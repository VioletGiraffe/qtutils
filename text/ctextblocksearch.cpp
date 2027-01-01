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

	const int64_t textFrom = std::max<int64_t>(from - marginSize(), 0);
	const int64_t textTo = std::min(to + marginSize(), contentSize);
	const std::optional<CTextBlock> block = CTextBlock::read(_source, _decoder, textFrom, textTo);
	if (!block)
		return std::nullopt;

	// The text around the range is part of the haystack: ^ matches only at the content's start, and lookbehinds and word boundaries see what precedes the range
	QString text;
	block->appendText(textFrom, from, text);
	const qsizetype firstChar = text.size();
	block->appendText(from, to, text);
	const qsizetype endChar = text.size();
	block->appendText(to, textTo, text);

	// Maps characters to bytes from the range's start on, in ascending order only: each call continues from the previous one
	const int64_t rangeBegin = block->characterBoundary(from);
	const QByteArrayView bytes = block->bytes(from, textTo);
	qsizetype mappedChar = firstChar;
	qsizetype mappedByte = 0;
	const auto byteOfChar = [&](qsizetype charPosition) {
		mappedByte += _decoder.byteLength(bytes.sliced(mappedByte), charPosition - mappedChar);
		mappedChar = charPosition;
		return mappedByte;
	};

	Matches result{ .ranges = {}, .block = *block };
	const auto addMatch = [&](qsizetype position, qsizetype length) {
		const qsizetype matchBegin = byteOfChar(position);
		result.ranges.push_back({ .start = rangeBegin + matchBegin, .length = byteOfChar(position + length) - matchBegin });
	};

	const auto [nextChar, gaveUp] = _matcher.forEachMatch(text, firstChar, endChar, addMatch);
	result.gaveUp = gaveUp;
	result.nextFrom = nextChar == endChar ? block->characterBoundary(to) : rangeBegin + byteOfChar(nextChar);
	return result;
}
