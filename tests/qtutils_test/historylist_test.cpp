#include "historylist/chistorylist.h"
#include "qtcore_helpers/catch_qt.hpp"

#include <deque>
#include <string>
#include <vector>

namespace {

using History = CHistoryList<std::string>;
using Items = std::deque<std::string>;

History historyWith(const std::vector<std::string>& items, size_t currentIndex)
{
	History history;
	history.assign(items);
	history.setCurrentIndex(currentIndex);
	return history;
}

}

TEST_CASE("CHistoryList: a new item goes to the end and becomes current", "[historylist]")
{
	History history;
	CHECK(history.empty());
	CHECK_FALSE(history.historyLocationSet());

	history.addLatest("a");
	history.addLatest("b");
	CHECK(history.list() == Items{ "a", "b" });
	CHECK(history.currentItem() == "b");
	CHECK(history.isAtEnd());

	// The current item again: no change
	history.addLatest("b");
	CHECK(history.list() == Items{ "a", "b" });

	// An item from further back moves to the end
	history.addLatest("a");
	CHECK(history.list() == Items{ "b", "a" });
	CHECK(history.currentItem() == "a");
}

TEST_CASE("CHistoryList: a new item after going back is reached from the item it was opened from", "[historylist]")
{
	auto history = historyWith({ "a", "b", "c", "d" }, 1);
	history.addLatest("new");
	CHECK(history.list() == Items{ "c", "d", "a", "b", "new" });
	CHECK(history.currentItem() == "new");
	CHECK(history.navigateBack() == "b");
}

TEST_CASE("CHistoryList: adding an item of the list itself", "[historylist]")
{
	// The reference must not be read after the list has been rearranged
	for (size_t currentIndex = 0; currentIndex < 5; ++currentIndex)
	{
		for (size_t addedIndex = 0; addedIndex < 5; ++addedIndex)
		{
			CAPTURE(currentIndex, addedIndex);
			auto history = historyWith({ "a", "b", "c", "d", "e" }, currentIndex);
			auto expected = history;
			const std::string copy = history[addedIndex];

			expected.addLatest(copy);
			history.addLatest(history[addedIndex]);
			CHECK(history.list() == expected.list());
			CHECK(history.currentItem() == copy);
			CHECK(history.size() == 5);
		}
	}
}

TEST_CASE("CHistoryList: going back after adding an item leads to the item that was current", "[historylist]")
{
	const std::vector<std::string> items{ "a", "b", "c", "d", "e" };
	for (size_t currentIndex = 0; currentIndex < items.size(); ++currentIndex)
	{
		for (const std::string added : { "a", "b", "c", "d", "e", "new" })
		{
			CAPTURE(currentIndex, added);
			if (added == items[currentIndex])
				continue;

			auto history = historyWith(items, currentIndex);
			history.addLatest(added);
			CHECK(history.isAtEnd());
			CHECK(history.currentItem() == added);
			CHECK(history.navigateBack() == items[currentIndex]);
		}
	}

	// The items that were ahead of the cursor come first
	auto history = historyWith(items, 1);
	history.addLatest("a");
	CHECK(history.list() == Items{ "c", "d", "e", "b", "a" });
}

TEST_CASE("CHistoryList: the oldest items are dropped past the maximum size", "[historylist]")
{
	History history{ 2 };
	history.addLatest("a");
	history.addLatest("b");
	history.addLatest("c");
	CHECK(history.list() == Items{ "b", "c" });
	CHECK(history.currentItem() == "c");

	history.assign(std::vector<std::string>{ "x", "y", "x", "z" });
	CHECK(history.list() == Items{ "x", "z" });

	// After going back, the first of the items ahead of the cursor is the one dropped
	History longerHistory{ 4 };
	longerHistory.assign(std::vector<std::string>{ "a", "b", "c", "d" });
	longerHistory.setCurrentIndex(1);
	longerHistory.addLatest("new");
	CHECK(longerHistory.list() == Items{ "d", "a", "b", "new" });
	CHECK(longerHistory.navigateBack() == "b");
}

TEST_CASE("CHistoryList: assign() replaces the whole history", "[historylist]")
{
	auto history = historyWith({ "a", "b", "c" }, 0);
	history.assign({ "x", "y", "x" });
	CHECK(history.list() == Items{ "y", "x" });
	CHECK(history.currentItem() == "x");

	history.assign({});
	CHECK(history.empty());
	CHECK_FALSE(history.historyLocationSet());
}

TEST_CASE("CHistoryList: a default value can be the first item", "[historylist]")
{
	CHistoryList<int> history;
	history.addLatest(0);
	CHECK(history.list() == std::deque<int>{ 0 });
}

TEST_CASE("CHistoryList: a cleared list has no current location", "[historylist]")
{
	History history;
	history.addLatest("a");
	CHECK(history.historyLocationSet());

	history.clear();
	CHECK_FALSE(history.historyLocationSet());
	CHECK(history.currentItem().empty());

	history.addLatest("b");
	CHECK(history.currentItem() == "b");
	CHECK(history.historyLocationSet());
}
