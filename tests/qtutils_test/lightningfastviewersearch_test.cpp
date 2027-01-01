#include "backgroundsearch_waiting.h"

#include "widgets/clightningfastviewer.h"
#include "widgets/searchmatchstyle.h"
#include "qtcore_helpers/catch_qt.hpp"


// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QByteArray>
#include <QColor>
#include <QDeadlineTimer>
#include <QImage>
#include <QPalette>
#include <QRegularExpression>
#include <QScrollBar>
#include <QString>
RESTORE_COMPILER_WARNINGS

#include <cstdint>
#include <cstdlib>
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

// Finds as find(), waiting for the result of a search in the background
template <typename Pattern>
static FindResult findAndWait(CLightningFastViewerWidget& viewer, const Pattern& pattern)
{
	return waitForFind(viewer, viewer.find(pattern));
}

template <typename Pattern>
static MatchCount countAtOnce(CLightningFastViewerWidget& viewer, const Pattern& pattern, QTextDocument::FindFlags options = {})
{
	return waitForCount([&] { return viewer.countMatches(pattern, options, QDeadlineTimer{ QDeadlineTimer::Forever }); });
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

TEST_CASE("An emoji is found in a long text when case is ignored", "[lightningviewer][find][count]")
{
	CLightningFastViewerWidget viewer;
	viewer.setText(QString{ 1000, u'x' } + QStringLiteral("Hello 😀 hello 😀"));
	const QString pattern = QStringLiteral("hello 😀");

	REQUIRE(viewer.find(pattern) == FindResult::Found);
	const MatchCount count = countAtOnce(viewer, pattern);
	CHECK(count.total == 2);
	CHECK(count.number == 1);
}

TEST_CASE("A regex too complex for the text is told from one not found", "[lightningviewer][find][count][regex]")
{
	CLightningFastViewerWidget viewer;
	viewer.setText(QString{ 40, u'a' } + QStringLiteral("! b b"));
	const QRegularExpression complex{ QStringLiteral("(a+)+$|b") };

	CHECK(viewer.find(complex, {}, true) == FindResult::GaveUp);
	const MatchCount count = countAtOnce(viewer, complex);
	CHECK(count.gaveUp);
	CHECK(count.total == 0);
	CHECK(viewer.find(complex, {}, true) == FindResult::GaveUp); // Nor does the complete count tell that there is no match

	viewer.moveToEnd(); // At the last "b"
	CHECK(viewer.find(complex, {}, true) == FindResult::Found);

	const QRegularExpression absent{ QStringLiteral("c+") };
	CHECK(viewer.find(absent, {}, true) == FindResult::NotFound);
	CHECK(!countAtOnce(viewer, absent).gaveUp);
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
	CHECK(findAndWait(viewer, QStringLiteral("ā")) == FindResult::NotFound);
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

static void showSized(CLightningFastViewerWidget& viewer)
{
	viewer.setAttribute(Qt::WA_DontShowOnScreen);
	viewer.resize(600, 400);
	viewer.show();
}

// The rows of the viewport with a pixel of this colour
static std::vector<int> rowsPainted(CLightningFastViewerWidget& viewer, const QColor& color)
{
	const QImage image = viewer.viewport()->grab().toImage();
	std::vector<int> rows;
	for (int y = 0; y < image.height(); ++y)
	{
		for (int x = 0; x < image.width(); ++x)
		{
			if (image.pixel(x, y) == color.rgb())
			{
				rows.push_back(y);
				break;
			}
		}
	}
	return rows;
}

TEST_CASE("Current match has its own fill and frame and a line band", "[lightningviewer][highlight]")
{
	CLightningFastViewerWidget viewer;
	showSized(viewer);
	const QString text = QStringLiteral("some text\n").repeated(4) + QStringLiteral("a needle\n") + QStringLiteral("some text\n").repeated(4) + QStringLiteral("a needle\n");
	if (GENERATE(false, true))
		viewer.setData(text.toLatin1());
	else
		viewer.setText(text);
	const QColor band = SearchMatchStyle::currentLineBand(viewer.palette().color(QPalette::Base));

	CHECK(rowsPainted(viewer, SearchMatchStyle::currentFill).empty());
	REQUIRE(findAndWait(viewer, QStringLiteral("needle")) == FindResult::Found);
	const std::vector<int> matchRows = rowsPainted(viewer, SearchMatchStyle::currentFill);
	CHECK(!matchRows.empty());
	CHECK(!rowsPainted(viewer, SearchMatchStyle::currentFrame).empty());
	CHECK(!rowsPainted(viewer, band).empty());
	CHECK(rowsPainted(viewer, SearchMatchStyle::otherFill).empty());

	viewer.setCountedMatchesHighlighted(true);
	REQUIRE(countAtOnce(viewer, QStringLiteral("needle")).total == 2);
	CHECK(!rowsPainted(viewer, SearchMatchStyle::otherFill).empty());
	CHECK(rowsPainted(viewer, SearchMatchStyle::currentFill) == matchRows);

	viewer.setCountedMatchesHighlighted(false);
	CHECK(rowsPainted(viewer, SearchMatchStyle::otherFill).empty());
	CHECK(rowsPainted(viewer, SearchMatchStyle::currentFill) == matchRows);

	viewer.clearMatchMarks();
	CHECK(rowsPainted(viewer, SearchMatchStyle::currentFill).empty());
	CHECK(rowsPainted(viewer, SearchMatchStyle::currentFrame).empty());
	CHECK(rowsPainted(viewer, band).empty());

	// Continues from the match whose mark was cleared
	REQUIRE(findAndWait(viewer, QStringLiteral("needle")) == FindResult::Found);
	const std::vector<int> nextMatchRows = rowsPainted(viewer, SearchMatchStyle::currentFill);
	REQUIRE(!nextMatchRows.empty());
	CHECK(nextMatchRows.front() > matchRows.back());
}

TEST_CASE("Find in the viewer scrolls only to a match out of view and shows its context", "[lightningviewer][scroll]")
{
	CLightningFastViewerWidget viewer;
	showSized(viewer);
	viewer.setWordWrap(false);
	const QString filler = QStringLiteral("line\n").repeated(100);
	const QString farRight = QString{ 300, u'.' } + QStringLiteral("needle") + QString{ 300, u'.' } + u'\n';
	viewer.setText(QStringLiteral("needle\n") + filler + farRight + QStringLiteral("needle\n") + filler);
	const QScrollBar& vertical = *viewer.verticalScrollBar();
	const QScrollBar& horizontal = *viewer.horizontalScrollBar();

	REQUIRE(viewer.find(QStringLiteral("needle")) == FindResult::Found);
	CHECK(vertical.value() == 0);

	REQUIRE(viewer.find(QStringLiteral("needle")) == FindResult::Found);
	const int scrolled = vertical.value();
	CHECK(scrolled == 101 - vertical.pageStep() / 3);
	// All of the match is in view, in the middle
	const int charWidth = horizontal.singleStep();
	const int matchCenter = 303 * charWidth - horizontal.value();
	CHECK(std::abs(matchCenter - horizontal.pageStep() / 2) <= charWidth);

	REQUIRE(viewer.find(QStringLiteral("needle")) == FindResult::Found);
	CHECK(vertical.value() == scrolled);
	CHECK(horizontal.value() == 0);
}
