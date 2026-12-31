#pragma once

#include "compiler/compiler_warnings_control.h"

DISABLE_COMPILER_WARNINGS
#include <QObject>
RESTORE_COMPILER_WARNINGS

#include <chrono>
#include <functional>

class QPlainTextEdit;
class QTimer;

// Lays out the wrapped text of a QPlainTextEdit that is out of view, between the UI thread's other work.
// QPlainTextEdit does so only as text comes into view, counting every other paragraph as one line until then: the slider moves as the count grows.
// The text in view stays where it is.
// Starts over when the text needs laying out anew, such as at another width. Does nothing without line wrap, where every paragraph is one line.
class CBackgroundTextLayout final : public QObject
{
public:
	// A child of the view, disabled until setEnabled()
	// onRunningChanged: called with true when there may be text to lay out, and with false once there is none or when disabled
	explicit CBackgroundTextLayout(QPlainTextEdit& view, std::function<void (bool running)> onRunningChanged = {});

	void setEnabled(bool enabled);

private:
	// Stops when disabled or without line wrap
	void startOver(std::chrono::milliseconds delay);
	// Goes on for one time slice
	void layOutSlice();
	void setRunning(bool running);

private:
	QPlainTextEdit& _view;
	const std::function<void (bool running)> _onRunningChanged;
	QTimer* _timer = nullptr; // Active until all of the text is laid out
	int _nextBlock = 0;
	bool _enabled = false;
	bool _running = false;
};
