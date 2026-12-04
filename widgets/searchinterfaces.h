#pragma once

#include "cfindbar.h"

class CLightningFastViewerWidget;
class QPlainTextEdit;
class QTextEdit;

// CFindBar::SearchInterface over a QTextEdit or a QPlainTextEdit
// Highlights matches as extra selections, replacing only its own: the widget may hold others, such as a current line highlight
template <class TextEdit>
class CTextEditSearchInterface final : public CFindBar::SearchInterface
{
public:
	explicit CTextEditSearchInterface(TextEdit& textEdit) noexcept : _textEdit{ textEdit } {}

	FindResult find(const QString& pattern, QTextDocument::FindFlags flags) override;
	FindResult find(const QRegularExpression& pattern, QTextDocument::FindFlags flags) override;
	MatchCount countMatches(const QString& pattern, QTextDocument::FindFlags flags, QDeadlineTimer deadline, bool highlight) override;
	MatchCount countMatches(const QRegularExpression& pattern, QTextDocument::FindFlags flags, QDeadlineTimer deadline, bool highlight) override;
	void clearHighlights() override;
	MatchList listMatches(const QString& pattern, QTextDocument::FindFlags flags, QDeadlineTimer deadline) override;
	MatchList listMatches(const QRegularExpression& pattern, QTextDocument::FindFlags flags, QDeadlineTimer deadline) override;
	MatchDescription describeMatch(MatchRange match, int64_t contextLength) override;
	void selectMatch(MatchRange match) override;

private:
	TextEdit& _textEdit;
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
	MatchList listMatches(const QString& pattern, QTextDocument::FindFlags flags, QDeadlineTimer deadline) override;
	MatchList listMatches(const QRegularExpression& pattern, QTextDocument::FindFlags flags, QDeadlineTimer deadline) override;
	MatchDescription describeMatch(MatchRange match, int64_t contextLength) override;
	void selectMatch(MatchRange match) override;

private:
	CLightningFastViewerWidget& _viewer;
};
