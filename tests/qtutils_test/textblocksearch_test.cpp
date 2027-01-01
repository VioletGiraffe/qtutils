#include "text/cbytesource.h"
#include "text/ctextblocksearch.h"
#include "widgets/clightningfastviewer.h"
#include "qtcore_helpers/catch_qt.hpp"


// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QByteArray>
#include <QDeadlineTimer>
#include <QRegularExpression>
#include <QString>
#include <QStringEncoder>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <cstdint>
#include <optional>
#include <random>
#include <utility>
#include <variant>
#include <vector>

using Unicode = CTextBlockDecoder::Unicode;
using Pattern = MatchCounting::Pattern;

namespace {

class ByteArraySource final : public CByteSource
{
public:
	explicit ByteArraySource(QByteArray bytes) : _bytes{ std::move(bytes) } {}

	int64_t size() const override { return _bytes.size(); }
	std::optional<QByteArray> read(int64_t offset, int64_t count) const override
	{
		REQUIRE(offset >= 0);
		REQUIRE(count >= 0);
		REQUIRE(offset + count <= _bytes.size());
		largestRead = std::max(largestRead, count);
		if (offset + count > readableSize.value_or(_bytes.size()))
			return std::nullopt;
		return _bytes.mid(offset, count);
	}

	std::optional<int64_t> readableSize; // Reads past it fail
	mutable int64_t largestRead = 0;

private:
	const QByteArray _bytes;
};

// Searches the whole content, a range of rangeSize bytes at a time
std::vector<MatchRange> allMatches(const CTextBlockSearch& search, const CByteSource& source, int64_t rangeSize)
{
	std::vector<MatchRange> matches;
	for (int64_t from = 0; from < source.size(); )
	{
		const int64_t to = std::min(from + rangeSize, source.size());
		const std::optional<CTextBlockSearch::Matches> found = search.matchesStartingIn(from, to);
		REQUIRE(found);
		REQUIRE(found->nextFrom >= to);
		matches.insert(matches.end(), found->ranges.begin(), found->ranges.end());
		from = found->nextFrom;
	}
	return matches;
}

// What the viewer counts in the same text when all of it is loaded, as positions in the encoded text
template <typename Encode>
std::vector<MatchRange> matchesInLoadedText(const QString& text, const Pattern& pattern, QTextDocument::FindFlags flags, Encode encode)
{
	CLightningFastViewerWidget viewer;
	viewer.setText(text);
	const MatchCount count = std::visit([&](const auto& expression) { return viewer.countMatches(expression, flags, QDeadlineTimer{ QDeadlineTimer::Forever }); }, pattern);
	REQUIRE(count.complete());

	std::vector<MatchRange> matches;
	for (const MatchRange& match : *viewer.countedMatches())
		matches.push_back({ encode(text.left(match.start)).size(), encode(text.mid(match.start, match.length)).size() });
	return matches;
}

std::vector<MatchRange> matchesInLatin1(const QByteArray& text, const Pattern& pattern, QTextDocument::FindFlags flags, int64_t rangeSize, CTextMatcher::WordChars wordChars = CTextMatcher::WordChars::Unicode)
{
	const ByteArraySource source{ text };
	return allMatches(CTextBlockSearch{ source, CTextBlockDecoder::latin1(), CTextMatcher{ pattern, flags, wordChars } }, source, rangeSize);
}

} // namespace

TEST_CASE("Search range by range finds what the viewer finds in the loaded text", "[textblocksearch]")
{
	// Characters of 1 to 4 bytes in UTF-8, letters and others, few enough to match often
	const std::vector<QString> characters{ QStringLiteral("a"), QStringLiteral("a"), QStringLiteral("A"), QStringLiteral("b"), QStringLiteral(" "), QStringLiteral("\n"), QStringLiteral("я"), QStringLiteral("Я"), QStringLiteral("漢"), QStringLiteral("😀") };
	std::mt19937 random{ 1 };
	QString text;
	for (int i = 0; i < 500; ++i)
		text += characters[random() % characters.size()];

	const std::vector<Pattern> patterns{
		QStringLiteral("a"), QStringLiteral("aa"), QStringLiteral("aяa"), QStringLiteral("漢😀"), QStringLiteral("😀a😀"), QStringLiteral("absent"),
		QRegularExpression{ QStringLiteral("a+") }, QRegularExpression{ QStringLiteral("(?<=я)[ab]+") }, QRegularExpression{ QStringLiteral("\\ba\\b") },
		QRegularExpression{ QStringLiteral("^.") }, QRegularExpression{ QStringLiteral(".$") }, QRegularExpression{ QStringLiteral("b*") }, QRegularExpression{ QStringLiteral(".+\\n.") },
		QRegularExpression{ QStringLiteral("absent") }
	};
	const std::vector<std::pair<Unicode, QStringConverter::Encoding>> encodings{
		{ Unicode::Utf8, QStringConverter::Utf8 }, { Unicode::Utf16LE, QStringConverter::Utf16LE }, { Unicode::Utf16BE, QStringConverter::Utf16BE }, { Unicode::Utf32LE, QStringConverter::Utf32LE }
	};

	for (const auto& [encoding, qtEncoding] : encodings)
	{
		const auto encode = [qtEncoding = qtEncoding](const QString& string) -> QByteArray { return QStringEncoder{ qtEncoding }.encode(string); };
		const ByteArraySource source{ encode(text) };

		for (size_t patternIndex = 0; patternIndex < patterns.size(); ++patternIndex)
		{
			for (const QTextDocument::FindFlags flags : { QTextDocument::FindFlags{}, QTextDocument::FindFlags{ QTextDocument::FindCaseSensitively }, QTextDocument::FindFlags{ QTextDocument::FindWholeWords } })
			{
				const std::vector<MatchRange> expected = matchesInLoadedText(text, patterns[patternIndex], flags, encode);
				const CTextBlockSearch search{ source, CTextBlockDecoder{ encoding }, CTextMatcher{ patterns[patternIndex], flags } };
				for (const int64_t rangeSize : { int64_t{ 1 }, int64_t{ 7 }, int64_t{ 300 }, source.size() })
				{
					INFO(QStringConverter::nameForEncoding(qtEncoding) << ", pattern " << patternIndex << ", flags " << flags.toInt() << ", range size " << rangeSize);
					REQUIRE(allMatches(search, source, rangeSize) == expected);
				}
			}
		}
	}
}

