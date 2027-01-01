#include "text/ctextblockdecoder.h"
#include "qtcore_helpers/catch_qt.hpp"


// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QByteArray>
#include <QString>
#include <QStringEncoder>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <random>
#include <utility>
#include <vector>

using Unicode = CTextBlockDecoder::Unicode;

namespace {

constexpr std::array unicodeEncodings{
	std::pair{ Unicode::Utf8, QStringConverter::Utf8 },
	std::pair{ Unicode::Utf16LE, QStringConverter::Utf16LE },
	std::pair{ Unicode::Utf16BE, QStringConverter::Utf16BE },
	std::pair{ Unicode::Utf32LE, QStringConverter::Utf32LE },
	std::pair{ Unicode::Utf32BE, QStringConverter::Utf32BE },
};

QString decoded(const CTextBlockDecoder& decoder, QByteArrayView bytes)
{
	QString text;
	decoder.appendDecoded(bytes, text);
	return text;
}

QString replacements(qsizetype count)
{
	return QString{ count, QChar{ QChar::ReplacementCharacter } };
}

// As in the Chinese, Japanese and Korean encodings: the lead bytes' values, and some of ASCII, are valid second bytes too
CTextBlockDecoder doubleByteDecoder()
{
	const auto table = std::make_shared<CTextBlockDecoder::DoubleByteTable>();
	for (size_t byte = 0; byte < 256; ++byte)
	{
		const bool lead = byte > 0x80 && byte < 0xFF;
		table->singleBytes[byte] = byte < 0x80 ? static_cast<char16_t>(byte) : char16_t{ QChar::ReplacementCharacter };
		if (!lead)
			continue;

		std::vector<char16_t>& characters = table->afterLeadByte[byte];
		characters.assign(256, QChar::ReplacementCharacter);
		for (size_t second = 'a'; second < 0xFF; ++second)
		{
			if (second != 0x7F)
				characters[second] = static_cast<char16_t>(0x4E00 + (byte - 0x81) * 158 + (second - 'a'));
		}
	}
	return CTextBlockDecoder{ table };
}

// Values that start, continue and break characters in every encoding
QByteArray randomBytes(std::mt19937& random, qsizetype size)
{
	static constexpr std::array<uint8_t, 26> values{ 0x00, 0x00, 0x00, 0x01, '\n', '\n', 0x10, 0x11, 'a', 'b', 0x7F, 0x80, 0x8F, 0x90, 0x9F, 0xA0, 0xBF, 0xC2, 0xD8, 0xDB, 0xDC, 0xDF, 0xE0, 0xED, 0xF0, 0xF4 };
	QByteArray bytes;
	for (qsizetype i = 0; i < size; ++i)
		bytes += static_cast<char>(values[random() % values.size()]);
	return bytes;
}

} // namespace

TEST_CASE("Block decoder reads valid text as Qt encoded it", "[textblockdecoder]")
{
	const QString text = QStringLiteral("ASCII, äöü, Привет, 漢字, 😀\U0010FFFF, \uFEFF\uFFFD");
	for (const auto& [encoding, qtEncoding] : unicodeEncodings)
	{
		QStringEncoder encoder{ qtEncoding, QStringConverter::Flag::Default };
		const QByteArray bytes = encoder.encode(text);
		INFO(QStringConverter::nameForEncoding(qtEncoding));
		CHECK(decoded(CTextBlockDecoder{ encoding }, bytes) == text);
	}
}

TEST_CASE("Block decoder reads every byte through the table of an 8-bit encoding", "[textblockdecoder]")
{
	CHECK(decoded(CTextBlockDecoder::latin1(), QByteArray{ "a\0\xE4\xFF", 4 }) == QString::fromLatin1(QByteArray{ "a\0\xE4\xFF", 4 }));

	CTextBlockDecoder::ByteTable table{};
	table[0xCF] = u'П';
	table['a'] = u'a';
	CHECK(decoded(CTextBlockDecoder{ table }, "a\xCF") == QStringLiteral("aП"));

	table[0x15] = table[0x85] = u'\n'; // As EBCDIC has it, not at 0x0A
	CHECK(CTextBlockDecoder{ table }.lineBreakCount("a\x15\n\x85\x15") == 3);
}

TEST_CASE("Block decoder reads one and two byte characters of a double-byte encoding", "[textblockdecoder]")
{
	const CTextBlockDecoder decoder = doubleByteDecoder();
	CHECK(decoded(decoder, "a\x81" "ab\x82\x81") == QStringLiteral("a") + QChar{ 0x4E00 } + u'b' + QChar{ 0x4E00 + 158 + 0x81 - 'a' });
	// A lead byte before what is no second byte, and one cut short
	CHECK(decoded(decoder, "\x81\n\x81") == replacements(1) + u'\n' + replacements(1));
}

