#include "ctextblockdecoder.h"


// Submodule includes
#include "assert/advanced_assert.h"


DISABLE_COMPILER_WARNINGS
#include <QChar>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <cstdint>
#include <utility>

using Unicode = CTextBlockDecoder::Unicode;
using DoubleByteTable = CTextBlockDecoder::DoubleByteTable;

// A second byte can have the value of a lead byte too, so a boundary can depend on all the bytes back to the nearest one that is no lead byte.
// A line break is one, and few lines of text are longer than this.
static constexpr qsizetype doubleByteBoundaryContext = 16 * 1024;

namespace {

struct DecodedChar
{
	char32_t codePoint;
	qsizetype byteLength;

	[[nodiscard]] qsizetype charCount() const { return QChar::requiresSurrogates(codePoint) ? 2 : 1; }
};

[[nodiscard]] bool isContinuationByte(uint8_t byte)
{
	return (byte & 0xC0) == 0x80;
}

// 'available' is the number of bytes from 'bytes' on, at least 1
[[nodiscard]] DecodedChar utf8CharAt(const uint8_t* bytes, qsizetype available)
{
	constexpr DecodedChar malformed{ QChar::ReplacementCharacter, 1 };

	const uint8_t lead = bytes[0];
	if (lead < 0x80) [[likely]]
		return { lead, 1 };
	if (lead < 0xC2 || lead > 0xF4) // A continuation byte, an overlong form, or past U+10FFFF
		return malformed;

	const qsizetype length = lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : 4;
	if (length > available)
		return malformed;

	// The second byte's range rules out the remaining overlong forms, the surrogates and the code points past U+10FFFF
	const uint8_t secondMin = lead == 0xE0 ? 0xA0 : lead == 0xF0 ? 0x90 : 0x80;
	const uint8_t secondMax = lead == 0xED ? 0x9F : lead == 0xF4 ? 0x8F : 0xBF;
	if (bytes[1] < secondMin || bytes[1] > secondMax)
		return malformed;

	char32_t codePoint = lead & (0x7F >> length);
	for (qsizetype i = 1; i < length; ++i)
	{
		if (!isContinuationByte(bytes[i]))
			return malformed;
		codePoint = (codePoint << 6) | (bytes[i] & 0x3F);
	}

	return { codePoint, length };
}

// A cut short last unit is one malformed character
[[nodiscard]] DecodedChar utf32CharAt(const uint8_t* bytes, qsizetype available, bool bigEndian)
{
	if (available < 4)
		return { QChar::ReplacementCharacter, available };

	const char32_t codePoint = bigEndian
		? char32_t{ bytes[0] } << 24 | char32_t{ bytes[1] } << 16 | char32_t{ bytes[2] } << 8 | char32_t{ bytes[3] }
		: char32_t{ bytes[3] } << 24 | char32_t{ bytes[2] } << 16 | char32_t{ bytes[1] } << 8 | char32_t{ bytes[0] };
	return { codePoint > QChar::LastValidCodePoint || QChar::isSurrogate(codePoint) ? char32_t{ QChar::ReplacementCharacter } : codePoint, 4 };
}

[[nodiscard]] char16_t utf16UnitAt(const uint8_t* bytes, bool bigEndian)
{
	return static_cast<char16_t>(bigEndian ? bytes[0] << 8 | bytes[1] : bytes[1] << 8 | bytes[0]);
}

// A lead byte without a valid second byte is malformed, and the byte after it is read on its own
[[nodiscard]] DecodedChar doubleByteCharAt(const DoubleByteTable& table, const uint8_t* bytes, qsizetype available)
{
	const std::vector<char16_t>& afterLeadByte = table.afterLeadByte[bytes[0]];
	if (!afterLeadByte.empty() && available > 1)
	{
		if (const char16_t ch = afterLeadByte[bytes[1]]; ch != QChar::ReplacementCharacter)
			return { ch, 2 };
	}
	return { table.singleBytes[bytes[0]], 1 };
}

[[nodiscard]] const uint8_t* unsignedBytes(QByteArrayView bytes)
{
	return reinterpret_cast<const uint8_t*>(bytes.data());
}

[[nodiscard]] bool isBigEndian(Unicode encoding)
{
	return encoding == Unicode::Utf16BE || encoding == Unicode::Utf32BE;
}

// Both take charAt(bytes, available), which returns a DecodedChar, and work for the encodings where a character's length varies in bytes or in UTF-16 units

template <typename CharAt>
[[nodiscard]] char16_t* decodeChars(QByteArrayView bytes, char16_t* out, CharAt charAt)
{
	const uint8_t* const data = unsignedBytes(bytes);
	for (qsizetype position = 0; position < bytes.size(); )
	{
		const DecodedChar ch = charAt(data + position, bytes.size() - position);
		position += ch.byteLength;
		if (ch.charCount() == 2)
		{
			*out++ = QChar::highSurrogate(ch.codePoint);
			*out++ = QChar::lowSurrogate(ch.codePoint);
		}
		else
			*out++ = static_cast<char16_t>(ch.codePoint);
	}
	return out;
}

template <typename CharAt>
[[nodiscard]] qsizetype byteLengthOfChars(QByteArrayView bytes, qsizetype charCount, CharAt charAt)
{
	const uint8_t* const data = unsignedBytes(bytes);
	qsizetype position = 0;
	while (charCount > 0 && position < bytes.size())
	{
		const DecodedChar ch = charAt(data + position, bytes.size() - position);
		position += ch.byteLength;
		charCount -= ch.charCount();
	}
	return position;
}

[[nodiscard]] qsizetype doubleByteBoundaryAtOrAfter(const DoubleByteTable& table, QByteArrayView bytes, qsizetype position)
{
	const uint8_t* const data = unsignedBytes(bytes);
	// A byte that is no lead byte ends a character, so the one after it starts one
	const qsizetype searchEnd = std::max<qsizetype>(position - doubleByteBoundaryContext, 0);
	qsizetype boundary = position;
	while (boundary > searchEnd && !table.afterLeadByte[data[boundary - 1]].empty())
		--boundary;

	while (boundary < position)
		boundary += doubleByteCharAt(table, data + boundary, bytes.size() - boundary).byteLength;
	return boundary;
}

// An odd last byte and a lone surrogate are malformed characters
[[nodiscard]] char16_t* decodeUtf16(QByteArrayView bytes, char16_t* out, bool bigEndian)
{
	const uint8_t* const data = unsignedBytes(bytes);
	char16_t* const begin = out;
	for (qsizetype position = 0; position + 1 < bytes.size(); position += 2)
	{
		const char16_t unit = utf16UnitAt(data + position, bigEndian);
		const bool previousIsHigh = out != begin && QChar::isHighSurrogate(out[-1]);
		if (QChar::isLowSurrogate(unit) && !previousIsHigh)
			*out++ = QChar::ReplacementCharacter;
		else
		{
			if (previousIsHigh && !QChar::isLowSurrogate(unit))
				out[-1] = QChar::ReplacementCharacter;
			*out++ = unit;
		}
	}

	if (out != begin && QChar::isHighSurrogate(out[-1]))
		out[-1] = QChar::ReplacementCharacter;
	if (bytes.size() % 2 != 0)
		*out++ = QChar::ReplacementCharacter;
	return out;
}

} // namespace

