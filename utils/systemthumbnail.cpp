#include "systemthumbnail.h"

#if defined _WIN32 || defined __APPLE__
#include "assert/advanced_assert.h"

#include <filesystem>
#include <optional>

QImage systemThumbnail(const QString& path, const int requestedSize, const ThumbnailSource source)
{
	assert_and_return_r(requestedSize > 0, {});

	const std::optional<SystemThumbnail> thumbnail = systemThumbnail(std::filesystem::path{ path.toStdU16String() }.make_preferred(), static_cast<uint32_t>(requestedSize), source);
	if (!thumbnail)
		return {};

	// Copied: an image made over the pixels does not own them
	return QImage{ reinterpret_cast<const uchar*>(thumbnail->pixels.data()), static_cast<int>(thumbnail->width), static_cast<int>(thumbnail->height), QImage::Format_ARGB32_Premultiplied }.copy();
}
#endif
