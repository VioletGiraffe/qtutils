#include "text/cbytesource.h"
#include "text/clinebreakindex.h"
#include "text/ctextblock.h"
#include "qtcore_helpers/catch_qt.hpp"


// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QByteArray>
#include <QString>
#include <QStringEncoder>
#include <QStringView>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <memory>
#include <optional>
#include <random>
#include <utility>

namespace {

class TextSource final : public CByteSource
{
public:
	explicit TextSource(QByteArray bytes) : _bytes{ std::move(bytes) } {}

	int64_t size() const override { return _bytes.size(); }
	std::optional<QByteArray> read(int64_t offset, int64_t count) const override
	{
		largestRead = std::max(largestRead, count);
		return readable ? std::optional{ _bytes.sliced(offset, count) } : std::nullopt;
	}

	bool readable = true;
	mutable int64_t largestRead = 0;

private:
	const QByteArray _bytes;
};

void countOn(CLineBreakIndex& index, const CByteSource& source, const CTextBlockDecoder& decoder, int64_t blockSize)
{
	const int64_t from = index.countedUpTo();
	const int64_t to = std::min(from + blockSize, source.size());
	const std::optional<CTextBlock> block = CTextBlock::read(source, decoder, from, to);
	REQUIRE(block);
	index.addParts(CLineBreakIndex::countParts(*block, from, block->characterBoundary(to)));
}

} // namespace

TEST_CASE("The line breaks before any counted position are known", "[linebreakindex]")
{
	using Unicode = CTextBlockDecoder::Unicode;
	const auto [unicode, qtEncoding] = GENERATE(std::pair{ Unicode::Utf8, QStringConverter::Utf8 }, std::pair{ Unicode::Utf16LE, QStringConverter::Utf16LE }, std::pair{ Unicode::Utf32BE, QStringConverter::Utf32BE });
	const auto seed = std::random_device{}();
	CAPTURE(seed);
	std::mt19937 random{ seed };

	static constexpr QStringView pieces[]{ u"a", u"bc", u"я", u"漢", u"😀", u"\n", u"\r\n" };
	QString text;
	while (text.size() < 200'000)
		text += pieces[random() % std::size(pieces)];
	QStringEncoder encoder{ qtEncoding, QStringConverter::Flag::Default };
	const TextSource source{ encoder.encode(text) };
	const auto sharedSource = std::make_shared<TextSource>(source);
	const CTextBlockDecoder decoder{ unicode };
	const auto positionOf = [&](qsizetype charCount) { return static_cast<int64_t>(QByteArray{ encoder.encode(QStringView{ text }.first(charCount)) }.size()); };

	CLineBreakIndex index{ sharedSource, decoder };
	CHECK(index.lineBreaksBefore(0) == 0);
	CHECK(!index.lineBreaksBefore(1));
	while (index.countedUpTo() < source.size())
	{
		countOn(index, source, decoder, 1 + static_cast<int64_t>(random() % 200'000));

		for (int i = 0; i < 20; ++i)
		{
			auto charCount = static_cast<qsizetype>(random() % static_cast<size_t>(text.size() + 1));
			if (charCount > 0 && text[charCount - 1].isHighSurrogate())
				--charCount;
			const int64_t position = positionOf(charCount);
			CAPTURE(charCount, position, index.countedUpTo());
			if (position <= index.countedUpTo())
				REQUIRE(index.lineBreaksBefore(position) == QStringView{ text }.first(charCount).count(u'\n'));
			else
				REQUIRE(!index.lineBreaksBefore(position));
		}
	}
	CHECK(index.countedLineBreaks() == text.count(u'\n'));
	CHECK(index.lineBreaksBefore(source.size()) == text.count(u'\n'));
	CHECK(sharedSource->largestRead <= CLineBreakIndex::partSize + 100);

	sharedSource->readable = false;
	CHECK(!index.lineBreaksBefore(100));
}
