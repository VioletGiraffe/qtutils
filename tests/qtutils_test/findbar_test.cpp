#include "widgets/cfindbar.h"
#include "widgets/searchinterfaces.h"
#include "qtcore_helpers/catch_qt.hpp"


// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QList>
#include <QPlainTextEdit>
#include <QScrollBar>
#include <QString>
#include <QTextCursor>
#include <QVBoxLayout>
#include <QWidget>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <memory>

namespace {

// A text of 200 lines "needle", scrolled to its middle, with the text cursor there and a find bar that has not searched yet
struct UnsearchedHost
{
	UnsearchedHost()
	{
		host.setAttribute(Qt::WA_DontShowOnScreen);
		auto* const layout = new QVBoxLayout{ &host };
		layout->addWidget(view, 1);
		layout->addWidget(bar);
		host.resize(900, 500);
		view->setPlainText(QStringLiteral("needle\n").repeated(200));
		bar->setSearchInterface(std::make_unique<CTextEditSearchInterface<QPlainTextEdit>>(*view));
		host.show();

		QTextCursor cursor = view->textCursor();
		cursor.setPosition(100 * 7 + 3);
		view->setTextCursor(cursor);
		view->verticalScrollBar()->setValue(95);
		QApplication::processEvents();
	}

	void setPattern(const QString& pattern) const
	{
		bar->findChild<QComboBox*>()->setEditText(pattern);
	}

	void trigger(int findAction) const
	{
		bar->findActions().at(findAction)->trigger();
		QApplication::processEvents(); // The count goes on from a timer
	}

	[[nodiscard]] bool showsLabel(const QString& text) const
	{
		const QList<QLabel*> labels = bar->findChildren<QLabel*>();
		return std::ranges::any_of(labels, [&text](const QLabel* label) { return label->text() == text; });
	}

	[[nodiscard]] bool showsAnyLabel() const
	{
		const QList<QLabel*> labels = bar->findChildren<QLabel*>();
		return std::ranges::any_of(labels, [](const QLabel* label) { return !label->text().isEmpty(); });
	}

	[[nodiscard]] qsizetype highlightCount() const
	{
		view->viewport()->grab(); // The paint sets the highlights
		return view->extraSelections().size();
	}

	QWidget host;
	QPlainTextEdit* const view = new QPlainTextEdit;
	CFindBar* const bar = new CFindBar{ {}, {} };
};

constexpr int Find = 0;
constexpr int FindNext = 1;

} // namespace

TEST_CASE("Find shows the matches of the text in its field without moving to one", "[findbar]")
{
	const UnsearchedHost window;
	window.setPattern(QStringLiteral("needle"));
	REQUIRE(window.highlightCount() == 0);

	window.trigger(Find);
	CHECK(window.bar->isVisible());
	CHECK(window.showsLabel(QStringLiteral("?/200")));
	CHECK(window.highlightCount() > 0);
	CHECK(window.view->textCursor().position() == 100 * 7 + 3);
	CHECK(!window.view->textCursor().hasSelection());
	CHECK(window.view->verticalScrollBar()->value() == 95);
	CHECK(window.bar->findChild<QLineEdit*>()->selectedText() == QStringLiteral("needle")); // Typing replaces it

	window.trigger(FindNext);
	CHECK(window.showsLabel(QStringLiteral("102/200")));

	// Once more, with a match selected
	window.trigger(Find);
	CHECK(window.showsLabel(QStringLiteral("102/200")));
	CHECK(window.view->textCursor().selectionStart() == 101 * 7);
}

TEST_CASE("Find counts anew after an edit of the text", "[findbar]")
{
	const UnsearchedHost window;
	window.setPattern(QStringLiteral("needle"));
	window.trigger(Find);
	REQUIRE(window.showsLabel(QStringLiteral("?/200")));

	QTextCursor{ window.view->document() }.insertText(QStringLiteral("needle "));
	window.trigger(Find);
	CHECK(window.showsLabel(QStringLiteral("?/201")));
	CHECK(window.highlightCount() > 0);

	window.view->selectAll();
	window.view->insertPlainText(QStringLiteral("something else"));
	window.trigger(Find);
	CHECK(window.showsLabel(QStringLiteral("Not found")));
	CHECK(!window.showsLabel(QStringLiteral("?/0")));

	window.view->insertPlainText(QStringLiteral(" needle"));
	window.trigger(Find);
	CHECK(window.showsLabel(QStringLiteral("?/1")));
	CHECK(!window.showsLabel(QStringLiteral("Not found")));
}

TEST_CASE("Find tells a regex too complex for the text from one not found", "[findbar]")
{
	const UnsearchedHost window;
	const QList<QCheckBox*> boxes = window.bar->findChildren<QCheckBox*>();
	const auto regexBox = std::ranges::find_if(boxes, [](const QCheckBox* box) { return box->text().contains(QStringLiteral("gex")); });
	REQUIRE(regexBox != boxes.end());
	(*regexBox)->setChecked(true);
	const QString complexLine = QString{ 40, u'a' } + QStringLiteral("! b\n");
	window.setPattern(QStringLiteral("(a+)+$|b"));

	const QString nothingFound = QStringLiteral("Nothing found: the regex may be too complex");
	const QString matchesMissing = QStringLiteral("Matches may be missing: the regex may be too complex");
	window.view->setPlainText(complexLine);
	window.trigger(Find);
	CHECK(window.showsLabel(matchesMissing));
	CHECK(!window.showsLabel(QStringLiteral("?/0")));
	window.trigger(FindNext);
	CHECK(window.showsLabel(nothingFound));

	window.view->setPlainText(complexLine + QStringLiteral("b"));
	window.trigger(FindNext);
	CHECK(window.showsLabel(QStringLiteral("1/1")));
	CHECK(window.showsLabel(matchesMissing));

	// Found past the complex part of a line, which the count does not get past
	window.view->setPlainText(QString{ 40, u'a' } + QStringLiteral("! b b"));
	QTextCursor cursor = window.view->textCursor();
	cursor.setPosition(43);
	window.view->setTextCursor(cursor);
	window.trigger(FindNext);
	CHECK(window.view->textCursor().selectionStart() == 44);
	CHECK(window.showsLabel(matchesMissing));
	CHECK(!window.showsLabel(nothingFound));
}

TEST_CASE("Find reports a pattern in its field that is invalid and nothing for an empty one", "[findbar]")
{
	const UnsearchedHost window;
	window.trigger(Find);
	CHECK(window.bar->isVisible());
	CHECK(!window.showsAnyLabel());

	const QList<QCheckBox*> boxes = window.bar->findChildren<QCheckBox*>();
	const auto regexBox = std::ranges::find_if(boxes, [](const QCheckBox* box) { return box->text().contains(QStringLiteral("gex")); });
	REQUIRE(regexBox != boxes.end());
	(*regexBox)->setChecked(true);
	window.setPattern(QStringLiteral("(needle"));
	window.trigger(Find);
	CHECK(window.showsAnyLabel());
	CHECK(window.highlightCount() == 0);

	window.setPattern(QStringLiteral("nee(dle)"));
	window.trigger(Find);
	CHECK(window.showsLabel(QStringLiteral("?/200")));
}
