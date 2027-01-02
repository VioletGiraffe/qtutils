#include "widgetutils.h"

#include "assert/advanced_assert.h"

DISABLE_COMPILER_WARNINGS
#include <QApplication>
#include <QColorSpace>
#include <QDropEvent>
#include <QEvent>
#include <QIcon>
#include <QLayout>
#include <QMainWindow>
#include <QPixmap>
#include <QScreen>
#include <QStyle>
#include <QSurfaceFormat>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <utility>

namespace {

// Parented to the window it filters
class ReturnFromOtherAppFilter final : public QObject
{
public:
	ReturnFromOtherAppFilter(QWidget* window, std::function<void()> onReturn) :
		QObject{ window },
		_window{ window },
		_onReturn{ std::move(onReturn) }
	{
		window->installEventFilter(this);
		// Inactive, Hidden and Suspended alike: another application had the user
		connect(qApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
			if (state != Qt::ApplicationActive)
				_returnPending = true;
		});
	}

protected:
	bool eventFilter(QObject* watched, QEvent* event) override
	{
		if (watched == _window && event->type() == QEvent::WindowActivate && std::exchange(_returnPending, false))
			_onReturn();
		return false;
	}

private:
	QWidget* const _window;
	const std::function<void()> _onReturn;
	bool _returnPending = false;
};

} // namespace

void WidgetUtils::setLayoutVisible(QLayout* layout, bool visible)
{
	if (!layout)
		return;

	for (int i = 0, count =	layout->count(); i < count; ++i)
	{
		QWidget * widget = layout->itemAt(i)->widget();
		if (widget)
			widget->setVisible(visible);
		else
			setLayoutVisible(layout->itemAt(i)->layout(), visible);
	}
}

QMainWindow* WidgetUtils::findParentMainWindow(QWidget* child)
{
	for (QWidget* widget = child; widget != nullptr; widget = widget->parentWidget())
	{
		if (widget->inherits("QMainWindow"))
			return qobject_cast<QMainWindow*>(widget);
	}

	return nullptr;
}

QMainWindow* WidgetUtils::findTopLevelWindow()
{
	return findTopLevelWindow<QMainWindow>();
}

void WidgetUtils::bringWindowToFront(QWidget* window)
{
	assert_r(window->isWindow());

	window->show();
	if (window->isMinimized())
		window->setWindowState(window->windowState() & ~Qt::WindowMinimized);
	window->raise();
	window->activateWindow();
}

void WidgetUtils::callOnReturnFromOtherApp(QWidget* window, std::function<void()> onReturn)
{
	assert_r(window->isWindow());
	new ReturnFromOtherAppFilter{ window, std::move(onReturn) }; // parented to the window, which owns it from here
}

void WidgetUtils::tagWindowsAsSrgb()
{
#ifdef Q_OS_MACOS
	QSurfaceFormat format = QSurfaceFormat::defaultFormat();
	format.setColorSpace(QColorSpace::SRgb);
	QSurfaceFormat::setDefaultFormat(format);
#endif
}

QIcon WidgetUtils::iconForSystemTray(const QIcon& icon)
{
#ifdef Q_OS_WIN
	// Qt multiplies the tray icon's size in screen pixels by the device pixel ratio once more, and would pass a frame that is too large (6.12.1).
	// It passes the right one if there is no other: QIcon never enlarges a frame.
	const int size = qRound(16 * QGuiApplication::primaryScreen()->devicePixelRatio());
	return icon.pixmap(QSize{ size, size }, 1.0);
#else
	return icon;
#endif
}

void WidgetUtils::acceptDropAsCopy(QDropEvent* event)
{
	if (!event->possibleActions().testFlag(Qt::CopyAction))
	{
		event->ignore();
		return;
	}
	event->setDropAction(Qt::CopyAction);
	event->accept();
}

void* WidgetUtils::nativeOwnerWinId(const QWidget* widget)
{
	assert_and_return_r(widget, nullptr);
	return reinterpret_cast<void*>(widget->window()->winId());
}

bool WidgetUtils::widgetBelongsToHierarchy(const QWidget* widget, const QObject* hierarchy)
{
	for (const QObject* object = widget; object; object = object->parent())
	{
		if (object == hierarchy)
			return true;
	}
	return false;
}

QRect WidgetUtils::currentScreenGeometryForWidget(const QWidget *widget)
{
	return widget->screen()->availableGeometry(); // falls back to the primary screen on its own
}

QRect WidgetUtils::geometryAtCenter(const QRect &reference, qreal scale)
{
	return geometryAtCenter(reference, reference.size() * scale);
}

