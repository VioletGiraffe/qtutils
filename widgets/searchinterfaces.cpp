#include "searchinterfaces.h"
#include "cbackgroundtextlayout.h"
#include "clightningfastviewer.h"
#include "cscrollbarmarks.h"
#include "searchmatchstyle.h"

DISABLE_COMPILER_WARNINGS
#include <QAbstractTextDocumentLayout>
#include <QColor>
#include <QCoreApplication>
#include <QEvent>
#include <QFontMetrics>
#include <QList>
#include <QLocale>
#include <QPainter>
#include <QPalette>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPointF>
#include <QRect>
#include <QRectF>
#include <QRegion>
#include <QRegularExpression>
#include <QScrollBar>
#include <QTextBlock>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextEdit>
#include <QTextLayout>
#include <QWidget>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <functional>
#include <type_traits>
#include <utility>

// Calls beforePaint ahead of every paint of the viewport
class ViewportPaintObserver final : public QObject
{
public:
	ViewportPaintObserver(QWidget& viewport, std::function<void ()> beforePaint) : _viewport{ &viewport }, _beforePaint{ std::move(beforePaint) }
	{
		viewport.installEventFilter(this);
	}

	~ViewportPaintObserver() override
	{
		if (_viewport)
			_viewport->removeEventFilter(this);
	}

protected:
	bool eventFilter(QObject* /*watched*/, QEvent* event) override
	{
		if (event->type() == QEvent::Paint)
			_beforePaint();
		return false;
	}

private:
	const QPointer<QWidget> _viewport; // The search interface may outlive the view
	const std::function<void ()> _beforePaint;
};

// Draws the current match over the text edit, which paints its selection over any extra selection.
// A child of the viewport as large as the visible part of the match, so it scrolls with the text.
class CurrentMatchOverlay final : public QWidget
{
public:
	explicit CurrentMatchOverlay(QWidget& viewport) : QWidget{ &viewport }
	{
		setAttribute(Qt::WA_TransparentForMouseEvents);
		hide();
	}

	// match: a selection within one block that is laid out
	// blockStart: the top left of cursorRect() at the start of the block
	void showOver(const QTextCursor& match, QPoint blockStart)
	{
		const QTextBlock block = match.block();
		const QTextLayout& layout = *block.layout();
		const int matchStart = match.selectionStart() - block.position();
		const int matchEnd = match.selectionEnd() - block.position();

		QPointF layoutOrigin{ blockStart };
		if (const QTextLine firstLine = layout.lineAt(0); firstLine.isValid())
			layoutOrigin -= QPointF{ firstLine.cursorToX(0), firstLine.y() };

		const QRect visibleArea = parentWidget()->rect();
		QList<QRect> lineRects;
		QRect bounds;
		for (int i = 0; i < layout.lineCount(); ++i)
		{
			const QTextLine line = layout.lineAt(i);
			if (line.textStart() >= matchEnd || layoutOrigin.y() + line.y() > visibleArea.bottom())
				break;
			if (line.textStart() + line.textLength() <= matchStart || layoutOrigin.y() + line.y() + line.height() < visibleArea.top())
				continue;

			const qreal from = line.cursorToX(std::max(matchStart, line.textStart()));
			const qreal to = line.cursorToX(std::min(matchEnd, line.textStart() + line.textLength()));
			const QRect rect = QRectF{ QPointF{ std::min(from, to), line.y() } + layoutOrigin, QSizeF{ std::abs(to - from), line.height() } }.toRect();
			const QRect framed = rect.adjusted(-SearchMatchStyle::frameOverhang, -SearchMatchStyle::frameOverhang, SearchMatchStyle::frameOverhang, SearchMatchStyle::frameOverhang);
			if (!framed.intersects(visibleArea))
				continue;

			lineRects.push_back(rect);
			bounds |= framed & visibleArea;
		}

		if (lineRects.isEmpty())
		{
			hide();
			return;
		}

		// Called before every paint of the viewport, which an unconditional update() would repeat endlessly
		const bool changed = lineRects != _lineRects || match.selectionStart() != _match.selectionStart() || match.selectionEnd() != _match.selectionEnd();
		_match = match;
		_lineRects = std::move(lineRects);
		_layoutOrigin = layoutOrigin;
		if (geometry() != bounds)
			setGeometry(bounds);
		if (changed)
			update();
		show();
	}

protected:
	void paintEvent(QPaintEvent* /*event*/) override
	{
		const QTextBlock block = _match.block();
		if (!block.isValid() || !_match.hasSelection())
			return;

		const QTextLayout& layout = *block.layout();
		QTextLayout::FormatRange matchFormat;
		matchFormat.start = _match.selectionStart() - block.position();
		matchFormat.length = _match.selectionEnd() - _match.selectionStart();
		matchFormat.format.setBackground(SearchMatchStyle::currentFill);
		matchFormat.format.setForeground(SearchMatchStyle::text);

		QPainter painter{ this };
		painter.translate(-pos());

		QRegion matchRegion;
		for (const QRect& rect : _lineRects)
			matchRegion += rect;
		painter.save();
		painter.setClipRegion(matchRegion);
		layout.draw(&painter, _layoutOrigin - layout.position(), { matchFormat }, matchRegion.boundingRect());
		painter.restore();

		for (const QRect& rect : _lineRects)
			SearchMatchStyle::drawCurrentFrame(painter, rect);
	}

private:
	QTextCursor _match;
	QList<QRect> _lineRects; // The match's visible lines, in the viewport's coordinates
	QPointF _layoutOrigin; // Of the match's block, in the viewport's coordinates
};

