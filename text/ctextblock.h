#pragma once

#include "ctextblockdecoder.h"

#include "compiler/compiler_warnings_control.h"

DISABLE_COMPILER_WARNINGS
#include <QByteArray>
#include <QByteArrayView>
#include <QString>
RESTORE_COMPILER_WARNINGS

#include <cstdint>
#include <optional>

class CByteSource;

// A part of a text read from a CByteSource, with the bytes around it that tell where its characters start.
// Positions are byte offsets in the text.
class CTextBlock
{
public:
	// Reads the characters that start in [from, to). nullopt when they could not be read.
	[[nodiscard]] static std::optional<CTextBlock> read(const CByteSource& source, const CTextBlockDecoder& decoder, int64_t from, int64_t to);

	// The functions below take positions from 'from' to the end of the last character read

	// The start of the first character at or after the position
	[[nodiscard]] int64_t characterBoundary(int64_t position) const;
	// The characters that start in [from, to)
	[[nodiscard]] QByteArrayView bytes(int64_t from, int64_t to) const;
	void appendText(int64_t from, int64_t to, QString& text) const;
	[[nodiscard]] QString text(int64_t from, int64_t to) const;
	[[nodiscard]] int64_t lineBreakCount(int64_t from, int64_t to) const;

private:
	CTextBlock(const CTextBlockDecoder& decoder, QByteArray bytes, int64_t start, int64_t to);

private:
	CTextBlockDecoder _decoder;
	QByteArray _bytes;
	int64_t _start; // Of _bytes
	int64_t _to;
	int64_t _end; // Of the last character that starts before _to
};
