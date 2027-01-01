#include "backgroundsearch_waiting.h"

#include "text/cbackgroundtextsearch.h"
#include "text/cbytesource.h"
#include "widgets/cfadingnotice.h"
#include "widgets/cfindbar.h"
#include "widgets/clightningfastviewer.h"
#include "widgets/searchinterfaces.h"
#include "qtcore_helpers/catch_qt.hpp"


// Submodule includes
#include "compiler/compiler_warnings_control.h"
#include "utility/on_scope_exit.hpp"


DISABLE_COMPILER_WARNINGS
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QCoreApplication>
#include <QEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QObject>
#include <QRegularExpression>
#include <QScrollBar>
#include <QString>
#include <QVBoxLayout>
#include <QWidget>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <random>
#include <thread>
#include <utility>
#include <vector>

using Pattern = MatchCounting::Pattern;

namespace {

constexpr int64_t MB = 1024 * 1024;

// Spaces with "needle" at the given positions, in order. Takes no memory for its size.
class NeedleSource final : public CByteSource
{
public:
	NeedleSource(int64_t size, std::vector<int64_t> needles) : _size{ size }, _needles{ std::move(needles) } {}

	int64_t size() const override { return _size; }
	std::optional<QByteArray> read(int64_t offset, int64_t count) const override
	{
		// A read on another thread must not fail an assertion of the test there
		while (blocked && offset >= blockedFrom)
			std::this_thread::sleep_for(std::chrono::milliseconds{ 1 });

		largestRead = std::max<int64_t>(largestRead, count);
		if (offset < 0 || count < 0 || offset + count > std::min<int64_t>(_size, readableSize))
			return std::nullopt;

		QByteArray bytes{ static_cast<qsizetype>(count), ' ' };
		const QByteArray needle = QByteArrayLiteral("needle");
		for (const int64_t position : _needles)
		{
			for (int64_t i = std::max(position, offset); i < std::min<int64_t>(position + needle.size(), offset + count); ++i)
				bytes[static_cast<qsizetype>(i - offset)] = needle[static_cast<qsizetype>(i - position)];
		}
		return bytes;
	}

	std::atomic<int64_t> readableSize = std::numeric_limits<int64_t>::max();
	mutable std::atomic<int64_t> largestRead = 0;
	// While blocked, reads from blockedFrom on wait
	std::atomic<bool> blocked = false;
	int64_t blockedFrom = 0;

private:
	const int64_t _size;
	const std::vector<int64_t> _needles;
};

CBackgroundTextSearch searchIn(std::shared_ptr<const CByteSource> source)
{
	return CBackgroundTextSearch{ std::move(source), CTextBlockDecoder::latin1(), CTextMatcher::WordChars::Ascii, CBackgroundTextSearch::LineCount::Off, [] {} };
}

CBackgroundTextSearch::FindOutcome find(CBackgroundTextSearch& search, const Pattern& pattern, QTextDocument::FindFlags flags, int64_t from, bool wrapAround)
{
	search.startFind(pattern, flags, from, wrapAround);
	return stepUntil([&search] { return search.continueFind(); }, [](const CBackgroundTextSearch::FindOutcome& outcome) { return outcome.result != FindResult::Searching; });
}

const QString needle = QStringLiteral("needle");

} // namespace

TEST_CASE("Background find goes to the nearest match and wraps around", "[backgroundsearch][find]")
{
	// One crosses the edge of the first block
	const auto source = std::make_shared<NeedleSource>(5 * MB, std::vector<int64_t>{ 100, MB - 3, 4 * MB });
	CBackgroundTextSearch search = searchIn(source);

	const auto check = [&](QTextDocument::FindFlags flags, int64_t from, FindResult result, int64_t start) {
		INFO("From " << from);
		const auto outcome = find(search, needle, flags, from, true);
		CHECK(outcome.result == result);
		CHECK(outcome.match == MatchRange{ start, 6 });
		CHECK(!search.findInProgress());
	};

	check({}, 0, FindResult::Found, 100);
	check({}, 100, FindResult::Found, 100);
	check({}, 101, FindResult::Found, MB - 3);
	check({}, MB, FindResult::Found, 4 * MB);
	check({}, 4 * MB + 6, FindResult::FoundAfterWrapAround, 100);
	check({}, 5 * MB, FindResult::FoundAfterWrapAround, 100);

	check(QTextDocument::FindBackward, 5 * MB, FindResult::Found, 4 * MB);
	check(QTextDocument::FindBackward, 4 * MB, FindResult::Found, MB - 3);
	check(QTextDocument::FindBackward, MB - 2, FindResult::Found, MB - 3);
	check(QTextDocument::FindBackward, MB - 3, FindResult::Found, 100);
	check(QTextDocument::FindBackward, 100, FindResult::FoundAfterWrapAround, 4 * MB);
	check(QTextDocument::FindBackward, 0, FindResult::FoundAfterWrapAround, 4 * MB);

	CHECK(find(search, needle, {}, 4 * MB + 1, false).result == FindResult::NotFound);
	CHECK(find(search, needle, QTextDocument::FindBackward, 100, false).result == FindResult::NotFound);
	CHECK(find(search, QStringLiteral("absent"), {}, MB, true).result == FindResult::NotFound);
	CHECK(source->largestRead < 2 * MB);
}

