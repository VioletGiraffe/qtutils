#include "desktopservices.h"

#include "compiler/compiler_warnings_control.h"

DISABLE_COMPILER_WARNINGS
#include <QCoreApplication>
#include <QDesktopServices>
#include <QTimer>
#include <QUrl>
RESTORE_COMPILER_WARNINGS

#include <utility>

void openUrl(const QUrl& url, std::function<void()> onFailure)
{
	const auto open = [url, onFailure = std::move(onFailure)] {
		if (!QDesktopServices::openUrl(url) && onFailure)
			onFailure();
	};

#if defined Q_OS_WIN || defined Q_OS_MACOS
	open();
#else
	// On Wayland, QDesktopServices::openUrl() launches only once the focus window receives an activation token: destroying that window first loses the launch
	// The delay spans more than one event loop pass: a menu or dialog destroyed after the triggering click is gone before the call, not destroyed while the token is pending
	QTimer::singleShot(20, qApp, open);
#endif
}
