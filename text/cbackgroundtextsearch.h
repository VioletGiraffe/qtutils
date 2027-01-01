#pragma once

#include "clinebreakindex.h"
#include "ctextblockdecoder.h"
#include "ctextmatcher.h"

#include "widgets/findresult.h"


// Submodule includes
#include "threading/cbackgroundtask.h"


DISABLE_COMPILER_WARNINGS
#include <QTextDocument>
RESTORE_COMPILER_WARNINGS

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

class CByteSource;
class CTextBlockSearch;

// Finds and counts matches, and counts lines, in content read in blocks, on a thread of its own, for a UI that takes the results. Positions are byte offsets. Call from one thread only.
//   The thread runs for one step at a time, a fraction of a second at most. continueFind(), continueCount() and continueLineCount() take the finished step's result and start the next step.
//   Starting and stopping a find, a match count that takes the thread from a line count or from the count of another pattern, and destruction wait for the block being read or searched.
class CBackgroundTextSearch
{
public:
	enum class LineCount { Off, On };
	// LineCount::On: continueLineCount() can be called, and a match count counts the line breaks it gets past, too.
	// onStepFinished: called each time there is more to take for any of the continue functions, or a dropped step has ended.
	//   Runs on the search's thread or within a call to this class, and must only notify the UI: see CBackgroundTask::start().
	CBackgroundTextSearch(std::shared_ptr<const CByteSource> source, const CTextBlockDecoder& decoder, CTextMatcher::WordChars wordChars, LineCount lineCount, std::function<void ()> onStepFinished);
	~CBackgroundTextSearch();

	// Starts a find for the match nearest to 'from': forward, the first starting at or after it; backward, the last starting before it.
	// wrapAround: a miss continues from the far end. A find in progress is dropped, unless it is the same one: that one goes on.
	// A backward find steps forward through one block at a time, so of overlapping matches it may stop at one that a count skips.
	void startFind(const MatchCounting::Pattern& pattern, QTextDocument::FindFlags flags, int64_t from, bool wrapAround);
	struct FindOutcome
	{
		FindResult result = FindResult::NotFound;
		MatchRange match; // Of a result that isFound()
	};
	// The outcome of the find in progress, which ends with it, or Searching. Requires a find in progress.
	[[nodiscard]] FindOutcome continueFind();
	[[nodiscard]] bool findInProgress() const { return _find.has_value(); }
	// The part of the content searched, from 0 to 1
	[[nodiscard]] double findProgress() const;
	void stopFind();

	// Adds the matches found since the last call and goes on from where 'counting' got to, until its end or a read failure.
	// Does nothing while a find is in progress.
	void continueCount(MatchCounting& counting);

	// Goes on counting line breaks up to the position at least. Does nothing while a find or a step of a match count is in progress.
	// After a read failure, goes on only with retryAfterFailure: a call after each step would otherwise read the same place without end.
	void continueLineCount(int64_t upTo, bool retryAfterFailure = false);
	// Requires LineCount::On
	[[nodiscard]] const CLineBreakIndex& lineBreaks() const { return *_lineBreaks; }

private:
	struct Step
	{
		std::vector<MatchRange> matches;
		std::vector<CLineBreakIndex::Part> lineBreaks; // Of the text from _lineBreaks->countedUpTo() on
		int64_t reached = 0; // The position the step got up to, or down to for a backward find
		bool gaveUp = false; // As in FindResult::GaveUp
		bool readFailed = false;
	};

	struct Find
	{
		MatchCounting::Pattern pattern;
		QTextDocument::FindFlags flags;
		int64_t from = 0;
		bool wrapAround = false;
		std::shared_ptr<const CTextBlockSearch> search;
		// What is left of the content before wrapping around, or after it
		int64_t position = 0;
		int64_t end = 0;
		bool wrappedAround = false;
		bool gaveUp = false;

		[[nodiscard]] bool backward() const { return flags.testFlag(QTextDocument::FindBackward); }
	};

	struct Count
	{
		MatchCounting::Pattern pattern;
		QTextDocument::FindFlags flags;
		int64_t from = 0;
		std::shared_ptr<const CTextBlockSearch> search;
		std::optional<Step> finishedStep; // Until continueCount() takes it, while line counting has the thread
	};

	[[nodiscard]] std::shared_ptr<const CTextBlockSearch> searchFor(const MatchCounting::Pattern& pattern, QTextDocument::FindFlags flags) const;
	// Searches on from _find->position, after wrapping around if that part is done. False when everything is searched.
	[[nodiscard]] bool startFindStep();
	// payload: as in CBackgroundTask::start(). Requires the previous step to be taken or dropped.
	template <typename Payload>
	void startStep(Payload&& payload);
	// The result of the finished step. A step that failed, e.g. for lack of memory, counts as a read failure. Adds the line breaks it counted to _lineBreaks.
	Step takeStep();
	// Ends the step, if any, and loses what it found but not the line breaks it counted
	void dropStep();

	// linesCountedUpTo: counts the line breaks from there on, too. Must not be before 'from'.
	[[nodiscard]] static Step searchForward(const CTextBlockSearch& search, int64_t from, int64_t end, bool firstMatchOnly, std::optional<int64_t> linesCountedUpTo, const std::atomic<bool>& cancelled);
	[[nodiscard]] static Step searchBackward(const CTextBlockSearch& search, int64_t from, int64_t end, const std::atomic<bool>& cancelled);
	[[nodiscard]] static Step countLineBreaks(const CByteSource& source, const CTextBlockDecoder& decoder, int64_t from, int64_t end, const std::atomic<bool>& cancelled);

private:
	const std::shared_ptr<const CByteSource> _source;
	const CTextBlockDecoder _decoder;
	const CTextMatcher::WordChars _wordChars;
	const std::function<void ()> _onStepFinished;

	std::optional<Find> _find;
	std::optional<Count> _count; // The last step of a count, running or not taken yet; empty while _find has a value
	std::optional<CLineBreakIndex> _lineBreaks; // Empty with LineCount::Off
	bool _lineCountFailed = false; // The last step that only counted lines could not read the content
	// The step of _find, otherwise of _count if that has no finishedStep, otherwise one that only counts lines. Last: destroyed first, joining the thread.
	std::optional<CBackgroundTask<Step>> _step;
};
