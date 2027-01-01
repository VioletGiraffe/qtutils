#include "ctextblocksearch.h"
#include "cbytesource.h"


// Submodule includes
#include "assert/advanced_assert.h"


DISABLE_COMPILER_WARNINGS
#include <QByteArrayView>
#include <QString>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <utility>

CTextBlockSearch::CTextBlockSearch(const CByteSource& source, const CTextBlockDecoder& decoder, CTextMatcher matcher) :
	_source{ source },
	_decoder{ decoder },
	_matcher{ std::move(matcher) }
{
}

int64_t CTextBlockSearch::marginSize() const
{
	// For a literal: a match starting at the range's last character, and the character after it, which decides on a whole word
	const std::optional<qsizetype> literalLength = _matcher.literalLength();
	return literalLength ? (*literalLength + 1) * CTextBlockDecoder::maxCharBytes : maxRegexReach;
}

std::optional<CTextBlockSearch::Matches> CTextBlockSearch::matchesStartingIn(int64_t from, int64_t to) const
{
	const int64_t contentSize = _source.size();
	assert_and_return_r(from >= 0 && from <= to && to <= contentSize, std::nullopt);

	// The decoder needs the bytes around a position to find the character boundary there, in a block that starts at a multiple of its maxCharBytes
	constexpr int64_t boundaryContext = CTextBlockDecoder::maxCharBytes;
	const int64_t textFrom = std::max<int64_t>(from - marginSize(), 0);
	const int64_t textTo = std::min(to + marginSize(), contentSize);
	const int64_t blockStart = std::max<int64_t>(textFrom - boundaryContext, 0) / boundaryContext * boundaryContext;
	const int64_t blockEnd = std::min(textTo + boundaryContext, contentSize);

	const std::optional<QByteArray> block = _source.read(blockStart, blockEnd - blockStart);
	if (!block)
		return std::nullopt;
	assert_and_return_r(block->size() == blockEnd - blockStart, std::nullopt);

	const QByteArrayView bytes{ *block };
	const auto boundaryInBlock = [&](int64_t position) { return _decoder.boundaryAtOrAfter(bytes, static_cast<qsizetype>(position - blockStart)); };
	const qsizetype textBegin = boundaryInBlock(textFrom);
	const qsizetype rangeBegin = boundaryInBlock(from);
	const qsizetype rangeEnd = boundaryInBlock(to);
	const qsizetype textEnd = boundaryInBlock(textTo);

	// The text around the range is part of the haystack: ^ matches only at the content's start, and lookbehinds and word boundaries see what precedes the range
	QString text;
	_decoder.appendDecoded(bytes.sliced(textBegin, rangeBegin - textBegin), text);
	const qsizetype firstChar = text.size();
	_decoder.appendDecoded(bytes.sliced(rangeBegin, rangeEnd - rangeBegin), text);
	const qsizetype endChar = text.size();
	_decoder.appendDecoded(bytes.sliced(rangeEnd, textEnd - rangeEnd), text);

	// Maps characters to bytes in the block, in ascending order only: each call continues from the previous one
	qsizetype mappedChar = firstChar;
	qsizetype mappedByte = rangeBegin;
	const auto byteOfChar = [&](qsizetype charPosition) {
		mappedByte += _decoder.byteLength(bytes.sliced(mappedByte), charPosition - mappedChar);
		mappedChar = charPosition;
		return mappedByte;
	};

	Matches result;
	const auto addMatch = [&](qsizetype position, qsizetype length) {
		const qsizetype matchBegin = byteOfChar(position);
		result.ranges.push_back({ .start = blockStart + matchBegin, .length = byteOfChar(position + length) - matchBegin });
	};

	const auto [nextChar, gaveUp] = _matcher.forEachMatch(text, firstChar, endChar, addMatch);
	result.gaveUp = gaveUp;
	result.nextFrom = blockStart + (nextChar == endChar ? rangeEnd : byteOfChar(nextChar));
	return result;
}