CTextBlockDecoder::CTextBlockDecoder(Unicode encoding) : _encoding{ encoding }
{
}

CTextBlockDecoder::CTextBlockDecoder(const ByteTable& byteTable) : _encoding{ byteTable }
{
}

CTextBlockDecoder::CTextBlockDecoder(std::shared_ptr<const DoubleByteTable> doubleByteTable) : _encoding{ std::move(doubleByteTable) }
{
}

CTextBlockDecoder CTextBlockDecoder::latin1()
{
	ByteTable byteTable;
	for (size_t byte = 0; byte < byteTable.size(); ++byte)
		byteTable[byte] = static_cast<char16_t>(byte);
	return CTextBlockDecoder{ byteTable };
}

qsizetype CTextBlockDecoder::boundaryAtOrAfter(QByteArrayView bytes, qsizetype position) const
{
	assert_debug_only(position >= 0 && position <= bytes.size());

	if (std::holds_alternative<ByteTable>(_encoding))
		return position;
	if (const auto* const doubleByteTable = std::get_if<std::shared_ptr<const DoubleByteTable>>(&_encoding))
		return doubleByteBoundaryAtOrAfter(**doubleByteTable, bytes, position);

	const Unicode unicode = std::get<Unicode>(_encoding);
	const uint8_t* const data = unsignedBytes(bytes);
	switch (unicode)
	{
	case Unicode::Utf8:
		// Inside a character only if the nearest byte before that can start one starts one that reaches past the position
		for (qsizetype lead = position - 1; lead >= 0 && lead > position - maxCharBytes; --lead)
		{
			if (!isContinuationByte(data[lead]))
				return std::max(position, lead + utf8CharAt(data + lead, bytes.size() - lead).byteLength);
		}
		return position;
	case Unicode::Utf16LE:
	case Unicode::Utf16BE:
	{
		const qsizetype unitStart = position + position % 2;
		const bool splitsPair = unitStart >= 2 && unitStart + 2 <= bytes.size()
			&& QChar::isHighSurrogate(utf16UnitAt(data + unitStart - 2, isBigEndian(unicode)))
			&& QChar::isLowSurrogate(utf16UnitAt(data + unitStart, isBigEndian(unicode)));
		return std::min(unitStart + (splitsPair ? 2 : 0), bytes.size());
	}
	case Unicode::Utf32LE:
	case Unicode::Utf32BE:
		return std::min((position + 3) / 4 * 4, bytes.size());
	}
	assert_and_return_unconditional_r("Unknown encoding", position);
}

