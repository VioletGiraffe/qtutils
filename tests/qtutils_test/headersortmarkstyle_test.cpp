#include "qtcore_helpers/catch_qt.hpp"
#include "theme/cstylefixups.h"


// Submodule includes
#include "compiler/compiler_warnings_control.h"
#include "utility/on_scope_exit.hpp"


DISABLE_COMPILER_WARNINGS
#include <QApplication>
#include <QFontMetrics>
#include <QHeaderView>
#include <QImage>
#include <QMap>
#include <QProxyStyle>
#include <QStandardItemModel>
#include <QString>
#include <QStyleFactory>
#include <QStyleOptionHeader>
#include <QTreeView>
RESTORE_COMPILER_WARNINGS

namespace {

// Records where the titles are drawn
class TitleRecorder final : public QProxyStyle
{
public:
	TitleRecorder() : QProxyStyle{ QStyleFactory::create(QStringLiteral("Fusion")) } {}

	void drawControl(ControlElement element, const QStyleOption* option, QPainter* painter, const QWidget* widget) const override
	{
		if (const auto* header = qstyleoption_cast<const QStyleOptionHeader*>(option); header && element == CE_HeaderLabel)
			titleRects[header->text] = header->rect;
		QProxyStyle::drawControl(element, option, painter, widget);
	}

	mutable QMap<QString, QRect> titleRects;
};

// Where the header's titles are drawn with column 1 of "a", "b" and "c" sorted, 100 px each
[[nodiscard]] QMap<QString, QRect> titleRects(QStyle& style, const TitleRecorder& recorder, const Qt::LayoutDirection direction)
{
	QStandardItemModel model{ 1, 3 };
	model.setHorizontalHeaderLabels({ QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c") });

	QTreeView view;
	view.setLayoutDirection(direction);
	view.setModel(&model);
	view.resize(300, 100);
	QHeaderView& header = *view.header();
	header.setStyle(&style);
	header.setStretchLastSection(false);
	for (int column = 0; column < 3; ++column)
		header.resizeSection(column, 100);
	header.setSortIndicatorShown(true);
	header.setSortIndicator(1, Qt::AscendingOrder);

	recorder.titleRects.clear();
	QImage image{ header.size(), QImage::Format_ARGB32_Premultiplied };
	header.render(&image);
	return recorder.titleRects;
}

} // namespace

TEST_CASE("CHeaderSortMarkStyle: a styled header's title ends before the sort mark in the sorted column only", "[headersortmark]")
{
	qApp->setStyleSheet(QStringLiteral("QHeaderView::section { border: none; padding: 5px 8px; }"));
	EXEC_ON_SCOPE_EXIT([] { qApp->setStyleSheet({}); });

	TitleRecorder plainStyle;
	auto* recorder = new TitleRecorder; // The style owns it
	CHeaderSortMarkStyle style{ recorder };

	for (const Qt::LayoutDirection direction : { Qt::LeftToRight, Qt::RightToLeft })
	{
		CAPTURE(direction);
		const auto plain = titleRects(plainStyle, plainStyle, direction);
		const auto fixed = titleRects(style, *recorder, direction);
		REQUIRE(plain.size() == 3);
		REQUIRE(fixed.size() == 3);

		CHECK(fixed[QStringLiteral("a")] == plain[QStringLiteral("a")]);
		CHECK(fixed[QStringLiteral("c")] == plain[QStringLiteral("c")]);

		// Column 1 spans 100 to 199 px in either direction
		QStyleOptionHeader section;
		section.direction = direction;
		section.state = QStyle::State_Horizontal;
		section.fontMetrics = QFontMetrics{ QApplication::font("QHeaderView") };
		section.rect = QRect{ 100, 0, 100, plain[QStringLiteral("b")].height() };
		const QRect mark = plainStyle.subElementRect(QStyle::SE_HeaderArrow, &section, nullptr);
		const QRect plainTitle = plain[QStringLiteral("b")], fixedTitle = fixed[QStringLiteral("b")];
		CHECK(plainTitle.intersects(mark)); // What the style is for
		CHECK_FALSE(fixedTitle.intersects(mark));
		CHECK(plainTitle.contains(fixedTitle));
		CHECK(fixedTitle.width() > plainTitle.width() / 2);
	}
}
