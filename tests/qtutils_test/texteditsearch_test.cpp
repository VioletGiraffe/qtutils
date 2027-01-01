#include "widgets/searchinterfaces.h"
#include "widgets/searchmatchstyle.h"
#include "qtcore_helpers/catch_qt.hpp"


// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QAbstractTextDocumentLayout>
#include <QColor>
#include <QDeadlineTimer>
#include <QImage>
#include <QPalette>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QScrollBar>
#include <QString>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextEdit>
#include <QTextLayout>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <utility>
#include <variant>
#include <vector>

using Pattern = std::variant<QString, QRegularExpression>;

static std::vector<std::pair<int64_t, int64_t>> rangesOf(const MatchList& matches)
{
	std::vector<std::pair<int64_t, int64_t>> ranges;
	for (const MatchRange& match : matches)
		ranges.emplace_back(match.start, match.length);
	return ranges;
}

// The non-empty matches a forward QTextDocument::find() steps through, one call per match
static std::vector<std::pair<int64_t, int64_t>> matchesByDocumentFind(const QTextDocument& document, const Pattern& pattern, QTextDocument::FindFlags flags)
{
	std::vector<std::pair<int64_t, int64_t>> ranges;
	for (int from = 0;;)
	{
		const QTextCursor match = std::visit([&](const auto& expression) { return document.find(expression, from, flags); }, pattern);
		if (match.isNull())
			return ranges;

		if (match.hasSelection())
			ranges.emplace_back(match.selectionStart(), match.selectionEnd() - match.selectionStart());
		from = match.selectionEnd() + (match.hasSelection() ? 0 : 1);
	}
}

static MatchCount count(CTextEditSearchInterface<QPlainTextEdit>& search, const Pattern& pattern, QTextDocument::FindFlags flags, QDeadlineTimer deadline)
{
	return std::visit([&](const auto& expression) { return search.countMatches(expression, flags, deadline, false); }, pattern);
}

TEST_CASE("Count finds what QTextDocument::find steps through", "[texteditsearch][count]")
{
	struct Case
	{
		std::string name;
		QString text;
		Pattern pattern;
		QTextDocument::FindFlags flags;
	};

	const QString text = QStringLiteral("Foo foo\nfoofoo bar_foo\n\nfoo") + QChar::Nbsp + QStringLiteral("bar FOO");
	const std::vector<Case> cases{
		{ "literal, case-insensitive", text, QStringLiteral("foo"), {} },
		{ "literal, case-sensitive", text, QStringLiteral("foo"), QTextDocument::FindCaseSensitively },
		{ "literal, whole words", text, QStringLiteral("foo"), QTextDocument::FindWholeWords },
		{ "literal across a non-breaking space", text, QStringLiteral("foo bar"), {} },
		{ "regex anchored at block starts", text, QRegularExpression{ QStringLiteral("^f\\w*") }, {} },
		{ "regex with empty matches", text, QRegularExpression{ QStringLiteral("o*") }, {} },
		{ "regex with a lookbehind", text, QRegularExpression{ QStringLiteral("(?<=_)foo") }, QTextDocument::FindCaseSensitively },
		{ "regex, whole words", text, QRegularExpression{ QStringLiteral("fo+") }, QTextDocument::FindWholeWords },
	};

	for (const Case& testCase : cases)
	{
		INFO(testCase.name);
		QPlainTextEdit view;
		view.setPlainText(testCase.text);
		const auto expected = matchesByDocumentFind(*view.document(), testCase.pattern, testCase.flags);
		REQUIRE_FALSE(expected.empty());

		CTextEditSearchInterface<QPlainTextEdit> onePass{ view };
		const MatchCount total = count(onePass, testCase.pattern, testCase.flags, QDeadlineTimer{ QDeadlineTimer::Forever });
		CHECK(total.complete());
		CHECK(total.total == static_cast<int64_t>(expected.size()));
		CHECK(rangesOf(*onePass.countedMatches()) == expected);

		// An expired deadline stops after each match
		CTextEditSearchInterface<QPlainTextEdit> stepped{ view };
		int steps = 0;
		for (MatchCount step; !step.complete() || steps == 0; ++steps)
		{
			step = count(stepped, testCase.pattern, testCase.flags, QDeadlineTimer{});
			REQUIRE(steps < 100);
		}
		CHECK(rangesOf(*stepped.countedMatches()) == expected);
	}
}

