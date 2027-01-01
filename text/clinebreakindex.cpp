#include "clinebreakindex.h"
#include "cbytesource.h"
#include "ctextblock.h"


// Submodule includes
#include "assert/advanced_assert.h"


#include <algorithm>
#include <iterator>
#include <utility>

std::vector<CLineBreakIndex::Part> CLineBreakIndex::countParts(const CTextBlock& block, int64_t from, int64_t to)
{
	std::vector<Part> parts;
	while (from < to)
	{
		const int64_t partEnd = block.characterBoundary(std::min((from / partSize + 1) * partSize, to));
		parts.push_back({ .end = partEnd, .lineBreaks = block.lineBreakCount(from, partEnd) });
		from = partEnd;
	}
	return parts;
}

CLineBreakIndex::CLineBreakIndex(std::shared_ptr<const CByteSource> source, const CTextBlockDecoder& decoder) :
	_source{ std::move(source) },
	_decoder{ decoder },
	_totals{ Part{ .end = 0, .lineBreaks = 0 } }
{
}

void CLineBreakIndex::addParts(const std::vector<Part>& parts)
{
	for (const Part& part : parts)
	{
		assert_debug_only(part.end > countedUpTo());
		_totals.push_back({ .end = part.end, .lineBreaks = countedLineBreaks() + part.lineBreaks });
	}
}

std::optional<int64_t> CLineBreakIndex::lineBreaksBefore(int64_t position) const
{
	assert_and_return_r(position >= 0, std::nullopt);
	if (position > countedUpTo())
		return std::nullopt;

	const Part& before = *std::prev(std::ranges::upper_bound(_totals, position, {}, &Part::end));
	if (before.end == position)
		return before.lineBreaks;

	const std::optional<CTextBlock> block = CTextBlock::read(*_source, _decoder, before.end, position);
	if (!block)
		return std::nullopt;
	return before.lineBreaks + block->lineBreakCount(before.end, position);
}
