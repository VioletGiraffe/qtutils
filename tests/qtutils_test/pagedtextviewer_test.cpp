#include "backgroundsearch_waiting.h"

#include "text/cbytesource.h"
#include "widgets/cfindbar.h"
#include "widgets/clightningfastviewer.h"
#include "widgets/searchinterfaces.h"
#include "qtcore_helpers/catch_qt.hpp"


// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QAction>
#include <QApplication>
#include <QByteArray>
#include <QClipboard>
#include <QComboBox>
#include <QDeadlineTimer>
#include <QFontMetrics>
#include <QImage>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QRegularExpression>
#include <QScrollBar>
#include <QString>
#include <QWheelEvent>
#include <QWidget>
RESTORE_COMPILER_WARNINGS

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <memory>
#include <optional>
#include <random>
#include <thread>
#include <utility>

namespace {

// Every line starts with its number in this many digits
constexpr int numberDigits = 7;
// Several pages
constexpr int lineCount = 60'000;

QString numberedLines()
{
	QString text;
	for (int i = 0; i < lineCount; ++i)
		text += QString::number(i).rightJustified(numberDigits, u'0') + QStringLiteral(" текст 漢😀 and more of it\n");
	return text;
}

const QString& sampleText()
{
	static const QString text = numberedLines();
	return text;
}

class TextSource final : public CByteSource
{
public:
	explicit TextSource(QByteArray bytes) : _bytes{ std::move(bytes) } {}

	int64_t size() const override { return _bytes.size(); }
	std::optional<QByteArray> read(int64_t offset, int64_t count) const override
	{
		if (std::this_thread::get_id() != _uiThread)
		{
			while (backgroundBlocked)
				std::this_thread::sleep_for(std::chrono::milliseconds{ 1 });
			bytesReadInBackground += count;
		}
		else
			++uiThreadReads;
		return readable && (backgroundReadable || std::this_thread::get_id() == _uiThread) ? std::optional{ _bytes.sliced(offset, count) } : std::nullopt;
	}

	std::atomic<bool> readable = true;
	mutable int uiThreadReads = 0;
	std::atomic<bool> backgroundBlocked = false; // Reads in the background wait
	std::atomic<bool> backgroundReadable = true;
	mutable std::atomic<int64_t> bytesReadInBackground = 0;

private:
	const std::thread::id _uiThread = std::this_thread::get_id();
	const QByteArray _bytes;
};

struct PagedViewer
{
	explicit PagedViewer(int64_t eagerlyCountedSize = 0)
	{
		widget.setAttribute(Qt::WA_DontShowOnScreen);
		widget.resize(700, 400);
		widget.show();
		widget.setText(source, CTextBlockDecoder{ CTextBlockDecoder::Unicode::Utf8 }, eagerlyCountedSize);
	}

	[[nodiscard]] QScrollBar& scrollBar() const { return *widget.verticalScrollBar(); }

	// The number in the line at this height, in pixels
	[[nodiscard]] int lineNumberAt(int y)
	{
		const QPointF pos{ 10.0, static_cast<double>(y) };
		QMouseEvent doubleClick{ QEvent::MouseButtonDblClick, pos, widget.viewport()->mapToGlobal(pos), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier };
		QApplication::sendEvent(widget.viewport(), &doubleClick);
		QMouseEvent release{ QEvent::MouseButtonRelease, pos, widget.viewport()->mapToGlobal(pos), Qt::LeftButton, Qt::NoButton, Qt::NoModifier };
		QApplication::sendEvent(widget.viewport(), &release);
		const QString number = copied();
		INFO(number);
		REQUIRE(number.size() == numberDigits);
		return number.toInt();
	}
	[[nodiscard]] int topLineNumber() { return lineNumberAt(0); }

	[[nodiscard]] QString copied()
	{
		pressKey(Qt::Key_C, Qt::ControlModifier);
		return QApplication::clipboard()->text();
	}

	void pressKey(int key, Qt::KeyboardModifiers modifiers = Qt::NoModifier)
	{
		QKeyEvent press{ QEvent::KeyPress, key, modifiers };
		QApplication::sendEvent(&widget, &press);
	}