TEST_CASE("Search reads little more than the range", "[textblocksearch]")
{
	const ByteArraySource source{ QByteArray{ 1'000'000, 'x' } };

	const CTextBlockSearch literal{ source, CTextBlockDecoder{ Unicode::Utf8 }, CTextMatcher{ QStringLiteral("abc"), {} } };
	REQUIRE(literal.matchesStartingIn(500'000, 510'000));
	CHECK(source.largestRead < 10'000 + 100);

	const CTextBlockSearch regex{ source, CTextBlockDecoder{ Unicode::Utf8 }, CTextMatcher{ QRegularExpression{ QStringLiteral("abc") }, {} } };
	REQUIRE(regex.matchesStartingIn(500'000, 510'000));
	CHECK(source.largestRead < 10'000 + 2 * CTextBlockSearch::maxRegexReach + 100);
}

TEST_CASE("A regex match ends at the reach past the range and the search goes on from there", "[textblocksearch]")
{
	constexpr int64_t rangeSize = 1000;
	constexpr int64_t longestMatch = rangeSize + CTextBlockSearch::maxRegexReach;
	const QByteArray text{ 2 * longestMatch + 10, 'x' };

	CHECK(matchesInLatin1(text, QRegularExpression{ QStringLiteral("x+") }, {}, rangeSize)
		== std::vector<MatchRange>{ { 0, longestMatch }, { longestMatch, longestMatch }, { 2 * longestMatch, 10 } });
}

TEST_CASE("Whole words in binary content are ASCII words", "[textblocksearch]")
{
	const QByteArray text{ "\xE4word word" };
	const QString pattern = QStringLiteral("word");

	for (const int64_t rangeSize : { 1, 100 })
	{
		CHECK(matchesInLatin1(text, pattern, QTextDocument::FindWholeWords, rangeSize) == std::vector<MatchRange>{ { 6, 4 } });
		CHECK(matchesInLatin1(text, pattern, QTextDocument::FindWholeWords, rangeSize, CTextMatcher::WordChars::Ascii) == std::vector<MatchRange>{ { 1, 4 }, { 6, 4 } });
	}
}

TEST_CASE("Search tells in which range a regex gave up", "[textblocksearch]")
{
	const ByteArraySource source{ QByteArray{ 40, 'a' } + "!" + QByteArray{ 2 * CTextBlockSearch::maxRegexReach, ' ' } + "b" };
	const CTextBlockSearch search{ source, CTextBlockDecoder::latin1(), CTextMatcher{ QRegularExpression{ QStringLiteral("(a+)+$|b") }, {} } };

	const auto complexRange = search.matchesStartingIn(0, 50);
	REQUIRE(complexRange);
	CHECK(complexRange->gaveUp);
	CHECK(complexRange->nextFrom == 50);

	const auto lastRange = search.matchesStartingIn(source.size() - 10, source.size());
	REQUIRE(lastRange);
	CHECK(!lastRange->gaveUp);
	CHECK(lastRange->ranges == std::vector<MatchRange>{ { source.size() - 1, 1 } });
}

TEST_CASE("Search reports content it cannot read", "[textblocksearch]")
{
	ByteArraySource source{ QByteArrayLiteral("needle needle needle") };
	source.readableSize = 18; // Cut in the third one
	const CTextBlockSearch search{ source, CTextBlockDecoder::latin1(), CTextMatcher{ QStringLiteral("needle"), {} } };

	CHECK(!search.matchesStartingIn(0, source.size()));
	// The context read past the range reaches the unreadable end
	CHECK(!search.matchesStartingIn(0, 1));

	source.readableSize.reset();
	const auto found = search.matchesStartingIn(0, 1);
	REQUIRE(found);
	CHECK(found->ranges == std::vector<MatchRange>{ { 0, 6 } });
	CHECK(found->nextFrom == 6);
}
