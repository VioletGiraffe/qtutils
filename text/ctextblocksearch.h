#pragma once

#include "ctextblock.h"
#include "ctextblockdecoder.h"
#include "ctextmatcher.h"

#include "widgets/findresult.h"

#include <cstdint>
#include <optional>
#include <vector>

class CByteSource;

// Searches content for a matcher's pattern, reading only a range of it at a time. Positions are byte offsets in the content.
// Ranges searched one after another find what a search of the whole text at once finds, except with a regex:
//   A match, its lookaheads included, reaches at most maxRegexReach bytes past the end of the searched range, and a lookbehind as far back before its start.
//   \G also matches at the start of a range, and a match where \K moves the start past the end of its range is lost.
// Searching is const and may run on any thread.
class CTextBlockSearch
{
public:
	static constexpr int64_t maxRegexReach = 64 * 1024;

	// 'source' must outlive the search
	CTextBlockSearch(const CByteSource& source, const CTextBlockDecoder& decoder, CTextMatcher matcher);

	struct Matches
	{
		std::vector<MatchRange> ranges;
		int64_t nextFrom = 0; // Where the next range starts: at the searched one's end, or past it when a match or a character goes over that end
		bool gaveUp = false; // The regex search failed on the range, as in FindResult::GaveUp: matches may be missing
		CTextBlock block; // What was read: the range, up to nextFrom at least, and some of the text around it
	};
	// The matches starting in [from, to), as a forward search from 'from' steps through them. Loads the range, so its size sets the memory used.
	// nullopt when the content could not be read.
	[[nodiscard]] std::optional<Matches> matchesStartingIn(int64_t from, int64_t to) const;

private:
	// How far around the range the matches starting in it can depend on the text
	[[nodiscard]] int64_t marginSize() const;

private:
	const CByteSource& _source;
	const CTextBlockDecoder _decoder;
	const CTextMatcher _matcher;
};
