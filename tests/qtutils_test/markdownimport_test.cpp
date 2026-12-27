#include "text/markdownimport.h"
#include "qtcore_helpers/catch_qt.hpp"


// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QTextDocument>
RESTORE_COMPILER_WARNINGS

namespace {

QString importedText(const QString& markdown)
{
	QTextDocument document;
	setMarkdownKeepingAllText(document, markdown);
	return document.toPlainText();
}

} // namespace

TEST_CASE("Markdown that Qt imports whole gives the same document", "[markdownimport]")
{
	for (const QString& ending : { QStringLiteral("# Title\n\ntext **bold**\n\n- a\n- b"), QStringLiteral("| a | b |\n|---|---|\n| 1 | 2 |"),
			 QStringLiteral("text\n\n```\ncode\n```\n"), QStringLiteral("text\n\n```\nunclosed code"), QStringLiteral("text\n\n```\nunclosed code\n"),
			 QStringLiteral("> quote"), QString{} })
	{
		// With HTML too: the import then works differently
		for (const QString& markdown : { ending, QString{ QStringLiteral("<b>closed</b> tag\n\n") + ending } })
		{
			INFO(markdown);
			QTextDocument plainImport;
			plainImport.setMarkdown(markdown);
			QTextDocument document;
			setMarkdownKeepingAllText(document, markdown);
			CHECK(document.toPlainText() == plainImport.toPlainText());
			CHECK(document.blockCount() == plainImport.blockCount());
		}
	}
}

TEST_CASE("Text after an unclosed HTML tag in Markdown is kept", "[markdownimport]")
{
	for (const QString& markdown : { QStringLiteral("# T\n\nfirst<br>second\n\nafter"), QStringLiteral("first <BR> second\n\nafter"),
			 QStringLiteral("<img src=\"a.png\" width=\"20\">\n\nfirst second\n\nafter"),
			 QStringLiteral("<p align=\"center\">\n<img src=\"a.png\">\n</p>\n\nfirst second\n\nafter"),
			 QStringLiteral("<!-- a <b comment -->\n\nfirst second\n\nafter"), QStringLiteral("first </p> second\n\nafter"),
			 QStringLiteral("<div>\n\nfirst second\n\nafter"),
			 // An open code block at the end
			 QStringLiteral("<img src=\"a.png\">\n\nfirst second\n\n```\nafter"), QStringLiteral("<br>\n\nfirst second\n\n~~~~~\n```\nafter\n") })
	{
		INFO(markdown);
		const QString text = importedText(markdown);
		CHECK(text.contains("first"));
		CHECK(text.contains("second"));
		CHECK(text.trimmed().endsWith("after"));
	}

	// Closed, so not shown as text
	CHECK(!importedText(QStringLiteral("first<br>second\n\nafter")).contains('<'));
}

// Backtracking over the run would take minutes
TEST_CASE("Markdown with a long run of backticks is imported in reasonable time", "[markdownimport]")
{
	CHECK(importedText(QStringLiteral("first<br>second\n\n") + QString{ 60'000, u'`' } + QStringLiteral("\n\nafter")).contains("second"));
}

TEST_CASE("Tags inside Markdown code stay as written", "[markdownimport]")
{
	const QString text = importedText(QStringLiteral("a<br>b, `<br>` and\n\n```html\n<img src=\"a.png\">\n```\n\nafter"));
	CHECK(text.contains("`") == false);
	CHECK(text.contains("<br> and"));
	CHECK(text.contains("<img src=\"a.png\">"));
	CHECK(text.trimmed().endsWith("after"));
}
