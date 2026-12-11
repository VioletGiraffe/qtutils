#include "searchinterfaces.h"
#include "clightningfastviewer.h"
#include "theme/colorutils.h"

DISABLE_COMPILER_WARNINGS
#include <QColor>
#include <QCoreApplication>
#include <QEvent>
#include <QList>
#include <QPalette>
#include <QPlainTextEdit>
#include <QPointer>
#include <QRegularExpression>
#include <QScrollBar>
#include <QTextBlock>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTextEdit>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <functional>
#include <span>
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

// A miss on both passes leaves the cursor and the scroll as they were
template <class TextEdit, class Expression>
static FindResult findWrappingAround(TextEdit& view, const Expression& expression, QTextDocument::FindFlags flags)
{
	if (view.find(expression, flags))
		return FindResult::Found;

	const QTextCursor cursor = view.textCursor();
	const int horizontalScroll = view.horizontalScrollBar()->value();
	const int verticalScroll = view.verticalScrollBar()->value();

	view.moveCursor(flags.testFlag(QTextDocument::FindBackward) ? QTextCursor::End : QTextCursor::Start);
	if (view.find(expression, flags))
		return FindResult::FoundAfterWrapAround;

	view.setTextCursor(cursor);
	view.horizontalScrollBar()->setValue(horizontalScroll);
	view.verticalScrollBar()->setValue(verticalScroll);
	return FindResult::NotFound;
}

// The next match of 'pattern' in 'text' at or after 'offset' as {index, length}; index -1 when there is none
static std::pair<int, int> nextMatchIn(const QString& text, const QString& pattern, int offset, Qt::CaseSensitivity cs)
{
	return { static_cast<int>(text.indexOf(pattern, offset, cs)), static_cast<int>(pattern.size()) };
}

// 'pattern' must carry the case sensitivity of the search
static std::pair<int, int> nextMatchIn(const QString& text, const QRegularExpression& pattern, int offset, Qt::CaseSensitivity /*cs*/)
{
	QRegularExpressionMatch match;
	const auto index = static_cast<int>(text.indexOf(pattern, offset, &match));
	return { index, index < 0 ? 0 : static_cast<int>(match.capturedLength()) };
}

// Calls onMatch(position, length) for every non-empty match a forward QTextDocument::find() steps through from 'from', until the deadline.
// Returns where to resume: the document's character count when done.
// Searches as find() does, block by block, but copies each block's text once: find() copies it on every call, once per match on a long line.
template <class Expression, class OnMatch>
static int forEachMatch(const QTextDocument& document, const Expression& pattern, QTextDocument::FindFlags flags, int from, QDeadlineTimer deadline, const OnMatch& onMatch)
{
	const Qt::CaseSensitivity cs = flags.testFlag(QTextDocument::FindCaseSensitively) ? Qt::CaseSensitive : Qt::CaseInsensitive;
	const bool wholeWords = flags.testFlag(QTextDocument::FindWholeWords);

	for (QTextBlock block = document.findBlock(from); block.isValid(); block = block.next())
	{
		QString text = block.text();
		text.replace(QChar::Nbsp, u' ');

		for (int offset = std::max(from - block.position(), 0); offset <= text.size(); )
		{
			const auto [index, length] = nextMatchIn(text, pattern, offset, cs);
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
				return block.position() + offset;
		}

		if (deadline.hasExpired())
			return block.position() + block.length();
	}

	return document.characterCount();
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

template <class TextEdit>
CTextEditSearchInterface<TextEdit>::CTextEditSearchInterface(TextEdit& textEdit) :
	_textEdit{ textEdit },
	_paintObserver{ std::make_unique<ViewportPaintObserver>(*textEdit.viewport(), [this] { updateVisibleHighlights(); }) }
{
	// Edits only: a format change leaves the matches where they are
	QObject::connect(textEdit.document(), &QTextDocument::contentsChange, _paintObserver.get(), [this](int /*position*/, int charsRemoved, int charsAdded) {
		if (charsRemoved != 0 || charsAdded != 0)
			_matchCounting.reset();
	});
}

template <class TextEdit>
CTextEditSearchInterface<TextEdit>::~CTextEditSearchInterface() = default;

template <class TextEdit>
FindResult CTextEditSearchInterface<TextEdit>::find(const QString& pattern, QTextDocument::FindFlags flags)
{
	if (const std::optional<FindResult> result = findCountedMatch(pattern, flags))
		return *result;

	return findWrappingAround(_textEdit, pattern, flags);
}

template <class TextEdit>
FindResult CTextEditSearchInterface<TextEdit>::find(const QRegularExpression& pattern, QTextDocument::FindFlags flags)
{
	if (const std::optional<FindResult> result = findCountedMatch(pattern, flags))
		return *result;

	return findWrappingAround(_textEdit, pattern, flags);
}

template <class TextEdit>
MatchCount CTextEditSearchInterface<TextEdit>::countMatches(const QString& pattern, QTextDocument::FindFlags flags, QDeadlineTimer deadline, bool highlight)
{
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
		_highlighted.reset(); // The highlights shown belong to the previous count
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

		counting.countedUpTo = forEachMatch(document, searchPattern, flags, static_cast<int>(counting.countedUpTo), deadline, [&counting](int position, int length) {
			counting.add(position, length);
		});
	}

	_highlight = highlight;
	if (highlight)
		_textEdit.viewport()->update(); // The paint highlights the new matches in view
	else
		updateVisibleHighlights();

	return matchCountOf(counting);
}

