#pragma once

#include "compiler/compiler_warnings_control.h"

DISABLE_COMPILER_WARNINGS
#include <QByteArrayView>
#include <QString>
RESTORE_COMPILER_WARNINGS

#include <array>
#include <variant>

// Decodes any part of a text on its own, as it reads within the whole.
// Every byte belongs to a character: a byte that is malformed in the encoding is a U+FFFD of its own, and so is a code unit of UTF-16 or UTF-32.
// The same text split at any character boundaries decodes to the same characters, and each maps back to its bytes.
class CTextBlockDecoder
{
public:
	enum class Unicode { Utf8, Utf16LE, Utf16BE, Utf32LE, Utf32BE };
	// The character of each byte value in an 8-bit encoding
	using ByteTable = std::array<char16_t, 256>;

	static constexpr qsizetype maxCharBytes = 4;

	explicit CTextBlockDecoder(Unicode encoding);
	explicit CTextBlockDecoder(const ByteTable& byteTable);
	[[nodiscard]] static CTextBlockDecoder latin1();

	// The first character boundary at or after 'position' in 'bytes'.
	// 'bytes' must start at a multiple of maxCharBytes in the text and hold maxCharBytes bytes on either side of the position, or reach the text's ends.
	[[nodiscard]] qsizetype boundaryAtOrAfter(QByteArrayView bytes, qsizetype position) const;
	// 'bytes' must start and end at character boundaries
	void appendDecoded(QByteArrayView bytes, QString& text) const;
	// The number of bytes that the first 'charCount' UTF-16 units of the decoded 'bytes' take. 'bytes' must start at a character boundary, and the units must not end inside a surrogate pair.
	[[nodiscard]] qsizetype byteLength(QByteArrayView bytes, qsizetype charCount) const;

private:
	std::variant<Unicode, ByteTable> _encoding;
};
