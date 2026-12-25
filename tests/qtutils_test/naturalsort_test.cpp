#include "qtcore_helpers/catch_qt.hpp"
#include "utils/naturalsorting/cnaturalsorterqcollator.h"


// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QString>
RESTORE_COMPILER_WARNINGS

#include <set>
#include <vector>

namespace {

using NameSet = std::set<QString, NaturalSort::MapKeyLess>;

}

TEST_CASE("NaturalSort::MapKeyLess: keys are in case-insensitive natural order", "[naturalsort]")
{
	const NameSet names{ QStringLiteral("Trip 10"), QStringLiteral("beach"), QStringLiteral("Trip 2"), QStringLiteral("Alps") };
	CHECK(std::vector<QString>(names.begin(), names.end())
		== std::vector<QString>{ QStringLiteral("Alps"), QStringLiteral("beach"), QStringLiteral("Trip 2"), QStringLiteral("Trip 10") });
}

TEST_CASE("NaturalSort::MapKeyLess: only identical strings are the same key", "[naturalsort]")
{
	const NameSet names{ QStringLiteral("trip"), QStringLiteral("Trip"), QStringLiteral("1"), QStringLiteral("01"), QString{} };
	CHECK(names.size() == 5);
	CHECK(names.contains(QStringLiteral("Trip")));
	CHECK_FALSE(names.contains(QStringLiteral("TRIP")));
	CHECK_FALSE(names.contains(QStringLiteral("001")));

	CHECK_FALSE(NaturalSort::MapKeyLess{}(QStringLiteral("trip"), QStringLiteral("trip")));
}
