#pragma once

class CLoggerInterface;

// While alive, keeps Qt messages and failed assertions in applicationLog(). Both also reach the message handler that was installed before.
// Create it first thing in main(), before any other thread logs: QApplication logs from its constructor to its destructor.
// Create only one: a second one would forward messages to itself.
// Must be destroyed before static destruction: the message handler must not outlive the log.
// Sets the message pattern (time, type, category, text) and the AdvancedAssert logging function. Both stay set after its destruction.
// For another pattern, call qSetMessagePattern() after creating it.
class ScopedApplicationLog
{
public:
	ScopedApplicationLog();
	~ScopedApplicationLog();

	ScopedApplicationLog(const ScopedApplicationLog&) = delete;
	ScopedApplicationLog& operator=(const ScopedApplicationLog&) = delete;
};

// In memory only, the most recent lines. Can be shown with ReportBugDialog.
[[nodiscard]] CLoggerInterface& applicationLog();
