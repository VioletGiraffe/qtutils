#include "markdownimport.h"

#include "compiler/compiler_warnings_control.h"

DISABLE_COMPILER_WARNINGS
#include <QRegularExpression>
#include <QString>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
RESTORE_COMPILER_WARNINGS

// False if the end of the text did not reach the document. Must be called in an edit block: see setMarkdownKeepingAllText().
// Qt collects the text from an HTML tag on and inserts it once as many tags were closed as opened. At the end of the text it drops the rest.
[[nodiscard]] static bool importWhole(QTextDocument& document, const QString& markdown, const QTextDocument::MarkdownFeatures features)
{
	static const QString endMarker = QStringLiteral("\n\n") + QChar{ 0xE000 }; // A private use character
	document.setMarkdown(markdown + endMarker, features);
	// Code is inserted even while Qt collects text, so a marker inside a code block that the text left open proves nothing
	if (const QString openFence = document.lastBlock().blockFormat().stringProperty(QTextFormat::BlockCodeFence); !openFence.isEmpty())
		document.setMarkdown(markdown + (markdown.endsWith(u'\n') ? QString{} : QStringLiteral("\n")) + openFence.repeated(100) + endMarker, features);

	const QTextBlock lastBlock = document.lastBlock();
	if (lastBlock.text() != endMarker.last(1) || lastBlock.blockFormat().hasProperty(QTextFormat::BlockCodeFence))
		return false;

	QTextCursor cursor{ &document };
	const int markerPosition = lastBlock.position();
	const bool followsParagraph = markerPosition > 0 && document.characterAt(markerPosition - 1) == QChar::ParagraphSeparator;
	cursor.setPosition(followsParagraph ? markerPosition - 1 : markerPosition);
	cursor.setPosition(markerPosition + 1, QTextCursor::KeepAnchor);
	cursor.removeSelectedText();
	return true;
}

// The tags without a closing one, outside fenced and inline code: <br> becomes <br/>
[[nodiscard]] static QString withVoidTagsClosed(const QString& markdown)
{
	// Possessive and only from the start of a run: otherwise a long run of backticks takes seconds
	static const QRegularExpression codeOrVoidTag{ QStringLiteral(R"(((?<!`)`{3,}+|(?<!~)~{3,}+)[\s\S]*?\1|`[^`\n]+`|<(img|br|hr|input|source|wbr)\b([^<>]*?)/?>)"),
		QRegularExpression::CaseInsensitiveOption };

	QString result;
	result.reserve(markdown.size() + markdown.size() / 16);
	qsizetype copiedUpTo = 0;
	for (auto it = codeOrVoidTag.globalMatch(markdown); it.hasNext();)
	{
		const QRegularExpressionMatch match = it.next();
		if (!match.hasCaptured(2))
			continue;

		result += QStringView{ markdown }.sliced(copiedUpTo, match.capturedStart() - copiedUpTo);
		result += u'<';
		result += match.capturedView(2);
		result += match.capturedView(3);
		result += QStringLiteral("/>");
		copiedUpTo = match.capturedEnd();
	}
	result += QStringView{ markdown }.sliced(copiedUpTo);
	return result;
}

void setMarkdownKeepingAllText(QTextDocument& document, const QString& markdown)
{
	document.setUndoRedoEnabled(false);
	// One edit block for everything: a document shown in an editor is otherwise laid out whole after each step
	QTextCursor editBlock{ &document };
	editBlock.beginEditBlock();

	const QTextDocument::MarkdownFeatures gitHub = QTextDocument::MarkdownDialectGitHub;
	if (!markdown.contains(u'<'))
		document.setMarkdown(markdown);
	else if (!importWhole(document, markdown, gitHub) && !importWhole(document, withVoidTagsClosed(markdown), gitHub)
		&& !importWhole(document, markdown, gitHub | QTextDocument::MarkdownNoHTML))
		document.setPlainText(markdown);

	editBlock.endEditBlock();
}
