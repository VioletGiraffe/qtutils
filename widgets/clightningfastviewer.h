#pragma once

#include "ccharactercolumns.h"
#include "clightningfastviewer_glyphs.h"
#include "cpagedtext.h"
#include "cscrollbarmarks.h"
#include "findresult.h"
#include "text/ctextblockdecoder.h"
#include "text/ctextmatcher.h"

DISABLE_COMPILER_WARNINGS
#include <QAbstractScrollArea>
#include <QBrush>
#include <QByteArray>
#include <QByteArrayView>
#include <QDeadlineTimer>
#include <QFont>
#include <QFontMetrics>
#include <QRegularExpression>
#include <QTextDocument>
RESTORE_COMPILER_WARNINGS

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <utility>

class CBackgroundTextSearch;
class CByteSource;
class CFadingNotice;
class QMenu;
class QPalette;

// Read-only text and hex viewer for content too large to lay out as a document: it indexes visual lines
// instead, so open time and memory follow the line count rather than the file size.
//   setText enters text mode, setData enters hex mode. Hex mode reads only the bytes it shows, copies or searches, so the content can be of any size.
//   Beyond the API below: a wrap-aware line number column, keyboard navigation, clipboard, context menu.
//   Both find() overloads honour FindBackward, FindWholeWords and FindCaseSensitively, and wrap around at either end on request.
//   No syntax highlighting and no rich text: those need a QTextEdit, which must lay the document out.
class CLightningFastViewerWidget final : public QAbstractScrollArea
{
public:
	explicit CLightningFastViewerWidget(QWidget* parent = nullptr);
	~CLightningFastViewerWidget() override;

	// The font this widget sets on itself from its parent's font, exposed so sibling views can match it. A font set by the caller afterwards still wins.
	// Sized so that its 'M' is as tall as the reference's; attributes the chosen family leaves unset come from 'reference'.
	[[nodiscard]] static QFont preferredFixedFont(const QFont& reference);

	void setData(const QByteArray& bytes);
	// Released by the next setData() or setText(), or with the widget; each waits for a read by a search in progress
	void setData(std::shared_ptr<const CByteSource> bytes);
	void setText(const QString& text);
	// Shows a text of any size that is read as it is shown, copied or searched, as setData() does it. The vertical scroll bar then follows the bytes instead of the lines.
	// The lines are counted in the background to number them: those of the first 'eagerlyCountedSize' bytes at once, and after that as far as the text was in view.
	// A complete count of matches counts them all. Where they are not counted yet, the line number column is empty.
	// Without word wrap, a view of lines of tens of KB takes many pages, which are read at once: about 70, or 20 MB, for a large text on a single line.
	void setText(std::shared_ptr<const CByteSource> bytes, const CTextBlockDecoder& decoder, int64_t eagerlyCountedSize);
	void setWordWrap(bool enabled);
	void setTabWidth(int columns);

	// Hex mode and a text given as a CByteSource are searched in the background:
	//   find() returns Searching, unless a complete count of the pattern holds the answer; continueFind() then has the result once it is there.
	//   countMatches() ignores its deadline and returns at once with what was counted by then. It doesn't go on while a find is in progress.
	[[nodiscard]] bool searchesInBackground() const;
	// The result of the find in progress, which ends with it, or Searching. Requires that find() returned Searching, and no stopFind() since.
	FindResult continueFind();
	// The part of the content searched, from 0 to 1
	[[nodiscard]] double findProgress() const;
	void stopFind();
	// onAdvanced: called from the event loop each time continueFind() or countMatches() has more to return than before. Also after a search was stopped or dropped, and while lines are counted.
	void setOnBackgroundSearchAdvanced(std::function<void ()> onAdvanced);

