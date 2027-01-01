#pragma once

#include "compiler/compiler_warnings_control.h"

DISABLE_COMPILER_WARNINGS
#include <QByteArray>
RESTORE_COMPILER_WARNINGS

#include <cstdint>
#include <memory>
#include <optional>
#include <utility>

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

// Loaded content
class CByteArraySource final : public CByteSource
{
public:
	explicit CByteArraySource(QByteArray bytes) : _bytes{ std::move(bytes) } {}

	[[nodiscard]] int64_t size() const override { return _bytes.size(); }
	[[nodiscard]] std::optional<QByteArray> read(int64_t offset, int64_t count) const override { return _bytes.sliced(offset, count); }

private:
	const QByteArray _bytes;
};

// Another source without its first bytes, such as a byte order mark
class COffsetByteSource final : public CByteSource
{
public:
	COffsetByteSource(std::shared_ptr<const CByteSource> source, int64_t start) : _source{ std::move(source) }, _start{ start } {}

	[[nodiscard]] int64_t size() const override { return _source->size() - _start; }
	[[nodiscard]] std::optional<QByteArray> read(int64_t offset, int64_t count) const override { return _source->read(_start + offset, count); }

private:
	const std::shared_ptr<const CByteSource> _source;
	const int64_t _start;
};
