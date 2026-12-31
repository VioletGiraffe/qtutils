#include "widgets/clightningfastviewer.h"
#include "qtcore_helpers/catch_qt.hpp"


// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QApplication>
#include <QFont>
#include <QFontMetricsF>
#include <QImage>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPixmap>
#include <QScrollBar>
#include <QString>
RESTORE_COMPILER_WARNINGS

#include <cmath>
#include <random>
#include <vector>

// The viewer's distance between the column checkpoints of a line
static constexpr qsizetype checkpointInterval = 4096;
static constexpr int tabWidth = 4;

// The display column of every offset, and one past the end, measured from the start of its line
static std::vector<qsizetype> modelColumns(const QString& text)
{
	std::vector<qsizetype> columns;
	qsizetype column = 0;
	for (qsizetype i = 0; i < text.size(); ++i)
	{
		columns.push_back(column);
		const QChar ch = text.at(i);
		if (ch == u'\n')
			column = 0;
		else if (ch == u'\t')
			column += tabWidth - column % tabWidth;
		else if (ch.isHighSurrogate())
			column += 2;
		else if (!ch.isLowSurrogate() && !(ch == u'\r' && i + 1 < text.size() && text.at(i + 1) == u'\n'))
			++column;
	}
	columns.push_back(column);
	return columns;
}

// ASCII with tabs and characters outside the BMP
static QString mixedText(qsizetype size, std::mt19937& random)
{
	QString text;
	while (text.size() < size)
	{
		const auto kind = random() % 20;
		if (kind == 0)
			text += u'\t';
		else if (kind == 1)
			text += QStringLiteral("😀");
		else
			text += QChar(char16_t(u'a' + random() % 26));
	}
	return text;
}

