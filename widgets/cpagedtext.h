#pragma once

#include "cwrappedtext.h"
#include "text/ctextblockdecoder.h"

DISABLE_COMPILER_WARNINGS
#include <QString>
RESTORE_COMPILER_WARNINGS

#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

class CByteSource;
class CCharacterColumns;
class CLineBreakIndex;

// A text split into visual lines, either held whole or read from a CByteSource a page at a time, with a few pages in memory.
//   Positions in the text are characters if it is held whole, and bytes if it is read. A position inside a character stands for that character.
//   Lines are those of the loaded pages, numbered from 0. load() and unloadFarFrom() change the numbers, so a line is only valid until the next call.
//   Functions that take a line or a position require it to be loaded, unless they say otherwise.
//   The lines don't depend on the order in which pages are loaded: a page starts after the end of the first line that ends past a multiple of the page size.
//   Only where none ends within a quarter of a page, it starts in the middle of a line, which then goes on in a new visual line.
class CPagedText
{
public:
	// Measured on an i5-12600K, median of a jump to an unloaded place, file cached: 1.2 ms in ASCII, 3.6 ms in Cyrillic UTF-8.
	// The time is proportional to the size. Jumping and painting together must fit a frame, as the scroll bar is dragged: 11 ms in Cyrillic.
	static constexpr int64_t defaultPageSize = 256 * 1024;

	// 'columns' must outlive this object
	explicit CPagedText(const CCharacterColumns& columns);

	// Both replace the text. There are no lines until the next wrap(), and until load() for a text that is read.
	void setText(const QString& text);
	// pageSize: a multiple of 16. Tests lower it.
	void setSource(std::shared_ptr<const CByteSource> source, const CTextBlockDecoder& decoder, int64_t pageSize = defaultPageSize);

	[[nodiscard]] bool isPaged() const { return _source != nullptr; }
	// Requires !isPaged()
	[[nodiscard]] const CWrappedText& wholeText() const;
	[[nodiscard]] int64_t size() const;

	// As in CWrappedText, for all pages
	void wrap(qsizetype maxColumns);
	void dropLines();

	// Loads the line at the position and this many lines before and after it, or up to the text's ends. Cheap when they are loaded.
	// What was loaded stays if the position is in it or on the next page, and is dropped otherwise.
	// False if the text cannot be read or is not wrapped yet; what is loaded then need not include the position.
	// A text held whole is always loaded.
	bool load(int64_t position, qsizetype linesBefore, qsizetype linesAfter);
	// Drops the pages that these loaded lines are not on, but for a few
	void unloadFarFrom(int64_t position, qsizetype linesBefore, qsizetype linesAfter);

	// Gives the loaded pages that have no line numbers yet theirs, as far as the line breaks before them are counted. True if any got them.
	// A text held whole always has line numbers.
	bool numberLines(const CLineBreakIndex& lineBreaks);

	[[nodiscard]] qsizetype lineCount() const;
	[[nodiscard]] int64_t lineStart(qsizetype line) const;
	// One past the last character, which may be a line break
	[[nodiscard]] int64_t lineEnd(qsizetype line) const;
	// Negative when the position is not loaded
	[[nodiscard]] qsizetype lineOfPosition(int64_t position) const;
	// The width of the widest line among all that were loaded since the text was last wrapped to another width
	[[nodiscard]] qsizetype maxLineColumns() const { return _maxLineColumns; }
	// The start of the first of the text's last 'count' lines. At least 1. Need not be loaded, and the loaded pages stay; nullopt if they cannot be read.
	[[nodiscard]] std::optional<int64_t> startOfLastLines(qsizetype count) const;

	// As the functions of the same names in CWrappedText
	[[nodiscard]] int64_t positionAtColumn(qsizetype line, qsizetype column) const;
	[[nodiscard]] qsizetype columnOfPosition(qsizetype line, int64_t position) const;
	[[nodiscard]] std::pair<qsizetype, qsizetype> columnsOfRange(qsizetype line, int64_t rangeStart, int64_t rangeEnd) const;

	[[nodiscard]] int64_t characterStart(int64_t position) const;
	// The nearest character after or before the one at the position, or that one if there is none loaded
	[[nodiscard]] int64_t nextCharacter(int64_t position) const;
	[[nodiscard]] int64_t previousCharacter(int64_t position) const;
	// The first and the last character of the word at the position, as far as it is in one page
	[[nodiscard]] std::pair<int64_t, int64_t> wordAt(int64_t position) const;

	// The characters that start in [from, to). Need not be loaded; nullopt if they cannot be read.
	[[nodiscard]] std::optional<QString> textBetween(int64_t from, int64_t to) const;

private:
	struct Page
	{
		int64_t index;
		int64_t start;
		int64_t end;
		bool startsLogicalLine; // False where the page's start cuts one
		std::optional<int64_t> lineBreaksBefore; // Empty until known: see numberLines()
		CWrappedText text;
		// The position of every character relative to 'start', and of the end. Both halves of a surrogate pair have the same. Empty if that is the character's offset.
		std::vector<uint32_t> positions;

		[[nodiscard]] int64_t positionOf(qsizetype offset) const;
		[[nodiscard]] qsizetype offsetOf(int64_t position) const;
	};

public:
	// A line with its characters, for painting them
	class Line
	{
	public:
		Line(const Page& page, qsizetype line) : _page{ page }, _line{ line } {}

		[[nodiscard]] const CWrappedText& text() const { return _page.text; }
		// In text()
		[[nodiscard]] qsizetype index() const { return _line; }
		// The position of a character of text()
		[[nodiscard]] int64_t positionOf(qsizetype offset) const { return _page.positionOf(offset); }
		// The 1-based number in the whole text. Empty if the line goes on from the one before it, or has no number yet: see numberLines().
		[[nodiscard]] std::optional<int64_t> logicalLineNumber() const;

	private:
		const Page& _page;
		const qsizetype _line;
	};

	// Valid as long as the line is
	[[nodiscard]] Line line(qsizetype line) const;

private:
	[[nodiscard]] std::optional<Page> readPage(int64_t index) const;
	[[nodiscard]] const Page& pageAt(int64_t position) const;
	// Makes the page with the position part of the loaded ones, which stay if they are next to it
	bool loadPageAt(int64_t position);
	void addPage(Page page);
	[[nodiscard]] bool isLoaded(int64_t position) const;

private:
	const CCharacterColumns& _columns;
	std::shared_ptr<const CByteSource> _source; // Null for a text held whole
	CTextBlockDecoder _decoder = CTextBlockDecoder::latin1(); // Of _source
	int64_t _pageSize = defaultPageSize;
	qsizetype _maxColumns = -1; // -1 until wrapped
	qsizetype _maxLineColumns = 0;
	std::deque<Page> _pages; // Consecutive. One for a text held whole.
};
