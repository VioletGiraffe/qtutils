#include "text/ctextmatcher.h"
#include "qtcore_helpers/catch_qt.hpp"


// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QRegularExpression>
#include <QString>
RESTORE_COMPILER_WARNINGS

#include <vector>

using Match = CTextMatcher::Match;
using Pattern = MatchCounting::Pattern;

static constexpr Match noMatch{};

static std::vector<Match> matchesIn(const CTextMatcher& matcher, const QString& text, qsizetype from, qsizetype end, qsizetype& nextFrom)
{
	std::vector<Match> matches;
	const CTextMatcher::Progress progress = matcher.forEachMatch(text, from, end, [&](qsizetype position, qsizetype length) { matches.push_back({ position, length }); });
	CHECK(!progress.gaveUp);
	nextFrom = progress.nextFrom;
	return matches;
}

TEST_CASE("Matcher takes the whole matches that start in the range", "[textmatcher]")
{
	const QString text = QStringLiteral("abab ab");
	for (const Pattern& pattern : { Pattern{ QStringLiteral("ab") }, Pattern{ QRegularExpression{ QStringLiteral("ab") } } })
	{
		const CTextMatcher matcher{ pattern, {} };
		qsizetype nextFrom = -1;
		CHECK(matchesIn(matcher, text, 0, 3, nextFrom) == std::vector<Match>{ { 0, 2 }, { 2, 2 } });
		CHECK(nextFrom == 4); // Past the match that goes over the end
		CHECK(matchesIn(matcher, text, 1, 5, nextFrom) == std::vector<Match>{ { 2, 2 } });
		CHECK(nextFrom == 5);

		CHECK(matcher.firstMatch(text, 1, 7) == Match{ 2, 2 });
		CHECK(matcher.firstMatch(text, 3, 5) == noMatch);
		CHECK(matcher.lastMatch(text, 0, 5) == Match{ 2, 2 });
		CHECK(matcher.lastMatch(text, 0, 7) == Match{ 5, 2 });
		CHECK(matcher.lastMatch(text, 3, 5) == noMatch);
		CHECK(matcher.lastMatch(text, 0, 0) == noMatch);
	}
}

TEST_CASE("Matcher stops when told to", "[textmatcher]")
{
	const CTextMatcher matcher{ QStringLiteral("a"), QTextDocument::FindWholeWords };
	std::vector<qsizetype> positions;
	std::vector<qsizetype> offeredStops;
	const qsizetype nextFrom = matcher.forEachMatch(QStringLiteral("aa a a"), 0, 6,
		[&](qsizetype position, qsizetype /*length*/) { positions.push_back(position); },
		[&](qsizetype next) { offeredStops.push_back(next); return next == 4; }).nextFrom;

	CHECK(nextFrom == 4);
	CHECK(positions == std::vector<qsizetype>{ 3 });
	CHECK(offeredStops == std::vector<qsizetype>{ 1, 2, 4 }); // The matches that are not whole words included
}

TEST_CASE("Matcher skips parts of words in both directions", "[textmatcher]")
{
	const QString text = QStringLiteral("ab xab äab ab");
	for (const Pattern& pattern : { Pattern{ QStringLiteral("AB") }, Pattern{ QRegularExpression{ QStringLiteral("AB") } } })
	{
		const CTextMatcher unicode{ pattern, QTextDocument::FindWholeWords };
		CHECK(unicode.firstMatch(text, 1, text.size()) == Match{ 11, 2 });
		CHECK(unicode.lastMatch(text, 0, 11) == Match{ 0, 2 });

		const CTextMatcher ascii{ pattern, QTextDocument::FindWholeWords, CTextMatcher::WordChars::Ascii };
		CHECK(ascii.firstMatch(text, 1, text.size()) == Match{ 8, 2 });
		CHECK(ascii.lastMatch(text, 0, 11) == Match{ 8, 2 });

		CHECK(CTextMatcher{ pattern, QTextDocument::FindCaseSensitively }.firstMatch(text, 0, text.size()) == noMatch);
	}
}

TEST_CASE("Matcher finds an emoji in a long text when case is ignored", "[textmatcher]")
{
	const QString text = QString{ 1000, u'x' } + QStringLiteral("Hello 😀 hello 😀");
	const CTextMatcher matcher{ QStringLiteral("hello 😀"), {} };
	CHECK(matcher.firstMatch(text, 0, text.size()) == Match{ 1000, 8 });
	CHECK(matcher.lastMatch(text, 0, text.size()) == Match{ 1009, 8 });
}

TEST_CASE("Matcher tells when a regex gave up", "[textmatcher]")
{
	const QString text = QString{ 40, u'a' } + QStringLiteral("! b b");
	const CTextMatcher matcher{ QRegularExpression{ QStringLiteral("(a+)+$|b") }, {} };

	CHECK(matcher.forEachMatch(text, 0, text.size(), [](qsizetype, qsizetype) { FAIL(); }).gaveUp);
	CHECK(matcher.firstMatch(text, 0, text.size()) == Match{ .gaveUp = true });
	CHECK(matcher.lastMatch(text, 0, text.size()) == Match{ .gaveUp = true });
	CHECK(matcher.firstMatch(text, 41, text.size()) == Match{ 42, 1 }); // Past the part that is too complex

	const QString invalidText = QStringLiteral("b") + QChar{ 0xD83D }; // A surrogate alone
	CHECK(matcher.firstMatch(invalidText, 0, invalidText.size()) == Match{ .gaveUp = true });
}

TEST_CASE("Matcher searches on from inside a surrogate pair", "[textmatcher]")
{
	const QString text = QStringLiteral("😀a");
	for (const Pattern& pattern : { Pattern{ QStringLiteral("a") }, Pattern{ QRegularExpression{ QStringLiteral("a") } } })
		CHECK(CTextMatcher{ pattern, {} }.firstMatch(text, 1, text.size()) == Match{ 2, 1 });
	CHECK(CTextMatcher{ QRegularExpression{ QStringLiteral("c") }, {} }.firstMatch(text, 1, text.size()) == noMatch);
}

TEST_CASE("Matcher finds no empty match and nothing for an empty pattern or an invalid regex", "[textmatcher]")
{
	const QString text = QStringLiteral("text (");
	for (const Pattern& pattern : { Pattern{ QString{} }, Pattern{ QRegularExpression{} }, Pattern{ QRegularExpression{ QStringLiteral("(") } }, Pattern{ QRegularExpression{ QStringLiteral("z*") } } })
	{
		const CTextMatcher matcher{ pattern, {} };
		qsizetype nextFrom = -1;
		CHECK(matchesIn(matcher, text, 0, text.size(), nextFrom).empty());
		CHECK(nextFrom == text.size());
		CHECK(matcher.firstMatch(text, 0, text.size()) == noMatch);
		CHECK(matcher.lastMatch(text, 0, text.size()) == noMatch);
	}
}
