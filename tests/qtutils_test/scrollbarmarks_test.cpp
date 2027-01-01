#include "backgroundsearch_waiting.h"

#include "widgets/clightningfastviewer.h"
#include "widgets/cscrollbarmarks.h"
#include "widgets/searchinterfaces.h"
#include "widgets/searchmatchstyle.h"
#include "qtcore_helpers/catch_qt.hpp"


// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QAbstractTextDocumentLayout>
#include <QApplication>
#include <QByteArray>
#include <QColor>
#include <QCursor>
#include <QDeadlineTimer>
#include <QElapsedTimer>
#include <QEvent>
#include <QEventLoop>
#include <QHelpEvent>
#include <QImage>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QPoint>
#include <QPointF>
#include <QScrollBar>
#include <QString>
#include <QStyle>
#include <QStyleFactory>
#include <QStyleOptionSlider>
#include <QTextBlock>
#include <QTextDocument>
#include <QTextEdit>
#include <QTextLayout>
#include <QTimer>
#include <QToolTip>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <optional>
#include <vector>

static QRect partOf(const QScrollBar& scrollBar, QStyle::SubControl part)
{
	QStyleOptionSlider option;
	option.initFrom(&scrollBar);
	option.orientation = scrollBar.orientation();
	option.minimum = scrollBar.minimum();
	option.maximum = scrollBar.maximum();
	option.sliderPosition = scrollBar.sliderPosition();
	option.sliderValue = scrollBar.value();
	option.pageStep = scrollBar.pageStep();
	return scrollBar.style()->subControlRect(QStyle::CC_ScrollBar, &option, part, &scrollBar);
}

// The marks are updated from a timer, some time after a change of the scroll range
static void waitForMarks()
{
	QEventLoop loop;
	QTimer::singleShot(400, &loop, &QEventLoop::quit);
	loop.exec();
}

// The rows of the scroll bar with a pixel of this colour
static std::vector<int> rowsPainted(QScrollBar& scrollBar, const QColor& color)
{
	const QImage image = scrollBar.grab().toImage();
	std::vector<int> rows;
	for (int y = 0; y < image.height(); ++y)
	{
		for (int x = 0; x < image.width(); ++x)
		{
			if (image.pixel(x, y) == color.rgb())
			{
				rows.push_back(y);
				break;
			}
		}
	}
	return rows;
}