TEST_CASE("Count starts over once the text changes", "[texteditsearch][count]")
{
	QPlainTextEdit view;
	view.setPlainText(QStringLiteral("foo foo"));
	CTextEditSearchInterface<QPlainTextEdit> search{ view };

	const QDeadlineTimer noDeadline{ QDeadlineTimer::Forever };
	REQUIRE(search.countMatches(QStringLiteral("foo"), {}, noDeadline, false).total == 2);

	QTextCursor{ view.document() }.insertText(QStringLiteral("foo "));
	CHECK(search.countMatches(QStringLiteral("foo"), {}, noDeadline, false).total == 3);
}

TEST_CASE("Find steps through the counted matches of a text edit", "[texteditsearch][find]")
{
	QPlainTextEdit view;
	view.setPlainText(QStringLiteral("aaaa"));
	CTextEditSearchInterface<QPlainTextEdit> search{ view };
	const QString pattern = QStringLiteral("aa");
	const QDeadlineTimer noDeadline{ QDeadlineTimer::Forever };
	REQUIRE(search.countMatches(pattern, {}, noDeadline, false).total == 2); // At 0 and 2; the overlapping one at 1 is not counted

	const auto findAndNumber = [&](QTextDocument::FindFlags flags) {
		const FindResult result = search.find(pattern, flags);
		return std::pair{ result, search.countMatches(pattern, {}, noDeadline, false).number };
	};

	CHECK(findAndNumber({}) == std::pair{ FindResult::Found, int64_t{ 1 } });
	CHECK(findAndNumber({}) == std::pair{ FindResult::Found, int64_t{ 2 } });
	CHECK(findAndNumber({}) == std::pair{ FindResult::FoundAfterWrapAround, int64_t{ 1 } });
	CHECK(findAndNumber(QTextDocument::FindBackward) == std::pair{ FindResult::FoundAfterWrapAround, int64_t{ 2 } });
	// QTextDocument::find() backward from 2 would stop at the overlapping match at 1
	CHECK(findAndNumber(QTextDocument::FindBackward) == std::pair{ FindResult::Found, int64_t{ 1 } });
}

TEST_CASE("An emoji is found in a long line of a text edit when case is ignored", "[texteditsearch][find][count]")
{
	QPlainTextEdit view;
	view.setPlainText(QString{ 1000, u'x' } + QStringLiteral("Hello. 😀 hello. 😀 helloX 😀"));
	const QString pattern = QStringLiteral("hello. 😀");

	CTextEditSearchInterface<QPlainTextEdit> search{ view };
	CHECK(search.find(pattern, {}) == FindResult::Found);
	CHECK(view.textCursor().selectionStart() == 1000);
	const MatchCount count = search.countMatches(pattern, {}, QDeadlineTimer{ QDeadlineTimer::Forever }, false);
	CHECK(count.total == 2);
	CHECK(count.number == 1);
	CHECK(search.find(pattern, {}) == FindResult::Found);
	CHECK(view.textCursor().selectionStart() == 1010);
	CHECK(search.find(pattern, QTextDocument::FindBackward) == FindResult::Found);
	CHECK(view.textCursor().selectionStart() == 1000);
}

TEST_CASE("Whole words with an emoji are found past a part of a word that an emoji follows", "[texteditsearch][find][count]")
{
	QPlainTextEdit view;
	view.setPlainText(QString{ 1000, u'x' } + QStringLiteral("hello. 😀😀 hello. 😀"));
	const QString pattern = QStringLiteral("hello. 😀");

	CTextEditSearchInterface<QPlainTextEdit> search{ view };
	CHECK(search.find(pattern, QTextDocument::FindWholeWords) == FindResult::Found);
	CHECK(view.textCursor().selectionStart() == 1012);
	CHECK(search.countMatches(pattern, QTextDocument::FindWholeWords, QDeadlineTimer{ QDeadlineTimer::Forever }, false).total == 1);
}

