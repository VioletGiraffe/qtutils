#include "ctextblock.h"
#include "cbytesource.h"


// Submodule includes
#include "assert/advanced_assert.h"


#include <algorithm>
#include <utility>

std::optional<CTextBlock> CTextBlock::read(const CByteSource& source, const CTextBlockDecoder& decoder, int64_t from, int64_t to)
{
	const int64_t textSize = source.size();
	assert_and_return_r(from >= 0 && from <= to && to <= textSize, std::nullopt);

	// What CTextBlockDecoder::boundaryAtOrAfter() needs for positions in the range
	constexpr int64_t charBytes = CTextBlockDecoder::maxCharBytes;
	const int64_t start = std::max<int64_t>(from - decoder.boundaryContext(), 0) / charBytes * charBytes;
	const int64_t end = std::min(to + charBytes, textSize);

	std::optional<QByteArray> bytes = source.read(start, end - start);
	if (!bytes)
		return std::nullopt;
	assert_and_return_r(bytes->size() == end - start, std::nullopt);
	return CTextBlock{ decoder, std::move(*bytes), start, to };
}

CTextBlock::CTextBlock(const CTextBlockDecoder& decoder, QByteArray bytes, int64_t start, int64_t to) :
	_decoder{ decoder },
	_bytes{ std::move(bytes) },
	_start{ start },
	_to{ to },
	_end{ start + _decoder.boundaryAtOrAfter(_bytes, static_cast<qsizetype>(to - start)) }
{
}

int64_t CTextBlock::characterBoundary(int64_t position) const
{
	assert_debug_only(position >= _start && position <= _end);
	return position >= _to ? _end : _start + _decoder.boundaryAtOrAfter(_bytes, static_cast<qsizetype>(position - _start));
}

QByteArrayView CTextBlock::bytes(int64_t from, int64_t to) const
{
	const int64_t begin = characterBoundary(from);
	return QByteArrayView{ _bytes }.sliced(static_cast<qsizetype>(begin - _start), static_cast<qsizetype>(characterBoundary(to) - begin));
}

void CTextBlock::appendText(int64_t from, int64_t to, QString& text) const
{
	_decoder.appendDecoded(bytes(from, to), text);
}

QString CTextBlock::text(int64_t from, int64_t to) const
{
	QString text;
	appendText(from, to, text);
	return text;
}

int64_t CTextBlock::lineBreakCount(int64_t from, int64_t to) const
{
	return _decoder.lineBreakCount(bytes(from, to));
}