// The regex to search for instead of a literal that QTextDocument::find() and QString::indexOf() can miss:
// ignoring case, they don't find characters outside the BMP, such as emoji, in a long line (Qt 6.12)
static std::optional<QRegularExpression> regexForMissedLiteral(const QString& literal, QTextDocument::FindFlags flags)
{
	if (flags.testFlag(QTextDocument::FindCaseSensitively) || std::ranges::none_of(literal, [](QChar ch) { return ch.isSurrogate(); }))
		return std::nullopt;

	QString pattern = QRegularExpression::escape(literal);
	// Left to find(), a match that is not a whole word could make it go on from inside a surrogate pair, where a regex matches nothing
	if (flags.testFlag(QTextDocument::FindWholeWords))
		pattern = QStringLiteral("(?<![\\p{L}\\p{N}])") + pattern + QStringLiteral("(?![\\p{L}\\p{N}])");
	return withCaseSensitivity(QRegularExpression{ pattern }, flags);
}

// The scroll bar steps, lines or pixels, to scroll down for a line at 'y' in the viewport to get its context above
static int scrollStepsToContext(const QPlainTextEdit& view, int y)
{
	return (y - SearchMatchStyle::contextAbove(view.viewport()->height())) / view.fontMetrics().lineSpacing();
}

static int scrollStepsToContext(const QTextEdit& view, int y)
{
	return y - SearchMatchStyle::contextAbove(view.viewport()->height());
}

// The visual line of 'block' holding a position in it; 0 while the block is not laid out.
// QTextLayout::lineForTextPosition() steps through the lines one by one, which is slow in a block of megabytes.
static int lineInBlock(const QTextBlock& block, int positionInBlock)
{
	const QTextLayout& layout = *block.layout();
	int line = 0;
	for (int count = layout.lineCount(); count > 1;)
	{
		const int half = count / 2;
		if (layout.lineAt(line + half).textStart() <= positionInBlock)
		{
			line += half;
			count -= half;
		}
		else
			count = half;
	}
	return line;
}

// How far down the view's content a position is, from 0 to 1
static double placeInContent(const QPlainTextEdit& view, int position)
{
	const QTextBlock block = view.document()->findBlock(position);
	return static_cast<double>(block.firstLineNumber() + lineInBlock(block, position - block.position())) / view.document()->lineCount();
}