TEST_CASE("A regex too complex for a line is told from one not found", "[texteditsearch][find][count]")
{
	const QString complexLine = QString{ 40, u'a' } + QStringLiteral("! b\n");
	const QRegularExpression complex{ QStringLiteral("(a+)+$|b") };
	const QDeadlineTimer noDeadline{ QDeadlineTimer::Forever };

	QPlainTextEdit view;
	CTextEditSearchInterface<QPlainTextEdit> search{ view };
	view.setPlainText(complexLine + QStringLiteral("text"));
	CHECK(search.find(complex, {}) == FindResult::GaveUp);
	CHECK(search.find(QRegularExpression{ QStringLiteral("c+") }, {}) == FindResult::NotFound);

	// The other lines are searched
	view.setPlainText(complexLine + QStringLiteral("b"));
	const MatchCount count = search.countMatches(complex, {}, noDeadline, false);
	CHECK(count.complete());
	CHECK(count.gaveUp);
	CHECK(count.total == 1);
	CHECK(search.find(complex, {}) == FindResult::Found);
}

TEST_CASE("A regex with empty matches is counted past an emoji", "[texteditsearch][count]")
{
	QPlainTextEdit view;
	view.setPlainText(QStringLiteral("x 😀 x"));
	CTextEditSearchInterface<QPlainTextEdit> search{ view };
	const MatchCount count = search.countMatches(QRegularExpression{ QStringLiteral("x*") }, {}, QDeadlineTimer{ QDeadlineTimer::Forever }, false);
	CHECK(count.total == 2);
	CHECK(!count.gaveUp);
}

// "line 0" to "line 199", with "needle" at the end of the lines given
static QString linesWithNeedleAt(const std::vector<int>& needleLines)
{
	QString text;
	for (int line = 0; line < 200; ++line)
		text += QStringLiteral("line %1%2\n").arg(line).arg(std::ranges::find(needleLines, line) != needleLines.end() ? QStringLiteral(" needle") : QString{});
	return text;
}

template <class TextEdit>
static void showWithText(TextEdit& view, const QString& text)
{
	view.setAttribute(Qt::WA_DontShowOnScreen);
	view.resize(400, 400);
	view.setPlainText(text);
	view.show();
	view.document()->documentLayout()->documentSize(); // Finishes the layout, which QTextEdit does in timed steps
}

template <class TextEdit>
static int64_t paintedPixels(TextEdit& view, const QColor& color)
{
	const QImage image = view.viewport()->grab().toImage();
	int64_t count = 0;
	for (int y = 0; y < image.height(); ++y)
	{
		for (int x = 0; x < image.width(); ++x)
			count += image.pixel(x, y) == color.rgb() ? 1 : 0;
	}
	return count;
}

