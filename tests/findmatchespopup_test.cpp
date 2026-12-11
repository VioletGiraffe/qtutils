#include "widgets/cfindmatchespopup.h"
#include "qtcore_helpers/catch_qt.hpp"


// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QApplication>
#include <QRect>
#include <QScopeGuard>
#include <QString>
#include <QWidget>
RESTORE_COMPILER_WARNINGS

#include <cstdint>
#include <memory>
#include <vector>

// Under a style sheet, the popup's own setWindowFlags sends StyleChange, which lays the rows out before the constructor returns
TEST_CASE("Matches popup opens under an application style sheet", "[findmatchespopup]")
{
	const QString previousStyleSheet = qApp->styleSheet();
	const auto restoreStyleSheet = qScopeGuard([&] { qApp->setStyleSheet(previousStyleSheet); });
	qApp->setStyleSheet(QStringLiteral("QWidget { }"));

	QWidget host;
	const auto matches = std::make_shared<const std::vector<MatchRange>>(std::vector<MatchRange>{ { 0, 1 }, { 5, 1 }, { 9, 1 } });
	std::vector<int64_t> selectedIndexes;
	auto* popup = new CFindMatchesPopup{
		matches,
		1,
		[](MatchRange match) { return MatchDescription{ QString::number(match.start), QStringLiteral("x"), 0, 1 }; },
		[&](int64_t index, MatchRange /*match*/) { selectedIndexes.push_back(index); },
		&host
	};
	popup->popUp(QRect{ 0, 0, 300, 300 }, Qt::TopEdge);

	CHECK(popup->currentIndex().row() == 1);
	CHECK(selectedIndexes.empty());
	popup->close();
}
