#include "cbasepalette.h"
#include "colorutils.h"

#include "assert/advanced_assert.h"

DISABLE_COMPILER_WARNINGS
#include <QPalette>
RESTORE_COMPILER_WARNINGS

CBasePalette resolvedPalette(CBasePalette p)
{
	if (!p.textDisabled.isValid())
		p.textDisabled = ColorUtils::disabledTextOn(p.surface, p.text);

	// Ordered: the border variants and buttonBorder read `border`, so it settles first.
	if (!p.border.isValid())
		p.border = ColorUtils::mix(p.surface, p.text, 0.16f);
	if (!p.borderSubtle.isValid())
		p.borderSubtle = ColorUtils::mix(p.surface, p.border, 0.55f);
	if (!p.borderStrong.isValid())
		p.borderStrong = ColorUtils::mix(p.border, p.text, 0.35f);
	if (!p.buttonBorder.isValid())
		p.buttonBorder = p.border;

	if (!p.accentText.isValid())
		p.accentText = p.accent;
	if (!p.accentBg.isValid())
		p.accentBg = ColorUtils::mix(p.surface, p.accent, 0.15f);
	if (!p.accentFg.isValid())
	{
		// Luminance, not lightness: a saturated blue reads as mid-lightness in HSL while carrying
		// little luminance, and picking on lightness puts dark glyphs on it.
		p.accentFg = ColorUtils::contrastRatio(p.accent, p.surface) >= ColorUtils::contrastRatio(p.accent, p.text) ? p.surface : p.text;
	}

	if (!p.errorText.isValid())
		p.errorText = defaultErrorText(p.surface);

	return p;
}

QColor defaultErrorText(const QColor& surface)
{
	// One hue and chroma, those of #e03030, never drawn toward the accent: an error must read as red in every theme.
	static constexpr double chroma = 0.21, hue = 27;
	// The contrast targets were picked by eye, one per polarity: the WCAG ratio does not rank reds the way they read
	static constexpr double contrastOnLight = 4.5, contrastOnDark = 5.2;

	const bool darkSurface = ColorUtils::contrastRatio(surface, Qt::white) > ColorUtils::contrastRatio(surface, Qt::black);
	return ColorUtils::oklchColorWithContrast(chroma, hue, surface, darkSurface ? contrastOnDark : contrastOnLight);
}

QPalette qtPaletteFor(const CBasePalette& p)
{
	assert_debug_only(p.border.isValid() && p.accentFg.isValid()); // resolvedPalette() was not called

	// Seeding from button and window lets Qt derive the bevel family (Light, Midlight, Dark, Shadow)
	// from our colours rather than leaving them on the platform palette, where they would not follow
	// the theme.
	QPalette palette{ p.button, p.windowBg };

	palette.setColor(QPalette::Window, p.windowBg);
	palette.setColor(QPalette::WindowText, p.text);
	palette.setColor(QPalette::Base, p.surface);
	palette.setColor(QPalette::AlternateBase, p.surfaceAlt);
	palette.setColor(QPalette::Text, p.text);
	palette.setColor(QPalette::Button, p.button);
	palette.setColor(QPalette::ButtonText, p.text);
	palette.setColor(QPalette::Mid, p.textDim);
	palette.setColor(QPalette::Highlight, p.selectionBg);
	palette.setColor(QPalette::HighlightedText, p.selectionFg);
	palette.setColor(QPalette::Accent, p.accent); // Qt derives this one from Highlight, which is the selection, not the accent
	palette.setColor(QPalette::PlaceholderText, p.textDim);
	palette.setColor(QPalette::Link, p.accentText);
	palette.setColor(QPalette::LinkVisited, p.accentText);
	palette.setColor(QPalette::ToolTipBase, p.surface);
	palette.setColor(QPalette::ToolTipText, p.text);

	for (const QPalette::ColorRole role : { QPalette::WindowText, QPalette::Text, QPalette::ButtonText, QPalette::PlaceholderText })
		palette.setColor(QPalette::Disabled, role, p.textDisabled);

	return palette;
}
