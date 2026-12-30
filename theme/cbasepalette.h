#pragma once

#include "compiler/compiler_warnings_control.h"

DISABLE_COMPILER_WARNINGS
#include <QColor>
RESTORE_COMPILER_WARNINGS

class QPalette;

// The colour vocabulary every app using this framework shares. Apps keep their own tokens beside it;
// only these are understood here, and only these feed the QPalette mapping below.
//
// The core fields must be authored. The derived fields may be left default-constructed, and resolvedPalette()
// computes them from the core - author one only where a palette genuinely differs from what the derivation produces.
struct CBasePalette
{
	// Core - required.
	QColor windowBg;    // the window's own background behind the content surfaces: bars, gaps between panes
	QColor surface;     // content surfaces
	QColor surfaceAlt;  // offset surface: secondary bars, alternating rows
	QColor text;
	QColor textDim;     // secondary text, placeholders
	QColor button;
	QColor accent;      // primary action and emphasis
	QColor selectionBg;
	QColor selectionFg;

	// Derived - optional.
	QColor textDisabled;  // text of disabled controls and unavailable items, on an ordinary surface
	QColor border;        // default container outline
	QColor borderSubtle;  // separators within one surface
	QColor borderStrong;  // edges of interactive controls
	QColor accentFg;      // text and glyphs drawn on top of `accent`
	QColor accentText;    // accent-coloured text on an ordinary surface
	QColor accentBg;      // accent-tinted surface
	QColor buttonBorder;
	QColor errorText;     // error messages and invalid input, on an ordinary surface
};

// Fills in every derived field left default-constructed, leaving authored ones untouched. Idempotent,
// so resolving an already-resolved palette is harmless.
[[nodiscard]] CBasePalette resolvedPalette(CBasePalette authored);

// The errorText resolvedPalette() derives for this surface: a red of one hue, at the lightness that keeps a set contrast with the surface.
// A mid-tone surface leaves no room for a vivid red: it pales as the surface nears mid-grey, and ends at white or near-black there.
[[nodiscard]] QColor defaultErrorText(const QColor& surface);

// Maps the palette onto QPalette roles so stock controls and native fallbacks follow the theme.
// The palette must be resolved.
[[nodiscard]] QPalette qtPaletteFor(const CBasePalette& palette);