static double placeInContent(const QTextEdit& view, int position)
{
	const QTextBlock block = view.document()->findBlock(position);
	const double blockTop = view.document()->documentLayout()->blockBoundingRect(block).top(); // Lays the block out
	const QTextLine line = block.layout()->lineAt(lineInBlock(block, position - block.position()));
	const QScrollBar& scrollBar = *view.verticalScrollBar();
	return (blockTop + (line.isValid() ? line.y() : 0.0)) / (scrollBar.maximum() + scrollBar.pageStep());
}

// QTextEdit lays a document out in timed steps, changing the scroll range with each. placeInContent() finishes the layout up to the position.
template <class TextEdit>
static constexpr std::chrono::milliseconds layoutSettleTime{ std::is_same_v<TextEdit, QTextEdit> ? 100 : 0 };

struct BlockMatch
{
	int index = -1; // -1 when there is no match
	int length = 0;
	bool gaveUp = false; // The regex search failed
};

// The next match of 'pattern' in 'text' at or after 'offset'
static BlockMatch nextMatchIn(const QString& text, const QString& pattern, int offset, Qt::CaseSensitivity cs)
{
	return { .index = static_cast<int>(text.indexOf(pattern, offset, cs)), .length = static_cast<int>(pattern.size()) };
}

// 'pattern' must carry the case sensitivity of the search
static BlockMatch nextMatchIn(const QString& text, const QRegularExpression& pattern, int offset, Qt::CaseSensitivity /*cs*/)
{
	const QRegularExpressionMatch match = pattern.match(text, regexSearchStart(text, offset));
	if (!match.hasMatch())
		return { .gaveUp = !match.isValid() };
	return { .index = static_cast<int>(match.capturedStart()), .length = static_cast<int>(match.capturedLength()) };
}

struct ScanProgress
{
	int resumeAt; // The document's character count when done
	bool gaveUp; // The regex search failed in some block: its matches from some position on are missing
};

// Calls onMatch(position, length) for every non-empty match a forward QTextDocument::find() steps through from 'from', until the deadline.
// After a regex gives up in a block, goes on with the next block.
// Searches as find() does, block by block, but copies each block's text once: find() copies it on every call, once per match on a long line.
template <class Expression, class OnMatch>
static ScanProgress forEachMatch(const QTextDocument& document, const Expression& pattern, QTextDocument::FindFlags flags, int from, QDeadlineTimer deadline, const OnMatch& onMatch)
{
	const Qt::CaseSensitivity cs = flags.testFlag(QTextDocument::FindCaseSensitively) ? Qt::CaseSensitive : Qt::CaseInsensitive;
	const bool wholeWords = flags.testFlag(QTextDocument::FindWholeWords);
	bool gaveUp = false;

	for (QTextBlock block = document.findBlock(from); block.isValid(); block = block.next())
	{
		QString text = block.text();
		text.replace(QChar::Nbsp, u' ');

		for (int offset = std::max(from - block.position(), 0); offset <= text.size(); )
		{
			const auto [index, length, gaveUpHere] = nextMatchIn(text, pattern, offset, cs);
			gaveUp |= gaveUpHere;
			if (index < 0)
				break;

			const int end = index + length;
			// find()'s word test, and its step past a rejected match
			if (wholeWords && ((index != 0 && text.at(index - 1).isLetterOrNumber()) || (end != text.size() && text.at(end).isLetterOrNumber())))
			{
				offset = end + 1;
				continue;
			}

			if (length > 0)
				onMatch(block.position() + index, length);

			offset = length > 0 ? end : index + 1;
			if (deadline.hasExpired())
				return { .resumeAt = block.position() + offset, .gaveUp = gaveUp };
		}

		if (deadline.hasExpired())
			return { .resumeAt = block.position() + block.length(), .gaveUp = gaveUp };
	}

	return { .resumeAt = document.characterCount(), .gaveUp = gaveUp };
}

