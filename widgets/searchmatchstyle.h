#pragma once

#include "cscrollbarmarks.h"
#include "compiler/compiler_warnings_control.h"
#include "theme/colorutils.h"

DISABLE_COMPILER_WARNINGS
#include <QColor>
#include <QPainter>
#include <QPen>
#include <QRect>
RESTORE_COMPILER_WARNINGS

// How every searchable view marks search matches.
// The fills are fixed, not derived from the palette: both stand out from light and dark surfaces and from each other.
namespace SearchMatchStyle
{
	inline constexpr QColor currentFill{ 0xff, 0x7a, 0x1a };
	inline constexpr QColor currentFrame{ 0xd9, 0x48, 0x0f };
	inline constexpr QColor otherFill{ 0x58, 0xc3, 0x22 };
	inline constexpr QColor text{ 0x00, 0x00, 0x00 }; // On either fill

	inline constexpr CScrollBarMarks::Colors scrollBarMarks{ .mark = otherFill, .current = currentFill, .currentFrame = currentFrame };

	// How far drawCurrentFrame() reaches outside the match
	inline constexpr int frameOverhang = 1;

	// The band across the line of the current match, over 'background'
	[[nodiscard]] inline QColor currentLineBand(const QColor& background)
	{
		return ColorUtils::mix(background, currentFill, 0.15f);
	}

	// Frames one line's part of the current match. Changes the painter's pen and brush.
	inline void drawCurrentFrame(QPainter& painter, const QRect& match)
	{
		painter.setPen(QPen{ currentFrame, 2.0 * frameOverhang, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin });
		painter.setBrush(Qt::NoBrush);
		painter.drawRect(match);
	}

	// The scroll position's distance above an out-of-view match that is scrolled to, for a view 'viewHeight' high.
	// Above the middle: a match list opened from a bar below the view covers its lower half.
	[[nodiscard]] constexpr int contextAbove(int viewHeight)
	{
		return viewHeight / 3;
	}
}
