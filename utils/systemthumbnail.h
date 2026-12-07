#pragma once

#include "compiler/compiler_warnings_control.h"
#include "system/systemthumbnail.hpp"

DISABLE_COMPILER_WARNINGS
#include <QImage>
#include <QString>
RESTORE_COMPILER_WARNINGS

// The thumbnail the system's file manager shows for a file, in QImage::Format_ARGB32_Premultiplied. Null when there is none.
// Windows, macOS: cpputils' systemThumbnail; see there for the size, the threads and the blocking.
// Linux, FreeBSD: the freedesktop.org thumbnail cache only, whatever the source. Any thread; blocks on reading the files.
//   The image is the smallest cached size at least requestedSize, up to the cache's largest, 1024 px.
//   A thumbnail without Thumb::MTime counts as current when it is no older than the file.
[[nodiscard]] QImage systemThumbnail(const QString& path, int requestedSize, ThumbnailSource source);