// The match found from the view's cursor on, else from the far end; a null cursor when there is none
template <class TextEdit, class Expression>
static std::pair<FindResult, QTextCursor> findWrappingAround(const TextEdit& view, const Expression& expression, QTextDocument::FindFlags flags)
{
	const QTextDocument& document = *view.document();
	if (const QTextCursor match = document.find(expression, view.textCursor(), flags); !match.isNull())
		return { FindResult::Found, match };

	QTextCursor farEnd{ view.document() };
	farEnd.movePosition(flags.testFlag(QTextDocument::FindBackward) ? QTextCursor::End : QTextCursor::Start);
	const QTextCursor match = document.find(expression, farEnd, flags);
	if (!match.isNull())
		return { FindResult::FoundAfterWrapAround, match };

	// QTextDocument::find() does not report that a regex gave up, so a regex that is not found is searched for once more
	if constexpr (std::is_same_v<Expression, QRegularExpression>)
	{
		const ScanProgress scanned = forEachMatch(document, withCaseSensitivity(expression, flags), flags, 0, QDeadlineTimer{ QDeadlineTimer::Forever }, [](int /*position*/, int /*length*/) {});
		if (scanned.gaveUp)
			return { FindResult::GaveUp, match };
	}
	return { FindResult::NotFound, match };
}

// QTextDocument::find() finds nothing for an empty string; an empty regex matches only empty strings, which do not count
static bool isEmptyPattern(const QString& pattern)
{
	return pattern.isEmpty();
}

static bool isEmptyPattern(const QRegularExpression& pattern)
{
	return pattern.pattern().isEmpty();
}

// Characters on either side of the match
static constexpr int64_t toolTipContextLength = 40;
static constexpr qsizetype maxToolTipMatchLength = 100;

// Marks this interface's extra selections, telling them from the view's others
static constexpr int searchHighlightProperty = QTextFormat::UserProperty + 1;

// The view's extra selections other than the search highlights, such as a current line highlight
template <class TextEdit>
static QList<QTextEdit::ExtraSelection> selectionsOtherThanHighlights(const TextEdit& view)
{
	QList<QTextEdit::ExtraSelection> selections = view.extraSelections();
	selections.removeIf([](const QTextEdit::ExtraSelection& selection) { return selection.format.hasProperty(searchHighlightProperty); });
	return selections;
}

static QString matchMarkToolTip(CFindBar::SearchInterface& search, const CScrollBarMarks::Mark& mark)
{
	const MatchDescription description = search.describeMatch(mark.firstRange, toolTipContextLength);
	const QString heading = mark.rangeCount > 1
		? QCoreApplication::translate("CFindBar", "%1, the first of %2 matches here").arg(description.location, QLocale{}.toString(static_cast<qulonglong>(mark.rangeCount)))
		: description.location;

	const MatchExcerptParts excerpt = excerptParts(description);
	const QString match = excerpt.match.size() > maxToolTipMatchLength ? excerpt.match.first(maxToolTipMatchLength) + QStringLiteral("...") : excerpt.match;
	return QStringLiteral("<p style=\"white-space: pre\">%1<br>%2<b>%3</b>%4</p>")
		.arg(heading.toHtmlEscaped(), excerpt.before.toHtmlEscaped(), match.toHtmlEscaped(), excerpt.after.toHtmlEscaped());
}

// A click on a match's scroll bar mark goes to the match, and the tooltip shows it
static CScrollBarMarks::Interaction matchMarkInteraction(CFindBar::SearchInterface& search)
{
	return {
		.onClicked = [&search](const CScrollBarMarks::Mark& mark) { search.pickMatch(mark.firstRange); },
		.toolTip = [&search](const CScrollBarMarks::Mark& mark) { return matchMarkToolTip(search, mark); },
	};
}