TEMPLATE_TEST_CASE("Current match is marked while it stays selected", "[texteditsearch][highlight]", QPlainTextEdit, QTextEdit)
{
	TestType view;
	showWithText(view, linesWithNeedleAt({ 3, 5 }));
	CTextEditSearchInterface<TestType> search{ view };
	const QString pattern = QStringLiteral("needle");
	const QColor band = SearchMatchStyle::currentLineBand(view.palette().color(QPalette::Base));

	CHECK(paintedPixels(view, SearchMatchStyle::currentFill) == 0);

	REQUIRE(search.find(pattern, {}) == FindResult::Found);
	CHECK(view.textCursor().selectedText() == pattern);
	const int64_t matchPixels = paintedPixels(view, SearchMatchStyle::currentFill);
	const int64_t bandPixels = paintedPixels(view, band);
	CHECK(matchPixels > 0);
	CHECK(paintedPixels(view, SearchMatchStyle::currentFrame) > 0);
	CHECK(bandPixels > matchPixels); // Across the view
	CHECK(paintedPixels(view, SearchMatchStyle::otherFill) == 0);

	SECTION("With the other matches highlighted")
	{
		REQUIRE(search.countMatches(pattern, {}, QDeadlineTimer{ QDeadlineTimer::Forever }, true).total == 2);
		CHECK(paintedPixels(view, SearchMatchStyle::otherFill) > 0);
		CHECK(paintedPixels(view, SearchMatchStyle::currentFill) == matchPixels);
	}
	SECTION("Until the cursor moves - selecting the same text again does not restore it")
	{
		const QTextCursor match = view.textCursor();
		view.moveCursor(QTextCursor::Start);
		CHECK(paintedPixels(view, SearchMatchStyle::currentFill) == 0);
		CHECK(paintedPixels(view, band) == 0);
		view.setTextCursor(match);
		CHECK(paintedPixels(view, SearchMatchStyle::currentFill) == 0);
	}
	SECTION("Until the highlights are cleared")
	{
		REQUIRE(search.countMatches(pattern, {}, QDeadlineTimer{ QDeadlineTimer::Forever }, true).total == 2);
		REQUIRE(paintedPixels(view, SearchMatchStyle::otherFill) > 0);
		search.clearHighlights();
		CHECK(paintedPixels(view, SearchMatchStyle::otherFill) == 0);
		CHECK(paintedPixels(view, SearchMatchStyle::currentFill) == 0);
		CHECK(paintedPixels(view, band) == 0);
		CHECK(view.textCursor().selectedText() == pattern);
	}
	SECTION("Until the match is typed over")
	{
		view.insertPlainText(QStringLiteral("x"));
		CHECK(paintedPixels(view, SearchMatchStyle::currentFill) == 0);
	}
	SECTION("While the view scrolls")
	{
		QScrollBar& scrollBar = *view.verticalScrollBar();
		scrollBar.setValue(scrollBar.singleStep());
		CHECK(paintedPixels(view, SearchMatchStyle::currentFill) == matchPixels);
		scrollBar.setValue(scrollBar.maximum());
		CHECK(paintedPixels(view, SearchMatchStyle::currentFill) == 0);
	}
}

TEMPLATE_TEST_CASE("Search interface leaves no marks in the view", "[texteditsearch][highlight]", QPlainTextEdit, QTextEdit)
{
	TestType view;
	showWithText(view, linesWithNeedleAt({ 3, 5 }));
	{
		CTextEditSearchInterface<TestType> search{ view };
		REQUIRE(search.find(QStringLiteral("needle"), {}) == FindResult::Found);
		REQUIRE(search.countMatches(QStringLiteral("needle"), {}, QDeadlineTimer{ QDeadlineTimer::Forever }, true).total == 2);
		REQUIRE(paintedPixels(view, SearchMatchStyle::otherFill) > 0);
	}
	CHECK(view.extraSelections().isEmpty());
	CHECK(paintedPixels(view, SearchMatchStyle::currentFill) == 0);
	CHECK(paintedPixels(view, SearchMatchStyle::otherFill) == 0);
}

TEMPLATE_TEST_CASE("Current match follows its line as the text wraps anew", "[texteditsearch][highlight]", QPlainTextEdit, QTextEdit)
{
	TestType view;
	showWithText(view, QStringLiteral("abc ").repeated(100) + QStringLiteral("needle"));
	CTextEditSearchInterface<TestType> search{ view };
	REQUIRE(search.find(QStringLiteral("needle"), {}) == FindResult::Found);

	for (const int width : { 330, 250, 370 })
	{
		view.resize(width, 400);
		const QImage firstPaint = view.viewport()->grab().toImage();
		CHECK(paintedPixels(view, SearchMatchStyle::currentFill) > 0);
		CHECK(view.viewport()->grab().toImage() == firstPaint);
	}
}

TEMPLATE_TEST_CASE("Current match wrapped over several lines is marked on each", "[texteditsearch][highlight]", QPlainTextEdit, QTextEdit)
{
	TestType view;
	const QString longLine = QStringLiteral("abc ").repeated(100);
	showWithText(view, longLine);
	CTextEditSearchInterface<TestType> search{ view };

	REQUIRE(search.find(QStringLiteral("abc"), {}) == FindResult::Found);
	const int64_t oneWord = paintedPixels(view, SearchMatchStyle::currentFill);
	search.selectMatch({ 0, longLine.size() });
	CHECK(paintedPixels(view, SearchMatchStyle::currentFill) > 90 * oneWord);
}

