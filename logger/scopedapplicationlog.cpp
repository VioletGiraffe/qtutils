#include "scopedapplicationlog.h"
#include "cloggerinmemory.h"

#include "assert/advanced_assert.h"
#include "compiler/compiler_warnings_control.h"

DISABLE_COMPILER_WARNINGS
#include <QString>
#include <QtLogging>
RESTORE_COMPILER_WARNINGS

namespace {

QtMessageHandler previousMessageHandler = nullptr;

// Runs on whichever thread logged
void logMessageAndForward(QtMsgType type, const QMessageLogContext& context, const QString& message)
{
	applicationLog().log(qFormatLogMessage(type, context, message));
	previousMessageHandler(type, context, message);
}

} // namespace

ScopedApplicationLog::ScopedApplicationLog()
{
	qSetMessagePattern(QStringLiteral("%{time hh:mm:ss.zzz} [%{type}] %{if-category}%{category}: %{endif}%{message}"));
	previousMessageHandler = qInstallMessageHandler(&logMessageAndForward); // never null: Qt returns its default handler

	// Stays set: it only reaches the log through the installed message handler
	AdvancedAssert::setLoggingFunc([](const char* message) { qCritical("%s", message); });
}

ScopedApplicationLog::~ScopedApplicationLog()
{
	qInstallMessageHandler(previousMessageHandler);
}

CLoggerInterface& applicationLog()
{
	return loggerInstance<CLoggerInMemory>();
}