template <class TextEdit>
CTextEditSearchInterface<TextEdit>::CTextEditSearchInterface(TextEdit& textEdit) :
	_textEdit{ textEdit },
	_currentMatchOverlay{ new CurrentMatchOverlay{ *textEdit.viewport() } },
	_scrollBarMarks{ new CScrollBarMarks{ *textEdit.verticalScrollBar(), [&textEdit](int64_t position) { return placeInContent(textEdit, static_cast<int>(position)); }, SearchMatchStyle::scrollBarMarks, layoutSettleTime<TextEdit> } },
	_paintObserver{ std::make_unique<ViewportPaintObserver>(*textEdit.viewport(), [this] { updateHighlights(); }) }
{
	_scrollBarMarks->setInteraction(matchMarkInteraction(*this));
	if constexpr (std::is_same_v<TextEdit, QPlainTextEdit>)
	{
		_backgroundLayout = new CBackgroundTextLayout{ textEdit, [marks = _scrollBarMarks](bool running) {
			if (marks)
				marks->setLayoutInProgress(running);
		} };
	}

	// Edits only: a format change leaves the matches where they are
	QObject::connect(textEdit.document(), &QTextDocument::contentsChange, _paintObserver.get(), [this](int /*position*/, int charsRemoved, int charsAdded) {
		if (charsRemoved != 0 || charsAdded != 0)
		{
			_matchCounting.reset();
			_currentMatch = QTextCursor{};
			_scrollBarMarks->setMarks(nullptr, std::nullopt); // Not left to the next paint: the old positions may be past the end of the new text
		}
	});

	// Selecting the same text again does not make it the current match
	QObject::connect(&textEdit, &TextEdit::selectionChanged, _paintObserver.get(), [this] {
		if (!isCurrentMatchSelected())
			_currentMatch = QTextCursor{};
	});

	// Not left to the next paint: the overlay would show one frame at its old place
	for (const QScrollBar* const scrollBar : { textEdit.horizontalScrollBar(), textEdit.verticalScrollBar() })
		QObject::connect(scrollBar, &QScrollBar::valueChanged, _paintObserver.get(), [this] { updateCurrentMatchOverlay(); });
}

template <class TextEdit>
CTextEditSearchInterface<TextEdit>::~CTextEditSearchInterface()
{
	if (!_currentMatchOverlay) // The view is gone
		return;

	delete _currentMatchOverlay.data();
	_scrollBarMarks->setInteraction({}); // Restores the scroll bar's cursor
	delete _scrollBarMarks.data();
	delete _backgroundLayout.data();
	_textEdit.setExtraSelections(selectionsOtherThanHighlights(_textEdit));
}

template <class TextEdit>
FindResult CTextEditSearchInterface<TextEdit>::find(const QString& pattern, QTextDocument::FindFlags flags)
{
	if (const std::optional<QRegularExpression> regex = regexForMissedLiteral(pattern, flags))
		return findMatch(*regex, flags);

	return findMatch(pattern, flags);
}

template <class TextEdit>
FindResult CTextEditSearchInterface<TextEdit>::find(const QRegularExpression& pattern, QTextDocument::FindFlags flags)
{
	return findMatch(pattern, flags);
}

template <class TextEdit>
template <class Expression>
FindResult CTextEditSearchInterface<TextEdit>::findMatch(const Expression& pattern, QTextDocument::FindFlags flags)
{
	if (const std::optional<FindResult> result = findCountedMatch(pattern, flags))
		return *result;

	const auto [result, match] = findWrappingAround(_textEdit, pattern, flags);
	if (isFound(result))
		setCurrentMatch(match);
	return result;
}

template <class TextEdit>
MatchCount CTextEditSearchInterface<TextEdit>::countMatches(const QString& pattern, QTextDocument::FindFlags flags, QDeadlineTimer deadline, bool highlight)
{
	if (const std::optional<QRegularExpression> regex = regexForMissedLiteral(pattern, flags))
		return countMatchesOf(*regex, flags, deadline, highlight);

	return countMatchesOf(pattern, flags, deadline, highlight);
}

template <class TextEdit>
MatchCount CTextEditSearchInterface<TextEdit>::countMatches(const QRegularExpression& pattern, QTextDocument::FindFlags flags, QDeadlineTimer deadline, bool highlight)
{
	return countMatchesOf(pattern, flags, deadline, highlight);
}

