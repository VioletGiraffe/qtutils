#include "ccharactercolumns.h"
#include "assert/advanced_assert.h"

DISABLE_COMPILER_WARNINGS
#include <QtGlobal>
RESTORE_COMPILER_WARNINGS

CCharacterColumns::CCharacterColumns(const QFontMetrics& fontMetrics) :
	_fontMetrics{ fontMetrics }
{
	setFontMetrics(fontMetrics);
}

void CCharacterColumns::setFontMetrics(const QFontMetrics& fontMetrics)
{
	_fontMetrics = fontMetrics;
	_columnWidth = _fontMetrics.horizontalAdvance('0');
	assert_r(_columnWidth > 0);
	_charColumns.clear();
}

void CCharacterColumns::setTabWidth(int columns)
{
	assert_and_return_r(columns > 0, );
	_tabWidth = columns;
}

uint8_t CCharacterColumns::measuredColumns(QChar ch) const
{
	if (GlyphSubstitution::isSubstituted(ch))
		return 1;

	return static_cast<uint8_t>(qBound(1, (_fontMetrics.horizontalAdvance(ch) + _columnWidth / 2) / _columnWidth, 255));
}
