#include "widgets/ccharactercolumns.h"
#include "widgets/clightningfastviewer.h"
#include "widgets/cpagedtext.h"
#include "text/cbytesource.h"
#include "text/clinebreakindex.h"
#include "text/ctextblock.h"
#include "qtcore_helpers/catch_qt.hpp"


// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QApplication>
#include <QByteArray>
#include <QFontMetrics>
#include <QString>
#include <QStringEncoder>
#include <QStringList>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <memory>
#include <optional>
#include <random>
#include <utility>
#include <vector>

namespace {

constexpr int64_t pageSize = 256;
constexpr int64_t maxCutDistance = pageSize / 4;

CCharacterColumns fixedPitchColumns()
{
	return CCharacterColumns{ QFontMetrics{ CLightningFastViewerWidget::preferredFixedFont(QApplication::font()) } };
}

// Fails to read past 'readableSize'
class TextSource final : public CByteSource
{
public:
	explicit TextSource(QByteArray content) : bytes{ std::move(content) }, readableSize{ bytes.size() } {}

	int64_t size() const override { return bytes.size(); }
	std::optional<QByteArray> read(int64_t offset, int64_t count) const override
	{
		++reads;
		return offset + count <= readableSize ? std::optional{ bytes.sliced(offset, count) } : std::nullopt;
	}

	QByteArray bytes;
	int64_t readableSize;
	mutable int reads = 0;
};

struct Encoding
{
	CTextBlockDecoder::Unicode decoder;
	QStringConverter::Encoding encoder;
};

QByteArray encoded(const QString& text, Encoding encoding)
{
	QStringEncoder encoder{ encoding.encoder, QStringConverter::Flag::Default };
	return encoder.encode(text);
}

struct TextLine
{
	int64_t start;
	int64_t end;
	QString text;