TEST_CASE("Background find tells why it has no match", "[backgroundsearch][find]")
{
	CBackgroundTextSearch empty = searchIn(std::make_shared<CByteArraySource>(QByteArray{}));
	CHECK(find(empty, needle, {}, 0, true).result == FindResult::NotFound);
	CHECK(find(empty, needle, QTextDocument::FindBackward, 0, true).result == FindResult::NotFound);

	CBackgroundTextSearch complex = searchIn(std::make_shared<CByteArraySource>(QByteArray{ 40, 'a' } + "!"));
	CHECK(find(complex, QRegularExpression{ QStringLiteral("(a+)+$") }, {}, 0, true).result == FindResult::GaveUp);

	const auto source = std::make_shared<NeedleSource>(5 * MB, std::vector<int64_t>{ 100, 4 * MB });
	source->readableSize = 3 * MB;
	CBackgroundTextSearch unreadable = searchIn(source);
	CHECK(find(unreadable, needle, {}, 0, true).result == FindResult::Found);
	CHECK(find(unreadable, needle, {}, 101, true).result == FindResult::ReadFailed);
	CHECK(!unreadable.findInProgress());
}

TEST_CASE("Background count takes up where it was", "[backgroundsearch][count]")
{
	std::vector<int64_t> positions;
	for (int64_t position = 10; position < 20 * MB; position += MB / 2 - 1)
		positions.push_back(position);
	const auto source = std::make_shared<NeedleSource>(20 * MB, positions);
	CBackgroundTextSearch search = searchIn(source);

	MatchCounting counting{ needle, {} };
	const auto countStep = [&] {
		search.continueCount(counting);
		return counting.count(source->size(), std::nullopt);
	};
	(void)countStep();

	// A find interrupts the count, and another pattern's count replaces it
	CHECK(find(search, needle, {}, 11, true).result == FindResult::Found);
	(void)countStep();
	MatchCounting otherCounting{ QStringLiteral("absent"), {} };
	search.continueCount(otherCounting);

	CHECK(waitForCount(countStep).total == static_cast<int64_t>(positions.size()));
	std::vector<int64_t> counted;
	for (const MatchRange& match : *counting.matches)
		counted.push_back(match.start);
	CHECK(counted == positions);
}

TEST_CASE("Background count ends where the content cannot be read", "[backgroundsearch][count]")
{
	const auto source = std::make_shared<NeedleSource>(5 * MB, std::vector<int64_t>{ 100, 4 * MB });
	source->readableSize = 3 * MB;
	CBackgroundTextSearch search = searchIn(source);

	MatchCounting counting{ needle, {} };
	stepUntil([&] { search.continueCount(counting); return counting.readFailed; }, [](bool failed) { return failed; });
	CHECK(counting.total == 1);
	CHECK(counting.countedUpTo < 3 * MB);
	search.continueCount(counting); // Does not try again
	CHECK(counting.readFailed);
}

TEST_CASE("Background find stops and the same find started again goes on", "[backgroundsearch][find]")
{
	const auto source = std::make_shared<NeedleSource>(5 * MB, std::vector<int64_t>{ 4 * MB });
	source->blockedFrom = 2 * MB;
	source->blocked = true;
	CBackgroundTextSearch search = searchIn(source);

	search.startFind(needle, {}, 0, true);
	search.startFind(needle, {}, 0, true); // Would wait for the blocked read if it dropped the first one
	CHECK(search.findInProgress());
	CHECK(search.continueFind().result == FindResult::Searching);

	source->blocked = false;
	search.stopFind();
	CHECK(!search.findInProgress());
	search.stopFind();

	MatchCounting counting{ needle, {} };
	CHECK(waitForCount([&] { search.continueCount(counting); return counting.count(source->size(), std::nullopt); }).total == 1);
}