template <class TextEdit>
void CTextEditSearchInterface<TextEdit>::clearHighlights()
{
	_highlight = false;
	updateVisibleHighlights();
}

template <class TextEdit>
std::shared_ptr<const std::vector<MatchRange>> CTextEditSearchInterface<TextEdit>::countedMatches() const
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

	QTextCursor excerpt{ _textEdit.document() };
	excerpt.setPosition(static_cast<int>(from));
	excerpt.setPosition(static_cast<int>(to), QTextCursor::KeepAnchor);
	return MatchDescription{ QCoreApplication::translate("CTextEditSearchInterface", "line %1").arg(block.blockNumber() + 1), excerpt.selectedText(), match.start - from, match.length };
}

template <class TextEdit>
void CTextEditSearchInterface<TextEdit>::selectMatch(MatchRange match)
{
	QTextCursor cursor{ _textEdit.document() };
	cursor.setPosition(static_cast<int>(match.start));
	cursor.setPosition(static_cast<int>(match.start + match.length), QTextCursor::KeepAnchor);
	_textEdit.setTextCursor(cursor);
	_textEdit.ensureCursorVisible();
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

	if (found->first != FindResult::NotFound)
		selectMatch(found->second);
	return found->first;
}

template <class TextEdit>
MatchCount CTextEditSearchInterface<TextEdit>::matchCountOf(const MatchCounting& counting) const
{
	const QTextCursor selection = _textEdit.textCursor();
	return counting.count(_textEdit.document()->characterCount(), selection.hasSelection() ? std::optional<int64_t>{ selection.selectionStart() } : std::nullopt);
}

template <class TextEdit>
void CTextEditSearchInterface<TextEdit>::updateVisibleHighlights()
{
	std::span<const MatchRange> visible;
	if (_highlight && _matchCounting)
	{
		// Corners of the viewport: everything between them is in view, or scrolled off sideways on a line that is
		const QRect viewportRect = _textEdit.viewport()->rect();
		const int firstVisible = _textEdit.cursorForPosition(viewportRect.topLeft()).position();
		const int lastVisible = _textEdit.cursorForPosition(viewportRect.bottomRight()).position();
		visible = matchesOverlapping(*_matchCounting->matches, firstVisible, lastVisible + 1);
	}

	const std::pair<size_t, size_t> highlighted{ visible.empty() ? 0 : static_cast<size_t>(visible.data() - _matchCounting->matches->data()), visible.size() };
	if (highlighted == _highlighted)
		return;

	_highlighted = highlighted;

	QList<QTextEdit::ExtraSelection> selections = selectionsOtherThanHighlights(_textEdit);
	if (!visible.empty())
	{
		const QColor highlightFill = ColorUtils::searchMatchFill(_textEdit.palette(), ColorUtils::SearchMatch::Other);
		const QColor paletteText = _textEdit.palette().color(QPalette::Text);
		QTextCharFormat highlightFormat;
		highlightFormat.setBackground(highlightFill);
		if (const QColor text = ColorUtils::readableTextOn(highlightFill, paletteText); text != paletteText)
			highlightFormat.setForeground(text); // Otherwise the syntax colours stay
		highlightFormat.setProperty(searchHighlightProperty, true);

		for (const MatchRange& match : visible)
		{
			QTextCursor cursor{ _textEdit.document() };
			cursor.setPosition(static_cast<int>(match.start));
			cursor.setPosition(static_cast<int>(match.start + match.length), QTextCursor::KeepAnchor);
			selections.push_back({ cursor, highlightFormat });
		}
	}

	_textEdit.setExtraSelections(selections);
}

template class CTextEditSearchInterface<QPlainTextEdit>;
template class CTextEditSearchInterface<QTextEdit>;

FindResult CLightningFastViewerSearchInterface::find(const QString& pattern, QTextDocument::FindFlags flags)
{
	return _viewer.find(pattern, flags, /*wrapAround=*/true);
}

FindResult CLightningFastViewerSearchInterface::find(const QRegularExpression& pattern, QTextDocument::FindFlags flags)
{
	return _viewer.find(pattern, flags, /*wrapAround=*/true);
}

MatchCount CLightningFastViewerSearchInterface::countMatches(const QString& pattern, QTextDocument::FindFlags flags, QDeadlineTimer deadline, bool highlight)
{
	_viewer.setCountedMatchesHighlighted(highlight);
	return _viewer.countMatches(pattern, flags, deadline);
}

MatchCount CLightningFastViewerSearchInterface::countMatches(const QRegularExpression& pattern, QTextDocument::FindFlags flags, QDeadlineTimer deadline, bool highlight)
{
	_viewer.setCountedMatchesHighlighted(highlight);
	return _viewer.countMatches(pattern, flags, deadline);
}

void CLightningFastViewerSearchInterface::clearHighlights()
{
	_viewer.setCountedMatchesHighlighted(false);
}

std::shared_ptr<const std::vector<MatchRange>> CLightningFastViewerSearchInterface::countedMatches() const
{
	return _viewer.countedMatches();
}

MatchDescription CLightningFastViewerSearchInterface::describeMatch(MatchRange match, int64_t contextLength)
{
	return _viewer.describeMatch(match, contextLength);
}

void CLightningFastViewerSearchInterface::selectMatch(MatchRange match)
{
	_viewer.selectMatch(match);
}
