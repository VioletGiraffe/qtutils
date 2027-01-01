#pragma once

#include "ctextblockdecoder.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

class CByteSource;
class CTextBlock;

// Numbers the lines of a text read from a CByteSource: tells how many line breaks precede a position, as far as they are counted. Positions are byte offsets in the text.
// The owner counts them from the start of the text on, a block at a time, possibly on another thread, and adds the results here.
class CLineBreakIndex
{
public:
	// How much of the text is read to look up a position, at most. Every such part of the text takes 16 bytes of memory.
	static constexpr int64_t partSize = 64 * 1024;

	struct Part
	{
		int64_t end; // The next part starts there
		int64_t lineBreaks;
	};
	// Counts the line breaks between two character boundaries in the block. 'from' is the end of the last part counted before.
	[[nodiscard]] static std::vector<Part> countParts(const CTextBlock& block, int64_t from, int64_t to);

	CLineBreakIndex(std::shared_ptr<const CByteSource> source, const CTextBlockDecoder& decoder);

	// The first part must start at countedUpTo()
	void addParts(const std::vector<Part>& parts);
	[[nodiscard]] int64_t countedUpTo() const { return _totals.back().end; }
	[[nodiscard]] int64_t countedLineBreaks() const { return _totals.back().lineBreaks; }

	// nullopt past countedUpTo(), or if the text cannot be read
	[[nodiscard]] std::optional<int64_t> lineBreaksBefore(int64_t position) const;

private:
	const std::shared_ptr<const CByteSource> _source;
	const CTextBlockDecoder _decoder;
	std::vector<Part> _totals; // The line breaks before the end of each part. The first one is empty, at the start of the text.
};
