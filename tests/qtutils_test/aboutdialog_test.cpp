#include "appdialogs/caboutdialog.h"
#include "qtcore_helpers/catch_qt.hpp"


// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QApplication>
#include <QIcon>
#include <QLabel>
#include <QLayout>
#include <QPixmap>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QWidget>
RESTORE_COMPILER_WARNINGS

#include <algorithm>

TEST_CASE("CAboutDialog lists Qt first and then the acknowledgements in the order added", "[aboutdialog]")
{
	const CAboutDialog::Acknowledgement first[] = { { "Parser", "A & B", "https://example.com/a", "MIT" } };
	const CAboutDialog::Acknowledgement second[] = { { "Codec", "C", "https://example.com/c", {} } };
	CAboutDialog dialog{ "1.0", nullptr };
	dialog.addAcknowledgements(first);
	dialog.addAcknowledgements(second);

	const auto labels = dialog.findChildren<QLabel*>();
	const auto list = std::ranges::find_if(labels, [](const QLabel* label) { return label->text().contains("https://www.qt.io"); });
	REQUIRE(list != labels.end());
	const QStringList lines = (*list)->text().split("<br/>");
	REQUIRE(lines.size() == 4); // The first one is the heading
	CHECK(lines[1].contains("Qt " QT_VERSION_STR));
	CHECK(lines[2] == "Parser - <a href=\"https://example.com/a\">A &amp; B</a> (MIT)");
	CHECK(lines[3] == "Codec - <a href=\"https://example.com/c\">C</a>");
}

TEST_CASE("CAboutDialog shows the icon of the application on the left of its name", "[aboutdialog]")
{
	QPixmap icon{ 256, 256 };
	icon.fill(Qt::red);
	QApplication::setWindowIcon(icon);
	const CAboutDialog dialog{ "1.0", nullptr };
	QApplication::setWindowIcon({});

	const QLayout* header = dialog.layout()->itemAt(0)->layout();
	REQUIRE(header);
	const QWidget* leftmost = header->itemAt(0)->widget(); // Null without an icon: the layout of the text comes first
	REQUIRE(leftmost);
	CHECK(leftmost->minimumSize() == QSize{ 96, 96 });
}
