#include "cpagedtext.h"
#include "ccharactercolumns.h"
#include "assert/advanced_assert.h"
#include "text/cbytesource.h"
#include "text/clinebreakindex.h"
#include "text/ctextblock.h"

DISABLE_COMPILER_WARNINGS
#include <QByteArrayView>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <iterator>

// Kept for scrolling back and forth, unless the lines in use take more
static constexpr size_t minLoadedPages = 4;

int64_t CPagedText::Page::positionOf(qsizetype offset) const
{
	return start + (positions.empty() ? offset : positions[static_cast<size_t>(offset)]);
}

qsizetype CPagedText::Page::offsetOf(int64_t position) const
{
	const int64_t relative = std::clamp(position, start, end) - start;
	if (positions.empty())
		return static_cast<qsizetype>(relative);

	// The last character at or before the position, and the first half of a surrogate pair
	const uint32_t characterStart = *std::prev(std::ranges::upper_bound(positions, static_cast<uint32_t>(relative)));
	return std::ranges::lower_bound(positions, characterStart) - positions.begin();
}

std::optional<int64_t> CPagedText::Line::logicalLineNumber() const
{
	const int64_t numberInPage = text().logicalLineNumber(_line);
	const bool startsLogicalLine = _line > 0 ? text().logicalLineNumber(_line - 1) != numberInPage : _page.startsLogicalLine;
	return startsLogicalLine && _page.lineBreaksBefore ? std::optional{ *_page.lineBreaksBefore + numberInPage } : std::nullopt;
}

CPagedText::CPagedText(const CCharacterColumns& columns) :
	_columns{ columns }
{
	setText({});
}

void CPagedText::setText(const QString& text)
{
	_source.reset();
	_pages.clear();
	_pages.push_back(Page{ .index = 0, .start = 0, .end = text.size(), .startsLogicalLine = true, .lineBreaksBefore = 0, .text = CWrappedText{ _columns }, .positions = {} });
	_pages.back().text.setText(text);
	dropLines();
}

void CPagedText::setSource(std::shared_ptr<const CByteSource> source, const CTextBlockDecoder& decoder, int64_t pageSize)
{
	assert_r(pageSize > 0 && pageSize % 16 == 0);
	_source = std::move(source);
	_decoder = decoder;
	_pageSize = pageSize;
	_pages.clear();
	dropLines();
}

const CWrappedText& CPagedText::wholeText() const
{
	assert_r(!isPaged());
	return _pages.front().text;
}

int64_t CPagedText::size() const
{
	return _source ? _source->size() : _pages.front().end;
}

void CPagedText::wrap(qsizetype maxColumns)
{
	if (maxColumns == _maxColumns)
		return;

	_maxColumns = maxColumns;
	_maxLineColumns = 0;
	for (Page& page : _pages)
	{
		page.text.wrap(maxColumns);
		_maxLineColumns = std::max(_maxLineColumns, page.text.maxLineColumns());
	}
}

void CPagedText::dropLines()
{
	_maxColumns = -1;
	_maxLineColumns = 0;
	for (Page& page : _pages)
		page.text.dropLines();
}

