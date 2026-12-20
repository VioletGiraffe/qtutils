#pragma once

#include "compiler/compiler_warnings_control.h"

DISABLE_COMPILER_WARNINGS
#include <QString>
RESTORE_COMPILER_WARNINGS

#include <optional>

class QTextDocument;

// GitHub-flavored Markdown for an HTML fragment, without line wrapping, escaping only where Markdown requires it.
// Content outside textDocumentToMarkdown()'s subset, or a result that does not parse back to the same text and structure,
// gets QTextDocument::toMarkdown(), which wraps lines at 80 columns.
[[nodiscard]] QString htmlToMarkdown(const QString& html);

// Empty when the document holds content outside the supported subset:
//   blocks - paragraphs, headings, bulleted and numbered lists with continuation paragraphs, code blocks, single-level quotes, rules;
//   tables - no merged cells, at most one paragraph per cell;
//   text - bold, italics, strike-through, code, links, images, line breaks.
// Requires a QGuiApplication: code is recognized by the system's fixed-pitch font family.
[[nodiscard]] std::optional<QString> textDocumentToMarkdown(const QTextDocument& document);

// True when the Markdown parses back to the document's text and block structure; formatting within the text is not compared
[[nodiscard]] bool markdownReproducesDocument(const QString& markdown, const QTextDocument& document);