	void turnWheel(int angle)
	{
		const QPointF pos{ 10.0, 10.0 };
		QWheelEvent wheel{ pos, widget.viewport()->mapToGlobal(pos), {}, { 0, angle }, Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false };
		QApplication::sendEvent(widget.viewport(), &wheel);
	}

	[[nodiscard]] QImage image() { return widget.viewport()->grab().toImage(); }

	[[nodiscard]] QString locationAt(int64_t position) const { return widget.describeMatch({ position, 1 }, 0).location; }
	void waitForLineNumberAt(int64_t position) const
	{
		stepUntil([&] { QApplication::processEvents(); return locationAt(position); }, [](const QString& location) { return location.startsWith(QStringLiteral("line")); });
	}

	// Whole lines in view
	[[nodiscard]] int visibleLines() const { return widget.viewport()->height() / QFontMetrics{ widget.font() }.height(); }

	const std::shared_ptr<TextSource> source = std::make_shared<TextSource>(sampleText().toUtf8());
	CLightningFastViewerWidget widget;
};

} // namespace

TEST_CASE("A paged text scrolls by exact lines and anywhere at once", "[pagedtext][lightningviewer]")
{
	PagedViewer viewer;
	QScrollBar& scrollBar = viewer.scrollBar();
	CHECK(viewer.topLineNumber() == 0);

	scrollBar.setValue(scrollBar.maximum() / 2); // As dragging the slider does
	const int middle = viewer.topLineNumber();
	CHECK(std::abs(middle - lineCount / 2) < 20);

	scrollBar.triggerAction(QAbstractSlider::SliderSingleStepAdd);
	CHECK(viewer.topLineNumber() == middle + 1);
	scrollBar.triggerAction(QAbstractSlider::SliderPageStepAdd);
	CHECK(viewer.topLineNumber() == middle + 1 + viewer.visibleLines());
	scrollBar.triggerAction(QAbstractSlider::SliderPageStepSub);
	scrollBar.triggerAction(QAbstractSlider::SliderSingleStepSub);
	CHECK(viewer.topLineNumber() == middle);

	viewer.turnWheel(-120);
	CHECK(viewer.topLineNumber() == middle + QApplication::wheelScrollLines());
	for (int i = 0; i < 4; ++i) // A fine-resolution wheel
		viewer.turnWheel(30);
	CHECK(viewer.topLineNumber() == middle);

	scrollBar.setValue(scrollBar.maximum());
	CHECK(viewer.lineNumberAt((viewer.visibleLines() - 1) * QFontMetrics{ viewer.widget.font() }.height()) == lineCount - 1);
	viewer.turnWheel(-120);
	CHECK(viewer.topLineNumber() == lineCount - viewer.visibleLines());
	CHECK(scrollBar.value() == scrollBar.maximum());

	scrollBar.triggerAction(QAbstractSlider::SliderToMinimum);
	viewer.turnWheel(120);
	CHECK(viewer.topLineNumber() == 0);
}

TEST_CASE("A paged text keeps the line at the top when it is resized", "[pagedtext][lightningviewer]")
{
	PagedViewer viewer;
	viewer.scrollBar().setValue(viewer.scrollBar().maximum() / 3);
	viewer.scrollBar().triggerAction(QAbstractSlider::SliderSingleStepAdd); // To the start of a line
	const int top = viewer.topLineNumber();

	for (const int width : { 180, 900, 150, 700 }) // Wrapped at some
	{
		viewer.widget.resize(width, 300);
		CHECK(viewer.topLineNumber() == top);
	}
	viewer.widget.setWordWrap(false);
	CHECK(viewer.topLineNumber() == top);

	// A line shown from its start after a jump into it is so after it is wrapped, too
	viewer.widget.resize(700, 300);
	viewer.scrollBar().setValue(viewer.scrollBar().maximum() / 5 * 2);
	const int topAfterJump = viewer.topLineNumber();
	viewer.widget.setWordWrap(true);
	viewer.widget.resize(150, 300);
	CHECK(viewer.topLineNumber() == topAfterJump);

	// At the end there is less below
	viewer.scrollBar().setValue(viewer.scrollBar().maximum());
	viewer.widget.resize(700, 600);
	CHECK(viewer.topLineNumber() == lineCount - viewer.visibleLines());
}

