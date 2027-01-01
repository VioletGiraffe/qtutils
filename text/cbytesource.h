#pragma once

#include "compiler/compiler_warnings_control.h"

DISABLE_COMPILER_WARNINGS
#include <QByteArray>
RESTORE_COMPILER_WARNINGS

#include <cstdint>
#include <optional>

// Content read a part at a time, such as a file too large to load. A byte order mark is not part of the content.
class CByteSource
{
public:
	virtual ~CByteSource() = default;

	// Constant
	[[nodiscard]] virtual int64_t size() const = 0;
	// The bytes of [offset, offset + count), which must lie within the content. Called from several threads at once.
	// nullopt when not all of them could be read: an I/O error, or the file has shrunk.
	[[nodiscard]] virtual std::optional<QByteArray> read(int64_t offset, int64_t count) const = 0;
};
