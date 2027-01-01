#include "cbackgroundtextsearch.h"
#include "cbytesource.h"
#include "ctextblocksearch.h"


// Submodule includes
#include "assert/advanced_assert.h"


DISABLE_COMPILER_WARNINGS
#include <QDeadlineTimer>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <utility>

static constexpr std::chrono::milliseconds stepDuration{ 250 };
static constexpr int64_t blockSize = 1024 * 1024;
// Ends a step early, to bound the memory of its matches
static constexpr size_t maxStepMatches = 1'000'000;

CBackgroundTextSearch::CBackgroundTextSearch(std::shared_ptr<const CByteSource> source, const CTextBlockDecoder& decoder, CTextMatcher::WordChars wordChars, std::function<void ()> onStepFinished) :
	_source{ std::move(source) },
	_decoder{ decoder },
	_wordChars{ wordChars },
	_onStepFinished{ std::move(onStepFinished) }
{
	assert_r(_onStepFinished);
}

CBackgroundTextSearch::~CBackgroundTextSearch() = default;

void CBackgroundTextSearch::startFind(const MatchCounting::Pattern& pattern, QTextDocument::FindFlags flags, int64_t from, bool wrapAround)
{
	assert_and_return_r(from >= 0 && from <= _source->size(), );

	if (_find && _find->pattern == pattern && _find->flags == flags && _find->from == from && _find->wrapAround == wrapAround)
		return;

	_step.reset();
	_count.reset();
	_find = Find{ .pattern = pattern, .flags = flags, .from = from, .wrapAround = wrapAround, .search = searchFor(pattern, flags), .position = from };
	_find->end = _find->backward() ? 0 : _source->size();
	if (!startFindStep())
		_onStepFinished(); // Nothing to search: continueFind() has the result
}

CBackgroundTextSearch::FindOutcome CBackgroundTextSearch::continueFind()
{
	assert_and_return_r(_find, {});

	if (_step)
	{
		if (!_step->finished())
			return { .result = FindResult::Searching };

		const Step step = takeStep();
		if (step.readFailed || !step.matches.empty())
		{
			const bool wrappedAround = _find->wrappedAround;
			_find.reset();
			if (step.readFailed)
				return { .result = FindResult::ReadFailed };
			return { .result = wrappedAround ? FindResult::FoundAfterWrapAround : FindResult::Found, .match = step.matches.front() };
		}

		_find->position = step.reached;
		_find->gaveUp |= step.gaveUp;
	}

	if (startFindStep())
		return { .result = FindResult::Searching };

	const bool gaveUp = _find->gaveUp;
	_find.reset();
	return { .result = gaveUp ? FindResult::GaveUp : FindResult::NotFound };
}

double CBackgroundTextSearch::findProgress() const
{
	if (!_find || _source->size() == 0)
		return 0.0;

	const int64_t size = _source->size();
	const int64_t left = std::abs(_find->end - _find->position);
	const int64_t leftAfterWrapAround = !_find->wrapAround || _find->wrappedAround ? 0 : _find->backward() ? size - _find->from : _find->from;
	const int64_t total = _find->wrapAround ? size : _find->backward() ? _find->from : size - _find->from;
	return total > 0 ? 1.0 - static_cast<double>(left + leftAfterWrapAround) / static_cast<double>(total) : 1.0;
}

void CBackgroundTextSearch::stopFind()
{
	if (!_find)
		return;

	_step.reset();
	_find.reset();
}

void CBackgroundTextSearch::continueCount(MatchCounting& counting)
{
	if (_find)
		return;

	if (_count && counting.isFor(_count->pattern, _count->flags) && _count->from == counting.countedUpTo)
	{
		if (!_step->finished())
			return;

		const Step step = takeStep();
		for (const MatchRange& match : step.matches)
			counting.add(match.start, match.length);
		counting.countedUpTo = step.reached;
		counting.gaveUp |= step.gaveUp;
		counting.readFailed |= step.readFailed;
	}
	else
	{
		_step.reset();
		_count = Count{ .pattern = counting.pattern, .flags = counting.flags, .from = 0, .search = searchFor(counting.pattern, counting.flags) };
	}

	if (counting.readFailed || counting.countedUpTo >= _source->size())
	{
		_count.reset();
		return;
	}

	_count->from = counting.countedUpTo;
	_step.emplace("Text search");
	_step->start([search = _count->search, from = _count->from, end = _source->size()](const std::atomic<bool>& cancelled) {
		return std::optional{ searchForward(*search, from, end, false, cancelled) };
	}, _onStepFinished);
}

std::shared_ptr<const CTextBlockSearch> CBackgroundTextSearch::searchFor(const MatchCounting::Pattern& pattern, QTextDocument::FindFlags flags) const
{
	return std::make_shared<const CTextBlockSearch>(*_source, _decoder, CTextMatcher{ pattern, flags, _wordChars });
}

bool CBackgroundTextSearch::startFindStep()
{
	Find& find = *_find;
	const bool backward = find.backward();
	const auto partDone = [&] { return backward ? find.position <= find.end : find.position >= find.end; };

	if (partDone() && find.wrapAround && !find.wrappedAround)
	{
		find.wrappedAround = true;
		find.position = backward ? _source->size() : 0;
		find.end = find.from;
	}
	if (partDone())
		return false;

	_step.emplace("Text search");
	_step->start([search = find.search, from = find.position, end = find.end, backward](const std::atomic<bool>& cancelled) {
		return std::optional{ backward ? searchBackward(*search, from, end, cancelled) : searchForward(*search, from, end, true, cancelled) };
	}, _onStepFinished);
	return true;
}

CBackgroundTextSearch::Step CBackgroundTextSearch::takeStep()
{
	Step step = _step->result().value_or(Step{ .readFailed = true });
	_step.reset();
	return step;
}

CBackgroundTextSearch::Step CBackgroundTextSearch::searchForward(const CTextBlockSearch& search, int64_t from, int64_t end, bool firstMatchOnly, const std::atomic<bool>& cancelled)
{
	const QDeadlineTimer deadline{ stepDuration };
	Step step{ .reached = from };
	do
	{
		const std::optional<CTextBlockSearch::Matches> found = search.matchesStartingIn(step.reached, std::min(step.reached + blockSize, end));
		if (!found)
		{
			step.readFailed = true;
			break;
		}

		step.matches.insert(step.matches.end(), found->ranges.begin(), found->ranges.end());
		step.reached = found->nextFrom;
		step.gaveUp |= found->gaveUp;
		if (firstMatchOnly && !step.matches.empty())
			break;
	} while (step.reached < end && step.matches.size() < maxStepMatches && !cancelled && !deadline.hasExpired());

	return step;
}

CBackgroundTextSearch::Step CBackgroundTextSearch::searchBackward(const CTextBlockSearch& search, int64_t from, int64_t end, const std::atomic<bool>& cancelled)
{
	const QDeadlineTimer deadline{ stepDuration };
	Step step{ .reached = from };
	do
	{
		const int64_t blockStart = std::max(step.reached - blockSize, end);
		const std::optional<CTextBlockSearch::Matches> found = search.matchesStartingIn(blockStart, step.reached);
		if (!found)
		{
			step.readFailed = true;
			break;
		}

		step.reached = blockStart;
		step.gaveUp |= found->gaveUp;
		if (!found->ranges.empty())
		{
			step.matches.push_back(found->ranges.back());
			break;
		}
	} while (step.reached > end && !cancelled && !deadline.hasExpired());

	return step;
}