TEMPLATE_TEST_CASE("Find scrolls only to a match out of view and shows its context", "[texteditsearch][scroll]", QPlainTextEdit, QTextEdit)
{
	TestType view;
	showWithText(view, linesWithNeedleAt({ 2, 100, 101 }));
	CTextEditSearchInterface<TestType> search{ view };
	const QString pattern = QStringLiteral("needle");
	const QScrollBar& scrollBar = *view.verticalScrollBar();
	const int third = view.viewport()->height() / 3;
	const int lineHeight = view.cursorRect().height();

	REQUIRE(search.find(pattern, {}) == FindResult::Found);
	CHECK(scrollBar.value() == 0);

	REQUIRE(search.find(pattern, {}) == FindResult::Found);
	CHECK(std::abs(view.cursorRect().top() - third) <= lineHeight);

	const int scrolled = scrollBar.value();
	REQUIRE(search.find(pattern, {}) == FindResult::Found);
	CHECK(scrollBar.value() == scrolled);

	// Upwards too
	view.moveCursor(QTextCursor::End);
	REQUIRE(search.find(pattern, QTextDocument::FindBackward) == FindResult::Found);
	CHECK(std::abs(view.cursorRect().top() - third) <= lineHeight);
}

TEMPLATE_TEST_CASE("Find scrolls sideways to show all of the match", "[texteditsearch][scroll]", QPlainTextEdit, QTextEdit)
{
	TestType view;
	view.setLineWrapMode(TestType::NoWrap);
	const QString filler{ 200, u'.' };
	showWithText(view, QStringLiteral("needle") + filler + QStringLiteral("needle") + filler + QStringLiteral("\n....needle") + filler);
	CTextEditSearchInterface<TestType> search{ view };
	const QString pattern = QStringLiteral("needle");
	const QScrollBar& scrollBar = *view.horizontalScrollBar();
	const int viewWidth = view.viewport()->width();

	// The x of the match's start and end
	const auto matchEdges = [&view] {
		QTextCursor start = view.textCursor();
		start.setPosition(start.selectionStart());
		return std::pair{ view.cursorRect(start).left(), view.cursorRect().left() };
	};

	REQUIRE(search.find(pattern, {}) == FindResult::Found);
	CHECK(scrollBar.value() == 0);

	REQUIRE(search.find(pattern, {}) == FindResult::Found);
	const auto [left, right] = matchEdges();
	CHECK(std::abs((left + right) / 2 - viewWidth / 2) <= 2);

	// Only the match's start is out of view
	view.horizontalScrollBar()->setValue(scrollBar.value() + left + (right - left) / 2);
	REQUIRE(matchEdges().first < 0);
	search.selectMatch({ 206, 6 });
	CHECK(matchEdges().first == left);

	REQUIRE(search.find(pattern, {}) == FindResult::Found);
	CHECK(scrollBar.value() == 0);
}

TEST_CASE("Describing a match lays out no text", "[texteditsearch]")
{
	QPlainTextEdit view;
	showWithText(view, (QStringLiteral("some words ").repeated(20) + QStringLiteral("needle, more words\n")).repeated(200));
	view.viewport()->grab();
	CTextEditSearchInterface<QPlainTextEdit> search{ view };
	const QTextBlock block = view.document()->findBlockByNumber(100);
	const int lineCount = view.document()->lineCount();

	const MatchDescription description = search.describeMatch({ block.position() + 220, 6 }, 10);
	CHECK(description.excerpt == QStringLiteral("ome words needle, more wor"));
	CHECK(description.excerpt.mid(description.matchStart, description.matchLength) == QStringLiteral("needle"));
	CHECK(view.document()->lineCount() == lineCount);
	CHECK(block.layout()->lineCount() == 0);
}
