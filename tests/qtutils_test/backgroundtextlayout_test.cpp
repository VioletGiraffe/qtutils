#include "widgets/cbackgroundtextlayout.h"
#include "widgets/cplaintexteditwithlinenumbers.h"
#include "widgets/searchinterfaces.h"
#include "qtcore_helpers/catch_qt.hpp"


// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QAbstractTextDocumentLayout>
#include <QApplication>
#include <QDeadlineTimer>
#include <QEventLoop>
#include <QFont>
#include <QPlainTextEdit>
#include <QPoint>
#include <QScrollBar>
#include <QString>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextLayout>
RESTORE_COMPILER_WARNINGS

#include <chrono>
#include <vector>

static constexpr int paragraphCount = 2'000;
// With some fonts, the text starts a fraction of a pixel below the view's edge, where the line above still shows
static constexpr QPoint insideTopLine{ 0, 3 };

// Every paragraph wraps to several lines
static void showWrappingText(QPlainTextEdit& view)
{
	view.setAttribute(Qt::WA_DontShowOnScreen);
	view.resize(400, 400);
	view.setPlainText((QStringLiteral("some words ").repeated(20) + QStringLiteral("needle\n")).repeated(paragraphCount));
	view.show();
	view.viewport()->grab();
}

static bool isAllLaidOut(const QPlainTextEdit& view)
{
	for (QTextBlock block = view.document()->begin(); block.isValid(); block = block.next())
	{
		if (block.layout()->lineCount() == 0)
			return false;
	}
	return true;
}

// Until all of the text is laid out, or the timeout
static bool waitForLayout(const QPlainTextEdit& view, std::chrono::milliseconds timeout = std::chrono::seconds{ 20 })
{
	const QDeadlineTimer deadline{ timeout };
	while (!isAllLaidOut(view) && !deadline.hasExpired())
		QApplication::processEvents(QEventLoop::AllEvents, 20);
	return isAllLaidOut(view);
}

