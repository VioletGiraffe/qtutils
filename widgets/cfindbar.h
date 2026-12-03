#pragma once

#include "compiler/compiler_warnings_control.h"
#include "findresult.h"

DISABLE_COMPILER_WARNINGS
#include <QDeadlineTimer>
#include <QFrame>
#include <QKeySequence>
#include <QList>
#include <QPointer>
#include <QString>
#include <QTextDocument>
RESTORE_COMPILER_WARNINGS

#include <cstdint>
#include <memory>

class CFadingNotice;
class CFindMatchesPopup;
class CHistoryComboBox;
class QAction;
class QCheckBox;
class QLabel;
class QRegularExpression;
class QShowEvent;
class QToolButton;

// Find bar: a pattern field with history, previous and next, case, whole-word, regex and highlight-all toggles, a status label, a close button.
//   Searches through the SearchInterface set with setSearchInterface(); searchinterfaces.h implements it for QTextEdit, QPlainTextEdit and CLightningFastViewerWidget.
//   A wrap-around shows a fading notice over the larger part of the parent above or below the bar, where a top or bottom bar's content is.
//   After a successful search, countMatches() numbers the match, with a second to count per search.
//   With a count, the list button opens the matches listMatches() finds, numbered as the count numbers them; see CFindMatchesPopup.
//   The host must add findActions() to a visible widget of its window, e.g. a menu: shortcuts on the hidden bar never fire.
//   Hidden until any of its actions; only Find moves the focus into it. Enter searches forward, Shift+Enter backward.
//   While visible, the bar takes Esc from its window's shortcuts and hides on it; a widget that handles Esc itself still gets it first.
//   Hiding on Esc or the close button moves focus from the bar back to the widget focused before activate().
//   Derives QFrame: a stylesheet background does not paint on a plain QWidget subclass.
class CFindBar final : public QFrame
{
public:
	// The content the bar searches
	class SearchInterface
	{
	public:
		virtual ~SearchInterface() = default;

		// Both wrap around at either end
		virtual FindResult find(const QString& pattern, QTextDocument::FindFlags flags) = 0;
		virtual FindResult find(const QRegularExpression& pattern, QTextDocument::FindFlags flags) = 0;
		// Both count the matches a forward find steps through, until the deadline; highlight: also highlight them, until the next count or clearHighlights()
		virtual MatchCount countMatches(const QString& pattern, QTextDocument::FindFlags flags, QDeadlineTimer deadline, bool highlight) = 0;
		virtual MatchCount countMatches(const QRegularExpression& pattern, QTextDocument::FindFlags flags, QDeadlineTimer deadline, bool highlight) = 0;
		virtual void clearHighlights() = 0;
		// Both list the matches a forward find steps through, until the deadline
		virtual MatchList listMatches(const QString& pattern, QTextDocument::FindFlags flags, QDeadlineTimer deadline) = 0;
		virtual MatchList listMatches(const QRegularExpression& pattern, QTextDocument::FindFlags flags, QDeadlineTimer deadline) = 0;
		// contextLength: the most characters of the match's line to include on either side of the match
		virtual MatchDescription describeMatch(MatchRange match, int64_t contextLength) = 0;
		// Makes the match the current one, as a search stopping at it does
		virtual void selectMatch(MatchRange match) = 0;
	};

	struct Keys
	{
		QKeySequence find;
		QKeySequence findNext;
		QKeySequence findPrevious;
	};

	// settingsRootKey: the QSettings group for the pattern history and the toggles; empty for no persistence
	CFindBar(const Keys& keys, QString settingsRootKey, QWidget* parent = nullptr);

	// Clears the status against the previous interface, then destroys it: call while the content behind it still exists. nullptr: nothing to search.
	void setSearchInterface(std::unique_ptr<SearchInterface> searchInterface);

	// Find, Find next and Find previous
	[[nodiscard]] QList<QAction*> findActions() const;

	// Shows the bar and focuses the pattern field, its text selected
	void activate();

	// Clears the match count, its highlights, the search message and the pattern's error tint; the host calls this when the searched content changes
	void clearStatus();

protected:
	bool eventFilter(QObject* watched, QEvent* event) override;
	void changeEvent(QEvent* event) override;
	void showEvent(QShowEvent* event) override;

private:
	void deactivate();

	// Shows the bar; activates it instead of searching while the pattern is empty
	void findMatch(bool backward);
	// Counts the matches of the pattern and options in the bar, highlighting them if Highlight all is on
	void updateMatchCount();
	// FindCaseSensitively and FindWholeWords as the option boxes set them
	[[nodiscard]] QTextDocument::FindFlags optionFlags() const;
	void clearMatchCount();
	void showMatchCount(const MatchCount& count);
	// Tints the pattern field red while its pattern is invalid or matches nothing
	void setPatternErrorTint(bool on);
	// The larger part of the parent above or below the bar, where a top or bottom bar's content is; in the parent's coordinates
	[[nodiscard]] QRect contentArea() const;
	void showWrapAroundNotice(bool backward);
	void openMatchList();

private:
	std::unique_ptr<SearchInterface> _searchInterface;
	const QString _settingsRootKey;
	QPointer<QWidget> _focusBeforeActivation;

	QAction* _findAction = nullptr;
	QAction* _findNextAction = nullptr;
	QAction* _findPreviousAction = nullptr;

	CHistoryComboBox* _patternBox = nullptr;
	QCheckBox* _caseSensitiveBox = nullptr;
	QCheckBox* _wholeWordsBox = nullptr;
	QCheckBox* _regexBox = nullptr;
	QCheckBox* _highlightAllBox = nullptr;
	QLabel* _countLabel = nullptr;
	QToolButton* _listMatchesButton = nullptr;
	QLabel* _statusLabel = nullptr;
	CFadingNotice* _wrapAroundNotice = nullptr; // A child of the parent, created on the first wrap-around
	QPointer<CFindMatchesPopup> _matchesPopup;
	MatchCount _matchCount; // As _countLabel shows it; all zero while it is empty
	bool _patternErrorTint = false;
};
