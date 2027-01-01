#pragma once

#include "cfindbar.h"

DISABLE_COMPILER_WARNINGS
#include <QColor>
#include <QPointer>
#include <QTextCursor>
RESTORE_COMPILER_WARNINGS

#include <functional>
#include <memory>
#include <optional>

class CBackgroundTextLayout;
class CLightningFastViewerWidget;
class CScrollBarMarks;
class CurrentMatchOverlay;
class QPlainTextEdit;
class QTextEdit;
class ViewportPaintObserver;

// CFindBar::SearchInterface over a QTextEdit or a QPlainTextEdit
// The current match is the selection. While marked, its line has a band, and an overlay draws the match itself.
// Marks over the vertical scroll bar show where the current match and the highlighted ones are. While there are any, a QPlainTextEdit's text is laid out in the background.
// Highlights the counted matches in view and the band as extra selections, replacing only its own: the widget may hold others, such as a current line highlight.
// The count is kept until the document's text changes.
template <class TextEdit>
class CTextEditSearchInterface final : public CFindBar::SearchInterface
{
public:
	explicit CTextEditSearchInterface(TextEdit& textEdit);
	~CTextEditSearchInterface() override;

	FindResult find(const QString& pattern, QTextDocument::FindFlags flags) override;
	FindResult find(const QRegularExpression& pattern, QTextDocument::FindFlags flags) override;
	MatchCount countMatches(const QString& pattern, QTextDocument::FindFlags flags, QDeadlineTimer deadline, bool highlight) override;
	MatchCount countMatches(const QRegularExpression& pattern, QTextDocument::FindFlags flags, QDeadlineTimer deadline, bool highlight) override;
	void clearHighlights() override;
	std::shared_ptr<const MatchList> countedMatches() const override;
	MatchDescription describeMatch(MatchRange match, int64_t contextLength) override;
	void selectMatch(MatchRange match) override;

private:
	// The extra selections shown, which are set again only when these change: setting them repaints
	struct ShownHighlights
	{
		MatchIndexRange matches;
		int bandPosition = -1; // In the line of the current match; -1 without one
		QColor bandColor;

		[[nodiscard]] bool operator==(const ShownHighlights&) const = default;
	};

	template <class Expression>
	FindResult findMatch(const Expression& pattern, QTextDocument::FindFlags flags);
	template <class Expression>
	MatchCount countMatchesOf(const Expression& pattern, QTextDocument::FindFlags flags, QDeadlineTimer deadline, bool highlight);
	// find() over the stored matches; nullopt unless a complete count of this pattern stored every match
	std::optional<FindResult> findCountedMatch(const MatchCounting::Pattern& pattern, QTextDocument::FindFlags flags);
	// The count so far, numbering the selected match
	[[nodiscard]] MatchCount matchCountOf(const MatchCounting& counting) const;
	// Selects and marks the match and scrolls to it, with some context when it was out of view
	void setCurrentMatch(const QTextCursor& match);
	[[nodiscard]] bool isCurrentMatchSelected() const;
	// Marks the current match and, with a highlighted count, the stored matches in view; runs before every paint of the viewport
	void updateHighlights();
	void updateCurrentMatchOverlay();

	TextEdit& _textEdit;
	std::optional<MatchCounting> _matchCounting;
	QTextCursor _currentMatch; // The marked match, as long as it stays selected; null without one, once the text changes and after clearHighlights()
	const QPointer<CurrentMatchOverlay> _currentMatchOverlay; // The viewport deletes it if the view goes first
	const QPointer<CScrollBarMarks> _scrollBarMarks; // The scroll bar deletes it if the view goes first
	QPointer<CBackgroundTextLayout> _backgroundLayout; // Null for a QTextEdit, which does this itself. The view deletes it if it goes first.
	std::unique_ptr<ViewportPaintObserver> _paintObserver; // Also the context of the connections
	std::optional<ShownHighlights> _shownHighlights; // Unknown after a new count
	bool _highlight = false;
};

extern template class CTextEditSearchInterface<QPlainTextEdit>;
extern template class CTextEditSearchInterface<QTextEdit>;

class CLightningFastViewerSearchInterface final : public CFindBar::SearchInterface
{
public:
	explicit CLightningFastViewerSearchInterface(CLightningFastViewerWidget& viewer);
	~CLightningFastViewerSearchInterface() override;

	FindResult find(const QString& pattern, QTextDocument::FindFlags flags) override;
	FindResult find(const QRegularExpression& pattern, QTextDocument::FindFlags flags) override;
	MatchCount countMatches(const QString& pattern, QTextDocument::FindFlags flags, QDeadlineTimer deadline, bool highlight) override;
	MatchCount countMatches(const QRegularExpression& pattern, QTextDocument::FindFlags flags, QDeadlineTimer deadline, bool highlight) override;
	void clearHighlights() override;
	std::shared_ptr<const MatchList> countedMatches() const override;
	MatchDescription describeMatch(MatchRange match, int64_t contextLength) override;
	void selectMatch(MatchRange match) override;
	bool searchesInBackground() const override;
	FindResult continueFind() override;
	double findProgress() const override;
	void stopFind() override;
	void setOnBackgroundSearchAdvanced(std::function<void ()> onAdvanced) override;

private:
	const QPointer<CLightningFastViewerWidget> _viewer; // The search interface may outlive the view
};
