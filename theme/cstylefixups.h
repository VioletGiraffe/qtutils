#pragma once

#include "compiler/compiler_warnings_control.h"

DISABLE_COMPILER_WARNINGS
#include <QColor>
#include <QObject>
#include <QProxyStyle>
RESTORE_COMPILER_WARNINGS

#include <functional>

// Fixups for Qt styling behaviors that QSS cannot express or repair on its own; the why of each is
// in docs/qt-styling-quirks.md. The classes are installed once at startup and resolve their parameters
// through a provider at each use, so they follow a live theme change with nothing to re-install.

class QFont;

// Under an application stylesheet a setFont() lasts only until the widget's next repolish. A font in the widget's own stylesheet stays.
// Replaces the widget's own stylesheet. Requires Q_OBJECT in the widget's class: the rule selects the class by name, its subclasses and children not.
void setFontThroughStyleSheet(QWidget& widget, const QFont& font);

// The private combo popup's opaque viewport defeats QSS border-radius, so this paints the popup's
// rounded surface itself. Install as an application-wide event filter.
class CComboPopupRounder final : public QObject
{
public:
	struct Frame
	{
		QColor borderColor;
		qreal radius = 0;
	};
	using FrameProvider = std::function<Frame ()>;

	explicit CComboPopupRounder(FrameProvider frame, QObject* parent = nullptr);

	bool eventFilter(QObject* watched, QEvent* event) override;

private:
	const FrameProvider _frame;
};

// QSplitterHandle does not enable WA_Hover itself, so QSS `QSplitter::handle:hover` would never
// match. Install as an application-wide event filter.
class CSplitterHandleHoverEnabler final : public QObject
{
public:
	using QObject::QObject;

	bool eventFilter(QObject* watched, QEvent* event) override;
};

// A widget with this property set to true draws its own text cursor: CTextCursorHidingStyle makes the native one 0 px wide.
inline constexpr char hiddenNativeTextCursorProperty[] = "hiddenNativeTextCursor";

// Hides the native text cursor of the widgets marked with hiddenNativeTextCursorProperty. Install via QApplication::setStyle().
// The cursor's width is the style's to set; its colour is not: QTextLayout draws it by inverting the pixels under it.
class CTextCursorHidingStyle final : public QProxyStyle
{
public:
	// The base-style argument follows QProxyStyle: null proxies the application's default style.
	using QProxyStyle::QProxyStyle;

	[[nodiscard]] int pixelMetric(PixelMetric metric, const QStyleOption* option, const QWidget* widget) const override;
};

// Under a stylesheet with a QHeaderView::section rule, Qt draws a sorted column's title across its whole section, the sort mark on top of it.
// This ends the title before the mark. Install via QApplication::setStyle().
// Not applied where a QHeaderView::section rule sets a font: Qt then bypasses the application's style. Set the font on QHeaderView instead.
class CHeaderSortMarkStyle final : public QProxyStyle
{
public:
	// The base-style argument follows QProxyStyle: null proxies the application's default style.
	using QProxyStyle::QProxyStyle;

	void drawControl(ControlElement element, const QStyleOption* option, QPainter* painter, const QWidget* widget) const override;
};

// Widens the base style's text-hugging QPushButton focus frame by outset() pixels a side.
// Install via QApplication::setStyle().
class CFocusFrameStyle final : public QProxyStyle
{
public:
	using OutsetProvider = std::function<int ()>;

	// The base-style argument follows QProxyStyle: null proxies the application's default style.
	explicit CFocusFrameStyle(OutsetProvider outset, QStyle* baseStyle = nullptr);

	void drawPrimitive(PrimitiveElement element, const QStyleOption* option, QPainter* painter,
	                   const QWidget* widget) const override;

private:
	const OutsetProvider _outset;
};