	// A match becomes the current match: highlighted apart from the selection, with the cursor at its start.
	// NotFound leaves the view as it was. wrapAround: a miss continues from the far end.
	// With a complete count of the pattern stored, steps through the counted matches only: an overlapping match is skipped backward too.
	FindResult find(const QString& exp, QTextDocument::FindFlags options = {}, bool wrapAround = false);
	FindResult find(const QRegularExpression& exp, QTextDocument::FindFlags options = {}, bool wrapAround = false);
	// Counts the matches a forward find() steps through from the start, numbering the current one; ignores FindBackward.
	// Stops at 'deadline'; a later call for the same pattern and options resumes where it stopped, until the content changes.
	[[nodiscard]] MatchCount countMatches(const QString& exp, QTextDocument::FindFlags options, QDeadlineTimer deadline);
	[[nodiscard]] MatchCount countMatches(const QRegularExpression& exp, QTextDocument::FindFlags options, QDeadlineTimer deadline);
	// The matches the last count stored, in order; null before any count
	[[nodiscard]] std::shared_ptr<const MatchList> countedMatches() const;
	// Tests lower it from maxStoredMatches; a count started before the call keeps the previous cap
	void setMaxStoredMatches(size_t maxMatches);
	// The location is the line number, or the offset in hex mode and where the lines are not counted yet. A text mode excerpt stays within the match's line.
	[[nodiscard]] MatchDescription describeMatch(MatchRange match, qsizetype contextLength) const;
	// Makes 'match' the current match, as find() stopping at it does
	void selectMatch(MatchRange match);
	// Paints the matches counted so far, besides the current one, and marks them over the vertical scroll bar
	void setCountedMatchesHighlighted(bool highlighted);
	// Stops painting the counted matches and the current one, which the next find() still continues from
	void clearMatchMarks();
	// What the marks over the vertical scroll bar do; they ignore the mouse until set
	void setMatchMarkInteraction(CScrollBarMarks::Interaction interaction);
	void moveToStart();
	void moveToEnd();
	// Where the first line in view starts: a character in a text held whole, otherwise a byte
	[[nodiscard]] int64_t topPosition() const;
	// Scrolls the line at the position to the top, or as near to it as the end of the content allows. Without effect before the first resize.
	void scrollToPosition(int64_t position);

	// The menu a right-click shows: copying the selection, selecting all. The caller owns it.
	[[nodiscard]] QMenu* createStandardContextMenu();

protected:
	void paintEvent(QPaintEvent*) override;
	void resizeEvent(QResizeEvent* event) override;
	void mousePressEvent(QMouseEvent* event) override;
	void mouseMoveEvent(QMouseEvent* event) override;
	void mouseReleaseEvent(QMouseEvent* event) override;
	void mouseDoubleClickEvent(QMouseEvent* event) override;
	void keyPressEvent(QKeyEvent* event) override;
	void timerEvent(QTimerEvent* event) override;
	bool event(QEvent* event) override;
	void contextMenuEvent(QContextMenuEvent* event) override;
	void wheelEvent(QWheelEvent* event) override;
	void scrollContentsBy(int dx, int dy) override;

private:
	enum class Mode { Hex, Text };
	enum class Region { Offset, Hex, Ascii, None };

	// Both ends are positions of _text in text mode and byte indices in hex mode. Without an anchor there is no selection, only a cursor.
	struct Selection
	{
		qsizetype cursor = -1; // Moving end, and the cell the cursor block paints on; -1 until placed
		qsizetype anchor = -1; // Fixed end; -1 when nothing is selected
		qsizetype desiredColumn = -1; // Display column vertical movement returns to; every other cursor change drops it
		Region region = Region::None;

		[[nodiscard]] bool hasCursor() const { return cursor >= 0; }
		[[nodiscard]] bool hasSelection() const { return anchor >= 0; }

		// The three below are only meaningful while hasSelection()
		[[nodiscard]] qsizetype first() const { return qMin(anchor, cursor); }
		[[nodiscard]] qsizetype last() const { return qMax(anchor, cursor); } // Inclusive
		[[nodiscard]] qsizetype count() const { return last() - first() + 1; }

		// keepColumn defaults to dropping the sticky column: only a caller that moved the cursor vertically passes one on
		void placeCursor(qsizetype offset, qsizetype keepColumn = -1) { cursor = offset; anchor = -1; desiredColumn = keepColumn; }

		void extendTo(qsizetype offset, qsizetype keepColumn = -1)
		{
			if (!hasSelection())
				anchor = cursor >= 0 ? cursor : 0; // Extending from an unplaced cursor starts at the beginning
			cursor = offset;
			desiredColumn = keepColumn;
		}

