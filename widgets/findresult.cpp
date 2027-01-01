#include "findresult.h"

DISABLE_COMPILER_WARNINGS
#include <QChar>
RESTORE_COMPILER_WARNINGS

#include <algorithm>

// The index of the first match 'isBefore' is false for. std::partition_point would step through the matches one by one.
template <typename Predicate>
static size_t firstIndexNotBefore(const MatchList& matches, const Predicate& isBefore)
{
	size_t first = 0;
	for (size_t count = matches.size(); count > 0;)
	{
		const size_t half = count / 2;
		if (isBefore(matches[first + half]))
		{
			first += half + 1;
			count -= half + 1;
		}
		else
			count = half;
	}

	return first;
}

static QTextDocument::FindFlags withoutBackward(QTextDocument::FindFlags flags)
{
	return flags.setFlag(QTextDocument::FindBackward, false);
}

MatchCounting::MatchCounting(Pattern countedPattern, QTextDocument::FindFlags findFlags, size_t maxStoredCount) :
	pattern{ std::move(countedPattern) },
	flags{ withoutBackward(findFlags) },
	maxStored{ maxStoredCount }
{
}

bool MatchCounting::isFor(const Pattern& otherPattern, QTextDocument::FindFlags otherFlags) const
{
	return pattern == otherPattern && flags == withoutBackward(otherFlags);
}

void MatchCounting::add(int64_t start, int64_t length)
{
	if (matches->size() < maxStored)
		matches->push_back(MatchRange{ start, length });
	++total;
}

MatchCount MatchCounting::count(int64_t contentSize, std::optional<int64_t> selectedStart) const
{
	MatchCount result{ .total = total, .stored = static_cast<int64_t>(matches->size()), .scanned = countedUpTo, .contentSize = contentSize, .gaveUp = gaveUp, .readFailed = readFailed };
	if (!selectedStart)
		return result;

	const size_t index = firstIndexNotBefore(*matches, [&](const MatchRange& match) { return match.start < *selectedStart; });
	if (index < matches->size() && (*matches)[index].start == *selectedStart)
		result.number = static_cast<int64_t>(index) + 1;

	return result;
}

std::optional<std::pair<FindResult, MatchRange>> MatchCounting::findStored(int64_t from, bool backward, bool wrapAround, int64_t contentSize) const
{
	if (countedUpTo < contentSize || gaveUp || static_cast<int64_t>(matches->size()) != total)
		return std::nullopt;

	if (matches->empty())
		return std::pair{ FindResult::NotFound, MatchRange{} };

	const size_t firstPast = firstIndexNotBefore(*matches, [from](const MatchRange& match) { return match.start < from; });
	if (backward ? firstPast > 0 : firstPast < matches->size())
		return std::pair{ FindResult::Found, (*matches)[backward ? firstPast - 1 : firstPast] };

	if (!wrapAround)
		return std::pair{ FindResult::NotFound, MatchRange{} };

	return std::pair{ FindResult::FoundAfterWrapAround, backward ? matches->back() : matches->front() };
}

QRegularExpression withCaseSensitivity(QRegularExpression rx, QTextDocument::FindFlags flags)
{
	rx.setPatternOptions(rx.patternOptions().setFlag(QRegularExpression::CaseInsensitiveOption, !flags.testFlag(QTextDocument::FindCaseSensitively)));
	return rx;
}

qsizetype regexSearchStart(const QString& text, qsizetype position)
{
	const bool splitsPair = position > 0 && position < text.size() && text[position].isLowSurrogate() && text[position - 1].isHighSurrogate();
	return position + (splitsPair ? 1 : 0);
}

MatchIndexRange matchesOverlapping(const MatchList& matches, int64_t from, int64_t to)
{
	MatchIndexRange range{ .first = firstIndexNotBefore(matches, [from](const MatchRange& match) { return match.start + match.length <= from; }) };
	for (auto match = matches.nth(range.first); match != matches.end() && match->start < to; ++match)
		++range.count;

	return !range.empty() ? range : MatchIndexRange{};
}

MatchExcerptParts excerptParts(const MatchDescription& description)
{
	QString excerpt = description.excerpt;
	for (QChar& ch : excerpt)
	{
		if (ch.isSpace() || ch.category() == QChar::Other_Control)
			ch = QLatin1Char{ ' ' };
	}

	const qsizetype matchStart = std::clamp<qsizetype>(description.matchStart, 0, excerpt.size());
	const QString match = excerpt.mid(matchStart, description.matchLength);
	return { .before = excerpt.left(matchStart), .match = match, .after = excerpt.mid(matchStart + match.size()) };
}
