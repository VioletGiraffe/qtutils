#pragma once
#include "compiler/compiler_warnings_control.h"

DISABLE_COMPILER_WARNINGS
#include <QApplication>
#include <QSize>
#include <QWidget>
RESTORE_COMPILER_WARNINGS

#include <functional>
#include <vector>

class QDropEvent;
class QIcon;
class QLayout;
class QMainWindow;
class QObject;
class QRect;
class QWidget;

namespace WidgetUtils
{
	void setLayoutVisible(QLayout* layout, bool visible);
	QMainWindow* findParentMainWindow(QWidget* child);
	QMainWindow* findTopLevelWindow();

	// Every top-level window of this type, in no particular order.
	// dynamic_cast, not qobject_cast: a window class declaring no meta-object is matched too.
	template <typename T>
	[[nodiscard]] std::vector<T*> findTopLevelWindows()
	{
		std::vector<T*> windows;
		for (QWidget* widget : QApplication::topLevelWidgets())
		{
			if (auto* window = dynamic_cast<T*>(widget))
				windows.push_back(window);
		}
		return windows;
	}

	// The first of them, or none
	template <typename T>
	[[nodiscard]] T* findTopLevelWindow()
	{
		for (QWidget* widget : QApplication::topLevelWidgets())
		{
			if (auto* window = dynamic_cast<T*>(widget))
				return window;
		}
		return nullptr;
	}

	// Shows, un-minimizes, raises and activates a window: neither show() nor raise() restores a minimized one.
	// A window minimized from maximized comes back maximized.
	void bringWindowToFront(QWidget* window);

	// Calls `onReturn` on the window's first activation after the user left the application for another one.
	// Activations inside the application - another of its windows, a dialog closing - never call it.
	void callOnReturnFromOtherApp(QWidget* window, std::function<void()> onReturn);

	// On macOS, has the system convert every window from sRGB to the display: Qt's default is the display's own color space.
	// Must run before the first window is created.
	void tagWindowsAsSrgb();

	// The icon to set on a QSystemTrayIcon for `icon` to be shown sharp.
	// On Windows: a single image, sized for the tray at the primary screen's scale at the time of the call. Elsewhere: `icon` itself.
	[[nodiscard]] QIcon iconForSystemTray(const QIcon& icon);

	// For the drag enter, drag move and drop events of a widget that only reads what is dropped.
	// Accepts event as a copy, or ignores it when the source offers no copy.
	// Never a move: a source such as Explorer deletes the originals after a drop that reports a move.
	void acceptDropAsCopy(QDropEvent* event);

	// The native handle of widget's top-level window, for native APIs needing an owner window. Deliberately not
	// widget->winId(): on a child that call turns it (and by default its siblings) into native windows.
	void* nativeOwnerWinId(const QWidget* widget);
	// Whether `widget` is `hierarchy` or a QObject descendant of it. Unlike QWidget::isAncestorOf, crosses
	// window boundaries: a dialog parented to a window belongs to it.
	[[nodiscard]] bool widgetBelongsToHierarchy(const QWidget* widget, const QObject* hierarchy);

	// Geometry of the screen the widget is on, minus taskbars and other reserved areas
	QRect currentScreenGeometryForWidget(const QWidget* widget);
	QRect geometryAtCenter(const QRect& reference, qreal scale);
	QRect geometryAtCenter(const QRect& reference, const QSize& size);

	void centerWidgetInRect(QWidget* widget, const QRect& rect, const QSize& newWidgetSize = QSize(-1, -1));

	void centerWidgetOnScreen(QWidget* widget, const QSize& newWidgetSize = QSize(-1, -1));
	void centerWidgetOnScreen(QWidget* widget, qreal fractionOfScreenSize);

	void centerWidgetInParent(QWidget* widget, const QSize& newWidgetSize = QSize(-1, -1));
	void centerWidgetInParent(QWidget* widget, qreal fractionOfParentSize);

	// Placement for already-sized top-level widgets; showing them is the caller's. Unlike the centerWidget*
	// family, these confine the widget to the screen.

	// Moves the widget fully onto its screen if part of it is outside. Top-level only: only there are pos()
	// and move() in screen coordinates.
	void keepWidgetWithinScreen(QWidget* widget);
	// Directly under `anchor`, or above it when there is no room below
	void placeUnder(QWidget* widget, const QWidget* anchor);
	// In the middle of `window`, for a widget whose trigger sits in a corner too far from where the eye is
	void placeCenteredOn(QWidget* widget, const QWidget* window);

	// For a window not yet on screen, up to and including its first Show event: moves it down and right, a title bar's height at a time,
	// while it would cover a visible window of `others`, and back to the top left of the work area where it would leave the area.
	// Only a window given a position, by move() or restoreGeometry(): an unpositioned one is left to the system's placement.
	// A maximized or full-screen window is left as it is.
	void placeCascaded(QWidget* window, const std::vector<const QWidget*>& others);
	// Cascades over the other top-level windows of type T
	template <typename T>
	void placeCascaded(QWidget* window)
	{
		const std::vector<T*> windows = findTopLevelWindows<T>();
		placeCascaded(window, std::vector<const QWidget*>(windows.begin(), windows.end()));
	}
} // namespace WidgetUtils
