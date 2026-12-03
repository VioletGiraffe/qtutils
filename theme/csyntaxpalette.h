#pragma once

#include "compiler/compiler_warnings_control.h"

DISABLE_COMPILER_WARNINGS
#include <QColor>
RESTORE_COMPILER_WARNINGS

class QPalette;

// Syntax highlighting colours derived from a palette, so that no theme has to author them.
// Each family has its own hue and two tiers: the secondary tier has the primary's hue and chroma at more contrast, for a
// sub-category. Every colour of a tier has the same contrast against the background, so that no family outweighs another.
struct CSyntaxPalette
{
	struct Family
	{
		QColor primary;
		QColor secondary;
	};

	QColor text;
	Family keyword; // the accent's hue, unless that is too close to the text's
	Family string;
	Family type;
	Family number;
	Family function;
	Family meta; // preprocessor directives, imports, attributes
	QColor comment;
	QColor documentation; // documentation comments: comment contrast, tinted with the keyword hue
	QColor commentTag;    // tags and names inside documentation comments
	QColor error;
	QColor alertBackground; // behind markers such as TODO, drawn in `error`
	QColor information;
	QColor regionBackground; // behind region markers
};

// Reads Base, Text, PlaceholderText, Accent and AlternateBase
[[nodiscard]] CSyntaxPalette syntaxPaletteFor(const QPalette& palette);
