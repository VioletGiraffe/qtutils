#include "findresult.h"

#include <iterator>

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
	MatchCount result{ .total = total, .stored = static_cast<int64_t>(matches->size()), .scanned = countedUpTo, .contentSize = contentSize };
	if (!selectedStart)
		return result;

	const auto stored = std::partition_point(matches->cbegin(), matches->cend(), [&](const MatchRange& match) { return match.start < *selectedStart; });
	if (stored != matches->cend() && stored->start == *selectedStart)
		result.number = stored - matches->cbegin() + 1;

	return result;
}

std::optional<std::pair<FindResult, MatchRange>> MatchCounting::findStored(int64_t from, bool backward, bool wrapAround, int64_t contentSize) const
{
	if (countedUpTo < contentSize || static_cast<int64_t>(matches->size()) != total)
		return std::nullopt;

	if (matches->empty())
		return std::pair{ FindResult::NotFound, MatchRange{} };

	const auto firstPast = std::partition_point(matches->cbegin(), matches->cend(), [from](const MatchRange& match) { return match.start < from; });
	if (backward ? firstPast != matches->cbegin() : firstPast != matches->cend())
		return std::pair{ FindResult::Found, backward ? *std::prev(firstPast) : *firstPast };

	if (!wrapAround)
		return std::pair{ FindResult::NotFound, MatchRange{} };

	return std::pair{ FindResult::FoundAfterWrapAround, backward ? matches->back() : matches->front() };
}

QRegularExpression withCaseSensitivity(QRegularExpression rx, QTextDocument::FindFlags flags)
{
	rx.setPatternOptions(rx.patternOptions().setFlag(QRegularExpression::CaseInsensitiveOption, !flags.testFlag(QTextDocument::FindCaseSensitively)));
	return rx;
}