TEST_CASE("The view scrolls to a position and tells where it is", "[pagedtext][lightningviewer]")
{
	PagedViewer viewer;
	const QByteArray utf8 = sampleText().toUtf8();
	const qsizetype lineSize = utf8.size() / lineCount;
	const qsizetype charsPerLine = sampleText().size() / lineCount;
	constexpr int line = 12'345;

	viewer.widget.scrollToPosition(line * lineSize + 20);
	CHECK(viewer.widget.topPosition() == line * lineSize);
	CHECK(viewer.topLineNumber() == line);

	viewer.widget.setText(sampleText());
	CHECK(viewer.widget.topPosition() == 0);
	viewer.widget.scrollToPosition(line * charsPerLine + 20);
	CHECK(viewer.widget.topPosition() == line * charsPerLine);
	CHECK(viewer.topLineNumber() == line);

	viewer.widget.setData(viewer.source);
	viewer.widget.scrollToPosition(line * lineSize);
	CHECK(viewer.widget.topPosition() <= line * lineSize);
	CHECK(viewer.widget.topPosition() > line * lineSize - 128);

	// As far as there is content
	viewer.widget.setText(viewer.source, CTextBlockDecoder{ CTextBlockDecoder::Unicode::Utf8 }, 0);
	viewer.widget.scrollToPosition(utf8.size() + 100);
	CHECK(viewer.topLineNumber() == lineCount - viewer.visibleLines());
	viewer.widget.scrollToPosition(-5);
	CHECK(viewer.widget.topPosition() == 0);
	viewer.widget.setText(QString{});
	viewer.widget.scrollToPosition(5);
	CHECK(viewer.widget.topPosition() == 0);
}

TEST_CASE("The cursor moves through a paged text as through one held whole", "[pagedtext][lightningviewer]")
{
	const auto seed = std::random_device{}();
	CAPTURE(seed);
	std::mt19937 random{ seed };

	PagedViewer paged;
	PagedViewer whole;
	whole.widget.setText(sampleText());
	for (PagedViewer* const viewer : { &paged, &whole })
		viewer->widget.setWordWrap(false); // The columns of line numbers need not be equally wide

	static constexpr int keys[]{ Qt::Key_Right, Qt::Key_Down, Qt::Key_Up, Qt::Key_PageDown, Qt::Key_PageDown, Qt::Key_PageUp, Qt::Key_Home, Qt::Key_End };
	for (int i = 0; i < 300; ++i)
	{
		const bool jump = random() % 30 == 0;
		const int key = jump ? (random() % 2 == 0 ? Qt::Key_End : Qt::Key_Home) : keys[random() % std::size(keys)];
		const Qt::KeyboardModifiers modifiers = jump ? Qt::ControlModifier : Qt::NoModifier;
		const int scrolled = random() % 10 == 0 ? static_cast<int>(random() % 1000) : 0; // Away from the cursor
		QString selections[2];
		for (PagedViewer* const viewer : { &paged, &whole })
		{
			if (scrolled > 0)
				viewer->scrollBar().setValue(static_cast<int>(static_cast<int64_t>(viewer->scrollBar().maximum()) * scrolled / 1000));
			viewer->pressKey(key, modifiers);
			viewer->pressKey(Qt::Key_Down, Qt::ShiftModifier);
			selections[viewer == &whole] = viewer->copied();
			viewer->pressKey(Qt::Key_Up);
		}
		CAPTURE(i, key, jump, scrolled);
		REQUIRE(selections[0] == selections[1]);
	}
}