TEST_CASE("Background search reports whenever it has results to take", "[backgroundsearch][find][count]")
{
	const int64_t size = GENERATE(as<int64_t>{}, 0, 20 * MB);
	const auto source = std::make_shared<NeedleSource>(size, size > 0 ? std::vector<int64_t>{ 100, size - 100 } : std::vector<int64_t>{});
	std::atomic<int> reports = 0;
	CBackgroundTextSearch search{ source, CTextBlockDecoder::latin1(), CTextMatcher::WordChars::Ascii, CBackgroundTextSearch::LineCount::Off, [&reports] { ++reports; } };
	auto waitForReport = [&reports, taken = 0]() mutable {
		stepUntil([&] { return reports > taken; }, [](bool reported) { return reported; });
		++taken;
	};

	search.startFind(needle, {}, size / 2, false);
	CBackgroundTextSearch::FindOutcome outcome;
	do
	{
		waitForReport();
		outcome = search.continueFind();
	} while (outcome.result == FindResult::Searching);
	CHECK(outcome.result == (size > 0 ? FindResult::Found : FindResult::NotFound));

	MatchCounting counting{ needle, {} };
	search.continueCount(counting);
	while (counting.countedUpTo < size)
	{
		waitForReport();
		search.continueCount(counting);
	}
	CHECK(counting.total == (size > 0 ? 2 : 0));
}

namespace {

constexpr int numberedLineSize = 16;

// Lines of numberedLineSize bytes that start with their number, from 0
QByteArray numberedLines(int count)
{
	QByteArray lines;
	lines.reserve(static_cast<qsizetype>(count) * numberedLineSize);
	for (int i = 0; i < count; ++i)
		lines += QByteArray::number(i).leftJustified(numberedLineSize - 1, ' ') + '\n';
	return lines;
}

CBackgroundTextSearch searchAndCountLinesIn(std::shared_ptr<const CByteSource> source, std::function<void ()> onStepFinished = [] {})
{
	return CBackgroundTextSearch{ std::move(source), CTextBlockDecoder{ CTextBlockDecoder::Unicode::Utf8 }, CTextMatcher::WordChars::Unicode, CBackgroundTextSearch::LineCount::On, std::move(onStepFinished) };
}

} // namespace

TEST_CASE("Background line count goes as far as asked and a match count takes it to the end", "[backgroundsearch][count]")
{
	constexpr int lineCount = 400'000;
	const auto source = std::make_shared<CByteArraySource>(numberedLines(lineCount));
	std::atomic<int> reports = 0;
	CBackgroundTextSearch search = searchAndCountLinesIn(source, [&reports] { ++reports; });

	constexpr int64_t target = 2 * MB + 5;
	search.continueLineCount(target);
	for (int taken = 0; search.lineBreaks().countedUpTo() < target; ++taken)
	{
		stepUntil([&] { return reports > taken; }, [](bool reported) { return reported; });
		search.continueLineCount(target);
	}
	CHECK(search.lineBreaks().countedUpTo() == target);
	CHECK(search.lineBreaks().countedLineBreaks() == target / numberedLineSize);
	const int reportsBefore = reports;
	search.continueLineCount(target); // Nothing more to do
	CHECK(reports == reportsBefore);

	MatchCounting counting{ QStringLiteral("99 "), {} };
	waitForCount([&] { search.continueCount(counting); return counting.count(source->size(), std::nullopt); });
	CHECK(search.lineBreaks().countedUpTo() == source->size());
	CHECK(search.lineBreaks().countedLineBreaks() == lineCount);
}

