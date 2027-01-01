#pragma once

#include "widgets/findresult.h"

DISABLE_COMPILER_WARNINGS
#include <QChar>
#include <QString>
#include <QTextDocument>
RESTORE_COMPILER_WARNINGS

#include <functional>
#include <optional>

// Finds the matches of one pattern in a text. Empty matches don't count, and nothing matches an empty pattern or an invalid regex.
// Searching is const and may run on any thread.
class CTextMatcher
{
public:
	// What a whole word is made of: letters and digits, either all of them or the ASCII ones
	enum class WordChars { Unicode, Ascii };

	// FindBackward in 'flags' is ignored
	CTextMatcher(MatchCounting::Pattern pattern, QTextDocument::FindFlags flags, WordChars wordChars = WordChars::Unicode);

	// The length of every match, 0 when nothing can match; nullopt for a valid regex
	[[nodiscard]] std::optional<qsizetype> literalLength() const;

	struct Progress
	{
		qsizetype nextFrom; // Where to go on from: the range's end, or past it when a match goes over it, or the position a search was stopped at
		bool gaveUp = false; // The regex search failed, as in FindResult::GaveUp: the matches from some position on are missing
	};

	using OnMatch = std::function<void (qsizetype position, qsizetype length)>;
	// Called after every match, one that is not a whole word included, with the position the search goes on from; true stops it there
	using ShouldStop = std::function<bool (qsizetype nextFrom)>;
	// Calls onMatch for the matches starting in ['from', 'end'), in order and without overlaps; the text past 'end' can belong to a match.
	// A regex is searched for past 'end' as far as the next match, so a long text should be searched in one call.
	Progress forEachMatch(const QString& text, qsizetype from, qsizetype end, const OnMatch& onMatch, const ShouldStop& shouldStop = {}) const;

	struct Match
	{
		qsizetype position = -1; // -1 when there is no match
		qsizetype length = 0;
		bool gaveUp = false; // As in Progress

		[[nodiscard]] bool operator==(const Match&) const = default;
	};

	// The first match starting in ['from', 'end')
	[[nodiscard]] Match firstMatch(const QString& text, qsizetype from, qsizetype end) const;
	// The last match starting in ['from', 'end'). Of a regex, among those that a search from the start of the text steps through.
	[[nodiscard]] Match lastMatch(const QString& text, qsizetype from, qsizetype end) const;

private:
	// The first occurrence of the literal starting in ['from', 'end'); negative when there is none
	[[nodiscard]] qsizetype indexOfLiteral(const QString& text, qsizetype from, qsizetype end) const;
	[[nodiscard]] bool isAcceptable(const QString& text, qsizetype position, qsizetype length) const;
	[[nodiscard]] bool isWordChar(QChar ch) const;

private:
	MatchCounting::Pattern _pattern; // An empty string when nothing can match
	Qt::CaseSensitivity _caseSensitivity;
	bool _wholeWords;
	WordChars _wordChars;
};
