#pragma once

#include "compiler/compiler_warnings_control.h"
#include "findresult.h"

DISABLE_COMPILER_WARNINGS
#include <QDeadlineTimer>
#include <QElapsedTimer>
#include <QFrame>
#include <QKeySequence>
#include <QList>
#include <QPointer>
#include <QString>
#include <QTextDocument>
RESTORE_COMPILER_WARNINGS

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>

class CFadingNotice;
class CFindMatchesPopup;
class CHistoryComboBox;
class QAction;
class QCheckBox;
class QLabel;
class QMargins;
class QRegularExpression;
class QShowEvent;
class QTimer;
class QToolButton;

// Find bar: a pattern field with history, previous and next, case, whole-word, regex and highlight-all toggles, a status label, a close button.
//   Searches through the SearchInterface set with setSearchInterface(); searchinterfaces.h implements it for QTextEdit, QPlainTextEdit and CLightningFastViewerWidget.
//   A wrap-around shows a fading notice over the larger part of the parent above or below the bar, where a top or bottom bar's content is.
//   Find also shows the matches of a pattern already in the field: highlighted and counted, with the content left where it is.
//   After a successful search, countMatches() counts every match in short steps on a timer, numbering the found one; a long count shows its progress in the notice.
//   Once the count is complete, the list button opens the counted matches, numbered as the count numbers them; see CFindMatchesPopup.
//   While the list is open, the bar takes up its place in the host's layout, so the content shrinks to what the list leaves uncovered.
//   In a host too short for that, the list covers some of the content.
//   A SearchInterface may search in the background: the bar then waits for its results, with the same notice and Esc as a long count.
//   The host must add findActions() to a visible widget of its window, e.g. a menu: shortcuts on the hidden bar never fire.
//   Hidden until any of its actions; only Find moves the focus into it. Enter searches forward, Shift+Enter backward.
//   While visible, the bar takes Esc from its window's shortcuts: Esc stops a search or a count in progress, and otherwise hides the bar. Find or the next search resumes a stopped count.
//   A widget that handles Esc itself still gets it first.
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

		// Both wrap around at either end. May return Searching only if searchesInBackground().
		virtual FindResult find(const QString& pattern, QTextDocument::FindFlags flags) = 0;
		virtual FindResult find(const QRegularExpression& pattern, QTextDocument::FindFlags flags) = 0;
		// Both count the matches a forward find steps through, until the deadline. A call for the pattern and flags of the last count resumes it.
		// highlight: also highlight them, until the next count or clearHighlights()
		virtual MatchCount countMatches(const QString& pattern, QTextDocument::FindFlags flags, QDeadlineTimer deadline, bool highlight) = 0;
		virtual MatchCount countMatches(const QRegularExpression& pattern, QTextDocument::FindFlags flags, QDeadlineTimer deadline, bool highlight) = 0;
		// Clears the highlights of the counted matches and the mark of the current one. The next find still continues from the current match.
		virtual void clearHighlights() = 0;
		// The matches the last count stored, in order; null before any count
		[[nodiscard]] virtual std::shared_ptr<const MatchList> countedMatches() const = 0;
		// contextLength: the most characters of the match's line to include on either side of the match
		virtual MatchDescription describeMatch(MatchRange match, int64_t contextLength) = 0;
		// Makes the match the current one, as a search stopping at it does
		virtual void selectMatch(MatchRange match) = 0;

		// True: countMatches() returns at once with what was counted by then, whatever its deadline, and find() may return Searching.
		// Requires setOnBackgroundSearchAdvanced() to be implemented.
		[[nodiscard]] virtual bool searchesInBackground() const { return false; }
		// After find() returned Searching: its result, or Searching again
		virtual FindResult continueFind() { return FindResult::NotFound; }
		// The part of the content searched by then, from 0 to 1
		[[nodiscard]] virtual double findProgress() const { return 0.0; }
		virtual void stopFind() {}
		// onAdvanced: to be called from the event loop each time continueFind() or countMatches() has more to return than before. An extra call is harmless.
		virtual void setOnBackgroundSearchAdvanced(std::function<void ()> /*onAdvanced*/) {}

		// Selects a match the user picked in the content, such as by its scroll bar mark, and reports that
		void pickMatch(MatchRange match);
		void setOnMatchPicked(std::function<void ()> onMatchPicked);

	private:
		std::function<void ()> _onMatchPicked;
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

	// Find, Find Next and Find Previous
	[[nodiscard]] QList<QAction*> findActions() const;

	// Shows the bar and focuses the pattern field, its text selected. Shows the matches of that text, if any, without moving to one.
	void activate();

	// Clears the match count, the marks of the matches, the search message and the pattern's error tint; the host calls this when the searched content changes
	void clearStatus();

