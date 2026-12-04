#include "searchinterfaces.h"
#include "clightningfastviewer.h"
#include "theme/colorutils.h"

DISABLE_COMPILER_WARNINGS
#include <QColor>
#include <QCoreApplication>
#include <QList>
#include <QPalette>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QScrollBar>
#include <QTextBlock>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTextEdit>
RESTORE_COMPILER_WARNINGS

#include <algorithm>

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

// Calls onMatch for every non-empty match a forward find steps through, until the deadline; true when it reached the end.
// Searches the document, not the view: the view's cursor and scroll stay as they are.
template <class TextEdit, class Expression, class OnMatch>
static bool forEachMatch(TextEdit& view, const Expression& expression, QTextDocument::FindFlags flags, QDeadlineTimer deadline, const OnMatch& onMatch)
{
	flags.setFlag(QTextDocument::FindBackward, false);
	for (int from = 0;;)
	{
		const QTextCursor match = view.document()->find(expression, from, flags);
		if (match.isNull())
			return true;

		if (match.hasSelection())
			onMatch(match);

		from = match.selectionEnd() + (match.hasSelection() ? 0 : 1); // An empty regex match is found again where it ends
		if (deadline.hasExpired())
			return false;
	}
}

// Marks the highlights of countMatchesIn(): any user property, since it is compared only among one view's extra selections
static constexpr int searchHighlightProperty = QTextFormat::UserProperty + 1;

// The view's extra selections other than the search highlights, such as a current line highlight
template <class TextEdit>
static QList<QTextEdit::ExtraSelection> selectionsOtherThanHighlights(const TextEdit& view)
{
	QList<QTextEdit::ExtraSelection> selections = view.extraSelections();
	selections.removeIf([](const QTextEdit::ExtraSelection& selection) { return selection.format.hasProperty(searchHighlightProperty); });
	return selections;
}

template <class TextEdit, class Expression>
static MatchCount countMatchesIn(TextEdit& view, const Expression& expression, QTextDocument::FindFlags flags, QDeadlineTimer deadline, bool highlight)
{
	static constexpr qsizetype maxHighlightedMatches = 10'000; // QPlainTextEdit walks every extra selection for each block it paints

	const QTextCursor selection = view.textCursor();

	const QColor highlightFill = ColorUtils::searchMatchFill(view.palette(), ColorUtils::SearchMatch::Other);
	const QColor paletteText = view.palette().color(QPalette::Text);
	QTextCharFormat highlightFormat;
	highlightFormat.setBackground(highlightFill);
	if (const QColor text = ColorUtils::readableTextOn(highlightFill, paletteText); text != paletteText)
		highlightFormat.setForeground(text); // Otherwise the syntax colours stay
	highlightFormat.setProperty(searchHighlightProperty, true);
	QList<QTextEdit::ExtraSelection> highlights;

	MatchCount count;
	count.complete = forEachMatch(view, expression, flags, deadline, [&](const QTextCursor& match) {
		++count.total;
		if (selection.hasSelection() && match.selectionStart() == selection.selectionStart())
			count.number = count.total;
		if (highlight && highlights.size() < maxHighlightedMatches)
			highlights.push_back({ match, highlightFormat });
	});

	view.setExtraSelections(selectionsOtherThanHighlights(view) + highlights);
	return count;
}

template <class TextEdit, class Expression>
static MatchList listMatchesIn(TextEdit& view, const Expression& expression, QTextDocument::FindFlags flags, QDeadlineTimer deadline)
{
	MatchList list;
	list.complete = forEachMatch(view, expression, flags, deadline, [&list](const QTextCursor& match) {
		list.matches.push_back({ match.selectionStart(), match.selectionEnd() - match.selectionStart() });
	});
	return list;
}

template <class TextEdit>
FindResult CTextEditSearchInterface<TextEdit>::find(const QString& pattern, QTextDocument::FindFlags flags)
{
	return findWrappingAround(_textEdit, pattern, flags);
}

template <class TextEdit>
FindResult CTextEditSearchInterface<TextEdit>::find(const QRegularExpression& pattern, QTextDocument::FindFlags flags)
{
	return findWrappingAround(_textEdit, pattern, flags);
}

template <class TextEdit>
MatchCount CTextEditSearchInterface<TextEdit>::countMatches(const QString& pattern, QTextDocument::FindFlags flags, QDeadlineTimer deadline, bool highlight)
{
	return countMatchesIn(_textEdit, pattern, flags, deadline, highlight);
}

template <class TextEdit>
MatchCount CTextEditSearchInterface<TextEdit>::countMatches(const QRegularExpression& pattern, QTextDocument::FindFlags flags, QDeadlineTimer deadline, bool highlight)
{
	return countMatchesIn(_textEdit, pattern, flags, deadline, highlight);
}

template <class TextEdit>
void CTextEditSearchInterface<TextEdit>::clearHighlights()
{
	_textEdit.setExtraSelections(selectionsOtherThanHighlights(_textEdit));
}

template <class TextEdit>
MatchList CTextEditSearchInterface<TextEdit>::listMatches(const QString& pattern, QTextDocument::FindFlags flags, QDeadlineTimer deadline)
{
	return listMatchesIn(_textEdit, pattern, flags, deadline);
}

template <class TextEdit>
MatchList CTextEditSearchInterface<TextEdit>::listMatches(const QRegularExpression& pattern, QTextDocument::FindFlags flags, QDeadlineTimer deadline)
{
	return listMatchesIn(_textEdit, pattern, flags, deadline);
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

MatchList CLightningFastViewerSearchInterface::listMatches(const QString& pattern, QTextDocument::FindFlags flags, QDeadlineTimer deadline)
{
	return _viewer.listMatches(pattern, flags, deadline);
}

MatchList CLightningFastViewerSearchInterface::listMatches(const QRegularExpression& pattern, QTextDocument::FindFlags flags, QDeadlineTimer deadline)
{
	return _viewer.listMatches(pattern, flags, deadline);
}

MatchDescription CLightningFastViewerSearchInterface::describeMatch(MatchRange match, int64_t contextLength)
{
	return _viewer.describeMatch(match, contextLength);
}

void CLightningFastViewerSearchInterface::selectMatch(MatchRange match)
{
	_viewer.selectMatch(match);
}
