#include "widgets/cfindbar.h"
#include "widgets/cfindmatchespopup.h"
#include "widgets/searchinterfaces.h"
#include "qtcore_helpers/catch_qt.hpp"


// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QAbstractItemView>
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QCursor>
#include <QEvent>
#include <QHelpEvent>
#include <QLabel>
#include <QList>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QPoint>
#include <QPointer>
#include <QPointF>
#include <QRect>
#include <QScopeGuard>
#include <QScrollBar>
#include <QString>
#include <QTextCursor>
#include <QToolButton>
#include <QToolTip>
#include <QVBoxLayout>
#include <QWidget>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <cstdint>
#include <memory>
#include <vector>

static std::shared_ptr<const MatchList> threeMatches()
{
	auto matches = std::make_shared<MatchList>();
	for (const int64_t start : { 0, 5, 9 })
		matches->push_back({ start, 1 });
	return matches;
}

static MatchDescription describeMatch(MatchRange match)
{
	return MatchDescription{ QString::number(match.start), QStringLiteral("x"), 0, 1 };
}

// An application style sheet sends StyleChange, which lays the list's rows out: the list must have its model by then
TEST_CASE("Matches popup opens under an application style sheet", "[findmatchespopup]")
{
	const QString previousStyleSheet = qApp->styleSheet();
	const auto restoreStyleSheet = qScopeGuard([&] { qApp->setStyleSheet(previousStyleSheet); });
	qApp->setStyleSheet(QStringLiteral("QWidget { }"));

	QWidget host;
	std::vector<int64_t> selectedIndexes;
	auto* popup = new CFindMatchesPopup{ threeMatches(), 1, describeMatch, [&](int64_t index, MatchRange /*match*/) { selectedIndexes.push_back(index); }, &host };
	popup->popUp(QRect{ 0, 0, 300, 300 }, Qt::TopEdge);

	const auto* const list = popup->findChild<QAbstractItemView*>();
	REQUIRE(list);
	CHECK(list->currentIndex().row() == 1);
	CHECK(selectedIndexes.empty());
	popup->close();
}

// An open popup receives every press, those outside it included
TEST_CASE("Matches popup closes on a click outside it", "[findmatchespopup]")
{
	QWidget host;
	const QPointer<CFindMatchesPopup> popup = new CFindMatchesPopup{ threeMatches(), -1, describeMatch, [](int64_t /*index*/, MatchRange /*match*/) {}, &host };
	popup->popUp(QRect{ 0, 0, 300, 300 }, Qt::TopEdge);
	REQUIRE(popup->isVisible());

	const QPointF outside{ -10, -10 };
	QMouseEvent press{ QEvent::MouseButtonPress, outside, popup->mapToGlobal(outside), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier };
	QApplication::sendEvent(popup.data(), &press);
	CHECK(!popup->isVisible());
	CHECK(popup->testAttribute(Qt::WA_NoMouseReplay)); // The click does nothing else
}

TEST_CASE("Matches popup is as tall as its rows and stays against its edge", "[findmatchespopup]")
{
	const Qt::Edge edge = GENERATE(Qt::TopEdge, Qt::BottomEdge);
	const QRect area{ 100, 100, 300, 300 };
	QWidget host;
	int previousHeight = 0;
	for (const int matchCount : { 1, 2, 3 })
	{
		CAPTURE(matchCount);
		auto matches = std::make_shared<MatchList>();
		for (int i = 0; i < matchCount; ++i)
			matches->push_back({ i, 1 });
		auto* const popup = new CFindMatchesPopup{ matches, -1, describeMatch, [](int64_t /*index*/, MatchRange /*match*/) {}, &host };
		popup->popUp(area, edge);

		CHECK(area.contains(popup->geometry()));
		CHECK((edge == Qt::TopEdge ? popup->geometry().top() == area.top() : popup->geometry().bottom() == area.bottom()));
		CHECK(popup->findChild<QAbstractItemView*>()->verticalScrollBar()->maximum() == 0); // All rows are in view
		CHECK(popup->height() > previousHeight);
		previousHeight = popup->height();
		popup->close();
	}
}

namespace {

// A text of lines "needle" with a find bar, which found the last one and counted them all
struct FindBarHost
{
	FindBarHost(bool barBelow, int lineCount)
	{
		host.setAttribute(Qt::WA_DontShowOnScreen);
		auto* const layout = new QVBoxLayout{ &host };
		if (barBelow)
		{
			layout->addWidget(view, 1);
			layout->addWidget(bar);
		}
		else
		{
			layout->addWidget(bar);
			layout->addWidget(view, 1);
		}
		host.resize(900, 500);
		view->setPlainText(QStringLiteral("needle\n").repeated(lineCount));
		bar->setSearchInterface(std::make_unique<CTextEditSearchInterface<QPlainTextEdit>>(*view));
		host.show();

		bar->findChild<QComboBox*>()->setEditText(QStringLiteral("needle"));
		view->moveCursor(QTextCursor::End);
		bar->findActions().at(2)->trigger(); // Find Previous
		QApplication::processEvents(); // The count goes on from a timer
		REQUIRE(view->textCursor().selectionStart() == (lineCount - 1) * 7);
		REQUIRE(listButton()->isEnabled());
	}

	[[nodiscard]] QToolButton* listButton() const
	{
		const QList<QToolButton*> buttons = bar->findChildren<QToolButton*>();
		const auto button = std::ranges::find_if(buttons, [](const QToolButton* candidate) { return candidate->text().contains(u'≡'); });
		REQUIRE(button != buttons.end());
		return *button;
	}