	bool operator==(const TextLine&) const = default;
};

TextLine lineOf(const CPagedText& paged, qsizetype line)
{
	const CPagedText::Line inPage = paged.line(line);
	const CWrappedText& text = inPage.text();
	return { paged.lineStart(line), paged.lineEnd(line), text.text().mid(text.lineStart(inPage.index()), text.lineEnd(inPage.index()) - text.lineStart(inPage.index())) };
}

// All lines, each loaded on its own from the start on
std::vector<TextLine> allLines(CPagedText& paged)
{
	std::vector<TextLine> lines;
	for (int64_t position = 0; position < paged.size(); position = lines.back().end)
	{
		REQUIRE(paged.load(position, 0, 0));
		lines.push_back(lineOf(paged, paged.lineOfPosition(position)));
		REQUIRE(lines.back().start == position);
		REQUIRE(lines.back().end > position);
	}
	return lines;
}

// 'maxLineSize' in characters
QString randomText(std::mt19937& random, qsizetype size, qsizetype maxLineSize)
{
	static const QStringList pieces{ QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c"), QStringLiteral("d"), QStringLiteral(" "), QStringLiteral("\t"), QStringLiteral("я"), QStringLiteral("漢"), QStringLiteral("😀") };
	QString text;
	qsizetype lineSize = 0;
	while (text.size() < size)
	{
		if (lineSize >= maxLineSize || random() % 12 == 0)
		{
			text += random() % 2 == 0 ? QStringLiteral("\n") : QStringLiteral("\r\n");
			lineSize = 0;
			continue;
		}
		text += pieces[static_cast<qsizetype>(random() % static_cast<size_t>(pieces.size()))];
		++lineSize;
	}
	return text;
}

} // namespace

TEST_CASE("A text read in pages has the lines of the same text held whole", "[pagedtext]")
{
	const auto seed = std::random_device{}();
	CAPTURE(seed);
	std::mt19937 random{ seed };
	const auto encoding = GENERATE(Encoding{ CTextBlockDecoder::Unicode::Utf8, QStringConverter::Utf8 }, Encoding{ CTextBlockDecoder::Unicode::Utf16LE, QStringConverter::Utf16LE }, Encoding{ CTextBlockDecoder::Unicode::Utf32BE, QStringConverter::Utf32BE });
	const qsizetype maxColumns = GENERATE(qsizetype{ 9 }, CWrappedText::noWrapping);

	const CCharacterColumns columns = fixedPitchColumns();
	for (int i = 0; i < 10; ++i)
	{
		const QString text = randomText(random, static_cast<qsizetype>(random() % 3000), maxCutDistance / 4 - 3); // No line is long enough to be cut

		CPagedText whole{ columns };
		whole.setText(text);
		whole.wrap(maxColumns);
		QStringList wholeLines;
		for (qsizetype line = 0; line < whole.lineCount(); ++line)
			wholeLines.push_back(lineOf(whole, line).text);

		CPagedText paged{ columns };
		const auto source = std::make_shared<TextSource>(encoded(text, encoding));
		paged.setSource(source, CTextBlockDecoder{ encoding.decoder }, pageSize);
		CHECK(!paged.load(0, 0, 0)); // Not wrapped yet
		paged.wrap(maxColumns);
		const std::vector<TextLine> lines = allLines(paged);

		QStringList pagedLines;
		for (const TextLine& line : lines)
			pagedLines.push_back(line.text);
		REQUIRE(pagedLines == wholeLines);
		CHECK(paged.maxLineColumns() == whole.maxLineColumns());

		for (int jump = 0; jump < 30 && !lines.empty(); ++jump)
		{
			const auto index = static_cast<qsizetype>(random() % lines.size());
			const TextLine& expected = lines[static_cast<size_t>(index)];
			const int64_t position = expected.start + static_cast<int64_t>(random() % static_cast<uint64_t>(expected.end - expected.start));
			const auto before = static_cast<qsizetype>(random() % 40);
			const auto after = static_cast<qsizetype>(random() % 40);
			CAPTURE(index, position, before, after);

			REQUIRE(paged.load(position, before, after));
			const qsizetype line = paged.lineOfPosition(position);
			const qsizetype first = std::max<qsizetype>(index - before, 0);
			const qsizetype last = std::min(index + after, static_cast<qsizetype>(lines.size()) - 1);
			REQUIRE(line - (index - first) >= 0);
			REQUIRE(line + (last - index) < paged.lineCount());
			for (qsizetype expectedIndex = first; expectedIndex <= last; ++expectedIndex)
				REQUIRE(lineOf(paged, line + expectedIndex - index) == lines[static_cast<size_t>(expectedIndex)]);
		}

		const size_t lastCount = 1 + random() % 50;
		CHECK(paged.startOfLastLines(static_cast<qsizetype>(lastCount)) == (lastCount < lines.size() ? lines[lines.size() - lastCount].start : 0));
	}
}

TEST_CASE("Positions of a text read in pages are bytes", "[pagedtext]")
{
	const CCharacterColumns columns = fixedPitchColumns();
	const QString text = (QStringLiteral("aя漢😀 b\n")).repeated(100);
	const QByteArray utf8 = text.toUtf8();
	CPagedText paged{ columns };
	paged.setSource(std::make_shared<TextSource>(utf8), CTextBlockDecoder{ CTextBlockDecoder::Unicode::Utf8 }, pageSize);
	paged.wrap(CWrappedText::noWrapping);

	// a, я, 漢, 😀, space, b, line break
	static constexpr int64_t charStarts[]{ 0, 1, 3, 6, 10, 11, 12 };
	constexpr int64_t lineSize = 13;
	for (const int64_t lineStart : { int64_t{ 0 }, 30 * lineSize, 99 * lineSize })
	{
		REQUIRE(paged.load(lineStart, 1, 1));
		const qsizetype line = paged.lineOfPosition(lineStart);
		for (size_t i = 0; i < std::size(charStarts); ++i)
		{
			const int64_t start = lineStart + charStarts[i];
			const int64_t next = i + 1 < std::size(charStarts) ? lineStart + charStarts[i + 1] : lineStart + lineSize;
			CAPTURE(start);
			for (int64_t position = start; position < next; ++position)
				CHECK(paged.characterStart(position) == start);
			CHECK(paged.nextCharacter(start) == (next < utf8.size() ? next : start));
			CHECK(paged.previousCharacter(next) == start);
			if (i + 1 < std::size(charStarts)) // The line break takes no column
				CHECK(paged.positionAtColumn(line, paged.columnOfPosition(line, start)) == start);
		}
		CHECK(paged.previousCharacter(lineStart) == (lineStart > 0 ? lineStart - 1 : 0));
		CHECK(paged.wordAt(lineStart + 3) == std::pair{ lineStart, lineStart + 3 });
		CHECK(paged.textBetween(lineStart + 1, lineStart + 7) == QStringLiteral("я漢😀"));
		CHECK(paged.textBetween(lineStart + 2, lineStart + 6) == QStringLiteral("漢")); // Starts inside a character
	}
}

TEST_CASE("A line too long for a page is cut in the same places in both directions", "[pagedtext]")
{
	const CCharacterColumns columns = fixedPitchColumns();
	const QByteArray utf8 = QStringLiteral("яb").repeated(700).toUtf8() + "\nshort\n" + QByteArray{ 1000, 'x' };
	CPagedText paged{ columns };
	paged.setSource(std::make_shared<TextSource>(utf8), CTextBlockDecoder{ CTextBlockDecoder::Unicode::Utf8 }, pageSize);
	paged.wrap(CWrappedText::noWrapping);

	const std::vector<TextLine> lines = allLines(paged);
	QString text;
	for (const TextLine& line : lines)
	{
		text += line.text;
		CHECK(line.end - line.start <= pageSize + maxCutDistance + CTextBlockDecoder::maxCharBytes);
	}
	CHECK(text == QString::fromUtf8(utf8));
	CHECK(lines.size() <= static_cast<size_t>(utf8.size() / pageSize) + 3);

	for (size_t i = lines.size(); i-- > 0; )
	{
		REQUIRE(paged.load(lines[i].end - 1, 0, 0));
		CHECK(lineOf(paged, paged.lineOfPosition(lines[i].end - 1)) == lines[i]);
	}
}

TEST_CASE("The last line is not cut for lack of a line break", "[pagedtext]")
{
	const CCharacterColumns columns = fixedPitchColumns();
	const QByteArray lastLine{ maxCutDistance, 'x' };
	for (qsizetype before = pageSize - maxCutDistance; before <= pageSize; ++before) // The page size falls anywhere in the last line
	{
		CPagedText paged{ columns };
		paged.setSource(std::make_shared<TextSource>(QByteArray{ before - 1, 'a' } + '\n' + lastLine), CTextBlockDecoder::latin1(), pageSize);
		paged.wrap(CWrappedText::noWrapping);
		INFO(before);
		REQUIRE(paged.load(before + 5, 0, 0));
		CHECK(lineOf(paged, paged.lineOfPosition(before + 5)).text == QString::fromLatin1(lastLine));
		CHECK(paged.startOfLastLines(1) == before);
	}
}

TEST_CASE("The lines of a text read in pages are numbered once they are counted", "[pagedtext]")
{
	const auto seed = std::random_device{}();
	CAPTURE(seed);
	std::mt19937 random{ seed };
	const qsizetype maxLineSize = GENERATE(qsizetype{ 10 }, 3 * pageSize); // Some pages start in the middle of a line that long
	const qsizetype maxColumns = GENERATE(qsizetype{ 9 }, CWrappedText::noWrapping);

	const CCharacterColumns columns = fixedPitchColumns();
	QString text = randomText(random, 5000, maxLineSize);
	if (maxLineSize > pageSize)
		text += QString{ 1000, u'x' } + QStringLiteral("\nlast");
	const auto source = std::make_shared<TextSource>(text.toUtf8());
	const CTextBlockDecoder decoder{ CTextBlockDecoder::Unicode::Utf8 };
	CPagedText paged{ columns };
	paged.setSource(source, decoder, pageSize);
	paged.wrap(maxColumns);
	CLineBreakIndex lineBreaks{ source, decoder };

	REQUIRE(paged.load(0, 0, 0));
	CHECK(paged.numberLines(lineBreaks));
	CHECK(!paged.numberLines(lineBreaks)); // No others
	CHECK(paged.line(0).logicalLineNumber() == 1);
	REQUIRE(paged.load(source->size() - 1, 0, 0));
	CHECK(!paged.numberLines(lineBreaks)); // Not counted that far
	CHECK(!paged.line(0).logicalLineNumber());

	const std::optional<CTextBlock> wholeText = CTextBlock::read(*source, decoder, 0, source->size());
	REQUIRE(wholeText);
	lineBreaks.addParts(CLineBreakIndex::countParts(*wholeText, 0, source->size()));
	CHECK(paged.numberLines(lineBreaks));
	for (int64_t position = 0; position < source->size(); )
	{
		REQUIRE(paged.load(position, 0, 0));
		paged.numberLines(lineBreaks);
		const qsizetype line = paged.lineOfPosition(position);
		const int64_t start = paged.lineStart(line);
		const bool startsLogicalLine = start == 0 || source->bytes.at(start - 1) == '\n';
		CAPTURE(start);
		REQUIRE(paged.line(line).logicalLineNumber() == (startsLogicalLine ? std::optional{ source->bytes.first(start).count('\n') + 1 } : std::nullopt));
		position = paged.lineEnd(line);
	}
}

TEST_CASE("A long line that starts where a page does is numbered", "[pagedtext]")
{
	const auto [encoding, charSize] = GENERATE(std::pair{ Encoding{ CTextBlockDecoder::Unicode::Utf8, QStringConverter::Utf8 }, 1 }, std::pair{ Encoding{ CTextBlockDecoder::Unicode::Utf16LE, QStringConverter::Utf16LE }, 2 }, std::pair{ Encoding{ CTextBlockDecoder::Unicode::Utf32BE, QStringConverter::Utf32BE }, 4 });
	const QString text = QString{ pageSize / charSize - 1, u'a' } + u'\n' + QString{ 3 * pageSize, u'x' };
	const auto source = std::make_shared<TextSource>(encoded(text, encoding));
	const CTextBlockDecoder decoder{ encoding.decoder };
	const CCharacterColumns columns = fixedPitchColumns();
	CPagedText paged{ columns };
	paged.setSource(source, decoder, pageSize);
	paged.wrap(CWrappedText::noWrapping);
	CLineBreakIndex lineBreaks{ source, decoder };
	const std::optional<CTextBlock> wholeText = CTextBlock::read(*source, decoder, 0, source->size());
	REQUIRE(wholeText);
	lineBreaks.addParts(CLineBreakIndex::countParts(*wholeText, 0, source->size()));

	REQUIRE(paged.load(pageSize, 0, 1));
	paged.numberLines(lineBreaks);
	const qsizetype line = paged.lineOfPosition(pageSize);
	REQUIRE(paged.lineStart(line) == pageSize);
	CHECK(paged.line(line).logicalLineNumber() == 2);
	CHECK(!paged.line(line + 1).logicalLineNumber()); // Goes on with the same line
}

TEST_CASE("A page is read once and stays until it is unloaded", "[pagedtext]")
{
	const CCharacterColumns columns = fixedPitchColumns();
	const auto source = std::make_shared<TextSource>(QByteArray{ "line\n" }.repeated(2000));
	const int pageCount = static_cast<int>(source->size() / pageSize) + 1;
	CPagedText paged{ columns };
	paged.setSource(source, CTextBlockDecoder::latin1(), pageSize);
	paged.wrap(80);

	// One more at most, to find the page of the first position
	REQUIRE(paged.load(5000, 1000, 1000));
	CHECK(source->reads <= pageCount + 1);
	source->reads = 0;
	REQUIRE(paged.load(100, 20, 1000));
	REQUIRE(paged.load(9000, 1000, 20));
	CHECK(source->reads == 0);

	paged.unloadFarFrom(5000, 10, 10);
	CHECK(paged.lineOfPosition(5000) >= 10);
	CHECK(paged.lineOfPosition(100) < 0);
	CHECK(paged.lineCount() < 300);
}

TEST_CASE("A text whose content has changed is not read without end", "[pagedtext]")
{
	const CCharacterColumns columns = fixedPitchColumns();
	const auto source = std::make_shared<TextSource>((QByteArray{ 200, 'x' } + '\n').repeated(500));
	CPagedText paged{ columns };
	paged.setSource(source, CTextBlockDecoder::latin1(), pageSize);
	paged.wrap(CWrappedText::noWrapping);

	REQUIRE(paged.load(50'000, 2, 2));
	source->bytes = source->bytes.sliced(77) + QByteArray{ 77, 'y' };
	source->reads = 0;
	for (int64_t position = 50'000; position > 45'000; position -= 400)
		(void)paged.load(position, 5, 5);
	CHECK(source->reads < 100); // Of 390 pages
}

TEST_CASE("The readable part of a text is loaded", "[pagedtext]")
{
	const CCharacterColumns columns = fixedPitchColumns();
	const auto source = std::make_shared<TextSource>(QByteArray{ "line\n" }.repeated(1000));
	source->readableSize = 2000;
	CPagedText paged{ columns };
	paged.setSource(source, CTextBlockDecoder::latin1(), pageSize);
	paged.wrap(80);

	CHECK(paged.load(1000, 10, 10));
	CHECK(!paged.load(4000, 0, 0));
	CHECK(paged.lineOfPosition(1000) >= 0);
	CHECK(!paged.startOfLastLines(1));
	CHECK(!paged.textBetween(1990, 2010));

	source->readableSize = source->size();
	CHECK(paged.load(4000, 0, 0));
}
