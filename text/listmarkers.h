#pragma once

#include "compiler/compiler_warnings_control.h"

DISABLE_COMPILER_WARNINGS
#include <QString>
#include <QTextListFormat>
RESTORE_COMPILER_WARNINGS

#include <optional>
#include <vector>

class QTextBlock;

[[nodiscard]] bool isOrderedList(QTextListFormat::Style style);

// Indentation and marker of a list item's first line: "- " or its number, such as "3. ". A nested item is indented to its parent's text.
// contentColumns: per list depth, the column where the latest item's text starts; updated for this item.
// The caller clears it after content outside lists.
// Returns nothing when contentColumns has no parent for a nested item.
[[nodiscard]] std::optional<QString> listItemPrefix(const QTextBlock& listItem, std::vector<qsizetype>& contentColumns);

// The text with a marker before each line that holds a list item of the HTML; everything else stays as it is.
// For two clipboard formats of the same content: browsers leave the markers out of the plain text.
// An item is left alone if:
//   its line has a marker already, or differs from the HTML in more than whitespace;
//   its list is shown without markers;
//   it starts with a code block, or comes after such an item in the same list.
[[nodiscard]] QString textWithListMarkers(const QString& text, const QString& html);
