#include "text/markdownwriter.h"
#include "qtcore_helpers/catch_qt.hpp"


// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QTextDocument>
RESTORE_COMPILER_WARNINGS

namespace {

// The writer's own Markdown, which must also pass the round-trip check
QString writtenMarkdown(const QString& html)
{
	QTextDocument document;
	document.setHtml(html);
	const std::optional<QString> markdown = textDocumentToMarkdown(document);
	REQUIRE(markdown.has_value());
	INFO(markdown->toStdString());
	CHECK(markdownReproducesDocument(*markdown, document));
	CHECK(htmlToMarkdown(html) == *markdown);
	return *markdown;
}

bool isSupported(const QString& html)
{
	QTextDocument document;
	document.setHtml(html);
	return textDocumentToMarkdown(document).has_value();
}

} // namespace

TEST_CASE("Headings and paragraphs keep their inline formatting", "[markdownwriter]")
{
	CHECK(writtenMarkdown(QStringLiteral("<h3>1. The disk cache</h3><p>Write <code>r = 1</code>, then <strong>bold</strong> and <em>italic</em> and <s>gone</s>.</p>"))
		== QStringLiteral("### 1. The disk cache\n\nWrite `r = 1`, then **bold** and *italic* and ~~gone~~.\n"));
}

TEST_CASE("Spaces at the edges of a formatted run go outside its markers", "[markdownwriter]")
{
	CHECK(writtenMarkdown(QStringLiteral("<p>a<strong> bold </strong>b and <em>c </em><strong>d</strong></p>")) == QStringLiteral("a **bold** b and *c* **d**\n"));
}

TEST_CASE("Lists nest and keep their numbers and continuation paragraphs", "[markdownwriter]")
{
	CHECK(writtenMarkdown(QStringLiteral(
			  "<ul><li><p>first</p><p>more of first</p></li><li>second<ul><li>nested</li></ul></li></ul>"
			  "<ol start=\"3\"><li>three</li><li>four<ul><li>under four</li></ul></li></ol>"))
		== QStringLiteral("- first\n\n  more of first\n\n- second\n  - nested\n\n3. three\n4. four\n   - under four\n"));
}

TEST_CASE("A code block is fenced with more backticks than it holds", "[markdownwriter]")
{
	CHECK(writtenMarkdown(QStringLiteral("<p>Before:</p><pre><code>int x = 1;\n\nif (a `b` c) {}</code></pre>"))
		== QStringLiteral("Before:\n\n```\nint x = 1;\n\nif (a `b` c) {}\n```\n"));
	CHECK(writtenMarkdown(QStringLiteral("<pre>```\nfenced\n```</pre>")) == QStringLiteral("````\n```\nfenced\n```\n````\n"));
}

TEST_CASE("Quotes and rules and line breaks", "[markdownwriter]")
{
	CHECK(writtenMarkdown(QStringLiteral("<blockquote><p>quoted<br>text</p></blockquote><hr><p>x<br>y</p>")) == QStringLiteral("> quoted\\\n> text\n\n---\n\nx\\\ny\n"));
}

TEST_CASE("A line break at either end of a block is dropped", "[markdownwriter]")
{
	CHECK(writtenMarkdown(QStringLiteral("<p>trailing<br></p><p><br>leading</p><blockquote><p>quoted<br><br></p></blockquote>"))
		== QStringLiteral("trailing\n\nleading\n\n> quoted\n"));
}

TEST_CASE("A table gets a header row and escaped pipes", "[markdownwriter]")
{
	CHECK(writtenMarkdown(QStringLiteral(
			  "<table><thead><tr><th>Signal vs base</th><th><code>d1</code></th></tr></thead>"
			  "<tbody><tr><td>+1.00 / −0.50</td><td>a|b <code>x|y</code></td></tr></tbody></table>"))
		== QStringLiteral("| Signal vs base | `d1` |\n| --- | --- |\n| +1.00 / −0.50 | a\\|b `x\\|y` |\n"));
}

TEST_CASE("Links and images", "[markdownwriter]")
{
	CHECK(writtenMarkdown(QStringLiteral("<p>See <a href=\"https://example.com/a b\">the <strong>docs</strong></a> or <a href=\"https://example.com/\">here</a></p>"))
		== QStringLiteral("See [the **docs**](<https://example.com/a b>) or [here](https://example.com/)\n"));
	CHECK(writtenMarkdown(QStringLiteral("<p><img src=\"picture.png\" alt=\"a [b]\"></p>")) == QStringLiteral("![a \\[b\\]](picture.png)\n"));
}

TEST_CASE("Text is escaped where Markdown would read it as syntax", "[markdownwriter]")
{
	CHECK(writtenMarkdown(QStringLiteral("<p>1. not a list</p><p>- not a bullet</p><p># not a heading</p><p>&gt; not a quote</p><p>---</p>"))
		== QStringLiteral("1\\. not a list\n\n\\- not a bullet\n\n\\# not a heading\n\n\\> not a quote\n\n\\---\n"));
	CHECK(writtenMarkdown(QStringLiteral("<p>*stars* _under_ snake_case `tick` [link] &lt;tag&gt; a~b x\\y 1. 2) +1</p>"))
		== QStringLiteral("\\*stars\\* \\_under\\_ snake_case \\`tick\\` \\[link] \\<tag> a\\~b x\\\\y 1. 2) +1\n"));
	CHECK(writtenMarkdown(QStringLiteral("<h2>C#</h2><h2>Ends with #</h2>")) == QStringLiteral("## C#\n\n## Ends with \\#\n"));
}

TEST_CASE("Content outside the supported subset is left to Qt", "[markdownwriter]")
{
	const QString mergedCells = QStringLiteral("<table><tr><td colspan=\"2\">wide</td></tr><tr><td>a</td><td>b</td></tr></table>");
	CHECK_FALSE(isSupported(mergedCells));
	CHECK_FALSE(isSupported(QStringLiteral("<table><tr><td>a<br>b</td></tr></table>")));
	CHECK_FALSE(isSupported(QStringLiteral("<blockquote><ul><li>x</li></ul></blockquote>")));
	CHECK_FALSE(isSupported(QStringLiteral("<blockquote><p>a</p><blockquote><p>nested</p></blockquote></blockquote>")));

	QTextDocument document;
	document.setHtml(mergedCells);
	CHECK(htmlToMarkdown(mergedCells) == document.toMarkdown(QTextDocument::MarkdownDialectGitHub));
}

TEST_CASE("The round-trip check compares text and block structure", "[markdownwriter]")
{
	QTextDocument document;
	document.setHtml(QStringLiteral("<h2>Title</h2><p>*not italic*</p><ul><li>item</li></ul>"));
	CHECK(markdownReproducesDocument(QStringLiteral("## Title\n\n\\*not italic\\*\n\n- item\n"), document));
	CHECK_FALSE(markdownReproducesDocument(QStringLiteral("## Title\n\n*not italic*\n\n- item\n"), document));
	CHECK_FALSE(markdownReproducesDocument(QStringLiteral("Title\n\n\\*not italic\\*\n\n- item\n"), document));
	CHECK_FALSE(markdownReproducesDocument(QStringLiteral("## Title\n\n\\*not italic\\*\n\n1. item\n"), document));
}
