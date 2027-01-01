#include "text/listmarkers.h"
#include "qtcore_helpers/catch_qt.hpp"


// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QString>
RESTORE_COMPILER_WARNINGS

TEST_CASE("List items get their numbers and bullets", "[listmarkers]")
{
	CHECK(textWithListMarkers(QStringLiteral("Steps:\nopen  it\nclose it\n\nor\nwait"),
			  QStringLiteral("<p>Steps:</p><ol start=\"9\"><li>open <code>it</code></li><li>close it</li></ol><p>or</p><ul><li>wait</li></ul>"))
		== QStringLiteral("Steps:\n9. open  it\n10. close it\n\nor\n- wait"));
}

TEST_CASE("Nested list items are indented to their parent's text", "[listmarkers]")
{
	CHECK(textWithListMarkers(QStringLiteral("one\nunder one\ndeeper\ntwo"),
			  QStringLiteral("<ol><li>one<ul><li>under one<ul><li>deeper</li></ul></li></ul></li><li>two</li></ol>"))
		== QStringLiteral("1. one\n   - under one\n     - deeper\n2. two"));
}

TEST_CASE("A nested list copied without its parent items gets markers", "[listmarkers]")
{
	CHECK(textWithListMarkers(QStringLiteral("nested\nouter"), QStringLiteral("<ul><ul><li>nested</li></ul><li>outer</li></ul>"))
		== QStringLiteral("  - nested\n- outer"));
}

TEST_CASE("Only the first line of a list item gets a marker", "[listmarkers]")
{
	CHECK(textWithListMarkers(QStringLiteral("a\nb\n\nc\nd"), QStringLiteral("<ol><li>a<br>b<p>c</p></li><li>d</li></ol>")) == QStringLiteral("1. a\nb\n\nc\n2. d"));
}

TEST_CASE("List items that have markers in the text are left alone", "[listmarkers]")
{
	const QString html = QStringLiteral("<ol><li>open it</li><li>close</li></ol><ul><li>wait</li></ul><p>close</p>");
	for (const QString& text : { QStringLiteral(" 1. open it\n 2. close\n\n * wait\n\nclose"), QStringLiteral("1.\topen it\r\n2.\tclose\r\n•\twait\r\nclose") })
		CHECK(textWithListMarkers(text, html) == text);
}

TEST_CASE("Text outside lists gets no marker when a list item has the same text", "[listmarkers]")
{
	CHECK(textWithListMarkers(QStringLiteral("Install\nInstall\nRun\nRun"), QStringLiteral("<h2>Install</h2><ol><li>Install</li><li>Run</li></ol><p>Run</p>"))
		== QStringLiteral("Install\n1. Install\n2. Run\nRun"));

	// The table's cells share a line in the text
	CHECK(textWithListMarkers(QStringLiteral("Ready\tYes\nNo\nYes"), QStringLiteral("<table><tr><td>Ready</td><td>Yes</td></tr></table><ul><li>No</li><li>Yes</li></ul>"))
		== QStringLiteral("Ready\tYes\n- No\n- Yes"));
}

TEST_CASE("A list item whose text differs from the HTML does not affect the others", "[listmarkers]")
{
	CHECK(textWithListMarkers(QStringLiteral("a\nchanged\nc"), QStringLiteral("<ol><li>a</li><li>b</li><li>c</li></ol>")) == QStringLiteral("1. a\nchanged\n3. c"));
}

TEST_CASE("Code lines get no markers", "[listmarkers]")
{
	CHECK(textWithListMarkers(QStringLiteral("Run:\na\nb\nNext"), QStringLiteral("<ol><li><p>Run:</p><pre><code>a\nb</code></pre></li><li>Next</li></ol>"))
		== QStringLiteral("1. Run:\na\nb\n2. Next"));
	// Qt's HTML import gives wrong numbers to the items after the code
	CHECK(textWithListMarkers(QStringLiteral("First\na\nb\nNext"), QStringLiteral("<ol><li>First</li><li><pre><code>a\nb</code></pre></li><li>Next</li></ol>"))
		== QStringLiteral("1. First\na\nb\nNext"));
}

TEST_CASE("A list shown without markers gets none", "[listmarkers]")
{
	const QString text = QStringLiteral("Home\nAbout");
	CHECK(textWithListMarkers(text, QStringLiteral("<ul style=\"list-style: none\"><li>Home</li><li>About</li></ul>")) == text);
}

TEST_CASE("Text without lists stays as it is", "[listmarkers]")
{
	const QString text = QStringLiteral("\tint x;  \r\n\r\n  return x;\n");
	CHECK(textWithListMarkers(text, {}) == text);
	CHECK(textWithListMarkers(text, QStringLiteral("<pre>\tint x;\n\n  return x;</pre>")) == text);
	CHECK(textWithListMarkers(text + QStringLiteral("item\n"), QStringLiteral("<pre>\tint x;\n\n  return x;</pre><ul><li>item</li></ul>")) == text + QStringLiteral("- item\n"));
}