static QString textWithLongLines(std::mt19937& random)
{
	QString text;
	for (const qsizetype lineSize : { qsizetype{ 20'000 }, qsizetype{ 0 }, qsizetype{ 50 }, checkpointInterval - 1, checkpointInterval, checkpointInterval + 1, 3 * checkpointInterval, qsizetype{ 30'000 } })
		text += mixedText(lineSize, random) + (random() % 2 == 0 ? QStringLiteral("\n") : QStringLiteral("\r\n"));
	return text + mixedText(15'000, random);
}

// The viewer's columns are whole pixels wide. In this font a character is not, so text that ignores the columns visibly leaves them.
static QFont fontWithFractionalCharWidth()
{
	QFont font = CLightningFastViewerWidget::preferredFixedFont(QApplication::font());
	font.setHintingPreference(QFont::PreferNoHinting); // Hinting may round the width
	for (int pointSize = 9; pointSize <= 16; ++pointSize)
	{
		font.setPointSize(pointSize);
		const double width = QFontMetricsF{ font }.horizontalAdvance(u'0');
		if (std::abs(width - std::round(width)) > 0.2)
			return font;
	}
	FAIL("No size of the font has a fractional character width: " << font.family());
	return font;
}

static void layOutWithoutWrapping(CLightningFastViewerWidget& viewer, const QString& text)
{
	viewer.setFont(fontWithFractionalCharWidth());
	viewer.setTabWidth(tabWidth);
	viewer.setWordWrap(false);
	viewer.setText(text);
	viewer.resize(600, 400);
	viewer.grab(); // Delivers the resize
}

static int charWidth(const CLightningFastViewerWidget& viewer)
{
	return viewer.horizontalScrollBar()->singleStep();
}

// The horizontal scroll position after scrolling from 'from' no further than it takes to show the character at 'column'
static int scrolledToShow(const CLightningFastViewerWidget& viewer, int from, qsizetype column)
{
	const int width = charWidth(viewer);
	const int visibleWidth = viewer.horizontalScrollBar()->pageStep();
	const int x = static_cast<int>(column) * width;
	return x < from ? x : qMax(from, x + width - visibleWidth);
}

// The horizontal scroll position after selecting a match of 'columnCount' columns: 'from' while all of it is in view, otherwise the one that centers it
static int scrolledToMatch(const CLightningFastViewerWidget& viewer, int from, qsizetype column, qsizetype columnCount)
{
	const int x = static_cast<int>(column) * charWidth(viewer);
	const int width = static_cast<int>(columnCount) * charWidth(viewer);
	const int visibleWidth = viewer.horizontalScrollBar()->pageStep();
	if (x >= from && x + width <= from + visibleWidth)
		return from;

	return qBound(0, x - (visibleWidth - width) / 2, viewer.horizontalScrollBar()->maximum());
}

TEST_CASE("Selecting a match in a long line scrolls to its column", "[lightningviewer][columns]")
{
	std::mt19937 random{ 1 };
	const QString text = textWithLongLines(random);
	const std::vector<qsizetype> columns = modelColumns(text);

	CLightningFastViewerWidget viewer;
	layOutWithoutWrapping(viewer, text);
	REQUIRE(viewer.horizontalScrollBar()->maximum() > 0);

	const auto check = [&](qsizetype offset) {
		const qsizetype columnCount = text.at(offset) == u'\n' ? 1 : columns[offset + 1] - columns[offset];
		const int expected = scrolledToMatch(viewer, viewer.horizontalScrollBar()->value(), columns[offset], columnCount);
		viewer.selectMatch({ offset, 1 });
		CAPTURE(offset, columns[offset]);
		REQUIRE(viewer.horizontalScrollBar()->value() == expected);
	};

	for (qsizetype checkpoint = checkpointInterval; checkpoint < 20'000; checkpoint += checkpointInterval) // In the first line
	{
		for (const qsizetype offset : { checkpoint - 1, checkpoint, checkpoint + 1 })
			check(offset);
	}

	for (int i = 0; i < 2000; ++i)
		check(static_cast<qsizetype>(random() % static_cast<uint32_t>(text.size())));
}

TEST_CASE("A click in a long line lands on the character at its column", "[lightningviewer][columns]")
{
	std::mt19937 random{ 2 };
	const QString text = textWithLongLines(random);
	const std::vector<qsizetype> columns = modelColumns(text);

	CLightningFastViewerWidget viewer;
	layOutWithoutWrapping(viewer, text);
	QScrollBar* const scrollBar = viewer.horizontalScrollBar();
	const int width = charWidth(viewer);
	const int visibleColumns = scrollBar->pageStep() / width;
	const int contentLeft = viewer.viewport()->width() - scrollBar->pageStep();
	const qsizetype firstLineEnd = text.indexOf(u'\n');

	for (int i = 0; i < 2000; ++i)
	{
		// Past the first screenful, so that the scroll position below tells the columns apart
		const qsizetype offset = 2 * visibleColumns + static_cast<qsizetype>(random() % static_cast<uint32_t>(firstLineEnd - 2 * visibleColumns - 2));
		if (text.at(offset).isLowSurrogate())
			continue;

		scrollBar->setValue(static_cast<int>(columns[offset] - visibleColumns / 2) * width);
		const QPointF pos{ contentLeft + static_cast<double>(columns[offset] * width - scrollBar->value()), 1.0 };
		QMouseEvent press{ QEvent::MouseButtonPress, pos, pos, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier };
		QApplication::sendEvent(viewer.viewport(), &press);
		QMouseEvent release{ QEvent::MouseButtonRelease, pos, pos, Qt::LeftButton, Qt::NoButton, Qt::NoModifier };
		QApplication::sendEvent(viewer.viewport(), &release);

		// The next character's column shows where the click put the cursor
		scrollBar->setValue(0);
		QKeyEvent right{ QEvent::KeyPress, Qt::Key_Right, Qt::NoModifier };
		QApplication::sendEvent(&viewer, &right);
		CAPTURE(offset, columns[offset]);
		REQUIRE(scrollBar->value() == scrolledToShow(viewer, 0, columns[offset + 1]));
	}
}

TEST_CASE("Text far to the right is drawn as it is near the start of the line", "[lightningviewer][columns]")
{
	std::mt19937 random{ 3 };
	static constexpr int shiftedBy = 5; // Columns
	// The first screenful of the tail; 'shift' columns of the prefix are scrolled into view before it and left out
	const auto drawnAfterPrefix = [](qsizetype prefixSize, const QString& tail, int shift = 0) {
		CLightningFastViewerWidget viewer;
		layOutWithoutWrapping(viewer, QString(prefixSize, u'x') + tail);
		viewer.selectMatch({ prefixSize + 10, 5 });
		QScrollBar* const scrollBar = viewer.horizontalScrollBar();
		const int width = charWidth(viewer);
		scrollBar->setValue((static_cast<int>(prefixSize) - shift) * width);
		const int contentLeft = viewer.viewport()->width() - scrollBar->pageStep();
		// Ends a column before the view does: a letter may reach into the column before it, and the one past the view is not drawn
		const int comparedWidth = scrollBar->pageStep() - (shiftedBy + 1) * width;
		return viewer.viewport()->grab({ contentLeft + shift * width, 0, comparedWidth, viewer.viewport()->height() }).toImage();
	};

	const QString tail = QStringLiteral("abcdefgh") + mixedText(1000, random); // Letters first: a tab would hide that something is missing at the left edge
	const QImage nearStart = drawnAfterPrefix(400, tail);
	REQUIRE(nearStart != drawnAfterPrefix(400, mixedText(1000, random))); // The text is really drawn
	CHECK(drawnAfterPrefix(checkpointInterval, tail) == nearStart);
	CHECK(drawnAfterPrefix(40'000, tail) == nearStart);
	CHECK(drawnAfterPrefix(40'000, tail, shiftedBy) == nearStart);
}

TEST_CASE("A highlight does not move the text after it", "[lightningviewer][columns]")
{
	QString text;
	for (int i = 0; i < 100; ++i)
		text += QChar(char16_t(u'a' + i % 26));

	// Columns 40 to 60
	const auto drawnWithMatchAt = [&text](qsizetype offset) {
		CLightningFastViewerWidget viewer;
		layOutWithoutWrapping(viewer, text);
		viewer.selectMatch({ offset, 5 });
		const int contentLeft = viewer.viewport()->width() - viewer.horizontalScrollBar()->pageStep();
		const int width = charWidth(viewer);
		return viewer.viewport()->grab({ contentLeft + 40 * width, 0, 20 * width, viewer.viewport()->height() }).toImage();
	};

	REQUIRE(drawnWithMatchAt(10) != drawnWithMatchAt(45)); // The text and the highlight are really drawn
	CHECK(drawnWithMatchAt(10) == drawnWithMatchAt(30));
}