	[[nodiscard]] QWidget* openList() const
	{
		listButton()->click();
		QWidget* const popup = QApplication::activePopupWidget();
		REQUIRE(popup);
		return popup;
	}

	QWidget host;
	QPlainTextEdit* const view = new QPlainTextEdit;
	CFindBar* const bar = new CFindBar{ {}, {} };
};

} // namespace

TEST_CASE("Open match list covers no match selected in it", "[findmatchespopup][findbar]")
{
	const bool barBelow = GENERATE(true, false);
	const int lineCount = GENERATE(1, 12, 200); // A list of one row; all in view without the list; more than fit

	const FindBarHost window{ barBelow, lineCount };
	const QPlainTextEdit& view = *window.view;
	const QRect viewBefore = view.geometry();
	const QRect hostBefore = window.host.geometry();
	const QPoint buttonBefore = window.listButton()->mapToGlobal(QPoint{});

	QWidget* const popup = window.openList();
	CHECK(window.host.geometry() == hostBefore);
	CHECK(window.listButton()->mapToGlobal(QPoint{}) == buttonBefore);

	// The view ends where the list begins
	const QRect viewOnScreen{ view.mapToGlobal(QPoint{}), view.size() };
	CHECK(!popup->geometry().intersects(viewOnScreen));
	CHECK(viewBefore.height() - view.height() == popup->height());

	const auto currentMatchInView = [&view] { return view.viewport()->rect().contains(view.cursorRect()); };
	CHECK(currentMatchInView());

	auto* const list = popup->findChild<QAbstractItemView*>();
	REQUIRE(list);
	for (const int row : { 0, lineCount / 2, lineCount - 1 })
	{
		CAPTURE(barBelow, lineCount, row);
		list->setCurrentIndex(list->model()->index(row, 0));
		CHECK(view.textCursor().selectionStart() == row * 7);
		CHECK(currentMatchInView());
	}

	popup->close();
	CHECK(view.geometry() == viewBefore);
	CHECK(window.host.geometry() == hostBefore);
}

TEST_CASE("Opening the match list keeps a selection made since the search", "[findmatchespopup][findbar]")
{
	const FindBarHost window{ true, 200 };
	QTextCursor selection = window.view->textCursor();
	SECTION("Elsewhere")
	{
		selection.setPosition(100 * 7 + 1);
		selection.setPosition(100 * 7 + 4, QTextCursor::KeepAnchor);
	}
	SECTION("Extended from the current match")
	{
		selection.setPosition(199 * 7);
		selection.setPosition(199 * 7 + 7, QTextCursor::KeepAnchor);
	}
	window.view->setTextCursor(selection);

	QWidget* const popup = window.openList();
	CHECK(window.view->textCursor().anchor() == selection.anchor());
	CHECK(window.view->textCursor().position() == selection.position());
	CHECK(popup->findChild<QAbstractItemView*>()->currentIndex().row() == 199); // Of the match found last
	popup->close();
}

TEST_CASE("Opening the match list does not enlarge a short window", "[findmatchespopup][findbar]")
{
	FindBarHost window{ GENERATE(true, false), 200 };
	window.host.resize(window.host.width(), window.host.minimumSizeHint().height() + 10);
	const QRect hostBefore = window.host.geometry();
	const QRect viewBefore = window.view->geometry();

	QWidget* const popup = window.openList();
	CHECK(window.host.geometry() == hostBefore);
	popup->close();
	CHECK(window.host.geometry() == hostBefore);
	CHECK(window.view->geometry() == viewBefore);
}

TEST_CASE("A click on a match's scroll bar mark selects the match and numbers it", "[findbar][scrollbarmarks]")
{
	const FindBarHost window{ true, 200 };
	QScrollBar& scrollBar = *window.view->verticalScrollBar();
	const auto sendMouse = [&scrollBar](QEvent::Type type, int y, Qt::MouseButton button, Qt::MouseButtons buttons) {
		const QPointF pos{ scrollBar.width() / 2.0, static_cast<double>(y) };
		QMouseEvent event{ type, pos, scrollBar.mapToGlobal(pos), button, buttons, Qt::NoModifier };
		QApplication::sendEvent(&scrollBar, &event);
	};
	const auto countText = [&window] {
		for (const QLabel* const label : window.bar->findChildren<QLabel*>())
		{
			if (label->text().contains(u'/'))
				return label->text();
		}
		return QString{};
	};

	window.view->viewport()->grab(); // Its paint passes the matches on to the marks, which update from a timer
	QApplication::processEvents();
	REQUIRE(countText() == QStringLiteral("200/200"));

	int y = 0;
	while (y < scrollBar.height() && scrollBar.cursor().shape() != Qt::PointingHandCursor)
		sendMouse(QEvent::MouseMove, ++y, Qt::NoButton, Qt::NoButton);
	REQUIRE(y < scrollBar.height());

	const QPoint hoveredPoint{ scrollBar.width() / 2, y };
	QHelpEvent help{ QEvent::ToolTip, hoveredPoint, scrollBar.mapToGlobal(hoveredPoint) };
	QApplication::sendEvent(&scrollBar, &help);
	CHECK(QToolTip::text().contains(QStringLiteral("line 1<br>")));
	CHECK(QToolTip::text().contains(QStringLiteral("<b>needle</b>")));

	sendMouse(QEvent::MouseButtonPress, y, Qt::LeftButton, Qt::LeftButton);
	sendMouse(QEvent::MouseButtonRelease, y, Qt::LeftButton, Qt::NoButton);
	CHECK(window.view->textCursor().selectionStart() == 0);
	CHECK(window.view->textCursor().selectedText() == QStringLiteral("needle"));
	CHECK(countText() == QStringLiteral("1/200"));
}
