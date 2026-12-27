#pragma once

#include "compiler/compiler_warnings_control.h"
#include "system/systemthumbnail.hpp"

DISABLE_COMPILER_WARNINGS
#include <QImage>
#include <QString>
RESTORE_COMPILER_WARNINGS

#include <atomic>
#include <expected>

// The thumbnail the system's file manager shows for a file, in QImage::Format_ARGB32_Premultiplied.
// Fails when there is none; the error is the reason, in English, for logs.
// Windows, macOS: cpputils' systemThumbnail; see there for the size, the threads, the blocking and the errors. cancelled is ignored.
// Linux, FreeBSD: the freedesktop.org thumbnail cache, else the installed thumbnailer for the file's MIME type. Any thread; blocks.
//   The image is the smallest cache size at least requestedSize, up to the cache's largest, 1024 px.
//   A cached thumbnail without Thumb::MTime counts as current when it is no older than the file.
//   A thumbnailer runs under bubblewrap when it works here: the file system read-only, no network, nothing writable but a private /tmp.
//   A thumbnailer is killed after 10 s, or once cancelled is set.
//   CacheOrExtract stores the thumbnail a thumbnailer made in the cache.
//   CacheOrExtract also records, under the cache's fail/ folder, a file its thumbnailer fails on: no thumbnailer runs for it again until the file changes.
//   A timeout or a cancel is not recorded.
[[nodiscard]] std::expected<QImage, QString> systemThumbnail(const QString& path, int requestedSize, ThumbnailSource source, const std::atomic_bool* cancelled = nullptr);

// As systemThumbnail(), but scaled down to fit in a square of maxSize pixels. Null if there is none.
[[nodiscard]] QImage systemThumbnailWithin(const QString& path, int maxSize, ThumbnailSource source, const std::atomic_bool* cancelled = nullptr);