TEST_CASE("Block decoder finds a boundary after a long run of lead byte values", "[textblockdecoder]")
{
	const CTextBlockDecoder decoder = doubleByteDecoder();
	const qsizetype context = decoder.boundaryContext();
	// The characters start at odd positions, so an even one is inside a character
	const QByteArray bytes = 'a' + QByteArray{ 2 * context, '\x90' };
	for (const qsizetype position : { qsizetype{ 1 }, qsizetype{ 2 }, context - 1, context, context + 1 })
	{
		INFO(position);
		CHECK(decoder.boundaryAtOrAfter(bytes, position) == position + (position % 2 == 0 ? 1 : 0));
	}
}

TEST_CASE("Block decoder replaces malformed bytes one by one", "[textblockdecoder]")
{
	const CTextBlockDecoder utf8{ Unicode::Utf8 };
	CHECK(decoded(utf8, "\xC3(") == replacements(1) + u'(');
	CHECK(decoded(utf8, "\xE2\x82") == replacements(2)); // Cut short
	CHECK(decoded(utf8, "\xE2\x82z") == replacements(2) + u'z');
	CHECK(decoded(utf8, "\xED\xA0\x80") == replacements(3)); // A surrogate
	CHECK(decoded(utf8, "\xC0\xAF") == replacements(2)); // Overlong
	CHECK(decoded(utf8, "\xE0\x9F\xBF") == replacements(3)); // Overlong
	CHECK(decoded(utf8, "\xF4\x90\x80\x80") == replacements(4)); // Past U+10FFFF

	const CTextBlockDecoder utf16{ Unicode::Utf16LE };
	CHECK(decoded(utf16, QByteArray{ "\x00\xD8" "a\x00", 4 }) == replacements(1) + u'a'); // A high surrogate alone
	CHECK(decoded(utf16, QByteArray{ "\x00\xDC" "a\x00", 4 }) == replacements(1) + u'a'); // A low surrogate alone
	CHECK(decoded(utf16, QByteArray{ "a\x00" "b", 3 }) == u'a' + replacements(1)); // Cut short

	const CTextBlockDecoder utf32{ Unicode::Utf32BE };
	CHECK(decoded(utf32, QByteArray{ "\x00\x11\x00\x00" "\x00\x00\xD8\x00" "\x00\x00\x00" "a", 12 }) == replacements(2) + u'a');
	CHECK(decoded(utf32, QByteArray{ "\x00\x00\x00" "a" "\x00\x00", 6 }) == u'a' + replacements(1)); // Cut short
}

TEST_CASE("Block decoder gives the same characters wherever the text is split", "[textblockdecoder]")
{
	std::mt19937 random{ 1 };
	std::vector<CTextBlockDecoder> decoders{ CTextBlockDecoder::latin1(), doubleByteDecoder() };
	for (const auto& encoding : unicodeEncodings)
		decoders.emplace_back(encoding.first);

	for (size_t decoderIndex = 0; decoderIndex < decoders.size(); ++decoderIndex)
	{
		const CTextBlockDecoder& decoder = decoders[decoderIndex];
		for (qsizetype size = 0; size < 64; ++size)
		{
			const QByteArray bytes = randomBytes(random, size);
			const QString whole = decoded(decoder, bytes);
			INFO("Decoder " << decoderIndex << ", bytes " << bytes.toHex(' '));
			REQUIRE(decoder.lineBreakCount(bytes) == whole.count(u'\n'));

			std::vector<qsizetype> boundaries;
			for (qsizetype charCount = 0; charCount <= whole.size(); ++charCount)
			{
				if (charCount == 0 || !whole[charCount - 1].isHighSurrogate())
					boundaries.push_back(decoder.byteLength(bytes, charCount));
			}
			REQUIRE(boundaries.back() == size);

			for (qsizetype position = 0; position <= size; ++position)
			{
				// As little as boundaryAtOrAfter() may be given
				constexpr qsizetype charBytes = CTextBlockDecoder::maxCharBytes;
				const qsizetype blockStart = std::max<qsizetype>(position - decoder.boundaryContext(), 0) / charBytes * charBytes;
				const qsizetype blockEnd = std::min(position + charBytes, size);
				const qsizetype boundary = blockStart + decoder.boundaryAtOrAfter(QByteArrayView{ bytes }.sliced(blockStart, blockEnd - blockStart), position - blockStart);

				INFO("Size " << size << ", position " << position);
				REQUIRE(boundary == *std::ranges::lower_bound(boundaries, position));

				const QString before = decoded(decoder, QByteArrayView{ bytes }.first(boundary));
				REQUIRE(before + decoded(decoder, QByteArrayView{ bytes }.sliced(boundary)) == whole);
				REQUIRE(decoder.byteLength(bytes, before.size()) == boundary);
			}
		}
	}
}