template <class TextEdit>
template <class Expression>
MatchCount CTextEditSearchInterface<TextEdit>::countMatchesOf(const Expression& pattern, QTextDocument::FindFlags flags, QDeadlineTimer deadline, bool highlight)
{
	flags.setFlag(QTextDocument::FindBackward, false);
	if (!_matchCounting || !_matchCounting->isFor(pattern, flags))
	{
		_matchCounting.emplace(pattern, flags);
		_shownHighlights.reset(); // They belong to the previous count
	}

	MatchCounting& counting = *_matchCounting;
	const QTextDocument& document = *_textEdit.document();
	if (isEmptyPattern(pattern))
		counting.countedUpTo = document.characterCount(); // Matches nothing, as find() does
	else if (counting.countedUpTo < document.characterCount())
	{
		Expression searchPattern = pattern;
		if constexpr (std::is_same_v<Expression, QRegularExpression>)
			searchPattern = withCaseSensitivity(pattern, flags);

		const auto [resumeAt, gaveUp] = forEachMatch(document, searchPattern, flags, static_cast<int>(counting.countedUpTo), deadline, [&counting](int position, int length) {
			counting.add(position, length);
		});
		counting.countedUpTo = resumeAt;
		counting.gaveUp |= gaveUp;
	}

	_highlight = highlight;
	if (highlight)
		_textEdit.viewport()->update(); // The paint highlights the new matches in view
	else
		updateHighlights();

	return matchCountOf(counting);
}

template <class TextEdit>
void CTextEditSearchInterface<TextEdit>::clearHighlights()
{
	_highlight = false;
	_currentMatch = QTextCursor{};
	updateHighlights();
}

template <class TextEdit>
std::shared_ptr<const MatchList> CTextEditSearchInterface<TextEdit>::countedMatches() const
{
	return _matchCounting ? _matchCounting->matches : nullptr;
}

// A match lies within one block: QTextDocument::find() does not match across blocks
template <class TextEdit>
MatchDescription CTextEditSearchInterface<TextEdit>::describeMatch(MatchRange match, int64_t contextLength)
{
	const QTextBlock block = _textEdit.document()->findBlock(static_cast<int>(match.start));
	const int64_t from = std::max<int64_t>(match.start - contextLength, block.position());
	const int64_t to = std::min<int64_t>(match.start + match.length + contextLength, block.position() + block.length() - 1); // Without the block separator

	// Not through a QTextCursor: setting its position lays the block out, which may change the line count and so move the scroll bar's slider and marks
	const QString excerpt = block.text().mid(from - block.position(), to - from);
	return MatchDescription{ QCoreApplication::translate("CTextEditSearchInterface", "line %1").arg(block.blockNumber() + 1), excerpt, match.start - from, match.length };
}

template <class TextEdit>
void CTextEditSearchInterface<TextEdit>::selectMatch(MatchRange match)
{
	QTextCursor cursor{ _textEdit.document() };
	cursor.setPosition(static_cast<int>(match.start));
	cursor.setPosition(static_cast<int>(match.start + match.length), QTextCursor::KeepAnchor);
	setCurrentMatch(cursor);
}

template <class TextEdit>
void CTextEditSearchInterface<TextEdit>::setCurrentMatch(const QTextCursor& match)
{
	QScrollBar& verticalBar = *_textEdit.verticalScrollBar();
	QScrollBar& horizontalBar = *_textEdit.horizontalScrollBar();
	const int previousVertical = verticalBar.value();
	const int previousHorizontal = horizontalBar.value();
	_textEdit.setTextCursor(match);
	_textEdit.ensureCursorVisible(); // The cursor is at the match's end
	if (verticalBar.value() != previousVertical) // The match was out of view, and is at an edge of it now
		verticalBar.setValue(verticalBar.value() + scrollStepsToContext(_textEdit, _textEdit.cursorRect().top()));

	QTextCursor matchStart = match;
	matchStart.setPosition(match.selectionStart());
	const auto [left, right] = std::minmax({ _textEdit.cursorRect(matchStart).left(), _textEdit.cursorRect().left() });
	const int viewWidth = _textEdit.viewport()->width();
	if (horizontalBar.value() != previousHorizontal || left < 0 || right >= viewWidth)
	{
		const int scrollRight = left - std::max(0, viewWidth - (right - left)) / 2;
		horizontalBar.setValue(horizontalBar.value() + (_textEdit.isRightToLeft() ? -scrollRight : scrollRight));
	}

	_currentMatch = match;
	updateHighlights();
}

