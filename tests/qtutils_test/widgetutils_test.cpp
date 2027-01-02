#include "widgets/widgetutils.h"
#include "qtcore_helpers/catch_qt.hpp"


// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QDropEvent>
#include <QGuiApplication>
#include <QIcon>
#include <QMimeData>
#include <QPixmap>
#include <QPointF>
#include <QScreen>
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

#ifdef Q_OS_WIN
// Must also hold with the environment variable QT_SCALE_FACTOR set to 1.25, 1.5, 1.75 or 2
TEST_CASE("iconForSystemTray() has the size of the tray only", "[widgetutils]")
{
	QIcon icon;
	for (const int size : { 16, 20, 24, 28, 32, 48, 64, 256 })
	{
		QPixmap pixmap{ size, size };
		pixmap.fill(Qt::red);
		icon.addPixmap(pixmap);
	}

	const int size = qRound(16 * QGuiApplication::primaryScreen()->devicePixelRatio());
	const QSize traySize{ size, size };
	const QIcon trayIcon = WidgetUtils::iconForSystemTray(icon);
	CHECK(trayIcon.availableSizes() == QList<QSize>{ traySize });
	CHECK(trayIcon.pixmap(traySize).size() == traySize); // The same call as in Qt's code for the Windows tray
}
#endif
