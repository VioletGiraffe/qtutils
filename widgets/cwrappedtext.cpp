#include "cwrappedtext.h"
#include "ccharactercolumns.h"

DISABLE_COMPILER_WARNINGS
#include <QtGlobal>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <iterator>

// Characters between the column checkpoints of a line
static constexpr qsizetype columnCheckpointInterval = 4096;

CWrappedText::CWrappedText(const CCharacterColumns& columns) :
	_columns{ &columns }
{
}

void CWrappedText::setText(const QString& text)
{
	_text = text;
	dropLines();

	// Counted as char16_t, not QChar: std::count only takes its vectorized path over integral elements.
	const char16_t* const chars = reinterpret_cast<const char16_t*>(_text.constData());
	_logicalLineCount = std::count(chars, chars + _text.size(), u'\n') + (_text.isEmpty() || _text.endsWith(u'\n') ? 0 : 1);
}

void CWrappedText::dropLines()
{
	_lineOffsets.clear();
	_logicalLineNumbers.clear();
	_columnCheckpoints.clear();
	_maxLineColumns = 0;
	_wrappedForMaxColumns = -1;
}

void CWrappedText::wrap(qsizetype maxColumns)
{
	if (maxColumns == _wrappedForMaxColumns)
		return;

	dropLines();
	_wrappedForMaxColumns = maxColumns;

	const qsizetype textLength = _text.length();
	if (textLength == 0)
		return;

	qsizetype lineStart = 0;
	qsizetype column = 0;           // Columns occupied by the current line so far
	qsizetype breakPos = -1;        // Last position the current line may be broken after; -1 when there is none
	qsizetype columnsBeforeBreak = 0; // Excludes the break character itself, which is whitespace hanging past the margin

	_lineOffsets.push_back(0);
	_logicalLineNumbers.push_back(1);

	uint32_t logicalLine = 1;
	// Both pushes describe the line that starts at nextLineStart; a soft break carries the number of the line it continues
	const auto endLine = [&](qsizetype endedLineColumns, qsizetype nextLineStart, bool hardBreak) {
		_maxLineColumns = qMax(_maxLineColumns, endedLineColumns);
		_lineOffsets.push_back(nextLineStart);
		if (hardBreak)
			++logicalLine;
		_logicalLineNumbers.push_back(logicalLine);
		lineStart = nextLineStart;
		column = 0;
		breakPos = -1;
	};

	const QChar* const chars = _text.constData(); // QString::operator[] is the detaching overload here, and setText leaves _text shared

	for (qsizetype i = 0; i < textLength; ++i)
	{
		const QChar ch = chars[i];
		const int columns = _columns->columnsForChar(ch, i + 1 < textLength ? chars[i + 1] : QChar(), column);
		column += columns;

		if (ch == u'\n')
		{
			endLine(column, i + 1, true);
			continue;
		}

		if (ch == u' ' || ch == u'\t')
		{
			breakPos = i;
			columnsBeforeBreak = column - columns;
		}

		if (column > maxColumns && i > lineStart)
		{
			// Both branches rewind: a tab's width depends on the column it starts at, so the carried-over text is measured again against the new line
			if (breakPos > lineStart)
			{
				i = breakPos; // Must precede endLine, which clears breakPos
				endLine(columnsBeforeBreak, i + 1, false); // The character broken after stays on the line it ends
			}
			else
			{
				endLine(column - columns, i, false);
				--i;
			}
		}
	}

	_maxLineColumns = qMax(_maxLineColumns, column);
	if (_lineOffsets.back() != textLength)
		_lineOffsets.push_back(textLength);

	// One number per visual line. endLine pushed one more when the text ends on a line break, the sentinel taking that line's place.
	_logicalLineNumbers.resize(_lineOffsets.size() - 1);

	// Not in the loop above: one more test per character there makes indexing 7-14% slower for every text
	for (size_t line = 0; line + 1 < _lineOffsets.size(); ++line)
	{
		// Each checkpoint is measured from the one before it
		for (qsizetype offset = _lineOffsets[line] + columnCheckpointInterval; offset < _lineOffsets[line + 1]; offset += columnCheckpointInterval)
			_columnCheckpoints.push_back({ .offset = offset, .column = columnOfOffset(static_cast<qsizetype>(line), offset) });
	}
}