		// A zero length places the cursor without selecting
		void selectRange(qsizetype from, qsizetype length, Region inRegion)
		{
			region = inRegion;
			anchor = length > 0 ? from : -1;
			cursor = length > 0 ? from + length - 1 : from;
			desiredColumn = -1;
		}
	};

	// Common methods
	// Of a paged text, the ones loaded. A line of it is only valid until more text is loaded or the view scrolls: see CPagedText.
	[[nodiscard]] qsizetype totalLines() const;
	[[nodiscard]] int visibleLines() const;
	// Outside the lines of a paged text if the top of the view is not loaded
	[[nodiscard]] qsizetype firstVisibleLine() const;
	// As near as the scroll bar's range and steps allow
	void scrollToFirstLine(qsizetype line);
	void scrollByLines(int lines);
	// Viewport x of content column 0. The line label column keeps its place while the content scrolls under it.
	[[nodiscard]] int contentOriginX() const;
	// Viewport width left for content once the line label column has taken its share. Zero where the column fills the viewport.
	[[nodiscard]] int visibleContentWidth() const;
	void updateLayoutAndScrollBars();
	void updateScrollBarByLines();
	void updateHorizontalScrollBar();
	// The visual line; negative when a text line index is not built or does not cover the offset
	[[nodiscard]] qsizetype lineOfOffset(qsizetype offset) const;
	void ensureVisible(qsizetype offset);
	// Shows as much of the match's first line as fits, with some context when it was out of view
	void scrollToMatch(MatchRange match);
	// Renders the selected bytes as the given column shows them. Text mode has only its own text, so it ignores the format.
	// Shows a notice instead when the selection is too large or cannot be read.
	void copySelection(Region format);
	void selectAll();
	void showNotice(const QString& message);
	[[nodiscard]] bool isSelected(qsizetype offset) const;
	enum class Highlight { None, OtherMatch, CurrentMatch, Selection };
	// The strongest highlight on a cell: the current match, then the selection or the cursor block, then the other counted matches
	[[nodiscard]] Highlight highlightAt(qsizetype offset) const;

	// Fill and text colours of highlighted cells, resolved once per paint for either mode
	struct HighlightColors
	{
		QBrush selectionFill;
		QColor selectionText;
		QBrush currentMatchFill;
		QBrush otherMatchFill;

		// Both require a highlighted cell
		[[nodiscard]] const QBrush& fill(Highlight highlight) const;
		[[nodiscard]] const QColor& text(Highlight highlight) const;
	};
	[[nodiscard]] static HighlightColors highlightColors(const QPalette& palette);

	void extendSelectionToDragPos();
	void autoScroll();
	void stopAutoScroll();
	void endDrag();
	void updateCursorShape(const QPoint& pos);
	void moveCursorTo(qsizetype offset);
	// The last byte, or the start of the last character
	[[nodiscard]] qsizetype lastCellOffset();
	void updateFontMetrics();
	// Around the match's part of every line in [firstLine, lastLine), in both columns in hex mode
	void drawCurrentMatchFrame(QPainter& painter, MatchRange match, qsizetype firstLine, qsizetype lastLine);
	// Offsets in hex mode, line numbers in text mode. Painted last: the band covers the content scrolled under it.
	void drawLineLabelColumn(QPainter& painter, qsizetype firstLine, qsizetype lastLine);
	void contentChanged();

	// The match find() stopped at, while the cursor stays unselected at its start
	[[nodiscard]] std::optional<MatchRange> currentMatch() const;
	// currentMatch(), unless its mark is cleared
	[[nodiscard]] std::optional<MatchRange> markedMatch() const;
	void setCurrentMatch(qsizetype start, qsizetype length);
	[[nodiscard]] qsizetype searchStartOffset(bool backward, qsizetype haystackSize) const;
	// Calls onBackgroundStepFinished() from the event loop after each step
	[[nodiscard]] std::function<void ()> backgroundStepNotifier();
	void onBackgroundStepFinished();
	FindResult startBackgroundFind(const MatchCounting::Pattern& pattern, QTextDocument::FindFlags options, bool wrapAround);
	MatchCount continueBackgroundCount(MatchCounting& counting);
	// Repaints if the count has stored more matches than storedBefore and they are highlighted
	void updateIfMoreMatchesShown(const MatchCounting& counting, size_t storedBefore);

