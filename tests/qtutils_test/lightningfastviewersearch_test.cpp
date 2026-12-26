#include "widgets/clightningfastviewer.h"
#include "qtcore_helpers/catch_qt.hpp"


// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QByteArray>
#include <QDeadlineTimer>
#include <QRegularExpression>
#include <QString>
RESTORE_COMPILER_WARNINGS

#include <cstdint>
#include <utility>
#include <vector>

// The literal count searches in chunks of this many characters
static constexpr qsizetype chunkSize = 1 << 20;

static std::vector<int64_t> storedStarts(const CLightningFastViewerWidget& viewer)
{
	std::vector<int64_t> starts;
	if (const auto matches = viewer.countedMatches())
	{
		for (const MatchRange& match : *matches)
			starts.push_back(match.start);
	}
	return starts;
}

// Counts with an expired deadline, so each call does the least it can; fails after maxSteps calls
template <typename Pattern>
static MatchCount countInSteps(CLightningFastViewerWidget& viewer, const Pattern& pattern, QTextDocument::FindFlags options, int maxSteps, int* steps = nullptr)
{
	MatchCount count;
	int calls = 0;
	do
	{
		count = viewer.countMatches(pattern, options, QDeadlineTimer{});
		++calls;
	} while (!count.complete() && calls < maxSteps);

	REQUIRE(count.complete());
	if (steps)
		*steps = calls;
	return count;
}

template <typename Pattern>
static MatchCount countAtOnce(CLightningFastViewerWidget& viewer, const Pattern& pattern, QTextDocument::FindFlags options = {})
{
	const MatchCount count = viewer.countMatches(pattern, options, QDeadlineTimer{ QDeadlineTimer::Forever });
	REQUIRE(count.complete());
	return count;
}

TEST_CASE("Literal count finds a match that crosses a chunk boundary", "[lightningviewer][count]")
{
	QString text(chunkSize + 10, u'x');
	text.replace(chunkSize - 1, 3, QStringLiteral("abc"));

	CLightningFastViewerWidget viewer;
	viewer.setText(text);

	int steps = 0;
	const MatchCount count = countInSteps(viewer, QStringLiteral("abc"), QTextDocument::FindCaseSensitively, 10, &steps);
	CHECK(steps == 2);
	CHECK(count.total == 1);
	CHECK(storedStarts(viewer) == std::vector<int64_t>{ chunkSize - 1 });
}

