# Qt text quirks

Known traps of `QFontMetrics`, of case-insensitive search and of `QTextDocument`'s HTML and Markdown conversions, with their remedies.

## Rounded widths

- `QFontMetrics::horizontalAdvance()` returns the text's fractional advance rounded to the nearest pixel (Qt 6.11.2).
- `QFontMetrics::elidedText()` returns the text whole only if its unrounded width fits the width given.
  Text elided to its own `horizontalAdvance()` loses its tail to an ellipsis whenever the fraction is below .5.
- `QPainter::drawText()` into a rect clips text wider than the rect, unless `Qt::TextDontClip` is set.
- Only fonts with fractional advances are affected, so the symptom depends on the font and the exact string.
- Remedy: size a rect that must hold text whole with `roundedUpTextWidth()` (`utils/painterutils.h`): the `QFontMetricsF`
  advance, rounded up.
- A fixed-pitch font's character width can be fractional too, where hinting does not round it (seen on Linux, and on Windows at a 150%
  display scale). Text drawn in one call then drifts off a grid of `horizontalAdvance()`-wide columns.
- Remedy: paint with a font whose `QFont::AbsoluteSpacing` letter spacing is the column width minus the `QFontMetricsF` advance.
  `horizontalAdvance(QChar)` leaves the letter spacing out.
- The offscreen platform has no fonts on Windows and draws every character as a box, a whole number of pixels wide. A test of text
  drawing needs `QFontDatabase::addApplicationFont()` there.

## Case-insensitive search

- Ignoring case, `QStringMatcher` never finds a pattern with characters outside the BMP, such as emoji (Qt 6.12.1).
  `QString::indexOf()` doesn't either once the text is over 500 characters and the pattern over 5 UTF-16 units. `lastIndexOf()` does.
- `QTextDocument::find()` uses `indexOf()` on each block, so it misses them in long lines.
- Remedy: `CTextMatcher` (`text/ctextmatcher.h`) finds them in a text. An escaped, case-insensitive `QRegularExpression` works everywhere.

## Markdown export: `QTextDocument::toMarkdown()`

Observed in Qt 6.12.1:
- Bold, italics and code come from the font each fragment matches (`QFontInfo`), not from its format. The output depends on the
  installed fonts: on Windows the offscreen platform matches a monospace, non-bold font for all text, and everything becomes code.
- Every block outside a table is wrapped at 80 columns. No option turns it off.
- A backslash goes before `#`, `*`, `+`, `-` or a number and `.` at the start of every text fragment, in headings and table cells too, where
  Markdown would not read them as syntax: `### 1\. Title`.
- Table header cells lose their inline formatting.
- Remedy: `htmlToMarkdown()` (`text/markdownwriter.h`) writes the Markdown itself for the content it supports.

## HTML import: `QTextDocument::setHtml()`

- `<code>`, `<tt>`, `<kbd>`, `<samp>` and `<pre>` set only the font family, to `QFontDatabase::systemFont(QFontDatabase::FixedFont)`'s;
  the fixed-pitch property stays unset.
- Only the first paragraph of a `<blockquote>` gets `BlockQuoteLevel`; the others get only its 40 px margins.
  A nested quote also gets level 1, with 80 px margins.
- A paragraph after the first in a list item is a block outside the list, with the list's nesting depth as its indent.
- When a code block starts a list item, each of its lines is an item of the list, so `QTextList::itemNumber()` is wrong for the items after it.
- The `value` attribute of `<li>` is ignored: the item gets the number that follows from the list's start.

## Markdown import: `QTextDocument::setMarkdown()`

- A hard line break starts a new block; the HTML import keeps a `<br>` inside its block as `QChar::LineSeparator`.
- An escaped pipe inside a code span in a table cell keeps its backslash; GFM drops it.
- An image gets one object replacement character for each piece md4c splits its alt text into.