TEST_CASE("Background layout lays out all of the text and leaves the text in view in place", "[backgroundtextlayout]")
{
	QPlainTextEdit view;
	showWrappingText(view);
	view.verticalScrollBar()->setValue(paragraphCount / 2);
	view.viewport()->grab(); // Lays out the text in view
	QApplication::processEvents();
	const int topPosition = view.cursorForPosition(insideTopLine).position();
	CBackgroundTextLayout layout{ view };
	waitForLayout(view, std::chrono::milliseconds{ 300 });
	CHECK(view.document()->lineCount() < 2 * paragraphCount); // Only the text in view, until enabled

	layout.setEnabled(true);
	REQUIRE(waitForLayout(view));
	CHECK(view.document()->lineCount() > 3 * paragraphCount);
	CHECK(view.cursorForPosition(insideTopLine).position() == topPosition);

	SECTION("Again at another width")
	{
		view.resize(300, 400);
		CHECK(!isAllLaidOut(view));
		CHECK(waitForLayout(view));
	}
	SECTION("But not a paragraph too long to do in the background")
	{
		QTextCursor{ view.document()->findBlockByNumber(paragraphCount - 100) }.insertText(QString{ 1'100'000, u'x' } + u'\n');
		QTextBlock longBlock = view.document()->findBlockByNumber(paragraphCount - 100);
		CHECK(!waitForLayout(view, std::chrono::milliseconds{ 1'000 }));
		CHECK(longBlock.layout()->lineCount() == 0);
		for (QTextBlock block = view.document()->begin(); block.isValid(); block = block.next())
			REQUIRE((block == longBlock || block.layout()->lineCount() > 0));
	}
	SECTION("Not once disabled")
	{
		layout.setEnabled(false);
		view.resize(300, 400);
		CHECK(!waitForLayout(view, std::chrono::milliseconds{ 600 }));
	}
}

TEST_CASE("A text view with line numbers keeps its top line as the text wraps anew", "[backgroundtextlayout][linenumbers]")
{
	CPlainTextEditWithLineNumbers view;
	showWrappingText(view);
	CBackgroundTextLayout layout{ view };
	layout.setEnabled(true);
	REQUIRE(waitForLayout(view));

	constexpr int topBlock = paragraphCount * 3 / 4;
	view.verticalScrollBar()->setValue(view.document()->findBlockByNumber(topBlock).firstLineNumber() + 2);
	REQUIRE(view.topPosition().blockNumber == topBlock);
	REQUIRE(view.topPosition().positionInBlock > 0);
	const int topPosition = view.cursorForPosition(insideTopLine).position();
	const auto isTopPositionInTopLine = [&] {
		const QTextCursor top = view.cursorForPosition(insideTopLine);
		const QTextLine line = top.block().layout()->lineForTextPosition(top.positionInBlock());
		const int lineStart = top.block().position() + line.textStart();
		return topPosition >= lineStart && topPosition < lineStart + line.textLength();
	};

	SECTION("At many widths in a row")
	{
		for (int width = 395; width >= 250; width -= 5)
		{
			view.resize(width, 400);
			REQUIRE(isTopPositionInTopLine());
		}
		REQUIRE(waitForLayout(view));
		CHECK(isTopPositionInTopLine());
	}
	SECTION("In another font")
	{
		QFont font = view.font();
		font.setPointSize(font.pointSize() + 4);
		view.setFont(font);
		CHECK(isTopPositionInTopLine());
	}
	SECTION("It can be restored in a new text")
	{
		const CPlainTextEditWithLineNumbers::TextPosition top = view.topPosition();
		view.setPlainText(view.toPlainText());
		view.scrollTo(top);
		CHECK(isTopPositionInTopLine());
	}
	SECTION("Or the end of a shorter one")
	{
		view.setPlainText(QStringLiteral("line\n").repeated(100));
		view.scrollTo({ .blockNumber = topBlock, .positionInBlock = 50 });
		CHECK(view.verticalScrollBar()->value() == view.verticalScrollBar()->maximum());
	}
}

// Without line numbers: their column's width follows the font, and a change of the text's width sets every paragraph back to one line
TEST_CASE("Background layout leaves the text in view in place as the line count shrinks", "[backgroundtextlayout]")
{
	QPlainTextEdit view;
	const QFont smallFont = view.font();
	QFont largeFont = smallFont;
	largeFont.setPointSize(smallFont.pointSize() * 2);
	view.setFont(largeFont);
	showWrappingText(view);
	// Loses more lines at once than there are below the view. Away from the text cursor, whose paragraph is laid out with the font change itself.
	QTextCursor{ view.document()->findBlockByNumber(100) }.insertText(QStringLiteral("some words ").repeated(10'000));
	CBackgroundTextLayout layout{ view };
	layout.setEnabled(true);
	REQUIRE(waitForLayout(view));

	// Close to the end: the scroll range gets shorter than the scroll bar's value
	constexpr int topBlock = paragraphCount - 40;
	view.verticalScrollBar()->setValue(view.document()->findBlockByNumber(topBlock).firstLineNumber());
	const auto topBlockNumber = [&view] { return view.cursorForPosition(insideTopLine).blockNumber(); };
	REQUIRE(topBlockNumber() == topBlock);
	const int lineCount = view.document()->lineCount();

	view.setFont(smallFont);
	CHECK(topBlockNumber() == topBlock);
	REQUIRE(waitForLayout(view));
	CHECK(view.document()->lineCount() < lineCount);
	CHECK(topBlockNumber() == topBlock);
}

TEST_CASE("A text view with line numbers keeps its top line in right-to-left text", "[linenumbers]")
{
	CPlainTextEditWithLineNumbers view;
	view.setAttribute(Qt::WA_DontShowOnScreen);
	view.setLayoutDirection(Qt::RightToLeft);
	view.resize(400, 400);
	view.setPlainText((QStringLiteral("שלום עולם ").repeated(40) + u'\n').repeated(100));
	view.show();
	view.viewport()->grab();
	view.verticalScrollBar()->setValue(50);
	view.verticalScrollBar()->setValue(view.verticalScrollBar()->value() + 2); // Within a paragraph: those in view are laid out by now
	const CPlainTextEditWithLineNumbers::TextPosition top = view.topPosition();
	REQUIRE(top.positionInBlock > 0);

	view.resize(395, 400);
	view.resize(400, 400);
	CHECK(view.topPosition().blockNumber == top.blockNumber);
	CHECK(view.topPosition().positionInBlock == top.positionInBlock);
}

TEST_CASE("Background layout waits while the slider is held", "[backgroundtextlayout]")
{
	QPlainTextEdit view;
	showWrappingText(view);
	CBackgroundTextLayout layout{ view };
	view.verticalScrollBar()->setSliderDown(true);
	layout.setEnabled(true);
	CHECK(!waitForLayout(view, std::chrono::milliseconds{ 500 }));

	view.verticalScrollBar()->setSliderDown(false);
	CHECK(waitForLayout(view));
}

TEST_CASE("Background layout does nothing without line wrap", "[backgroundtextlayout]")
{
	QPlainTextEdit view;
	view.setLineWrapMode(QPlainTextEdit::NoWrap);
	showWrappingText(view);
	CBackgroundTextLayout layout{ view };
	layout.setEnabled(true);
	CHECK(!waitForLayout(view, std::chrono::milliseconds{ 500 }));

	view.setLineWrapMode(QPlainTextEdit::WidgetWidth);
	CHECK(waitForLayout(view));
}

TEST_CASE("Background layout reports when it starts and when it is done", "[backgroundtextlayout]")
{
	QPlainTextEdit view;
	showWrappingText(view);
	std::vector<bool> reports;
	bool laidOutAtEnd = true;
	CBackgroundTextLayout layout{ view, [&](bool running) {
		reports.push_back(running);
		laidOutAtEnd = laidOutAtEnd && (running || isAllLaidOut(view));
	} };
	// Not waitForLayout(): the view lays out its last page itself, so all of the text can be laid out shortly before the report
	const auto waitUntilDone = [&reports] {
		const QDeadlineTimer deadline{ std::chrono::seconds{ 20 } };
		while ((reports.empty() || reports.back()) && !deadline.hasExpired())
			QApplication::processEvents(QEventLoop::AllEvents, 20);
	};
	CHECK(reports.empty());

	layout.setEnabled(true);
	waitUntilDone();
	CHECK(reports == std::vector{ true, false });
	CHECK(laidOutAtEnd);

	reports.clear();
	SECTION("Again at another width")
	{
		view.resize(300, 400);
		waitUntilDone();
		CHECK(reports == std::vector{ true, false });
		CHECK(laidOutAtEnd);
	}
	SECTION("When disabled halfway")
	{
		view.resize(300, 400);
		layout.setEnabled(false);
		CHECK(reports == std::vector{ true, false });
	}
	SECTION("When line wrap is turned off")
	{
		view.resize(300, 400);
		view.setLineWrapMode(QPlainTextEdit::NoWrap);
		CHECK(reports == std::vector{ true, false });
	}
	SECTION("But not without line wrap")
	{
		view.setLineWrapMode(QPlainTextEdit::NoWrap);
		view.resize(300, 300);
		CHECK(!waitForLayout(view, std::chrono::milliseconds{ 500 }));
		CHECK(reports.empty());
	}
}

TEST_CASE("Text with marked matches is laid out in the background", "[backgroundtextlayout][texteditsearch]")
{
	QPlainTextEdit view;
	showWrappingText(view);
	CTextEditSearchInterface<QPlainTextEdit> search{ view };
	view.viewport()->grab();
	CHECK(!waitForLayout(view, std::chrono::milliseconds{ 300 }));

	REQUIRE(search.find(QStringLiteral("needle"), {}) == FindResult::Found);
	view.viewport()->grab(); // Its paint marks the match
	CHECK(waitForLayout(view));
}