TEST_CASE("Literal count in steps finds what one pass finds", "[lightningviewer][count]")
{
	QString text;
	for (int i = 0; i < 800'000; ++i)
		text += QStringLiteral("ab ");

	CLightningFastViewerWidget onePass;
	onePass.setText(text);
	const MatchCount expected = countAtOnce(onePass, QStringLiteral("ab"));
	REQUIRE(expected.total == 800'000);

	CLightningFastViewerWidget stepped;
	stepped.setText(text);
	const MatchCount count = countInSteps(stepped, QStringLiteral("ab"), {}, 10);
	CHECK(count.total == expected.total);
	CHECK(count.stored == expected.stored);
	CHECK(storedStarts(stepped) == storedStarts(onePass));
}

TEST_CASE("Count resumes while the current match lies before the counted part", "[lightningviewer][count]")
{
	QString text(3 * chunkSize, u'x');
	text.replace(0, 2, QStringLiteral("ab"));
	text.replace(text.size() - 2, 2, QStringLiteral("ab"));

	CLightningFastViewerWidget viewer;
	viewer.setText(text);
	REQUIRE(viewer.find(QStringLiteral("ab")) == FindResult::Found);

	const MatchCount count = countInSteps(viewer, QStringLiteral("ab"), {}, 10);
	CHECK(count.total == 2);
	CHECK(count.number == 1);
}

TEST_CASE("Whole words skip a rejected match by one position", "[lightningviewer][count]")
{
	CLightningFastViewerWidget viewer;
	viewer.setText(QStringLiteral("aaa aa"));

	countAtOnce(viewer, QStringLiteral("aa"), QTextDocument::FindWholeWords);
	CHECK(storedStarts(viewer) == std::vector<int64_t>{ 4 });
}

TEST_CASE("Case sensitivity selects the matches counted", "[lightningviewer][count]")
{
	CLightningFastViewerWidget viewer;
	viewer.setText(QStringLiteral("Foo foo FOO"));

	CHECK(countAtOnce(viewer, QStringLiteral("foo")).total == 3);
	CHECK(countAtOnce(viewer, QStringLiteral("foo"), QTextDocument::FindCaseSensitively).total == 1);
}

TEST_CASE("Regex count skips empty matches and resumes past them", "[lightningviewer][count][regex]")
{
	const QRegularExpression pattern{ QStringLiteral("x*") };

	CLightningFastViewerWidget onePass;
	onePass.setText(QStringLiteral("axxbx"));
	CHECK(countAtOnce(onePass, pattern).total == 2);
	CHECK(storedStarts(onePass) == std::vector<int64_t>{ 1, 4 });

	CLightningFastViewerWidget stepped;
	stepped.setText(QStringLiteral("axxbx"));
	countInSteps(stepped, pattern, {}, 20);
	CHECK(storedStarts(stepped) == storedStarts(onePass));
}

TEST_CASE("Hex mode folds case per byte and finds nothing past Latin-1", "[lightningviewer][count][hex]")
{
	CLightningFastViewerWidget viewer;
	viewer.setData(QByteArray{ "\x00" "AbC abc\xFF", 9 });

	CHECK(countAtOnce(viewer, QStringLiteral("ABC")).total == 2);
	CHECK(countAtOnce(viewer, QStringLiteral("ABC"), QTextDocument::FindCaseSensitively).total == 0);

	const MatchCount beyondLatin1 = countAtOnce(viewer, QStringLiteral("ā"));
	CHECK(beyondLatin1.total == 0);
	CHECK(viewer.find(QStringLiteral("ā")) == FindResult::NotFound);
}

TEST_CASE("Matches past the cap are counted and found but not stored", "[lightningviewer][count][cap]")
{
	CLightningFastViewerWidget viewer;
	viewer.setMaxStoredMatches(3);
	viewer.setText(QStringLiteral("a a a a a"));

	const MatchCount count = countAtOnce(viewer, QStringLiteral("a"));
	CHECK(count.total == 5);
	CHECK(count.stored == 3);
	CHECK(storedStarts(viewer) == std::vector<int64_t>{ 0, 2, 4 });

	// Without every match stored, find() scans and reaches the unstored ones
	for (int i = 0; i < 5; ++i)
		REQUIRE(viewer.find(QStringLiteral("a"), {}, true) == FindResult::Found);
	CHECK(countAtOnce(viewer, QStringLiteral("a")).number == 0); // The fifth match, at 8, is not stored
	CHECK(viewer.find(QStringLiteral("a"), {}, true) == FindResult::FoundAfterWrapAround);
}

TEST_CASE("Find steps through the counted matches once the count is complete", "[lightningviewer][find]")
{
	CLightningFastViewerWidget viewer;
	viewer.setText(QStringLiteral("aaaa"));
	const QString pattern = QStringLiteral("aa");
	REQUIRE(countAtOnce(viewer, pattern).total == 2); // At 0 and 2; the overlapping one at 1 is not counted

	const auto findAndNumber = [&](QTextDocument::FindFlags options) {
		const FindResult result = viewer.find(pattern, options, true);
		return std::pair{ result, countAtOnce(viewer, pattern).number };
	};

	CHECK(findAndNumber({}) == std::pair{ FindResult::Found, int64_t{ 1 } });
	CHECK(findAndNumber({}) == std::pair{ FindResult::Found, int64_t{ 2 } });
	CHECK(findAndNumber({}) == std::pair{ FindResult::FoundAfterWrapAround, int64_t{ 1 } });
	CHECK(findAndNumber(QTextDocument::FindBackward) == std::pair{ FindResult::FoundAfterWrapAround, int64_t{ 2 } });
	// A scanning backward search from 2 would stop at the overlapping match at 1
	CHECK(findAndNumber(QTextDocument::FindBackward) == std::pair{ FindResult::Found, int64_t{ 1 } });
}

TEST_CASE("Find through the counted regex matches", "[lightningviewer][find][regex]")
{
	CLightningFastViewerWidget viewer;
	viewer.setText(QStringLiteral("b1 B22 b333"));
	const QRegularExpression pattern{ QStringLiteral("b\\d+") };
	REQUIRE(countAtOnce(viewer, pattern).total == 3); // Case-insensitive by default

	REQUIRE(viewer.find(pattern, QTextDocument::FindBackward, true) == FindResult::Found);
	CHECK(countAtOnce(viewer, pattern).number == 3);
}

TEST_CASE("Matches overlapping a range", "[findresult]")
{
	MatchList matches;
	for (const MatchRange match : { MatchRange{ 0, 2 }, MatchRange{ 5, 3 }, MatchRange{ 10, 1 } })
		matches.push_back(match);

	const auto startsOverlapping = [&](int64_t from, int64_t to) {
		std::vector<int64_t> starts;
		const MatchIndexRange overlapping = matchesOverlapping(matches, from, to);
		for (size_t i = overlapping.first; i < overlapping.first + overlapping.count; ++i)
			starts.push_back(matches[i].start);
		return starts;
	};

	CHECK(startsOverlapping(0, 1) == std::vector<int64_t>{ 0 });
	CHECK(startsOverlapping(1, 6) == std::vector<int64_t>{ 0, 5 });
	CHECK(startsOverlapping(2, 5).empty()); // Touching both ends, overlapping neither
	CHECK(startsOverlapping(7, 11) == std::vector<int64_t>{ 5, 10 });
	CHECK(startsOverlapping(11, 20).empty());
	CHECK(matchesOverlapping(matches, 11, 20) == MatchIndexRange{}); // Equal wherever nothing overlaps: a view compares it with what it shows
}

TEST_CASE("Matches overlapping a range of a long list", "[findresult]")
{
	MatchList matches;
	for (int64_t i = 0; i < 1000; ++i)
		matches.push_back({ i * 10, 3 });

	for (int64_t i = 0; i < 1000; ++i)
	{
		const size_t index = static_cast<size_t>(i);
		REQUIRE(matchesOverlapping(matches, i * 10 + 2, i * 10 + 3) == MatchIndexRange{ index, 1 }); // The match's last character
		REQUIRE(matchesOverlapping(matches, i * 10 + 3, i * 10 + 4).empty()); // The one after it
		REQUIRE(matchesOverlapping(matches, i * 10 + 3, i * 10 + 25) == (i < 998 ? MatchIndexRange{ index + 1, 2 } : i == 998 ? MatchIndexRange{ 999, 1 } : MatchIndexRange{}));
	}
}
