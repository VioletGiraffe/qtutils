#include "qtcore_helpers/catch_qt.hpp"
#include "qtcore_helpers/displayformatting.hpp"

#include <stdint.h>

TEST_CASE("fileSizeToString: a value that rounds up to the next unit is shown in that unit", "[displayformatting]")
{
	constexpr uint64_t K = 1024, M = 1024 * K, G = 1024 * M;
	const FileSizeFormat largestUnit{ .significantPlaces = 0, .decimalPlaces = 2 };

	CHECK(fileSizeToString(M - 1, largestUnit) == "1.00 MiB");
	CHECK(fileSizeToString(M - 6, largestUnit) == "1023.99 KiB");
	CHECK(fileSizeToString(G - 1, largestUnit) == "1.00 GiB");
	CHECK(fileSizeToString(M - 1, { .maxUnit = 'K', .significantPlaces = 0, .decimalPlaces = 2 }) == "1024.00 KiB"); // no larger unit allowed

	// Four digits of the whole part fit by default
	CHECK(fileSizeToString(M - 1) == "1024.0 KiB");
	CHECK(fileSizeToString(9999 * K + 1000) == "9.8 MiB");
	CHECK(fileSizeToString(9999 * K + 900) == "9999.9 KiB");

	CHECK_FALSE(fileSizeToString(UINT64_MAX, largestUnit).isEmpty());
}

TEST_CASE("fileSizeToShortString: the largest unit that fits as one letter", "[displayformatting]")
{
	constexpr uint64_t K = 1024, M = 1024 * K, G = 1024 * M;

	CHECK(fileSizeToShortString(0, 2) == "0B");
	CHECK(fileSizeToShortString(1023, 2) == "1023B"); // bytes have no decimals
	CHECK(fileSizeToShortString(K, 2) == "1.00K");
	CHECK(fileSizeToShortString(M - K, 2) == "1023.00K");
	CHECK(fileSizeToShortString(12 * M + 348 * K, 2) == "12.34M");
	CHECK(fileSizeToShortString(12 * M + 348 * K, 1) == "12.3M");
	CHECK(fileSizeToShortString(12 * M + 348 * K, 0) == "12M");
	CHECK(fileSizeToShortString(3 * G + 512 * M, 2) == "3.50G");
}

TEST_CASE("millisecondsToClockString: hours only when there are any", "[displayformatting]")
{
	CHECK(millisecondsToClockString(0) == "0:00");
	CHECK(millisecondsToClockString(7999) == "0:07");
	CHECK(millisecondsToClockString((12 * 60 + 34) * 1000) == "12:34");
	CHECK(millisecondsToClockString(3599999) == "59:59");
	CHECK(millisecondsToClockString(3600000) == "1:00:00");
	CHECK(millisecondsToClockString((26 * 3600 + 2 * 60 + 3) * 1000) == "26:02:03");
}