QRect WidgetUtils::geometryAtCenter(const QRect &reference, const QSize &size)
{
	QRect centeredRect(QPoint{0, 0}, size);
	centeredRect.moveCenter(reference.center());
	return centeredRect;
}

void WidgetUtils::centerWidgetInRect(QWidget *widget, const QRect &rect, const QSize &newWidgetSize)
{
	widget->setGeometry(geometryAtCenter(rect, newWidgetSize.isValid() ? newWidgetSize : widget->size()));
}

void WidgetUtils::centerWidgetOnScreen(QWidget *widget, const QSize &newWidgetSize)
{
	centerWidgetInRect(widget, currentScreenGeometryForWidget(widget), newWidgetSize);
}

void WidgetUtils::centerWidgetInParent(QWidget *widget, const QSize &newWidgetSize)
{
	if (widget->parentWidget())
		centerWidgetInRect(widget, widget->parentWidget()->geometry(), newWidgetSize);
	else
		centerWidgetOnScreen(widget, newWidgetSize);
}

void WidgetUtils::centerWidgetOnScreen(QWidget *widget, qreal fractionOfScreenSize)
{
	centerWidgetOnScreen(widget, currentScreenGeometryForWidget(widget).size() * fractionOfScreenSize);
}

void WidgetUtils::centerWidgetInParent(QWidget *widget, qreal fractionOfParentSize)
{
	centerWidgetInParent(widget, widget->parentWidget() ? (widget->parentWidget()->size() * fractionOfParentSize) : widget->size());
}

void WidgetUtils::keepWidgetWithinScreen(QWidget *widget)
{
	assert_r(widget->isWindow());

	const QRect available = currentScreenGeometryForWidget(widget);
	const QRect frame = widget->frameGeometry(); // move() positions the frame, so the frame is what has to fit

	// qMin then qMax, not qBound: a widget larger than the screen inverts the bounds
	widget->move(qMax(available.left(), qMin(frame.left(), available.right() - frame.width() + 1)),
		qMax(available.top(), qMin(frame.top(), available.bottom() - frame.height() + 1)));
}

void WidgetUtils::placeUnder(QWidget *widget, const QWidget *anchor)
{
	QPoint topLeft = anchor->mapToGlobal(QPoint{0, anchor->height()});
	if (topLeft.y() + widget->height() > currentScreenGeometryForWidget(anchor).bottom())
		topLeft.setY(anchor->mapToGlobal(QPoint{0, 0}).y() - widget->height()); // above instead, clear of the anchor

	widget->move(topLeft);
	keepWidgetWithinScreen(widget);
}

void WidgetUtils::placeCenteredOn(QWidget *widget, const QWidget *window)
{
	centerWidgetInRect(widget, window->geometry()); // a top-level window's geometry is already global
	keepWidgetWithinScreen(widget);
}

void WidgetUtils::placeCascaded(QWidget* window, const std::vector<const QWidget*>& others)
{
	assert_and_return_r(window->isWindow(), );
	// Only a normal window has a position to cascade; on Windows, a geometry set on a maximized one leaves it half-maximized (QTBUG-4397)
	if (!window->testAttribute(Qt::WA_Moved) || (window->windowState() & (Qt::WindowMaximized | Qt::WindowFullScreen)))
		return;

	// screen() of a window not shown yet is the primary screen, not the one at its position
	const QScreen* screen = QApplication::screenAt(window->geometry().center());
	const QRect available = screen ? screen->availableGeometry() : currentScreenGeometryForWidget(window);
	const int step = window->style()->pixelMetric(QStyle::PM_TitleBarHeight, nullptr, window);

	// Before the first show, pos() is the frame's position after move(), but the client area's after setGeometry() and
	// restoreGeometry(): the frame size is not known yet. A shown window is compared by both.
	const auto covers = [&](const QPoint position) {
		return std::ranges::any_of(others, [&](const QWidget* other) {
			return other != window && other->isVisible()
				&& std::min((other->pos() - position).manhattanLength(), (other->geometry().topLeft() - position).manhattanLength()) < step;
		});
	};

	const QPoint initialPosition = window->pos();
	QPoint position = initialPosition;
	// Bounded: where the area is too small for the cascade, positions repeat
	for (size_t attempt = 0; attempt <= others.size() && covers(position); ++attempt)
	{
		position += QPoint{ step, step };
		if (position.x() + window->width() > available.right() + 1 || position.y() + window->height() > available.bottom() + 1)
			position = available.topLeft();
	}

	// Only when it changed: move() places the frame, so it would shift a window whose client position was restored
	if (position != initialPosition)
		window->move(position);
}

