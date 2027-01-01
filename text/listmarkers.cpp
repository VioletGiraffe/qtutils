#include "listmarkers.h"

#include "compiler/compiler_warnings_control.h"

DISABLE_COMPILER_WARNINGS
#include <QSet>
#include <QStringList>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextList>
#include <QTextTable>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <iterator>

bool isOrderedList(const QTextListFormat::Style style)
{
	return style <= QTextListFormat::ListDecimal && style >= QTextListFormat::ListUpperRoman;
}

std::optional<QString> listItemPrefix(const QTextBlock& listItem, std::vector<qsizetype>& contentColumns)
{
	const QTextList* list = listItem.textList();
	const int depth = list->format().indent();
	if (depth < 1 || static_cast<size_t>(depth) > contentColumns.size() + 1)
		return {};

	const qsizetype indentation = depth == 1 ? 0 : contentColumns[static_cast<size_t>(depth) - 2];
	const QString marker = isOrderedList(list->format().style()) ? QString::number(list->format().start() + list->itemNumber(listItem)) + u'.' : QStringLiteral("-");
	QString prefix = QString(indentation, u' ') + marker + u' ';

	contentColumns.resize(static_cast<size_t>(depth));
	contentColumns.back() = prefix.size();
	return prefix;
}

// The line is the item's text after a single word, such as "1." or a bullet
static bool hasMarkerBeforeItem(const QString& line, const QString& item)
{
	const qsizetype markerLength = line.size() - item.size() - 1;
	return markerLength > 0 && line.endsWith(item) && line.indexOf(u' ') == markerLength;
}

QString textWithListMarkers(const QString& text, const QString& html)
{
	if (!html.contains(QStringLiteral("<li"), Qt::CaseInsensitive))
		return text;

	QTextDocument document;
	document.setHtml(html);

	QStringList lines = text.split(u'\n');
	QStringList simplifiedLines;
	simplifiedLines.reserve(lines.size());
	for (const QString& line : lines)
		simplifiedLines.push_back(line.simplified());

	std::vector<qsizetype> contentColumns;
	QSet<const QTextList*> listsWithWrongNumbers;
	qsizetype nextLine = 0;
	// Blocks outside lists are matched too: a paragraph can have the same text as a list item after it
	for (QTextBlock block = document.begin(); block.isValid(); block = block.next())
	{
		QString prefix;
		if (const QTextList* list = block.textList())
		{
			// A selection that starts inside a nested list can come without the parent items
			while (std::ssize(contentColumns) + 1 < list->format().indent())
				contentColumns.push_back((contentColumns.empty() ? 0 : contentColumns.back()) + 2);

			const std::optional<QString> itemPrefix = listItemPrefix(block, contentColumns);

			// When a code block starts a list item, Qt makes each of its lines an item: the code and the items after it would get wrong numbers
			if (block.blockFormat().nonBreakableLines())
				listsWithWrongNumbers.insert(list);

			// ListStyleUndefined: a list shown without markers ("list-style: none")
			if (itemPrefix && list->format().style() != QTextListFormat::ListStyleUndefined && !listsWithWrongNumbers.contains(list))
				prefix = *itemPrefix;
		}
		else
		{
			if (block.blockFormat().indent() == 0)
				contentColumns.clear();

			// In the text, one line holds all cells of a table row
			if (const QTextTable* table = QTextCursor{ block }.currentTable(); table && table->columns() > 1)
				continue;
		}

		const QString blockText = block.text().remove(QChar::ObjectReplacementCharacter); // Stands for an image
		for (const QStringView part : QStringView{ blockText }.split(QChar::LineSeparator))
		{
			const QString blockLine = part.toString().simplified();
			if (blockLine.isEmpty())
				continue;

			for (qsizetype i = nextLine; i < lines.size(); ++i)
			{
				const bool sameText = simplifiedLines[i] == blockLine;
				if (!sameText && (prefix.isEmpty() || !hasMarkerBeforeItem(simplifiedLines[i], blockLine)))
					continue;

				if (sameText)
				{
					QString& line = lines[i];
					const auto firstVisible = std::find_if(line.cbegin(), line.cend(), [](const QChar c) { return !c.isSpace(); });
					line.insert(firstVisible - line.cbegin(), prefix);
				}
				nextLine = i + 1;
				break;
			}
			prefix.clear(); // Only the item's first line gets the marker
		}
	}

	return lines.join(u'\n');
}
