#pragma once

#if defined _WIN32 || defined __APPLE__
#include "compiler/compiler_warnings_control.h"
#include "system/systemthumbnail.hpp"

DISABLE_COMPILER_WARNINGS
#include <QImage>
#include <QString>
RESTORE_COMPILER_WARNINGS

// cpputils' systemThumbnail in QImage::Format_ARGB32_Premultiplied: see there for the size, the threads and the blocking.
// Null when the file has no thumbnail.
[[nodiscard]] QImage systemThumbnail(const QString& path, int requestedSize, ThumbnailSource source);
#endif