qsizetype CTextBlockDecoder::boundaryContext() const
{
	return std::holds_alternative<std::shared_ptr<const DoubleByteTable>>(_encoding) ? doubleByteBoundaryContext : maxCharBytes;
}

void CTextBlockDecoder::appendDecoded(QByteArrayView bytes, QString& text) const
{
	const qsizetype sizeBefore = text.size();
	text.resize(sizeBefore + bytes.size()); // No encoding gives more UTF-16 units than bytes
	char16_t* const begin = reinterpret_cast<char16_t*>(text.data());
	char16_t* const out = begin + sizeBefore;

	const char16_t* const end = [&] {
		if (const ByteTable* const byteTable = std::get_if<ByteTable>(&_encoding))
			return std::transform(bytes.begin(), bytes.end(), out, [byteTable](char byte) { return (*byteTable)[static_cast<uint8_t>(byte)]; });
		if (const auto* const doubleByteTable = std::get_if<std::shared_ptr<const DoubleByteTable>>(&_encoding))
			return decodeChars(bytes, out, [&table = **doubleByteTable](const uint8_t* data, qsizetype available) { return doubleByteCharAt(table, data, available); });

		const Unicode encoding = std::get<Unicode>(_encoding);
		if (encoding == Unicode::Utf8)
			return decodeChars(bytes, out, utf8CharAt);
		if (encoding == Unicode::Utf16LE || encoding == Unicode::Utf16BE)
			return decodeUtf16(bytes, out, isBigEndian(encoding));
		return decodeChars(bytes, out, [bigEndian = isBigEndian(encoding)](const uint8_t* data, qsizetype available) { return utf32CharAt(data, available, bigEndian); });
	}();

	text.truncate(end - begin);
}

qsizetype CTextBlockDecoder::byteLength(QByteArrayView bytes, qsizetype charCount) const
{
	if (std::holds_alternative<ByteTable>(_encoding))
		return std::min(charCount, bytes.size());
	if (const auto* const doubleByteTable = std::get_if<std::shared_ptr<const DoubleByteTable>>(&_encoding))
		return byteLengthOfChars(bytes, charCount, [&table = **doubleByteTable](const uint8_t* data, qsizetype available) { return doubleByteCharAt(table, data, available); });

	const Unicode encoding = std::get<Unicode>(_encoding);
	if (encoding == Unicode::Utf8)
		return byteLengthOfChars(bytes, charCount, utf8CharAt);
	if (encoding == Unicode::Utf16LE || encoding == Unicode::Utf16BE)
		return std::min(charCount * 2, bytes.size());
	return byteLengthOfChars(bytes, charCount, [bigEndian = isBigEndian(encoding)](const uint8_t* data, qsizetype available) { return utf32CharAt(data, available, bigEndian); });
}

qsizetype CTextBlockDecoder::lineBreakCount(QByteArrayView bytes) const
{
	// Counting bytes takes much less time than decoding, where no longer character has such a byte in it
	if (const Unicode* const unicode = std::get_if<Unicode>(&_encoding); unicode && *unicode == Unicode::Utf8)
		return std::count(bytes.begin(), bytes.end(), '\n');
	if (const ByteTable* const byteTable = std::get_if<ByteTable>(&_encoding))
	{
		qsizetype count = 0;
		for (size_t byte = 0; byte < byteTable->size(); ++byte) // One byte value is a line feed, or few
		{
			if ((*byteTable)[byte] == u'\n')
				count += std::count(bytes.begin(), bytes.end(), static_cast<char>(byte));
		}
		return count;
	}

	QString text;
	appendDecoded(bytes, text);
	return text.count(u'\n');
}