protected:
	bool eventFilter(QObject* watched, QEvent* event) override;
	void changeEvent(QEvent* event) override;
	void showEvent(QShowEvent* event) override;

private:
	void deactivate();

	// Counts the matches of the pattern in the bar, highlighting them if Highlight all is on
	void showMatchesInPlace();
	// Shows the bar; activates it instead of searching while the pattern is empty
	void findMatch(bool backward);
	// Shows the result of a search and starts counting the matches, or waits for a result that is not there yet
	void handleFindResult(FindResult result, bool backward);
	// The next step of the search or the count in progress, if any
	void continueSearch();
	// Checks on the search in progress
	void continueFind();
	// Counts on the matches of the pattern and options in the bar, highlighting them if Highlight all is on; continueSearch() counts on while there are more
	void updateMatchCount();
	// One step of updateMatchCount(), until the deadline
	void continueMatchCount(QDeadlineTimer deadline);
	// Counts on the matches of the pattern and options in the bar until the deadline, highlighting them if Highlight all is on
	[[nodiscard]] MatchCount countMatchesUntil(QDeadlineTimer deadline);
	void startSearchTimer();
	// Drops a search in progress and leaves a count as far as it got
	void stopSearch();
	// FindCaseSensitively and FindWholeWords as the option boxes set them
	[[nodiscard]] QTextDocument::FindFlags optionFlags() const;
	void clearMatchCount();
	void showMatchCount(const MatchCount& count);
	// gaveUp: as in FindResult::GaveUp
	void showNotFound(bool gaveUp);
	// Returns false and shows nothing if the pattern is valid
	bool showInvalidPatternError();
	// Tints the pattern field red while its pattern is invalid or matches nothing
	void setPatternErrorTint(bool on);
	// The larger part of the parent above or below the bar, where a top or bottom bar's content is; in the parent's coordinates
	[[nodiscard]] QRect contentArea() const;
	// Created on first use; null without a parent to show it over
	[[nodiscard]] CFadingNotice* notice();
	void showWrapAroundNotice(bool backward);
	// True once a search or a count has taken long enough to show its progress, unless that would replace a wrap-around notice: that one stays until it fades
	[[nodiscard]] bool progressDue() const;
	void showProgress(const QString& message);
	void hideProgress();
	void toggleMatchList();
	// Grows the bar by 'space' on its sides, to be covered by the list instead of the content; empty to restore it
	void reserveListSpace(const QMargins& space);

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
	CFadingNotice* _notice = nullptr; // A child of the parent: the wrap-around notice and the progress of a search or a count
	QPointer<CFindMatchesPopup> _matchesPopup;
	QTimer* _searchTimer = nullptr; // Active while a search or a count goes on
	QElapsedTimer _searchElapsed; // Since _searchTimer started
	struct PendingFind
	{
		bool backward;
	};
	std::optional<PendingFind> _pendingFind; // Waits for the search interface's result
	MatchCount _matchCount; // As _countLabel shows it; all zero while it is empty
	bool _patternErrorTint = false;
	bool _progressShown = false; // The notice shows the progress of a search or a count
};