TEST_CASE("A selection in a paged text is copied whole", "[pagedtext][lightningviewer]")
{
	PagedViewer viewer;
	viewer.pressKey(Qt::Key_A, Qt::ControlModifier);
	CHECK(viewer.copied() == sampleText());

	viewer.pressKey(Qt::Key_Home, Qt::ControlModifier); // Drops the selection
	viewer.pressKey(Qt::Key_End, Qt::ControlModifier);
	viewer.pressKey(Qt::Key_PageUp, Qt::ShiftModifier);
	const QString lastPage = viewer.copied();
	CHECK(lastPage.count(u'\n') == viewer.visibleLines() + 1);
	CHECK(sampleText().endsWith(lastPage));

	// The characters of several bytes
	viewer.pressKey(Qt::Key_Home);
	for (int i = 0; i < numberDigits + 7; ++i)
		viewer.pressKey(Qt::Key_Right);
	viewer.pressKey(Qt::Key_Right, Qt::ShiftModifier);
	CHECK(viewer.copied() == QStringLiteral("漢😀"));
}

TEST_CASE("Keys that do not move the cursor leave the view of a paged text as it is", "[pagedtext][lightningviewer]")
{
	PagedViewer viewer;
	const bool cursorAbove = GENERATE(true, false);
	viewer.pressKey(cursorAbove ? Qt::Key_Home : Qt::Key_End, Qt::ControlModifier);
	viewer.scrollBar().setValue(viewer.scrollBar().maximum() / 2);
	for (const int key : { Qt::Key_Control, Qt::Key_Shift, Qt::Key_F3, Qt::Key_A, Qt::Key_Escape })
	{
		viewer.pressKey(key);
		viewer.widget.grab();
	}
	CHECK(std::abs(viewer.topLineNumber() - lineCount / 2) < 20);
}

TEST_CASE("A sideways wheel event scrolls a paged text sideways", "[pagedtext][lightningviewer]")
{
	PagedViewer viewer;
	viewer.widget.setWordWrap(false);
	viewer.widget.resize(100, 400);
	const QPointF pos{ 10.0, 10.0 };
	QWheelEvent wheel{ pos, viewer.widget.viewport()->mapToGlobal(pos), {}, { -120, -3 }, Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false };
	QApplication::sendEvent(viewer.widget.viewport(), &wheel);
	CHECK(viewer.widget.horizontalScrollBar()->value() > 0);
	CHECK(viewer.scrollBar().value() == 0);
}

