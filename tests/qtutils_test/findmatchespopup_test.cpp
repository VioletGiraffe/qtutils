#include "widgets/cfindmatchespopup.h"
#include "qtcore_helpers/catch_qt.hpp"


// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QAbstractItemView>
#include <QApplication>
#include <QMouseEvent>
#include <QPointF>
#include <QPointer>
#include <QRect>
#include <QScopeGuard>
#include <QString>
#include <QWidget>
RESTORE_COMPILER_WARNINGS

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
}