	// Characters in a text held whole, otherwise bytes
	[[nodiscard]] qsizetype contentSize() const;
	// Makes the match that searchFrom() finds from the cursor the current one; see matchWithWrapAround()
	template <typename SearchFrom>
	FindResult goToNearestMatch(SearchFrom searchFrom, bool backward, bool wrapAround);
	// Starts the count over unless it belongs to this pattern and these options
	MatchCounting& matchCountingFor(MatchCounting::Pattern pattern, QTextDocument::FindFlags options);
	// scanFrom(offset, onMatch) counts on until its deadline and returns the offset it stopped at
	template <typename ScanFrom>
	[[nodiscard]] MatchCount continueMatchCount(MatchCounting& counting, ScanFrom scanFrom);
	// The count so far, numbering the current match
	[[nodiscard]] MatchCount matchCountOf(const MatchCounting& counting) const;
	// find() over the stored matches; nullopt unless a complete count of this pattern stored every match
	std::optional<FindResult> findCountedMatch(const MatchCounting::Pattern& pattern, QTextDocument::FindFlags options, bool wrapAround);

	// Hex mode methods
	void calculateHexLayout();
	// nullopt when the bytes cannot be read. Keeps the last result, a failure too: an unreachable file would delay every paint.
	[[nodiscard]] const std::optional<QByteArray>& bytesToShow(qsizetype offset, qsizetype count);

	// Resolved once per paint, not per line
	struct HexColors
	{
		// Byte classes carry their own colours: QPalette has no categorical colour set to borrow, and the hues have to hold up on either background.
		QColor null;
		QColor whitespace;
		QColor printable;
		QColor control;
		QColor nonAscii;
		QColor filler;

		QColor separator; // The bar between the hex and ASCII columns
		HighlightColors highlights;

		[[nodiscard]] const QColor& forByte(uint8_t byte) const;
	};
	[[nodiscard]] static HexColors hexColors(const QPalette& palette);

	// Content coordinates: the hex column opens at 0, the line label column is not part of them
	struct LineLayout {
		int asciiStart = 0;
		int totalWidth = 0;
	};
	[[nodiscard]] LineLayout calculateHexLineLayout(int bytesPerLine) const;
	// Content x of the byte's first digit in the hex column
	[[nodiscard]] int hexColumnX(qsizetype byteInLine) const;
	// bytes: the content from 'offset' on, at least the whole line unless the content ends in it
	void drawHexLine(QPainter& painter, const HexColors& colors, QByteArrayView bytes, qsizetype offset, int y);
	[[nodiscard]] Region regionAtPos(const QPoint& pos) const;
	// The column a click at pos selects in. Differs from regionAtPos only over the line label column, which selects in the hex column.
	[[nodiscard]] Region selectionRegionAtPos(const QPoint& pos) const;
	// Byte at pos read within the given column, so a drag stays in the column it started in. An x outside that column clamps to the line's first or last byte.
	[[nodiscard]] qsizetype hexPosToOffset(const QPoint& pos, Region region) const;

	// Text mode methods
	struct TextColors
	{
		QColor text;
		HighlightColors highlights;
	};
	[[nodiscard]] static TextColors textColors(const QPalette& palette);

	void drawTextLine(QPainter& painter, const TextColors& colors, qsizetype lineIndex, int y);
	[[nodiscard]] qsizetype textPosToOffset(const QPoint& pos) const;

	// Offset lineDelta lines away from the one holding fromOffset, at 'column'. Derives 'column' from fromOffset when it is negative on entry.
	[[nodiscard]] qsizetype offsetLinesAway(qsizetype fromOffset, qsizetype lineDelta, qsizetype& column) const;

	void rebuildLineIndexIfNeeded();
	// Wide enough for every line number of the text. Of a paged text, it grows if there turn out to be many more lines than estimated.
	[[nodiscard]] int lineNumberColumnWidth() const;

