#pragma once

#include "compiler/compiler_warnings_control.h"
#include "container/chunked_deque.hpp"

DISABLE_COMPILER_WARNINGS
#include <QRegularExpression>
#include <QString>
#include <QTextDocument>
RESTORE_COMPILER_WARNINGS

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <variant>

// GaveUp: not found, but the regex search failed on a part of the content, so there may be matches.
//   The regex is too complex for that part, or the text is not valid UTF-16.
// ReadFailed: a part of the content could not be read before a match was found.
// Searching: the search goes on in the background; the result comes later.
enum class FindResult { NotFound, Found, FoundAfterWrapAround, GaveUp, ReadFailed, Searching };

[[nodiscard]] constexpr bool isFound(FindResult result)
{
	return result == FindResult::Found || result == FindResult::FoundAfterWrapAround;
}

// Positions in the searched content: characters in a loaded text, bytes in binary data and in content searched in blocks
struct MatchRange
{
	int64_t start = 0;
	int64_t length = 0;

	[[nodiscard]] bool operator==(const MatchRange&) const = default;
};

// Grows without copying: a vector would briefly need up to three times the matches' memory
using MatchList = chunked_deque<MatchRange>;

// Matches counted from the start of the content, as a forward search steps through them
struct MatchCount
{
	int64_t number = 0; // 1-based place of the selected match; 0 when it is not among the stored ones
	int64_t total = 0;
	int64_t stored = 0; // Matches kept for highlighting and listing: 'total' up to the cap
	int64_t scanned = 0; // Every match starting before this position is counted
	int64_t contentSize = 0;
	bool gaveUp = false; // The regex search failed on a part of the content, as in FindResult::GaveUp: matches may be missing
	bool readFailed = false; // The content could not be read past 'scanned': the count ends there

	// Until then 'total' is a lower bound
	[[nodiscard]] bool complete() const { return scanned >= contentSize; }
};

// 16 bytes each: 800 MB at the cap
inline constexpr size_t maxStoredMatches = 50'000'000;

// A count of one pattern's matches, the ones a forward find steps through from the start, kept so that a later call resumes it
struct MatchCounting
{
	using Pattern = std::variant<QString, QRegularExpression>;

	// FindBackward in 'findFlags' is dropped
	MatchCounting(Pattern countedPattern, QTextDocument::FindFlags findFlags, size_t maxStoredCount = maxStoredMatches);

	// FindBackward in 'otherFlags' is ignored
	[[nodiscard]] bool isFor(const Pattern& otherPattern, QTextDocument::FindFlags otherFlags) const;
	// Counts a match past the previous one, storing it while fewer than maxStored are
	void add(int64_t start, int64_t length);
	// The count so far, numbering the stored match that starts at selectedStart
	[[nodiscard]] MatchCount count(int64_t contentSize, std::optional<int64_t> selectedStart) const;
	// The stored match a find from 'from' stops at: forward, the first starting at or after it; backward, the last starting before it.
	// nullopt unless the count reached contentSize without giving up and stored every match: the caller searches instead.
	[[nodiscard]] std::optional<std::pair<FindResult, MatchRange>> findStored(int64_t from, bool backward, bool wrapAround, int64_t contentSize) const;

	Pattern pattern;
	QTextDocument::FindFlags flags; // Without FindBackward
	std::shared_ptr<MatchList> matches = std::make_shared<MatchList>(); // Sorted and non-overlapping
	size_t maxStored;
	int64_t total = 0;
	int64_t countedUpTo = 0; // Every match starting before this position is counted, unless the count gave up
	bool gaveUp = false; // As in MatchCount
	bool readFailed = false; // As in MatchCount
};

// 'rx' with the case sensitivity FindCaseSensitively sets, as QTextDocument::find() applies it
[[nodiscard]] QRegularExpression withCaseSensitivity(QRegularExpression rx, QTextDocument::FindFlags flags);

// 'position', or the one after the surrogate pair it splits: a regex search that starts inside a pair fails
[[nodiscard]] qsizetype regexSearchStart(const QString& text, qsizetype position);

// Consecutive matches of a MatchList
struct MatchIndexRange
{
	size_t first = 0;
	size_t count = 0;

	[[nodiscard]] bool empty() const { return count == 0; }
	[[nodiscard]] bool operator==(const MatchIndexRange&) const = default;
};

// The matches overlapping [from, to); all zero when there are none. 'matches' must be sorted and non-overlapping, as a count stores them.
[[nodiscard]] MatchIndexRange matchesOverlapping(const MatchList& matches, int64_t from, int64_t to);

// One match as a list of matches shows it
struct MatchDescription
{
	QString location; // A line number, or an offset in binary data and where the lines are not counted
	QString excerpt; // The match with some of its line around it
	int64_t matchStart = 0; // In 'excerpt'
	int64_t matchLength = 0;

	[[nodiscard]] bool operator==(const MatchDescription&) const = default;
};

// An excerpt split around its match, on one line: tabs, line breaks and control characters are spaces
struct MatchExcerptParts
{
	QString before;
	QString match;
	QString after;
};

[[nodiscard]] MatchExcerptParts excerptParts(const MatchDescription& description);
