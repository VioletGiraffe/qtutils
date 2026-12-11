#include "widgets/searchinterfaces.h"
#include "qtcore_helpers/catch_qt.hpp"


// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QDeadlineTimer>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QString>
#include <QTextCursor>
#include <QTextDocument>
RESTORE_COMPILER_WARNINGS

#include <cstdint>
#include <string>
#include <utility>
#include <variant>
#include <vector>

using Pattern = std::variant<QString, QRegularExpression>;

static std::vector<std::pair<int64_t, int64_t>> rangesOf(const std::vector<MatchRange>& matches)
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