qsizetype CWrappedText::lineCount() const
{
	return _lineOffsets.empty() ? 0 : static_cast<qsizetype>(_lineOffsets.size()) - 1; // The last entry is the end sentinel
}

qsizetype CWrappedText::lineOfOffset(qsizetype offset) const
{
	if (offset < 0 || offset >= _text.size())
		return -1;

	// The trailing sentinel guarantees a hit for any offset within the text
	const auto line = std::upper_bound(_lineOffsets.begin(), _lineOffsets.end(), offset);
	return line - _lineOffsets.begin() - 1;
}

template <typename IsReached>
CWrappedText::ColumnPosition CWrappedText::measuringStart(qsizetype line, IsReached isReached) const
{
	const ColumnPosition lineStart{ .offset = _lineOffsets[line], .column = 0 };
	const qsizetype lineEnd = _lineOffsets[line + 1];
	if (lineEnd - lineStart.offset <= columnCheckpointInterval)
		return lineStart;

	const auto first = std::ranges::upper_bound(_columnCheckpoints, lineStart.offset, {}, &ColumnPosition::offset);
	const auto firstPast = std::partition_point(first, _columnCheckpoints.end(), [&](const ColumnPosition& checkpoint) {
		return checkpoint.offset < lineEnd && isReached(checkpoint);
	});
	return firstPast == first ? lineStart : *std::prev(firstPast);
}

CWrappedText::ColumnPosition CWrappedText::positionBeforeColumn(qsizetype line, qsizetype column) const
{
	return measuringStart(line, [column](const ColumnPosition& position) { return position.column <= column; });
}

qsizetype CWrappedText::offsetAtColumn(qsizetype line, qsizetype targetColumn) const
{
	const qsizetype lineEnd = _lineOffsets[line + 1];
	const qsizetype textLength = _text.size();
	const QChar* const chars = _text.constData();

	const ColumnPosition start = positionBeforeColumn(line, targetColumn);
	qsizetype column = start.column;
	for (qsizetype offset = start.offset; offset < lineEnd; ++offset)
	{
		const int columns = _columns->columnsForChar(chars[offset], offset + 1 < textLength ? chars[offset + 1] : QChar(), column);
		if (columns == 0)
			continue;

		if (targetColumn < column + columns)
			return offset;

		column += columns;
	}

	return lineEnd - 1;
}

qsizetype CWrappedText::columnOfOffset(qsizetype line, qsizetype offset) const
{
	const qsizetype textLength = _text.size();
	const QChar* const chars = _text.constData();

	const ColumnPosition start = measuringStart(line, [offset](const ColumnPosition& position) { return position.offset <= offset; });
	qsizetype column = start.column;
	for (qsizetype i = start.offset; i < offset; ++i)
		column += _columns->columnsForChar(chars[i], i + 1 < textLength ? chars[i + 1] : QChar(), column);

	return column;
}

std::pair<qsizetype, qsizetype> CWrappedText::columnsOfRange(qsizetype line, qsizetype rangeStart, qsizetype rangeEnd) const
{
	const qsizetype lineEnd = _lineOffsets[line + 1];
	const qsizetype end = qMin(rangeEnd, lineEnd);
	const qsizetype from = columnOfOffset(line, qMax(rangeStart, _lineOffsets[line]));
	const bool coversLineBreak = end == lineEnd && _text[lineEnd - 1] == u'\n';
	return { from, columnOfOffset(line, end) + (coversLineBreak ? 1 : 0) };
}