template <class TextEdit>
bool CTextEditSearchInterface<TextEdit>::isCurrentMatchSelected() const
{
	const QTextCursor selection = _textEdit.textCursor();
	return _currentMatch.hasSelection() && selection.selectionStart() == _currentMatch.selectionStart() && selection.selectionEnd() == _currentMatch.selectionEnd();
}

template <class TextEdit>
std::optional<FindResult> CTextEditSearchInterface<TextEdit>::findCountedMatch(const MatchCounting::Pattern& pattern, QTextDocument::FindFlags flags)
{
	if (!_matchCounting || !_matchCounting->isFor(pattern, flags))
		return std::nullopt;

	// As QTextDocument::find() does: forward from the selection's end, backward from its start
	const bool backward = flags.testFlag(QTextDocument::FindBackward);
	const QTextCursor cursor = _textEdit.textCursor();
	const auto found = _matchCounting->findStored(backward ? cursor.selectionStart() : cursor.selectionEnd(), backward, true, _textEdit.document()->characterCount());
	if (!found)
		return std::nullopt;

	if (isFound(found->first))
		selectMatch(found->second);
	return found->first;
}

template <class TextEdit>
MatchCount CTextEditSearchInterface<TextEdit>::matchCountOf(const MatchCounting& counting) const
{
	const QTextCursor selection = _textEdit.textCursor();
	MatchCount count = counting.count(_textEdit.document()->characterCount(), selection.hasSelection() ? std::optional<int64_t>{ selection.selectionStart() } : std::nullopt);
	// A selection that only starts where a match does is not that match
	if (count.number > 0 && (*counting.matches)[static_cast<size_t>(count.number - 1)].length != selection.selectionEnd() - selection.selectionStart())
		count.number = 0;
	return count;
}

template <class TextEdit>
void CTextEditSearchInterface<TextEdit>::updateHighlights()
{
	updateCurrentMatchOverlay();
	const std::optional<MatchRange> currentMatch = isCurrentMatchSelected() ? std::optional<MatchRange>{ MatchRange{ _currentMatch.selectionStart(), _currentMatch.selectionEnd() - _currentMatch.selectionStart() } } : std::nullopt;
	_scrollBarMarks->setMarks(_highlight && _matchCounting ? _matchCounting->matches : nullptr, currentMatch);
	if (_backgroundLayout)
		_backgroundLayout->setEnabled(currentMatch || (_highlight && _matchCounting && !_matchCounting->matches->empty()));

	ShownHighlights highlights;
	if (_highlight && _matchCounting)
	{
		// Corners of the viewport: everything between them is in view, or scrolled off sideways on a line that is
		const QRect viewportRect = _textEdit.viewport()->rect();
		const int firstVisible = _textEdit.cursorForPosition(viewportRect.topLeft()).position();
		const int lastVisible = _textEdit.cursorForPosition(viewportRect.bottomRight()).position();
		highlights.matches = matchesOverlapping(*_matchCounting->matches, firstVisible, lastVisible + 1);
	}
	if (currentMatch)
	{
		highlights.bandPosition = static_cast<int>(currentMatch->start);
		highlights.bandColor = SearchMatchStyle::currentLineBand(_textEdit.palette().color(QPalette::Base));
	}

	if (highlights == _shownHighlights)
		return;

	_shownHighlights = highlights;

	QList<QTextEdit::ExtraSelection> selections = selectionsOtherThanHighlights(_textEdit);
	if (highlights.bandPosition >= 0)
	{
		QTextEdit::ExtraSelection band;
		band.cursor = QTextCursor{ _textEdit.document() };
		band.cursor.setPosition(highlights.bandPosition);
		band.format.setBackground(highlights.bandColor);
		band.format.setProperty(QTextFormat::FullWidthSelection, true);
		band.format.setProperty(searchHighlightProperty, true);
		selections.push_back(band);
	}

	// After the band, which they paint over
	QTextCharFormat matchFormat;
	matchFormat.setBackground(SearchMatchStyle::otherFill);
	matchFormat.setForeground(SearchMatchStyle::text);
	matchFormat.setProperty(searchHighlightProperty, true);
	for (size_t i = highlights.matches.first; i < highlights.matches.first + highlights.matches.count; ++i)
	{
		const MatchRange& match = (*_matchCounting->matches)[i];
		QTextCursor cursor{ _textEdit.document() };
		cursor.setPosition(static_cast<int>(match.start));
		cursor.setPosition(static_cast<int>(match.start + match.length), QTextCursor::KeepAnchor);
		selections.push_back({ cursor, matchFormat });
	}

	_textEdit.setExtraSelections(selections);
}