std::optional<CPagedText::Page> CPagedText::readPage(int64_t index) const
{
	const int64_t textSize = _source->size();
	const int64_t maxLineBreakDistance = _pageSize / 4;
	// The page's start and end follow from the text past these
	const int64_t nominalStart = index * _pageSize;
	const int64_t nominalEnd = std::min(nominalStart + _pageSize, textSize);

	const int64_t blockEnd = std::min<int64_t>(nominalEnd + maxLineBreakDistance + CTextBlockDecoder::maxCharBytes, textSize); // The first character past nominalEnd can start further on
	const int64_t blockStart = std::max<int64_t>(nominalStart - CTextBlockDecoder::maxCharBytes, 0); // With the character before the page, which can be a line break
	const std::optional<CTextBlock> block = CTextBlock::read(*_source, _decoder, blockStart, blockEnd);
	if (!block)
		return std::nullopt;

	const auto pageStartFrom = [&](int64_t nominal) -> int64_t {
		if (nominal == 0 || nominal == textSize)
			return nominal;

		const int64_t from = block->characterBoundary(nominal);
		const int64_t to = block->characterBoundary(std::min(from + maxLineBreakDistance, textSize));
		if (const qsizetype lineBreak = block->text(from, to).indexOf(u'\n'); lineBreak >= 0)
			return from + _decoder.byteLength(block->bytes(from, to), lineBreak + 1);
		return to == textSize ? to : from; // The text's end ends its last line, too
	};
	const int64_t start = pageStartFrom(nominalStart);
	const int64_t end = pageStartFrom(nominalEnd);
	const bool startsLogicalLine = start == 0 || block->text(start - CTextBlockDecoder::maxCharBytes, start).endsWith(u'\n');
	const QByteArrayView pageBytes = block->bytes(start, end);

	const QString text = block->text(start, end);
	Page page{ .index = index, .start = start, .end = end, .startsLogicalLine = startsLogicalLine, .lineBreaksBefore = {}, .text = CWrappedText{ _columns }, .positions = {} };
	if (text.size() != pageBytes.size()) // Else every character is one byte: none is more than one UTF-16 unit per byte
	{
		page.positions.reserve(static_cast<size_t>(text.size()) + 1);
		qsizetype position = 0;
		for (qsizetype offset = 0; offset < text.size(); ++offset)
		{
			page.positions.push_back(static_cast<uint32_t>(position));
			const bool isPair = text[offset].isHighSurrogate(); // The decoder gives no lone ones
			if (isPair)
			{
				page.positions.push_back(static_cast<uint32_t>(position));
				++offset;
			}
			position += _decoder.byteLength(pageBytes.sliced(position), isPair ? 2 : 1);
		}
		page.positions.push_back(static_cast<uint32_t>(position));
	}

	page.text.setText(text);
	page.text.wrap(_maxColumns);
	return page;
}

bool CPagedText::isLoaded(int64_t position) const
{
	return !_pages.empty() && position >= _pages.front().start && position < _pages.back().end;
}

const CPagedText::Page& CPagedText::pageAt(int64_t position) const
{
	const auto page = std::ranges::find_if(_pages, [position](const Page& candidate) { return position < candidate.end; });
	return page != _pages.end() ? *page : _pages.back();
}

bool CPagedText::loadPageAt(int64_t position)
{
	if (isLoaded(position))
		return true;

	std::optional<Page> page = readPage(position / _pageSize);
	if (page && position < page->start) // It starts past the multiple of the page size
		page = readPage(page->index - 1);
	if (!page)
		return false;

	addPage(std::move(*page));
	return isLoaded(position); // Not if the content has changed since the first read
}

void CPagedText::addPage(Page page)
{
	_maxLineColumns = std::max(_maxLineColumns, page.text.maxLineColumns());
	if (!_pages.empty() && page.index == _pages.front().index - 1)
		_pages.push_front(std::move(page));
	else
	{
		if (!_pages.empty() && page.index != _pages.back().index + 1)
			_pages.clear();
		_pages.push_back(std::move(page));
	}
}

bool CPagedText::load(int64_t position, qsizetype linesBefore, qsizetype linesAfter)
{
	if (!_source)
		return true;
	if (_maxColumns < 0)
		return false;
	const int64_t textSize = size();
	if (textSize == 0)
		return true;

	position = std::clamp<int64_t>(position, 0, textSize - 1);
	if (!loadPageAt(position))
		return false;

	while (lineOfPosition(position) < linesBefore && _pages.front().index > 0)
	{
		std::optional<Page> page = readPage(_pages.front().index - 1);
		if (!page)
			return false;
		addPage(std::move(*page));
	}
	while (lineCount() - lineOfPosition(position) <= linesAfter && _pages.back().index < (textSize - 1) / _pageSize)
	{
		std::optional<Page> page = readPage(_pages.back().index + 1);
		if (!page)
			return false;
		addPage(std::move(*page));
	}
	return true;
}

void CPagedText::unloadFarFrom(int64_t position, qsizetype linesBefore, qsizetype linesAfter)
{
	while (_pages.size() > minLoadedPages)
	{
		const qsizetype line = lineOfPosition(position);
		if (line - _pages.front().text.lineCount() >= linesBefore)
			_pages.pop_front();
		else if (lineCount() - _pages.back().text.lineCount() - line > linesAfter)
			_pages.pop_back();
		else
			break;
	}
}

bool CPagedText::numberLines(const CLineBreakIndex& lineBreaks)
{
	bool numbered = false;
	for (Page& page : _pages)
	{
		if (page.lineBreaksBefore)
			continue;
		page.lineBreaksBefore = lineBreaks.lineBreaksBefore(page.start);
		numbered |= page.lineBreaksBefore.has_value();
	}
	return numbered;
}

