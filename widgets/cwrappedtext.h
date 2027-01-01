#pragma once

#include "compiler/compiler_warnings_control.h"

DISABLE_COMPILER_WARNINGS
#include <QString>
RESTORE_COMPILER_WARNINGS

#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

class CCharacterColumns;

// A text split into visual lines, each up to a given number of display columns wide. Maps between offsets in the text, lines and columns.
//   A logical line ends with a line break; where it's too wide, it goes on in the next visual line. "Line" alone is a visual line.
//   Functions that take a line require it to exist.
class CWrappedText
{
public:
	// The width for wrap() to end lines at line breaks only
	static constexpr qsizetype noWrapping = std::numeric_limits<qsizetype>::max();

	// 'columns' must outlive this object
	explicit CWrappedText(const CCharacterColumns& columns);

	// There are no lines until the next wrap()
	void setText(const QString& text);
	[[nodiscard]] const QString& text() const { return _text; }
	// Breaks a line after whitespace, which may stand past the width, or between any characters where it has none.
	// Does nothing if the lines are of this width already. maxColumns: at least 1.
	void wrap(qsizetype maxColumns);
	// Must be called when the character columns change: the lines no longer fit them
	void dropLines();

	// Known before wrap(): the width can depend on it, as with a line number column beside the text
	[[nodiscard]] qsizetype logicalLineCount() const { return _logicalLineCount; }

	[[nodiscard]] qsizetype lineCount() const;
	[[nodiscard]] qsizetype lineStart(qsizetype line) const { return _lineOffsets[line]; }
	// One past the last character, which may be a line break
	[[nodiscard]] qsizetype lineEnd(qsizetype line) const { return _lineOffsets[line + 1]; }
	// The 1-based number of the logical line that the line belongs to
	[[nodiscard]] uint32_t logicalLineNumber(qsizetype line) const { return _logicalLineNumbers[line]; }
	// The width of the widest line, without the whitespace that stands past the width
	[[nodiscard]] qsizetype maxLineColumns() const { return _maxLineColumns; }
	// Negative when there are no lines or the offset is outside the text
	[[nodiscard]] qsizetype lineOfOffset(qsizetype offset) const;

	// An offset in a line, and the display column it starts at
	struct ColumnPosition
	{
		qsizetype offset;
		qsizetype column;
	};
	// Where to start measuring a line to get to 'column': a position at or before it, and not far from it in a long line either
	[[nodiscard]] ColumnPosition positionBeforeColumn(qsizetype line, qsizetype column) const;
	// Offset in the line whose columns cover targetColumn, or the line's last offset when the column is past its end
	[[nodiscard]] qsizetype offsetAtColumn(qsizetype line, qsizetype targetColumn) const;
	// Display column at which 'offset' starts. 'line' must be the one containing it.
	[[nodiscard]] qsizetype columnOfOffset(qsizetype line, qsizetype offset) const;
	// The display columns [first, second) that the characters [rangeStart, rangeEnd) cover in a line they overlap; a line break counts as one
	[[nodiscard]] std::pair<qsizetype, qsizetype> columnsOfRange(qsizetype line, qsizetype rangeStart, qsizetype rangeEnd) const;

private:
	// Where to start measuring a line's columns: the last checkpoint in it that isReached accepts, or the line's start.
	// isReached(position) must hold up to some position in the line and for none after it.
	template <typename IsReached>
	[[nodiscard]] ColumnPosition measuringStart(qsizetype line, IsReached isReached) const;

private:
	const CCharacterColumns* _columns;
	QString _text;
	qsizetype _logicalLineCount = 0;
	// Visual line starts, with a trailing sentinel equal to _text.size(): line i spans [_lineOffsets[i], _lineOffsets[i + 1]).
	std::vector<qsizetype> _lineOffsets;
	// 1-based number of the logical line each visual line belongs to; one entry per visual line, no sentinel
	std::vector<uint32_t> _logicalLineNumbers;
	// Positions within the lines longer than columnCheckpointInterval, in order: finding a column there need not measure the line from its start.
	std::vector<ColumnPosition> _columnCheckpoints;
	qsizetype _maxLineColumns = 0;
	qsizetype _wrappedForMaxColumns = -1; // -1 while there are no lines
};
