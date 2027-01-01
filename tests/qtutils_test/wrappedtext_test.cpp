#include "widgets/ccharactercolumns.h"
#include "widgets/clightningfastviewer.h"
#include "widgets/cwrappedtext.h"
#include "qtcore_helpers/catch_qt.hpp"


// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QApplication>
#include <QFontMetrics>
#include <QString>
#include <QStringList>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <cstdint>
#include <random>
#include <utility>
#include <vector>

static constexpr int tabWidth = 4;

static CCharacterColumns fixedPitchColumns()
{
	CCharacterColumns columns{ QFontMetrics{ CLightningFastViewerWidget::preferredFixedFont(QApplication::font()) } };
	columns.setTabWidth(tabWidth);
	return columns;
}

static QStringList linesOf(const CWrappedText& wrapped)
{
	QStringList lines;
	for (qsizetype line = 0; line < wrapped.lineCount(); ++line)
		lines.push_back(wrapped.text().mid(wrapped.lineStart(line), wrapped.lineEnd(line) - wrapped.lineStart(line)));
	return lines;
}

static std::vector<uint32_t> logicalLineNumbersOf(const CWrappedText& wrapped)
{
	std::vector<uint32_t> numbers;
	for (qsizetype line = 0; line < wrapped.lineCount(); ++line)
		numbers.push_back(wrapped.logicalLineNumber(line));
	return numbers;
}

static bool isBlank(QChar ch)
{
	return ch == u' ' || ch == u'\t';
}

// Columns of [from, to) in a line that starts at 'from'
static qsizetype columnCount(const QString& text, qsizetype from, qsizetype to)
{
	qsizetype column = 0;
	for (qsizetype i = from; i < to; ++i)
	{
		const QChar ch = text[i];
		if (ch == u'\t')
			column += tabWidth - column % tabWidth;
		else if (ch.isHighSurrogate())
			column += 2;
		else if (ch != u'\n' && !ch.isLowSurrogate() && !(ch == u'\r' && i + 1 < text.size() && text[i + 1] == u'\n'))
			++column;
	}
	return column;
}

TEST_CASE("Text is wrapped after whitespace and anywhere in a word too long for a line", "[wrappedtext]")
{
	const CCharacterColumns columns = fixedPitchColumns();
	CWrappedText wrapped{ columns };
	const auto wrap = [&wrapped](const QString& text, qsizetype maxColumns) {
		wrapped.setText(text);
		wrapped.wrap(maxColumns);
		return linesOf(wrapped);
	};

	CHECK(wrap(QStringLiteral("one two three"), 7) == QStringList{ QStringLiteral("one two "), QStringLiteral("three") }); // The space hangs past the margin
	CHECK(wrapped.maxLineColumns() == 7);
	CHECK(wrap(QStringLiteral("one two three"), 6) == QStringList{ QStringLiteral("one "), QStringLiteral("two "), QStringLiteral("three") });
	CHECK(wrap(QStringLiteral("abcdefgh"), 3) == QStringList{ QStringLiteral("abc"), QStringLiteral("def"), QStringLiteral("gh") });
	CHECK(wrap(QStringLiteral("a\tb"), 4) == QStringList{ QStringLiteral("a\t"), QStringLiteral("b") });
	CHECK(wrap(QStringLiteral("a😀b"), 3) == QStringList{ QStringLiteral("a😀"), QStringLiteral("b") });
	CHECK(wrap(QStringLiteral("one two\nthree four"), CWrappedText::noWrapping) == QStringList{ QStringLiteral("one two\n"), QStringLiteral("three four") });
	CHECK(wrapped.maxLineColumns() == 10);
	CHECK(wrap(QString{}, 10).isEmpty());
}

TEST_CASE("Line breaks end logical lines and wrapping does not", "[wrappedtext]")
{
	const CCharacterColumns columns = fixedPitchColumns();
	CWrappedText wrapped{ columns };

	wrapped.setText(QStringLiteral("one two\r\n\nthree\n"));
	CHECK(wrapped.logicalLineCount() == 3);
	wrapped.wrap(5);
	CHECK(linesOf(wrapped) == QStringList{ QStringLiteral("one "), QStringLiteral("two\r\n"), QStringLiteral("\n"), QStringLiteral("three\n") });
	CHECK(logicalLineNumbersOf(wrapped) == std::vector<uint32_t>{ 1, 1, 2, 3 });

	wrapped.setText(QStringLiteral("one\ntwo"));
	CHECK(wrapped.logicalLineCount() == 2);
	CHECK(wrapped.lineCount() == 0); // Until wrapped
	CHECK(wrapped.lineOfOffset(0) < 0);
	wrapped.wrap(5);
	CHECK(logicalLineNumbersOf(wrapped) == std::vector<uint32_t>{ 1, 2 });
	CHECK(wrapped.lineOfOffset(3) == 0);
	CHECK(wrapped.lineOfOffset(4) == 1);
	CHECK(wrapped.lineOfOffset(7) < 0);
}

