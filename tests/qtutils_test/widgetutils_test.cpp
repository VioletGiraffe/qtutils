#include "widgets/widgetutils.h"
#include "qtcore_helpers/catch_qt.hpp"


// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QDropEvent>
#include <QMimeData>
#include <QPointF>
RESTORE_COMPILER_WARNINGS

TEST_CASE("acceptDropAsCopy() accepts a copy although a move is proposed", "[widgetutils]")
{
	const QMimeData mimeData;
	QDropEvent drop{ QPointF{}, Qt::CopyAction | Qt::MoveAction | Qt::LinkAction, &mimeData, Qt::LeftButton, Qt::NoModifier };
	drop.setDropAction(Qt::MoveAction); // Not through the modifier keys: which one proposes a move depends on the platform
	drop.ignore();

	WidgetUtils::acceptDropAsCopy(&drop);
	CHECK(drop.isAccepted());
	CHECK(drop.dropAction() == Qt::CopyAction);
}

TEST_CASE("acceptDropAsCopy() refuses a drop that cannot be a copy", "[widgetutils]")
{
	const QMimeData mimeData;
	QDropEvent drop{ QPointF{}, Qt::MoveAction | Qt::LinkAction, &mimeData, Qt::LeftButton, Qt::NoModifier };
	drop.accept();
	WidgetUtils::acceptDropAsCopy(&drop);
	CHECK_FALSE(drop.isAccepted());
}