template <class TextEdit>
void CTextEditSearchInterface<TextEdit>::updateCurrentMatchOverlay()
{
	if (!isCurrentMatchSelected())
	{
		_currentMatchOverlay->hide();
		return;
	}

	// cursorRect() also lays the block out: a width change leaves it without a layout until the next paint
	_currentMatchOverlay->showOver(_currentMatch, _textEdit.cursorRect(QTextCursor{ _currentMatch.block() }).topLeft());
}

template class CTextEditSearchInterface<QPlainTextEdit>;
template class CTextEditSearchInterface<QTextEdit>;

CLightningFastViewerSearchInterface::CLightningFastViewerSearchInterface(CLightningFastViewerWidget& viewer) : _viewer{ &viewer }
{
	viewer.setMatchMarkInteraction(matchMarkInteraction(*this));
}

CLightningFastViewerSearchInterface::~CLightningFastViewerSearchInterface()
{
	if (!_viewer)
		return;

	_viewer->setMatchMarkInteraction({});
	_viewer->setOnBackgroundSearchAdvanced({});
}

FindResult CLightningFastViewerSearchInterface::find(const QString& pattern, QTextDocument::FindFlags flags)
{
	return _viewer->find(pattern, flags, /*wrapAround=*/true);
}

FindResult CLightningFastViewerSearchInterface::find(const QRegularExpression& pattern, QTextDocument::FindFlags flags)
{
	return _viewer->find(pattern, flags, /*wrapAround=*/true);
}

MatchCount CLightningFastViewerSearchInterface::countMatches(const QString& pattern, QTextDocument::FindFlags flags, QDeadlineTimer deadline, bool highlight)
{
	_viewer->setCountedMatchesHighlighted(highlight);
	return _viewer->countMatches(pattern, flags, deadline);
}

MatchCount CLightningFastViewerSearchInterface::countMatches(const QRegularExpression& pattern, QTextDocument::FindFlags flags, QDeadlineTimer deadline, bool highlight)
{
	_viewer->setCountedMatchesHighlighted(highlight);
	return _viewer->countMatches(pattern, flags, deadline);
}

void CLightningFastViewerSearchInterface::clearHighlights()
{
	_viewer->clearMatchMarks();
}

std::shared_ptr<const MatchList> CLightningFastViewerSearchInterface::countedMatches() const
{
	return _viewer->countedMatches();
}

MatchDescription CLightningFastViewerSearchInterface::describeMatch(MatchRange match, int64_t contextLength)
{
	return _viewer->describeMatch(match, contextLength);
}

void CLightningFastViewerSearchInterface::selectMatch(MatchRange match)
{
	_viewer->selectMatch(match);
}

bool CLightningFastViewerSearchInterface::searchesInBackground() const
{
	return _viewer->searchesInBackground();
}

FindResult CLightningFastViewerSearchInterface::continueFind()
{
	return _viewer->continueFind();
}

double CLightningFastViewerSearchInterface::findProgress() const
{
	return _viewer->findProgress();
}

void CLightningFastViewerSearchInterface::stopFind()
{
	_viewer->stopFind();
}

void CLightningFastViewerSearchInterface::setOnBackgroundSearchAdvanced(std::function<void ()> onAdvanced)
{
	_viewer->setOnBackgroundSearchAdvanced(std::move(onAdvanced));
}