TEST_CASE("Lines are as long as the width allows", "[wrappedtext]")
{
	const auto seed = std::random_device{}();
	CAPTURE(seed);
	std::mt19937 random{ seed };

	const CCharacterColumns columns = fixedPitchColumns();
	CWrappedText wrapped{ columns };
	for (int i = 0; i < 300; ++i)
	{
		static const QStringList pieces{ QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c"), QStringLiteral("d"), QStringLiteral("e"), QStringLiteral("f"),
			QStringLiteral(" "), QStringLiteral("\t"), QStringLiteral("😀"), QStringLiteral("\n"), QStringLiteral("\r\n"), QStringLiteral("\r") };
		QString text;
		for (size_t size = 1 + random() % 200; size > 0; --size)
			text += pieces[static_cast<qsizetype>(random() % static_cast<size_t>(pieces.size()))];
		const qsizetype maxColumns = tabWidth + static_cast<qsizetype>(random() % 12);
		CAPTURE(text, maxColumns);

		wrapped.setText(text);
		wrapped.wrap(maxColumns);

		qsizetype offset = 0;
		uint32_t logicalLine = 1;
		for (qsizetype line = 0; line < wrapped.lineCount(); ++line)
		{
			CAPTURE(line);
			const qsizetype end = wrapped.lineEnd(line);
			REQUIRE(wrapped.lineStart(line) == offset);
			REQUIRE(end > offset);
			REQUIRE(wrapped.logicalLineNumber(line) == logicalLine);

			const bool endsInBlank = isBlank(text[end - 1]);
			REQUIRE(columnCount(text, offset, endsInBlank ? end - 1 : end) <= maxColumns);
			if (text[end - 1] == u'\n')
				++logicalLine;
			else if (end < text.size())
			{
				// What comes before the next place to wrap at does not fit, too
				qsizetype nextPlace = end;
				if (endsInBlank && end - 1 > offset)
				{
					while (nextPlace < text.size() && !isBlank(text[nextPlace]) && text[nextPlace] != u'\n')
						++nextPlace;
				}
				else
				{
					REQUIRE(std::none_of(text.cbegin() + offset + 1, text.cbegin() + end, isBlank)); // Else the line would end there
					++nextPlace;
				}
				REQUIRE(columnCount(text, offset, nextPlace) > maxColumns);
			}
			offset = end;
		}
		REQUIRE(offset == text.size());
	}
}

TEST_CASE("Text is wrapped again for another width or tab width", "[wrappedtext]")
{
	CCharacterColumns columns = fixedPitchColumns();
	CWrappedText wrapped{ columns };
	wrapped.setText(QStringLiteral("a\tb c"));
	wrapped.wrap(7);
	CHECK(wrapped.lineCount() == 1);
	wrapped.wrap(5);
	CHECK(linesOf(wrapped) == QStringList{ QStringLiteral("a\tb "), QStringLiteral("c") });

	columns.setTabWidth(8);
	wrapped.dropLines();
	CHECK(wrapped.lineCount() == 0);
	wrapped.wrap(5);
	CHECK(linesOf(wrapped) == QStringList{ QStringLiteral("a\t"), QStringLiteral("b c") });
}

TEST_CASE("Columns of a range within each line that it overlaps", "[wrappedtext]")
{
	const CCharacterColumns columns = fixedPitchColumns();
	CWrappedText wrapped{ columns };
	wrapped.setText(QStringLiteral("a\tbc\ndef"));
	wrapped.wrap(CWrappedText::noWrapping);

	using Columns = std::pair<qsizetype, qsizetype>;
	CHECK(wrapped.columnsOfRange(0, 1, 3) == Columns{ 1, 5 });
	CHECK(wrapped.columnsOfRange(0, 2, 7) == Columns{ 4, 7 }); // With the line break
	CHECK(wrapped.columnsOfRange(1, 2, 7) == Columns{ 0, 2 });
}
