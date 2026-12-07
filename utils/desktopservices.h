#pragma once

#include <functional>

class QUrl;

// QDesktopServices::openUrl(), safe to call from a menu action or a dialog button that closes the window.
// May return before the URL is handed off; onFailure runs on the GUI thread if the handoff fails.
void openUrl(const QUrl& url, std::function<void()> onFailure = {});
