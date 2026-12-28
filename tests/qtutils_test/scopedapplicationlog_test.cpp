#include "qtcore_helpers/catch_qt.hpp"
#include "logger/cloggerinterface.h"
#include "logger/scopedapplicationlog.h"


// Submodule includes
#include "assert/advanced_assert.h"
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QRegularExpression>
#include <QString>
#include <QStringList>
#include <QtLogging>
RESTORE_COMPILER_WARNINGS

static int numForwardedMessages = 0;

TEST_CASE("ScopedApplicationLog: messages and assertions are logged only while it is alive", "[applicationlog]")
{
	numForwardedMessages = 0;
	const QtMessageHandler originalHandler = qInstallMessageHandler([](QtMsgType, const QMessageLogContext&, const QString&) { ++numForwardedMessages; });
	const qsizetype numLinesBefore = applicationLog().contents().size();
	{
		const ScopedApplicationLog scope;
		qWarning("a warning");
		log_unconditional_r("an assertion message"); // Logged as a failed assertion is, but without a debug break
	}
	qWarning("too late");

	// The log leaves these two set
	qSetMessagePattern(QStringLiteral("%{if-category}%{category}: %{endif}%{message}"));
	AdvancedAssert::setLoggingFunc({});
	qInstallMessageHandler(originalHandler);

	CHECK(numForwardedMessages == 3);
	const QStringList lines = applicationLog().contents().mid(numLinesBefore);
	REQUIRE(lines.size() == 2);
	CHECK(QRegularExpression{ QStringLiteral(R"(^\d\d:\d\d:\d\d\.\d{3} \[warning\] a warning$)") }.match(lines[0]).hasMatch());
	CHECK(QRegularExpression{ QStringLiteral(R"(^\d\d:\d\d:\d\d\.\d{3} \[critical\] .*: an assertion message$)") }.match(lines[1]).hasMatch());
}