	// Paged text methods. Between events, the text in view is loaded, unless it cannot be read.
	// Every function that loads another part ends with the text in view loaded: it either scrolls there or calls loadVisibleText().
	void updatePagedScrollBar();
	void onScrollBarAction(int action);
	[[nodiscard]] int scrollBarValueOf(int64_t topPosition) const;
	void setTopPosition(int64_t position);
	void loadVisibleText();
	// Starts counting the lines on, if the thread has nothing else to do, and numbers the loaded ones that are counted.
	// retryAfterFailure: also if the content could not be read the last time. Never set after a step, or an unreadable place would be read without end.
	void continueLineCount(bool retryAfterFailure);
	// Loads the line at the position and this many on either side of it. False if they cannot be read, or there are none yet. Always true for a text held whole.
	[[nodiscard]] bool loadTextAround(int64_t position, int lines);

private:
	Mode _mode = Mode::Hex;

	// Hex mode data
	std::shared_ptr<const CByteSource> _bytes; // Null in text mode and before any content is set
	struct ShownBytes
	{
		qsizetype offset = -1;
		qsizetype count = 0;
		std::optional<QByteArray> bytes;
	};
	ShownBytes _shownBytes; // See bytesToShow()
	qsizetype _bytesPerLine = 16;

	// Text mode data
	CCharacterColumns _characterColumns;
	CPagedText _text; // Empty in hex mode
	bool _wordWrap = true;

	// Paged text data
	int64_t _topPosition = 0; // In the first line in view
	int64_t _lastTopPosition = 0; // The first line in view when scrolled to the end
	int64_t _bytesPerScrollStep = 1;
	bool _visibleTextLoaded = false;
	bool _settingScrollRange = false; // The scroll bar's value is not the user's
	int64_t _lineCountTarget = 0; // The lines are to be counted up to this position
	int64_t _estimatedLineCount = 0;
	std::pair<int64_t, int64_t> _loadedRange; // The start and end of the text loaded for the last view that could be read
	int _wheelDelta = 0; // The part of a line that the wheel was turned

	// Common display data
	int _lineHeight = 0;
	int _charWidth = 0;
	qsizetype _linesPerScrollStep = 1; // More than one where the vertical scroll bar could not count the lines
	int _lineLabelColumnWidth = 0; // The band alone, both modes, in viewport coordinates: the content starts a margin further right
	QString _paintScratch; // Reused by both painters: QPainter::drawText has no QStringView overload. Emptied with resize(0), which keeps the buffer.

	GlyphSubstitution::Table _glyphs; // Rebuilt on every font change
	QFontMetrics _fontMetrics;
	QFont _paintFont; // font() with letter spacing that makes every character exactly _charWidth wide
	Selection _selection;
	std::unique_ptr<CBackgroundTextSearch> _backgroundSearch; // Of _bytes or a paged text; null for a text held whole and before any content is set. Its thread posts events to this widget.
	std::function<void ()> _onBackgroundSearchAdvanced;
	std::optional<MatchCounting> _matchCounting; // Of the last pattern countMatches() was given, until the content changes
	std::optional<MatchRange> _currentMatch; // The last find() result; currentMatch() drops it once the cursor moves off
	bool _currentMatchMarked = false;
	size_t _maxStoredMatches = maxStoredMatches;
	bool _highlightCountedMatches = false;
	CFadingNotice* _notice = nullptr; // A child, created by the first showNotice()
	CScrollBarMarks* _scrollBarMarks = nullptr; // A child of the vertical scroll bar
	QPoint _dragPos;          // Last position of a drag in progress, in viewport coordinates
	int _autoScrollTimer = 0; // startTimer id while a drag is past a viewport edge; 0 otherwise
	bool _dragging = false;   // Set only by a press that landed on content, so a drag cannot resume an older selection
	bool _geometrySettled = false; // The line index needs the real viewport width, which only exists after the first resize

	// Hex layout positions
	int _asciiStart = 0;
	int _nDigits = 0; // Digits in the largest offset, which is what sizes the label column
};
