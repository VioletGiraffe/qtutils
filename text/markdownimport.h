#pragma once

class QString;
class QTextDocument;

// QTextDocument::setMarkdown() (GitHub dialect) that loses no text: Qt drops everything after an HTML tag that is never closed, such as <br>.
// Such tags are closed first; if text is still lost, the document shows its HTML tags as text.
// Turns the document's undo history off.
void setMarkdownKeepingAllText(QTextDocument& document, const QString& markdown);
