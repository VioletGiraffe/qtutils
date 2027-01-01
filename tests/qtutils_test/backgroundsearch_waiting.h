#pragma once

#include "widgets/findresult.h"
#include "qtcore_helpers/catch_qt.hpp"

DISABLE_COMPILER_WARNINGS
#include <QDeadlineTimer>
RESTORE_COMPILER_WARNINGS

#include <chrono>
#include <thread>

// Calls step() until done(result) is true for what it returns, and returns that; fails after a while
template <typename Step, typename Done>
auto stepUntil(Step step, Done done)
{
	const QDeadlineTimer timeout{ std::chrono::seconds{ 20 } };
	auto result = step();
	while (!done(result))
	{
		REQUIRE(!timeout.hasExpired());
		std::this_thread::sleep_for(std::chrono::milliseconds{ 1 });
		result = step();
	}
	return result;
}

// The final result of a find that returned 'result', on a viewer or a search interface
template <typename Searched>
FindResult waitForFind(Searched& searched, FindResult result)
{
	if (result != FindResult::Searching)
		return result;
	return stepUntil([&searched] { return searched.continueFind(); }, [](FindResult latest) { return latest != FindResult::Searching; });
}

// The complete count. countStep(): one call of countMatches().
template <typename CountStep>
MatchCount waitForCount(CountStep countStep)
{
	return stepUntil(countStep, [](const MatchCount& count) { return count.complete(); });
}