qsizetype CPagedText::lineCount() const
{
	qsizetype count = 0;
	for (const Page& page : _pages)
		count += page.text.lineCount();
	return count;
}

CPagedText::Line CPagedText::line(qsizetype line) const
{
	assert_debug_only(line >= 0 && line < lineCount());
	auto page = _pages.begin();
	for (; line >= page->text.lineCount(); ++page)
		line -= page->text.lineCount();
	return Line{ *page, line };
}

int64_t CPagedText::lineStart(qsizetype line) const
{
	const Line lineInPage = this->line(line);
	return lineInPage.positionOf(lineInPage.text().lineStart(lineInPage.index()));
}

int64_t CPagedText::lineEnd(qsizetype line) const
{
	const Line lineInPage = this->line(line);
	return lineInPage.positionOf(lineInPage.text().lineEnd(lineInPage.index()));
}

qsizetype CPagedText::lineOfPosition(int64_t position) const
{
	if (!isLoaded(position))
		return -1;

	qsizetype firstLine = 0;
	for (const Page& page : _pages)
	{
		if (position < page.end)
		{
			const qsizetype line = page.text.lineOfOffset(page.offsetOf(position));
			return line < 0 ? -1 : firstLine + line;
		}
		firstLine += page.text.lineCount();
	}
	return -1;
}

std::optional<int64_t> CPagedText::startOfLastLines(qsizetype count) const
{
	assert_r(_source && _maxColumns > 0 && count > 0);
	for (int64_t index = (size() - 1) / _pageSize; index >= 0 && size() > 0; --index)
	{
		const std::optional<Page> page = readPage(index);
		if (!page)
			return std::nullopt;

		const qsizetype pageLines = page->text.lineCount();
		if (pageLines >= count)
			return page->positionOf(page->text.lineStart(pageLines - count));
		count -= pageLines;
	}
	return 0;
}

int64_t CPagedText::positionAtColumn(qsizetype line, qsizetype column) const
{
	const Line lineInPage = this->line(line);
	return lineInPage.positionOf(lineInPage.text().offsetAtColumn(lineInPage.index(), column));
}

qsizetype CPagedText::columnOfPosition(qsizetype line, int64_t position) const
{
	const Line lineInPage = this->line(line);
	return lineInPage.text().columnOfOffset(lineInPage.index(), pageAt(position).offsetOf(position));
}

std::pair<qsizetype, qsizetype> CPagedText::columnsOfRange(qsizetype line, int64_t rangeStart, int64_t rangeEnd) const
{
	const Line lineInPage = this->line(line);
	const Page& page = pageAt(lineStart(line));
	return lineInPage.text().columnsOfRange(lineInPage.index(), page.offsetOf(rangeStart), page.offsetOf(rangeEnd));
}

int64_t CPagedText::characterStart(int64_t position) const
{
	const Page& page = pageAt(position);
	return page.positionOf(page.offsetOf(position));
}

int64_t CPagedText::nextCharacter(int64_t position) const
{
	const Page& page = pageAt(position);
	const int64_t start = characterStart(position);
	qsizetype offset = page.offsetOf(position) + 1;
	while (offset < page.text.text().size() && page.positionOf(offset) == start)
		++offset;
	const int64_t next = page.positionOf(offset);
	return isLoaded(next) ? next : start;
}

int64_t CPagedText::previousCharacter(int64_t position) const
{
	const int64_t start = characterStart(position);
	return start > _pages.front().start ? characterStart(start - 1) : start;
}

std::pair<int64_t, int64_t> CPagedText::wordAt(int64_t position) const
{
	const Page& page = pageAt(position);
	const QString& text = page.text.text();
	qsizetype first = page.offsetOf(position);
	qsizetype last = first;
	while (first > 0 && text[first - 1].isLetterOrNumber())
		--first;
	while (last + 1 < text.size() && text[last + 1].isLetterOrNumber())
		++last;
	return { page.positionOf(first), page.positionOf(last) };
}

std::optional<QString> CPagedText::textBetween(int64_t from, int64_t to) const
{
	if (!_source)
		return wholeText().text().mid(from, to - from);

	const std::optional<CTextBlock> block = CTextBlock::read(*_source, _decoder, from, to);
	return block ? std::optional{ block->text(from, to) } : std::nullopt;
}
