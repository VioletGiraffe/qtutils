#pragma once

#include "cfindbar.h"

#include <memory>
#include <optional>

class CLightningFastViewerWidget;
class QPlainTextEdit;
class QTextEdit;
class ViewportPaintObserver;

// CFindBar::SearchInterface over a QTextEdit or a QPlainTextEdit
// Highlights the counted matches in view as extra selections, replacing only its own: the widget may hold others, such as a current line highlight.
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
	template <class Expression>
	MatchCount countMatchesOf(const Expression& pattern, QTextDocument::FindFlags flags, QDeadlineTimer deadline, bool highlight);
	// find() over the stored matches; nullopt unless a complete count of this pattern stored every match
	std::optional<FindResult> findCountedMatch(const MatchCounting::Pattern& pattern, QTextDocument::FindFlags flags);
	// The count so far, numbering the selected match
	[[nodiscard]] MatchCount matchCountOf(const MatchCounting& counting) const;
	// Highlights the stored matches in view, or none without a highlighted count; runs before every paint of the viewport
	void updateVisibleHighlights();

	TextEdit& _textEdit;
	std::optional<MatchCounting> _matchCounting;
	std::unique_ptr<ViewportPaintObserver> _paintObserver; // Also the context of the document connection
	// The stored matches the view highlights: unchanged ones are not set again, since setting repaints. Unknown after a new count.
	std::optional<MatchIndexRange> _highlighted;
	bool _highlight = false;
};

extern template class CTextEditSearchInterface<QPlainTextEdit>;
extern template class CTextEditSearchInterface<QTextEdit>;

class CLightningFastViewerSearchInterface final : public CFindBar::SearchInterface
{
public:
	explicit CLightningFastViewerSearchInterface(CLightningFastViewerWidget& viewer) noexcept : _viewer{ viewer } {}

	FindResult find(const QString& pattern, QTextDocument::FindFlags flags) override;
	FindResult find(const QRegularExpression& pattern, QTextDocument::FindFlags flags) override;
	MatchCount countMatches(const QString& pattern, QTextDocument::FindFlags flags, QDeadlineTimer deadline, bool highlight) override;
	MatchCount countMatches(const QRegularExpression& pattern, QTextDocument::FindFlags flags, QDeadlineTimer deadline, bool highlight) override;
	void clearHighlights() override;
	std::shared_ptr<const MatchList> countedMatches() const override;
	MatchDescription describeMatch(MatchRange match, int64_t contextLength) override;
	void selectMatch(MatchRange match) override;

private:
	CLightningFastViewerWidget& _viewer;
};