TEST_CASE("Every range has a mark at its place on the scroll bar", "[scrollbarmarks]")
{
	constexpr int64_t contentSize = 1'000'003;
	QScrollBar scrollBar{ Qt::Vertical };
	scrollBar.setAttribute(Qt::WA_DontShowOnScreen);
	scrollBar.resize(16, 500);
	scrollBar.setRange(0, 100);
	auto* const marks = new CScrollBarMarks{ scrollBar, [](int64_t position) { return static_cast<double>(position) / contentSize; }, SearchMatchStyle::scrollBarMarks };
	scrollBar.show();
	const QRect groove = partOf(scrollBar, QStyle::SC_ScrollBarGroove);
	const auto rowOf = [&groove](int64_t position) { return groove.top() + static_cast<int>(static_cast<double>(position) / contentSize * groove.height()); };

	const auto matches = std::make_shared<MatchList>();
	marks->setMarks(matches, std::nullopt);
	waitForMarks();
	CHECK(rowsPainted(scrollBar, SearchMatchStyle::otherFill).empty());

	for (const int64_t position : { int64_t{ 0 }, int64_t{ 1 }, int64_t{ 333'333 }, int64_t{ 700'000 }, contentSize - 1 })
		matches->push_back(MatchRange{ position, 1 });
	marks->setMarks(matches, std::nullopt); // The same list, grown
	waitForMarks();

	std::vector<int> expected;
	for (const MatchRange& match : *matches)
	{
		for (int row = rowOf(match.start) - 1; row <= rowOf(match.start) + 1; ++row)
			expected.push_back(row);
	}
	std::ranges::sort(expected);
	expected.erase(std::ranges::unique(expected).begin(), expected.end());
	std::erase_if(expected, [&](int row) { return row < 0 || row >= scrollBar.height(); });
	CHECK(rowsPainted(scrollBar, SearchMatchStyle::otherFill) == expected);

	marks->setMarks(matches, MatchRange{ 333'333, 1 });
	waitForMarks();
	const std::vector<int> current = rowsPainted(scrollBar, SearchMatchStyle::currentFill);
	REQUIRE(!current.empty());
	CHECK((current.front() + current.back()) / 2 == rowOf(333'333));

	scrollBar.setRange(0, 0); // All of the content is in view
	waitForMarks();
	CHECK(rowsPainted(scrollBar, SearchMatchStyle::otherFill).empty());
	CHECK(rowsPainted(scrollBar, SearchMatchStyle::currentFill).empty());

	scrollBar.setRange(0, 100);
	marks->setMarks(matches, std::nullopt); // The current match's mark covers others
	waitForMarks();
	CHECK(rowsPainted(scrollBar, SearchMatchStyle::otherFill) == expected);

	marks->setMarks(nullptr, std::nullopt);
	waitForMarks();
	CHECK(rowsPainted(scrollBar, SearchMatchStyle::otherFill).empty());
	CHECK(rowsPainted(scrollBar, SearchMatchStyle::currentFill).empty());
}

TEST_CASE("No place is looked up while the layout settles", "[scrollbarmarks]")
{
	const bool settling = GENERATE(false, true);
	QScrollBar scrollBar{ Qt::Vertical };
	scrollBar.setAttribute(Qt::WA_DontShowOnScreen);
	scrollBar.resize(16, 500);
	int lookups = 0;
	const auto placeOf = [&lookups](int64_t /*position*/) {
		++lookups;
		return 0.5;
	};
	auto* const marks = new CScrollBarMarks{ scrollBar, placeOf, SearchMatchStyle::scrollBarMarks, settling ? std::chrono::hours{ 1 } : std::chrono::hours{ 0 } };
	scrollBar.show();

	scrollBar.setRange(0, 100);
	marks->setMarks(nullptr, MatchRange{ 1, 1 });
	waitForMarks();
	CHECK((lookups == 0) == settling);
}

static void sendMouse(QScrollBar& scrollBar, QEvent::Type type, int y, Qt::MouseButton button = Qt::NoButton, Qt::MouseButtons buttons = Qt::NoButton)
{
	const QPointF pos{ scrollBar.width() / 2.0, static_cast<double>(y) };
	QMouseEvent event{ type, pos, scrollBar.mapToGlobal(pos), button, buttons, Qt::NoModifier };
	QApplication::sendEvent(&scrollBar, &event);
}

static void click(QScrollBar& scrollBar, int y)
{
	sendMouse(scrollBar, QEvent::MouseButtonPress, y, Qt::LeftButton, Qt::LeftButton);
	sendMouse(scrollBar, QEvent::MouseButtonRelease, y, Qt::LeftButton);
}

// Whether the mouse, where it was last moved to, is over a mark
static bool isHovered(const QScrollBar& scrollBar)
{
	return scrollBar.cursor().shape() == Qt::PointingHandCursor;
}

// Moves the mouse down the scroll bar to the first mark
static int hoverFirstMark(QScrollBar& scrollBar)
{
	int y = 0;
	do
		sendMouse(scrollBar, QEvent::MouseMove, y);
	while (!isHovered(scrollBar) && ++y < scrollBar.height());
	REQUIRE(y < scrollBar.height());
	return y;
}

static QString toolTipAt(QScrollBar& scrollBar, int y)
{
	const QPoint pos{ scrollBar.width() / 2, y };
	QHelpEvent help{ QEvent::ToolTip, pos, scrollBar.mapToGlobal(pos) };
	QApplication::sendEvent(&scrollBar, &help);
	return QToolTip::text();
}

TEST_CASE("Marks are updated now and then while the scroll range keeps changing", "[scrollbarmarks]")
{
	QScrollBar scrollBar{ Qt::Vertical };
	scrollBar.setAttribute(Qt::WA_DontShowOnScreen);
	scrollBar.resize(16, 500);
	scrollBar.setRange(0, 100);
	int lookups = 0;
	auto* const marks = new CScrollBarMarks{ scrollBar, [&lookups](int64_t /*position*/) { ++lookups; return 0.5; }, SearchMatchStyle::scrollBarMarks };
	scrollBar.show();
	marks->setMarks(nullptr, MatchRange{ 1, 1 });
	waitForMarks();
	lookups = 0;

	QElapsedTimer elapsed;
	elapsed.start();
	int changes = 0;
	while (elapsed.elapsed() < 1'000)
	{
		scrollBar.setMaximum(100 + ++changes);
		QApplication::processEvents(QEventLoop::AllEvents, 1);
	}
	CHECK(lookups >= 2);
	CHECK(lookups <= 6);
	CHECK(changes > 20);

	// The height of the bar is followed at once
	lookups = 0;
	scrollBar.resize(16, 400);
	QApplication::processEvents();
	CHECK(lookups == 1);
}

TEST_CASE("Marks are faded from a change of the scroll range until the layout in progress is done", "[scrollbarmarks]")
{
	QScrollBar scrollBar{ Qt::Vertical };
	scrollBar.setAttribute(Qt::WA_DontShowOnScreen);
	scrollBar.resize(16, 500);
	scrollBar.setRange(0, 100);
	double place = 0.5;
	auto* const marks = new CScrollBarMarks{ scrollBar, [&place](int64_t position) { return place + static_cast<double>(position) / 1'000; }, SearchMatchStyle::scrollBarMarks };
	scrollBar.show();
	const QImage bare = scrollBar.grab().toImage();

	const auto matches = std::make_shared<MatchList>();
	matches->push_back(MatchRange{ 0, 1 });
	matches->push_back(MatchRange{ 3, 1 }); // One or two pixels lower, so the marks overlap
	marks->setMarks(matches, std::nullopt);
	waitForMarks();
	const std::vector<int> fullRows = rowsPainted(scrollBar, SearchMatchStyle::otherFill);
	REQUIRE(fullRows.size() > 3);

	marks->setLayoutInProgress(true);
	QApplication::processEvents();
	CHECK(rowsPainted(scrollBar, SearchMatchStyle::otherFill) == fullRows);

	const auto checkFaded = [&] {
		CHECK(rowsPainted(scrollBar, SearchMatchStyle::otherFill).empty());
		const QImage faded = scrollBar.grab().toImage();
		const int x = faded.width() / 2;
		const QRgb color = faded.pixel(x, fullRows.front());
		CHECK(color != bare.pixel(x, fullRows.front()));
		for (const int row : fullRows)
			CHECK(faded.pixel(x, row) == color); // Also where the marks overlap
	};
	scrollBar.setRange(0, 101);
	checkFaded();
	waitForMarks(); // An update in the meantime
	checkFaded();

	// The last update comes at once, even right after another one
	scrollBar.setRange(0, 102);
	QApplication::processEvents();
	place = 0.7;
	scrollBar.setRange(0, 103);
	marks->setLayoutInProgress(false);
	QApplication::processEvents();
	const std::vector<int> finalRows = rowsPainted(scrollBar, SearchMatchStyle::otherFill);
	REQUIRE(!finalRows.empty());
	CHECK(finalRows.front() > fullRows.back());
}

TEST_CASE("Marks of a text edit are faded only while the background layout moves them", "[scrollbarmarks][texteditsearch]")
{
	QPlainTextEdit view;
	view.setAttribute(Qt::WA_DontShowOnScreen);
	view.resize(400, 400);
	view.setPlainText((QStringLiteral("some words ").repeated(20) + QStringLiteral("needle\n")).repeated(5'000));
	view.show();
	CTextEditSearchInterface<QPlainTextEdit> search{ view };
	REQUIRE(search.countMatches(QStringLiteral("needle"), {}, QDeadlineTimer{ QDeadlineTimer::Forever }, true).total == 5'000);
	const QTextDocument& document = *view.document();
	const auto isLaidOut = [&](int blockNumber) { return document.findBlockByNumber(blockNumber).layout()->lineCount() > 0; };
	view.viewport()->grab(); // Its paint marks the matches

	int timesMoving = 0;
	QObject::connect(document.documentLayout(), &QAbstractTextDocumentLayout::documentSizeChanged, &view, [&] {
		++timesMoving;
		CHECK(rowsPainted(*view.verticalScrollBar(), SearchMatchStyle::otherFill).empty());
	});
	const QDeadlineTimer deadline{ std::chrono::seconds{ 20 } };
	while (!isLaidOut(4'900) && !deadline.hasExpired()) // The view itself lays out the last page, for the scroll range
		QApplication::processEvents(QEventLoop::AllEvents, 1);
	CHECK(timesMoving > 0);
	waitForMarks();
	CHECK(!rowsPainted(*view.verticalScrollBar(), SearchMatchStyle::otherFill).empty());

	// Laid out again with the same line count, as after coloring it
	const QTextBlock block = document.findBlockByNumber(2'000);
	view.document()->markContentsDirty(block.position(), block.length());
	REQUIRE(!isLaidOut(2'000));
	while (!isLaidOut(2'000) && !deadline.hasExpired())
	{
		CHECK(!rowsPainted(*view.verticalScrollBar(), SearchMatchStyle::otherFill).empty());
		QApplication::processEvents(QEventLoop::AllEvents, 1);
	}
	CHECK(isLaidOut(2'000));
	CHECK(!rowsPainted(*view.verticalScrollBar(), SearchMatchStyle::otherFill).empty());
}

TEST_CASE("Marks take the clicks close to them and leave the others to the scroll bar", "[scrollbarmarks][interaction]")
{
	constexpr int64_t contentSize = 1'000;
	QScrollBar scrollBar{ Qt::Vertical };
	scrollBar.setAttribute(Qt::WA_DontShowOnScreen);
	scrollBar.resize(16, 500);
	scrollBar.setRange(0, 900);
	scrollBar.setPageStep(100);
	auto* const marks = new CScrollBarMarks{ scrollBar, [](int64_t position) { return static_cast<double>(position) / contentSize; }, SearchMatchStyle::scrollBarMarks };
	scrollBar.show();
	const QRect groove = partOf(scrollBar, QStyle::SC_ScrollBarGroove);
	const auto yOf = [&groove](int64_t position) { return groove.top() + static_cast<int>(position * groove.height() / contentSize); };

	const auto matches = std::make_shared<MatchList>();
	matches->push_back(MatchRange{ 20, 1 }); // Under the slider at the top
	for (const int64_t start : { 500, 500, 500, 700 })
		matches->push_back(MatchRange{ start, 1 });
	const MatchRange current{ 800, 5 };
	marks->setMarks(matches, current);
	waitForMarks();

	std::vector<CScrollBarMarks::Mark> clicked;
	const auto isHoveredAt = [&scrollBar](int y) {
		sendMouse(scrollBar, QEvent::MouseMove, y);
		return isHovered(scrollBar);
	};

	SECTION("Not without an interaction")
	{
		CHECK(!isHoveredAt(yOf(500)));
		click(scrollBar, yOf(500));
		CHECK(scrollBar.value() != 0);
	}

	marks->setInteraction({ .onClicked = [&clicked](const CScrollBarMarks::Mark& mark) { clicked.push_back(mark); }, .toolTip = [](const CScrollBarMarks::Mark& mark) { return QString::number(mark.firstRange.start); } });

	SECTION("On a mark and next to it")
	{
		for (const int offset : { 0, -4, 4 })
		{
			CAPTURE(offset);
			clicked.clear();
			CHECK(isHoveredAt(yOf(500) + offset));
			click(scrollBar, yOf(500) + offset);
			REQUIRE(clicked.size() == 1);
			CHECK(clicked.front().firstRange == MatchRange{ 500, 1 });
			CHECK(clicked.front().rangeCount == 3);
			CHECK(scrollBar.value() == 0);
			CHECK(!scrollBar.isSliderDown());
		}
	}
	SECTION("On the current mark")
	{
		CHECK(isHoveredAt(yOf(800)));
		click(scrollBar, yOf(800));
		REQUIRE(clicked.size() == 1);
		CHECK(clicked.front().firstRange == current);
		CHECK(clicked.front().rangeCount == 1);
	}
	SECTION("Between marks")
	{
		CHECK(isHoveredAt(yOf(500)));
		CHECK(!isHoveredAt(yOf(600)));
		click(scrollBar, yOf(600));
		CHECK(clicked.empty());
		CHECK(scrollBar.value() != 0);
	}
	SECTION("Not on the slider")
	{
		CHECK(!isHoveredAt(yOf(20)));
		sendMouse(scrollBar, QEvent::MouseButtonPress, yOf(20), Qt::LeftButton, Qt::LeftButton);
		CHECK(scrollBar.isSliderDown());
		sendMouse(scrollBar, QEvent::MouseButtonRelease, yOf(20), Qt::LeftButton);
		CHECK(clicked.empty());
	}
	SECTION("Not while a change of the marks is pending")
	{
		marks->setMarks(nullptr, std::nullopt);
		CHECK(!isHoveredAt(yOf(500)));
		CHECK(!isHoveredAt(yOf(800)));
		click(scrollBar, yOf(800));
		CHECK(clicked.empty());
	}
	SECTION("Also while added ranges have no marks yet")
	{
		matches->push_back(MatchRange{ 900, 1 });
		marks->setMarks(matches, current);
		CHECK(isHoveredAt(yOf(500)));
		click(scrollBar, yOf(500));
		REQUIRE(clicked.size() == 1);
		CHECK(clicked.front().firstRange == MatchRange{ 500, 1 });
	}
	SECTION("Not on a mark of a replaced list")
	{
		marks->setMarks(std::make_shared<MatchList>(), current);
		CHECK(!isHoveredAt(yOf(500)));
		CHECK(isHoveredAt(yOf(800)));
	}
	SECTION("Not on the mark of the previous current range")
	{
		marks->setMarks(matches, MatchRange{ 700, 1 });
		CHECK(!isHoveredAt(yOf(800)));
		CHECK(isHoveredAt(yOf(500)));
	}
	SECTION("Hovering follows the marks and the slider under a mouse at rest")
	{
		REQUIRE(isHoveredAt(yOf(500)));
		matches->push_back(MatchRange{ 900, 1 });
		marks->setMarks(matches, current);
		waitForMarks();
		CHECK(isHovered(scrollBar));

		scrollBar.setValue(450); // The slider covers the mark
		CHECK(!isHovered(scrollBar));
		scrollBar.setValue(0);
		CHECK(isHovered(scrollBar));

		marks->setMarks(nullptr, current);
		waitForMarks();
		CHECK(!isHovered(scrollBar));
	}
	SECTION("The tooltip goes with the hovered mark")
	{
		REQUIRE(isHoveredAt(yOf(500)));
		CHECK(toolTipAt(scrollBar, yOf(500)) == QStringLiteral("500"));
		REQUIRE(isHoveredAt(yOf(800)));
		CHECK(toolTipAt(scrollBar, yOf(800)) == QStringLiteral("800"));
	}
	SECTION("Hovering ends with the mouse gone")
	{
		REQUIRE(isHoveredAt(yOf(500)));
		const QImage hovered = scrollBar.grab().toImage();
		QEvent leave{ QEvent::Leave };
		QApplication::sendEvent(&scrollBar, &leave);
		CHECK(scrollBar.cursor().shape() != Qt::PointingHandCursor);
		CHECK(scrollBar.grab().toImage() != hovered);
	}
}

TEST_CASE("Marks leave the scroll bar's buttons alone", "[scrollbarmarks][interaction]")
{
	const std::unique_ptr<QStyle> styleWithButtons{ QStyleFactory::create(QStringLiteral("Fusion")) };
	REQUIRE(styleWithButtons);
	QScrollBar scrollBar{ Qt::Vertical };
	scrollBar.setStyle(styleWithButtons.get());
	scrollBar.setAttribute(Qt::WA_DontShowOnScreen);
	scrollBar.resize(16, 500);
	scrollBar.setRange(0, 900);
	scrollBar.setPageStep(100);
	scrollBar.setValue(450);
	auto* const marks = new CScrollBarMarks{ scrollBar, [](int64_t position) { return static_cast<double>(position); }, SearchMatchStyle::scrollBarMarks };
	scrollBar.show();
	const QRect groove = partOf(scrollBar, QStyle::SC_ScrollBarGroove);
	REQUIRE(groove.top() > 0);
	REQUIRE(groove.bottom() < scrollBar.height() - 1);

	int clicks = 0;
	marks->setInteraction({ .onClicked = [&clicks](const CScrollBarMarks::Mark& /*mark*/) { ++clicks; }, .toolTip = {} });
	const auto matches = std::make_shared<MatchList>();
	matches->push_back(MatchRange{ 0, 1 }); // At the top end of the groove
	matches->push_back(MatchRange{ 1, 1 }); // At the bottom end
	marks->setMarks(matches, std::nullopt);
	waitForMarks();

	click(scrollBar, groove.top());
	click(scrollBar, groove.bottom());
	CHECK(clicks == 2);
	CHECK(scrollBar.value() == 450);

	click(scrollBar, groove.top() - 1);
	CHECK(scrollBar.value() == 450 - scrollBar.singleStep());
	click(scrollBar, groove.bottom() + 1);
	CHECK(scrollBar.value() == 450);
	CHECK(clicks == 2);
}

TEST_CASE("Marks of a million ranges need few lookups", "[scrollbarmarks]")
{
	constexpr int64_t matchCount = 1'000'000;
	QScrollBar scrollBar{ Qt::Vertical };
	scrollBar.setAttribute(Qt::WA_DontShowOnScreen);
	scrollBar.resize(16, 500);
	scrollBar.setRange(0, 100);
	int lookups = 0;
	auto* const marks = new CScrollBarMarks{ scrollBar, [&lookups](int64_t position) {
		++lookups;
		return static_cast<double>(position) / matchCount;
	}, SearchMatchStyle::scrollBarMarks };
	scrollBar.show();

	// None in the third quarter
	const auto matches = std::make_shared<MatchList>();
	for (int64_t position = 0; position < matchCount; ++position)
	{
		if (position < matchCount / 2 || position >= matchCount * 3 / 4)
			matches->push_back(MatchRange{ position, 1 });
	}
	marks->setMarks(matches, std::nullopt);
	waitForMarks();

	const QRect groove = partOf(scrollBar, QStyle::SC_ScrollBarGroove);
	const std::vector<int> painted = rowsPainted(scrollBar, SearchMatchStyle::otherFill);
	// Each end of the two runs of marks adds the pixel a mark extends past its row, and up to two of the ends round up to a whole row
	CHECK(static_cast<int>(painted.size()) >= groove.height() * 3 / 4);
	CHECK(static_cast<int>(painted.size()) <= groove.height() * 3 / 4 + 6);
	CHECK(std::ranges::find(painted, groove.top() + groove.height() * 5 / 8) == painted.end());
	CHECK(lookups < 30 * groove.height());

	// A mark counts the ranges of its row, skipped ones too
	size_t rangesOfMark = 0;
	marks->setInteraction({ .onClicked = [&rangesOfMark](const CScrollBarMarks::Mark& mark) { rangesOfMark = mark.rangeCount; }, .toolTip = {} });
	click(scrollBar, groove.top() + groove.height() * 3 / 8);
	CHECK(std::abs(static_cast<int64_t>(rangesOfMark) - matchCount / groove.height()) <= 1);
}

// "needle" on lines 100 and 300 of 400; the lines of the first half are long enough to wrap
static QString textWithTwoNeedles()
{
	QString text;
	for (int line = 0; line < 400; ++line)
		text += (line < 200 ? QStringLiteral("some words ").repeated(20) : QStringLiteral("line")) + (line == 100 || line == 300 ? QStringLiteral(" needle\n") : QStringLiteral("\n"));
	return text;
}

// Finds both matches: the current one's mark must be on the slider whenever the match is in view
template <class View, class Search>
static void checkMarksFollowMatches(View& view, Search& search)
{
	QScrollBar& scrollBar = *view.verticalScrollBar();
	const QString pattern = QStringLiteral("needle");
	const auto countHighlighted = [&](bool highlight) {
		return waitForCount([&] { return search.countMatches(pattern, {}, QDeadlineTimer{ QDeadlineTimer::Forever }, highlight); }).total;
	};

	const auto updateMarks = [&view] {
		view.viewport()->grab(); // Its paint passes the matches on
		waitForMarks();
	};

	updateMarks();
	CHECK(rowsPainted(scrollBar, SearchMatchStyle::currentFill).empty());

	std::vector<int> markCenters;
	for (int i = 0; i < 2; ++i)
	{
		REQUIRE(waitForFind(search, search.find(pattern, {})) == FindResult::Found);
		updateMarks();
		const std::vector<int> rows = rowsPainted(scrollBar, SearchMatchStyle::currentFill);
		REQUIRE(!rows.empty());
		const int center = (rows.front() + rows.back()) / 2;
		const QRect slider = partOf(scrollBar, QStyle::SC_ScrollBarSlider);
		CAPTURE(i, center, slider.top(), slider.bottom());
		CHECK(center >= slider.top());
		CHECK(center <= slider.bottom());
		CHECK(rowsPainted(scrollBar, SearchMatchStyle::otherFill).empty());
		markCenters.push_back(center);
	}
	CHECK(markCenters[1] - markCenters[0] > scrollBar.height() / 4);

	REQUIRE(countHighlighted(true) == 2);
	updateMarks();
	const std::vector<int> others = rowsPainted(scrollBar, SearchMatchStyle::otherFill);
	// The first match, above the current one. Not compared with markCenters[0]: QPlainTextEdit counts wrapped lines as it lays them out, which moves places.
	REQUIRE(!others.empty());
	CHECK(others.front() < markCenters[1] - scrollBar.height() / 8);

	search.clearHighlights();
	updateMarks();
	CHECK(rowsPainted(scrollBar, SearchMatchStyle::otherFill).empty());
	CHECK(rowsPainted(scrollBar, SearchMatchStyle::currentFill).empty());
}

TEMPLATE_TEST_CASE("Scroll bar marks of a text edit follow its matches", "[scrollbarmarks][texteditsearch]", QPlainTextEdit, QTextEdit)
{
	TestType view;
	view.setAttribute(Qt::WA_DontShowOnScreen);
	view.resize(400, 400);
	view.setPlainText(textWithTwoNeedles());
	view.show();
	view.document()->documentLayout()->documentSize(); // Finishes the layout, which QTextEdit does in timed steps
	{
		CTextEditSearchInterface<TestType> search{ view };
		checkMarksFollowMatches(view, search);
	}
	CHECK(rowsPainted(*view.verticalScrollBar(), SearchMatchStyle::currentFill).empty());
}

TEMPLATE_TEST_CASE("Scroll bar marks survive a shorter text in a view that is not painted", "[scrollbarmarks][texteditsearch]", QPlainTextEdit, QTextEdit)
{
	TestType view;
	view.setAttribute(Qt::WA_DontShowOnScreen);
	view.resize(400, 400);
	view.setPlainText(textWithTwoNeedles());
	view.show();
	CTextEditSearchInterface<TestType> search{ view };
	REQUIRE(search.find(QStringLiteral("needle"), QTextDocument::FindBackward) == FindResult::FoundAfterWrapAround);
	view.viewport()->grab();

	view.hide();
	view.setPlainText(QStringLiteral("x\n").repeated(200)); // Ends before the match's position, and still scrolls: marks are looked up only then
	waitForMarks();
	view.show();
	view.viewport()->grab();
	waitForMarks();
	CHECK(rowsPainted(*view.verticalScrollBar(), SearchMatchStyle::currentFill).empty());
}

TEST_CASE("Matches in the rows of a table have marks at their places", "[scrollbarmarks][texteditsearch]")
{
	QString html = QStringLiteral("<table>");
	for (int row = 0; row < 400; ++row)
		html += QStringLiteral("<tr><td>cell</td><td>%1</td></tr>").arg(row == 100 || row == 300 ? QStringLiteral("needle") : QStringLiteral("other"));

	QTextEdit view;
	view.setAttribute(Qt::WA_DontShowOnScreen);
	view.resize(400, 400);
	view.setHtml(html + QStringLiteral("</table>"));
	view.show();
	view.document()->documentLayout()->documentSize(); // Finishes the layout, which QTextEdit does in timed steps
	CTextEditSearchInterface<QTextEdit> search{ view };
	checkMarksFollowMatches(view, search);
}

TEST_CASE("Scroll bar marks of the viewer follow its matches", "[scrollbarmarks][lightningviewer]")
{
	CLightningFastViewerWidget viewer;
	viewer.setAttribute(Qt::WA_DontShowOnScreen);
	viewer.resize(400, 400);
	viewer.show();
	if (GENERATE(false, true))
		viewer.setData(textWithTwoNeedles().toLatin1() + QByteArray(20'000, 'x'));
	else
		viewer.setText(textWithTwoNeedles());

	CLightningFastViewerSearchInterface search{ viewer };
	checkMarksFollowMatches(viewer, search);
}

TEMPLATE_TEST_CASE("Marks of a text edit react to the mouse", "[scrollbarmarks][texteditsearch][interaction]", QPlainTextEdit, QTextEdit)
{
	TestType view;
	view.setAttribute(Qt::WA_DontShowOnScreen);
	view.resize(400, 400);
	view.setPlainText(QStringLiteral("needle needle needle\n") + QStringLiteral("line\n").repeated(400) + QStringLiteral("needle\n"));
	view.show();
	view.document()->documentLayout()->documentSize(); // Finishes the layout, which QTextEdit does in timed steps
	QScrollBar& scrollBar = *view.verticalScrollBar();

	auto search = std::make_unique<CTextEditSearchInterface<TestType>>(view);
	const QString pattern = QStringLiteral("needle");
	REQUIRE(search->find(pattern, QTextDocument::FindBackward) == FindResult::FoundAfterWrapAround); // The last match
	REQUIRE(search->countMatches(pattern, {}, QDeadlineTimer{ QDeadlineTimer::Forever }, true).total == 4);
	view.viewport()->grab(); // Its paint passes the matches on
	waitForMarks();
	const int y = hoverFirstMark(scrollBar);

	SECTION("The tooltip tells how many matches the mark stands for")
	{
		const QString toolTip = toolTipAt(scrollBar, y);
		CHECK(toolTip.contains(QStringLiteral("line 1, the first of 3 matches here<br>")));
		CHECK(toolTip.contains(QStringLiteral("<b>needle</b> needle needle")));
	}
	SECTION("The hand cursor goes with the search interface")
	{
		search.reset();
		CHECK(!isHovered(scrollBar));
	}
}

TEST_CASE("A click on a mark of the viewer goes to its match", "[scrollbarmarks][lightningviewer][interaction]")
{
	CLightningFastViewerWidget viewer;
	viewer.setAttribute(Qt::WA_DontShowOnScreen);
	viewer.resize(400, 400);
	viewer.show();
	if (GENERATE(false, true))
		viewer.setData(textWithTwoNeedles().toLatin1() + QByteArray(20'000, 'x'));
	else
		viewer.setText(textWithTwoNeedles());
	QScrollBar& scrollBar = *viewer.verticalScrollBar();

	CLightningFastViewerSearchInterface search{ viewer };
	int picks = 0;
	search.setOnMatchPicked([&picks] { ++picks; });
	const QString pattern = QStringLiteral("needle");
	const auto count = [&] { return waitForCount([&] { return search.countMatches(pattern, {}, QDeadlineTimer{ QDeadlineTimer::Forever }, true); }); };
	REQUIRE(waitForFind(search, search.find(pattern, QTextDocument::FindBackward)) == FindResult::Found); // The last match: without a cursor, from the end
	REQUIRE(count().number == 2);
	viewer.viewport()->grab(); // Its paint passes the matches on
	waitForMarks();

	const int y = hoverFirstMark(scrollBar);
	CHECK(toolTipAt(scrollBar, y).contains(QStringLiteral("<b>needle</b>")));
	const int scrolledToLast = scrollBar.value();
	click(scrollBar, y);
	CHECK(picks == 1);
	CHECK(count().number == 1);
	CHECK(scrollBar.value() < scrolledToLast);
}