TEST_CASE("Searches and a line count that interrupt each other lose nothing", "[backgroundsearch][find][count]")
{
	const auto seed = std::random_device{}();
	CAPTURE(seed);
	std::mt19937 random{ seed };
	constexpr int lineCount = 300'000;
	const auto source = std::make_shared<CByteArraySource>(numberedLines(lineCount));
	CBackgroundTextSearch search = searchAndCountLinesIn(source);
	MatchCounting countings[]{ { QStringLiteral("99 "), {} }, { QStringLiteral("7"), {} } };

	for (int i = 0; i < 300; ++i)
	{
		switch (random() % 8)
		{
		case 0:
			search.startFind(QStringLiteral("299999"), {}, static_cast<int64_t>(random() % static_cast<size_t>(source->size())), true);
			break;
		case 1:
			search.stopFind();
			break;
		case 2:
		case 3:
			if (search.findInProgress())
			{
				if (const auto outcome = search.continueFind(); outcome.result != FindResult::Searching)
					REQUIRE(outcome.match.start == 299'999 * numberedLineSize);
			}
			break;
		case 4:
		case 5:
			search.continueCount(countings[random() % 20 == 0 ? 1 : 0]);
			break;
		default:
			search.continueLineCount(static_cast<int64_t>(random() % static_cast<size_t>(source->size())));
			break;
		}
		if (random() % 3 == 0)
			std::this_thread::sleep_for(std::chrono::microseconds{ random() % 2000 });
		REQUIRE(search.lineBreaks().countedLineBreaks() == search.lineBreaks().countedUpTo() / numberedLineSize);
	}

	search.stopFind();
	for (MatchCounting& counting : countings)
	{
		MatchCounting uninterrupted{ counting.pattern, {} };
		CBackgroundTextSearch otherSearch = searchIn(source);
		const int64_t total = waitForCount([&] { otherSearch.continueCount(uninterrupted); return uninterrupted.count(source->size(), std::nullopt); }).total;
		CHECK(waitForCount([&] { search.continueCount(counting); return counting.count(source->size(), std::nullopt); }).total == total);
	}
	CHECK(search.lineBreaks().countedLineBreaks() == lineCount);
}

TEST_CASE("Background line count does not try to read the same place again and again", "[backgroundsearch][count]")
{
	const auto source = std::make_shared<NeedleSource>(5 * MB, std::vector<int64_t>{});
	source->readableSize = 2 * MB;
	CBackgroundTextSearch search = searchAndCountLinesIn(source);
	const auto countUpTo = [&](int64_t target, auto isDone) {
		stepUntil([&] { search.continueLineCount(target); return search.lineBreaks().countedUpTo(); }, isDone);
	};
	const auto waitForSteps = [&] {
		for (int i = 0; i < 20; ++i)
		{
			search.continueLineCount(3 * MB);
			std::this_thread::sleep_for(std::chrono::milliseconds{ 5 });
		}
	};

	countUpTo(3 * MB, [](int64_t counted) { return counted > MB; });
	waitForSteps();
	CHECK(search.lineBreaks().countedUpTo() <= 2 * MB);

	source->readableSize = 5 * MB;
	source->largestRead = 0;
	waitForSteps();
	CHECK(source->largestRead == 0);
	search.continueLineCount(4 * MB, true);
	countUpTo(4 * MB, [](int64_t counted) { return counted == 4 * MB; });
}

static void showSized(QWidget& widget)
{
	widget.setAttribute(Qt::WA_DontShowOnScreen);
	widget.resize(700, 400);
	widget.show();
}

TEST_CASE("Hex view reads little of content of any size", "[backgroundsearch][lightningviewer]")
{
	// More lines than an int can count, for any number of bytes per line that fits the view
	constexpr int64_t size = 256 * 1024 * MB;
	const int64_t lastNeedle = size - 100;
	const auto source = std::make_shared<NeedleSource>(size, std::vector<int64_t>{ 50, lastNeedle });
	CLightningFastViewerWidget viewer;
	showSized(viewer);
	viewer.setData(source);
	REQUIRE(viewer.searchesInBackground());

	CHECK(waitForFind(viewer, viewer.find(needle)) == FindResult::Found);
	viewer.viewport()->grab();
	const QScrollBar& scrollBar = *viewer.verticalScrollBar();
	CHECK(scrollBar.value() == 0);

	viewer.moveToEnd();
	viewer.viewport()->grab();
	CHECK(scrollBar.value() == scrollBar.maximum());
	CHECK(waitForFind(viewer, viewer.find(needle, QTextDocument::FindBackward)) == FindResult::Found);
	CHECK(viewer.describeMatch({ lastNeedle, 6 }, 3) == MatchDescription{ QStringLiteral("offset %1").arg(lastNeedle), QStringLiteral("   needle   "), 3, 6 });
	CHECK(scrollBar.value() > scrollBar.maximum() - 100);
	CHECK(source->largestRead < 2 * MB);

	// Too much to copy
	QApplication::clipboard()->setText(QStringLiteral("unchanged"));
	QKeyEvent selectAll{ QEvent::KeyPress, Qt::Key_A, Qt::ControlModifier };
	QApplication::sendEvent(&viewer, &selectAll);
	QKeyEvent copy{ QEvent::KeyPress, Qt::Key_C, Qt::ControlModifier };
	QApplication::sendEvent(&viewer, &copy);
	CHECK(QApplication::clipboard()->text() == QStringLiteral("unchanged"));
	CHECK(source->largestRead < 2 * MB);
}

TEST_CASE("Hex view copies the selected bytes", "[lightningviewer]")
{
	CLightningFastViewerWidget viewer;
	showSized(viewer);
	viewer.setData(QByteArray{ "\x01" "Ab\xFF", 4 });
	QKeyEvent selectAll{ QEvent::KeyPress, Qt::Key_A, Qt::ControlModifier };
	QApplication::sendEvent(&viewer, &selectAll);
	QKeyEvent copy{ QEvent::KeyPress, Qt::Key_C, Qt::ControlModifier };
	QApplication::sendEvent(&viewer, &copy);
	CHECK(QApplication::clipboard()->text() == QStringLiteral("01 41 62 FF"));
}

namespace {

// A hex view of the source with a find bar that has the pattern "needle"
struct HexViewHost
{
	explicit HexViewHost(std::shared_ptr<const CByteSource> source)
	{
		auto* const layout = new QVBoxLayout{ &host };
		layout->addWidget(view, 1);
		layout->addWidget(bar);
		showSized(host);
		view->setData(std::move(source));
		auto searchInterface = std::make_unique<CLightningFastViewerSearchInterface>(*view);
		_searchInterface = searchInterface.get();
		bar->setSearchInterface(std::move(searchInterface));
		bar->findChild<QComboBox*>()->setEditText(needle);
	}

	[[nodiscard]] bool showsLabel(const QString& text) const
	{
		return std::ranges::any_of(bar->findChildren<QLabel*>(), [&text](const QLabel* label) { return label->text() == text; });
	}

	void waitForLabel(const QString& text) const
	{
		INFO(text);
		stepUntil([&] { QApplication::processEvents(); return showsLabel(text); }, [](bool shown) { return shown; });
	}

	[[nodiscard]] bool showsNotice() const
	{
		return std::ranges::any_of(host.findChildren<QWidget*>(), [](const QWidget* widget) { return dynamic_cast<const CFadingNotice*>(widget) && widget->isVisible(); });
	}

	void pressEsc() const
	{
		QKeyEvent press{ QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier };
		QApplication::sendEvent(host.window(), &press);
	}

	void activate() const { bar->findActions().at(0)->trigger(); }
	void findNext() const { bar->findActions().at(1)->trigger(); }
	// As a click on its scroll bar mark does
	void pickMatch(MatchRange match) const { _searchInterface->pickMatch(match); }

	QWidget host;
	CLightningFastViewerWidget* const view = new CLightningFastViewerWidget;
	CFindBar* const bar = new CFindBar{ {}, {} };

private:
	CFindBar::SearchInterface* _searchInterface = nullptr; // Owned by the bar
};

// Counts the calls queued for an object as they arrive
struct QueuedCallCounter final : QObject
{
	bool eventFilter(QObject* watched, QEvent* event) override
	{
		if (event->type() == QEvent::MetaCall)
			++count;
		return QObject::eventFilter(watched, event);
	}

	int count = 0;
};

} // namespace

TEST_CASE("Find bar follows a search in the background", "[backgroundsearch][findbar]")
{
	const auto source = std::make_shared<NeedleSource>(5 * MB, std::vector<int64_t>{ 100, 3 * MB, 4 * MB });
	const HexViewHost window{ source };

	window.findNext();
	// Delivers what the search reports and no timer events, so the bar cannot rely on its timer for the results
	stepUntil([&] { QCoreApplication::sendPostedEvents(window.view, QEvent::MetaCall); return window.showsLabel(QStringLiteral("1/3")); }, [](bool shown) { return shown; });
	window.findNext(); // From the complete count
	CHECK(window.showsLabel(QStringLiteral("2/3")));

	window.bar->findChild<QComboBox*>()->setEditText(QStringLiteral("absent"));
	window.findNext();
	CHECK(!window.showsLabel(QStringLiteral("Not found")));
	window.waitForLabel(QStringLiteral("Not found"));

	source->readableSize = 2 * MB;
	window.bar->findChild<QComboBox*>()->setEditText(QStringLiteral("absent again"));
	window.findNext();
	window.waitForLabel(QStringLiteral("The file could not be read"));
}

TEST_CASE("Find bar counts on after a read failure once the content can be read again", "[backgroundsearch][findbar]")
{
	const auto source = std::make_shared<NeedleSource>(5 * MB, std::vector<int64_t>{ 100, 5000, 4 * MB });
	source->readableSize = 2 * MB;
	const HexViewHost window{ source };
	window.findNext();
	window.waitForLabel(QStringLiteral("The file could not be read"));

	source->readableSize = 5 * MB;
	window.findNext();
	window.waitForLabel(QStringLiteral("2/3"));
	CHECK(!window.showsLabel(QStringLiteral("The file could not be read")));
}

TEST_CASE("A picked match ends the search in the background and Find leaves it going", "[backgroundsearch][findbar]")
{
	const auto source = std::make_shared<NeedleSource>(5 * MB, std::vector<int64_t>{ 100, 5000, 4 * MB });
	source->blockedFrom = 2 * MB;
	const HexViewHost window{ source };
	window.view->selectMatch({ 5000, 6 });
	source->blocked = true;
	window.findNext();
	QApplication::processEvents();

	window.activate();
	source->blocked = false;
	if (GENERATE(false, true))
	{
		window.pickMatch({ 100, 6 });
		window.waitForLabel(QStringLiteral("1/3"));
	}
	else
		window.waitForLabel(QStringLiteral("3/3"));
}

TEST_CASE("Esc stops a search in the background and then hides the find bar", "[backgroundsearch][findbar]")
{
	const auto source = std::make_shared<NeedleSource>(5 * MB, std::vector<int64_t>{ 4 * MB });
	source->blockedFrom = 2 * MB;
	source->blocked = true;
	const HexViewHost window{ source };

	window.findNext();
	QApplication::processEvents();
	source->blocked = false; // Stopping waits for the read
	window.pressEsc();
	CHECK(window.bar->isVisible());
	CHECK(window.view->findProgress() == 0.0);

	window.pressEsc();
	CHECK(!window.bar->isVisible());

	// The content can change during a search once the bar's interface is gone, as the text viewer does it
	window.findNext();
	window.bar->setSearchInterface(nullptr);
	window.view->setText(QStringLiteral("text"));
	QApplication::processEvents();
	CHECK(!window.view->searchesInBackground());
}

TEST_CASE("A count stopped with Esc stays stopped when its step ends", "[backgroundsearch][findbar]")
{
	const auto source = std::make_shared<NeedleSource>(5 * MB, std::vector<int64_t>{ 100, 4 * MB });
	source->blockedFrom = 2 * MB;
	source->blocked = true;
	const HexViewHost window{ source };
	QueuedCallCounter stepsEnded;
	window.view->installEventFilter(&stepsEnded);

	window.activate();
	window.pressEsc();
	CHECK(window.bar->isVisible());
	source->blocked = false;
	stepUntil([&] { QApplication::processEvents(); return stepsEnded.count; }, [](int count) { return count > 0; });
	CHECK(std::ranges::none_of(window.bar->findChildren<QLabel*>(), [](const QLabel* label) { return label->text().contains(QLatin1Char{ '/' }); }));

	window.activate();
	window.waitForLabel(QStringLiteral("?/2"));
}

TEST_CASE("Find bar shows that it searches while a read takes long", "[backgroundsearch][findbar]")
{
	const auto source = std::make_shared<NeedleSource>(5 * MB, std::vector<int64_t>{ 4 * MB });
	source->blockedFrom = 2 * MB; // A paint reads the start on this thread
	source->blocked = true;
	const HexViewHost window{ source };
	EXEC_ON_SCOPE_EXIT([&source] { source->blocked = false; }); // The window waits for the read as it goes

	window.findNext();
	CHECK(!window.showsNotice());
	stepUntil([&] { QApplication::processEvents(); return window.showsNotice(); }, [](bool shown) { return shown; });

	source->blocked = false;
	window.waitForLabel(QStringLiteral("1/1"));
	CHECK(!window.showsNotice());
}
