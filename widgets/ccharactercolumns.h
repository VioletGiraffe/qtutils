#pragma once

#include "clightningfastviewer_glyphs.h"

DISABLE_COMPILER_WARNINGS
#include <QChar>
#include <QFontMetrics>
RESTORE_COMPILER_WARNINGS

#include <cstdint>
#include <vector>

// The display columns that characters occupy in a fixed-pitch font.
class CCharacterColumns
{
public:
	explicit CCharacterColumns(const QFontMetrics& fontMetrics);

	void setFontMetrics(const QFontMetrics& fontMetrics);
	// At least 1
	void setTabWidth(int columns);
	[[nodiscard]] int tabWidth() const { return _tabWidth; }
	// The pixels in a column
	[[nodiscard]] int columnWidth() const { return _columnWidth; }

	// Columns occupied by ch starting at the given column. 'next' is the following character, which resolves CR-LF and surrogate pairs.
	[[nodiscard]] int columnsForChar(QChar ch, QChar next, qsizetype column) const;

private:
	[[nodiscard]] int columnsForNonAsciiChar(QChar ch) const;
	[[nodiscard]] uint8_t measuredColumns(QChar ch) const;

private:
	QFontMetrics _fontMetrics;
	int _columnWidth = 0;
	int _tabWidth = 4;
	// Columns per BMP code point, memoized. Empty until the first non-ASCII character, cleared on font change.
	mutable std::vector<uint8_t> _charColumns;
};

inline int CCharacterColumns::columnsForChar(QChar ch, QChar next, qsizetype column) const
{
	const char16_t code = ch.unicode();
	if (GlyphSubstitution::isPrintableAscii(code)) [[likely]]
		return 1;

	switch (code)
	{
	case u'\n':
		return 0;
	case u'\r':
		return next == u'\n' ? 0 : 1; // A CR before LF is part of the line terminator, a lone CR is content
	case u'\t':
		return static_cast<int>(_tabWidth - column % _tabWidth);
	default:
		break;
	}

	if (code < 0x20 || code == 0x7F)
		return 1; // Painted as a stand-in glyph

	return columnsForNonAsciiChar(ch);
}

inline int CCharacterColumns::columnsForNonAsciiChar(QChar ch) const
{
	if (ch.isLowSurrogate())
		return 0; // The pair occupies the columns claimed by its high surrogate
	if (ch.isHighSurrogate())
		return 2; // Measuring would require the whole pair; non-BMP characters are double width in practice

	if (_charColumns.empty())
		_charColumns.resize(0x10000, 0);

	uint8_t& columns = _charColumns[ch.unicode()];
	if (columns == 0)
		columns = measuredColumns(ch);

	return columns;
}