TEST_CASE("The cursor moves through long lines of a paged text without reading them again", "[pagedtext][lightningviewer]")
{
	PagedViewer viewer;
	const auto source = std::make_shared<TextSource>((QByteArray{ 20'000, 'x' } + '\n').repeated(2000));
	viewer.widget.setWordWrap(false);
	viewer.widget.setText(source, CTextBlockDecoder::latin1(), 0);
	viewer.scrollBar().setValue(viewer.scrollBar().maximum() / 2);
	viewer.widget.grab();
	viewer.pressKey(Qt::Key_PageDown); // From the start of the text
	source->uiThreadReads = 0;
	constexpr int keyCount = 30;
	for (int i = 0; i < keyCount; ++i)
		viewer.pressKey(Qt::Key_Down);
	CHECK(source->uiThreadReads <= 2 * (keyCount / 12 + 2)); // That many lines are on a page, and one more read finds their numbers
}

TEST_CASE("Find in a paged text goes to the match and describes it", "[pagedtext][lightningviewer][find]")
{
	PagedViewer viewer;
	REQUIRE(viewer.widget.searchesInBackground());
	const QString line = QStringLiteral("0045678");
	const int64_t lineStart = sampleText().left(sampleText().indexOf(line)).toUtf8().size();

	CHECK(waitForFind(viewer.widget, viewer.widget.find(line)) == FindResult::Found);
	const int top = viewer.topLineNumber();
	CHECK(top <= 45'678);
	CHECK(top + viewer.visibleLines() > 45'678);

	// In bytes: я takes two, the ideograph three, the emoji four
	const int64_t matchStart = lineStart + 7 + 1 + 10 + 1;
	viewer.waitForLineNumberAt(matchStart);
	CHECK(viewer.widget.describeMatch({ matchStart, 7 }, 6) == MatchDescription{ QStringLiteral("line 45679"), QStringLiteral("текст 漢😀 and m"), 6, 3 });
	CHECK(viewer.widget.describeMatch({ lineStart, 7 }, 60) == MatchDescription{ QStringLiteral("line 45679"), line + QStringLiteral(" текст 漢😀 and more of it"), 0, 7 });

	const auto count = [&viewer] { return viewer.widget.countMatches(QRegularExpression{ QStringLiteral("^\\d+5 ТЕКСТ"), QRegularExpression::MultilineOption }, {}, QDeadlineTimer{}); };
	CHECK(waitForCount(count).total == lineCount / 10);
}

TEST_CASE("A paged text that cannot be read comes back once it can be", "[pagedtext][lightningviewer]")
{
	PagedViewer viewer;
	const int top = lineCount / 4;
	viewer.scrollBar().setValue(viewer.scrollBar().maximum() / 4);

	viewer.source->readable = false;
	viewer.scrollBar().setValue(viewer.scrollBar().maximum() / 2);
	viewer.widget.grab();
	for (const int key : { Qt::Key_Down, Qt::Key_PageUp, Qt::Key_End, Qt::Key_Home })
		viewer.pressKey(key, Qt::ControlModifier);
	viewer.turnWheel(120);
	viewer.widget.selectMatch({ 1'000'000, 5 });
	viewer.widget.resize(500, 300);
	viewer.widget.grab();

	viewer.source->readable = true;
	viewer.widget.resize(700, 400);
	viewer.scrollBar().setValue(viewer.scrollBar().maximum() / 4);
	CHECK(std::abs(viewer.topLineNumber() - top) < 20);
}

// Waits for the lines in view to be counted
static void checkLooksAs(PagedViewer& paged, PagedViewer& whole)
{
	const QImage expected = whole.image();
	stepUntil([&] { QApplication::processEvents(); return paged.image() == expected; }, [](bool same) { return same; });
}

TEST_CASE("A paged text looks as the same text held whole once its lines are counted", "[pagedtext][lightningviewer]")
{
	const auto seed = std::random_device{}();
	CAPTURE(seed);
	std::mt19937 random{ seed };

	PagedViewer paged;
	PagedViewer whole;
	whole.widget.setText(sampleText());
	const int width = GENERATE(700, 200); // Wrapped at the smaller one
	for (PagedViewer* const viewer : { &paged, &whole })
		viewer->widget.resize(width, 400);
	checkLooksAs(paged, whole);

	static constexpr std::pair<int, Qt::KeyboardModifiers> keys[]{ { Qt::Key_End, Qt::ControlModifier }, { Qt::Key_Home, Qt::ControlModifier }, { Qt::Key_PageUp, Qt::NoModifier }, { Qt::Key_PageDown, Qt::NoModifier }, { Qt::Key_Down, Qt::NoModifier } };
	for (int i = 0; i < 40; ++i)
	{
		const auto [key, modifiers] = keys[random() % std::size(keys)];
		CAPTURE(i, key);
		paged.pressKey(key, modifiers);
		whole.pressKey(key, modifiers);
		checkLooksAs(paged, whole);
	}
}

TEST_CASE("Line numbers of a paged text appear after a jump once they are counted", "[pagedtext][lightningviewer]")
{
	PagedViewer paged;
	PagedViewer whole;
	whole.widget.setText(sampleText());
	checkLooksAs(paged, whole); // The start needs no count

	paged.source->backgroundBlocked = true;
	for (PagedViewer* const viewer : { &paged, &whole })
		viewer->pressKey(Qt::Key_End, Qt::ControlModifier);
	const int64_t lastCharacter = paged.source->size() - 1;
	QApplication::processEvents();
	CHECK(paged.image() != whole.image());
	CHECK(paged.locationAt(lastCharacter) == QStringLiteral("offset %1").arg(lastCharacter));

	paged.source->backgroundBlocked = false;
	checkLooksAs(paged, whole);
	CHECK(paged.locationAt(lastCharacter) == QStringLiteral("line %1").arg(lineCount));
}

TEST_CASE("The lines of a paged text are counted as far as asked and as it was in view", "[pagedtext][lightningviewer]")
{
	const int64_t size = sampleText().toUtf8().size();
	PagedViewer viewer{ size / 2 };
	viewer.waitForLineNumberAt(size / 2);
	for (int i = 0; i < 20; ++i)
	{
		QApplication::processEvents();
		std::this_thread::sleep_for(std::chrono::milliseconds{ 1 });
	}
	CHECK(viewer.locationAt(size * 3 / 4).startsWith(QStringLiteral("offset")));

	viewer.scrollBar().setValue(viewer.scrollBar().maximum() / 4 * 3);
	viewer.scrollBar().setValue(0);
	viewer.waitForLineNumberAt(size * 3 / 4);
	CHECK(viewer.locationAt(size - 1).startsWith(QStringLiteral("offset")));
	CHECK(viewer.source->bytesReadInBackground < size * 9 / 10);
}

TEST_CASE("The line count of a paged text goes on after a read failure once the view moves", "[pagedtext][lightningviewer]")
{
	PagedViewer viewer;
	const auto source = std::make_shared<TextSource>(sampleText().toUtf8());
	source->backgroundReadable = false;
	viewer.widget.setText(source, CTextBlockDecoder{ CTextBlockDecoder::Unicode::Utf8 }, source->size());
	stepUntil([&] { return source->bytesReadInBackground.load(); }, [](int64_t bytes) { return bytes > 0; });
	for (int i = 0; i < 20; ++i)
	{
		QApplication::processEvents();
		std::this_thread::sleep_for(std::chrono::milliseconds{ 1 });
	}
	CHECK(source->bytesReadInBackground < source->size() / 2); // Not again and again

	source->backgroundReadable = true;
	viewer.scrollBar().setValue(viewer.scrollBar().maximum() / 2);
	viewer.waitForLineNumberAt(source->size() - 1);
	CHECK(viewer.locationAt(source->size() - 1) == QStringLiteral("line %1").arg(lineCount));
}

TEST_CASE("Counting the matches in a paged text also counts its lines", "[pagedtext][lightningviewer][count]")
{
	PagedViewer viewer;
	const int64_t size = viewer.source->size();
	waitForCount([&viewer] { return viewer.widget.countMatches(QStringLiteral("absent"), {}, QDeadlineTimer{}); });
	CHECK(viewer.locationAt(size - 1) == QStringLiteral("line %1").arg(lineCount));
	CHECK(viewer.source->bytesReadInBackground < size * 3 / 2); // Not once more for the lines
}

TEST_CASE("The line numbers of a paged text get more room when there are more lines than its start suggests", "[pagedtext][lightningviewer]")
{
	const QString text = QString{ 100'000, u'x' } + u'\n' + QStringLiteral("line\n").repeated(200'000);
	PagedViewer paged;
	PagedViewer whole;
	whole.widget.setText(text);
	const auto source = std::make_shared<TextSource>(text.toUtf8());
	paged.widget.setText(source, CTextBlockDecoder::latin1(), source->size());
	checkLooksAs(paged, whole);
}

TEST_CASE("The lines of a paged text are counted on after a search with the find bar", "[pagedtext][lightningviewer][findbar]")
{
	QWidget host;
	host.setAttribute(Qt::WA_DontShowOnScreen);
	host.show();
	CFindBar bar{ {}, {}, &host };
	PagedViewer viewer{ sampleText().toUtf8().size() };
	const int64_t lastCharacter = viewer.source->size() - 1;
	bar.setSearchInterface(std::make_unique<CLightningFastViewerSearchInterface>(viewer.widget));
	bar.findChild<QComboBox*>()->setEditText(QStringLiteral("0000123"));
	bar.findActions().at(1)->trigger();

	enum class Esc { Never, DuringFind, DuringCount };
	const Esc esc = GENERATE(Esc::Never, Esc::DuringFind, Esc::DuringCount);
	if (esc == Esc::DuringCount)
		stepUntil([&] { QApplication::processEvents(); return viewer.widget.countedMatches() != nullptr; }, [](bool counting) { return counting; });
	if (esc != Esc::Never) // Otherwise the count of the matches gets there
	{
		QKeyEvent press{ QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier };
		QApplication::sendEvent(&host, &press);
	}
	viewer.waitForLineNumberAt(lastCharacter);
	CHECK(viewer.locationAt(lastCharacter) == QStringLiteral("line %1").arg(lineCount));
	bar.setSearchInterface(nullptr);
}
