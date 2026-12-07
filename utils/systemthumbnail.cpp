#include "systemthumbnail.h"
#include "assert/advanced_assert.h"

#if defined _WIN32 || defined __APPLE__
#include <filesystem>
#include <optional>
#else
DISABLE_COMPILER_WARNINGS
#include <QByteArray>
#include <QCryptographicHash>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QLatin1StringView>
#include <QStandardPaths>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <array>
#endif

#if defined _WIN32 || defined __APPLE__
QImage systemThumbnail(const QString& path, const int requestedSize, const ThumbnailSource source)
{
	assert_and_return_r(requestedSize > 0, {});

	const std::optional<SystemThumbnail> thumbnail = systemThumbnail(std::filesystem::path{ path.toStdU16String() }.make_preferred(), static_cast<uint32_t>(requestedSize), source);
	if (!thumbnail)
		return {};

	// Copied: an image made over the pixels does not own them
	return QImage{ reinterpret_cast<const uchar*>(thumbnail->pixels.data()), static_cast<int>(thumbnail->width), static_cast<int>(thumbnail->height), QImage::Format_ARGB32_Premultiplied }.copy();
}
#else
namespace {

struct CacheFolder
{
	QLatin1StringView name;
	int size;
};

// The Thumbnail Managing Standard's sizes, smallest first
constexpr std::array<CacheFolder, 4> cacheFolders{ {
	{ QLatin1StringView{ "normal" }, 128 },
	{ QLatin1StringView{ "large" }, 256 },
	{ QLatin1StringView{ "x-large" }, 512 },
	{ QLatin1StringView{ "xx-large" }, 1024 },
} };

// The URI's MD5 as a file name
// The URI must match GLib's g_filename_to_uri byte for byte: other programs file their thumbnails under its hash
// Not QUrl: whether it escapes '[' and ']' in a path depends on the Qt version
[[nodiscard]] QString cacheFileName(const QString& absolutePath)
{
	// What GLib 2.80 leaves unescaped besides the unreserved characters, which toPercentEncoding always keeps
	const QByteArray uri = "file://" + QFile::encodeName(absolutePath).toPercentEncoding("/!$&'()*+,:=@");
	return QString::fromLatin1(QCryptographicHash::hash(uri, QCryptographicHash::Md5).toHex()) + QStringLiteral(".png");
}

// Without Thumb::MTime, which PCManFM leaves out, a thumbnail no older than the file counts as current
// The decoded image's text, not QImageReader::text(): the reader cuts a key at its first ':'
[[nodiscard]] bool isCurrent(const QImage& thumbnail, const QString& thumbnailPath, const QDateTime& fileModified)
{
	const QString thumbnailMTime = thumbnail.text(QStringLiteral("Thumb::MTime"));
	if (thumbnailMTime.isEmpty())
		return QFileInfo{ thumbnailPath }.lastModified() >= fileModified;

	return thumbnailMTime.toLongLong() == fileModified.toSecsSinceEpoch();
}

}

QImage systemThumbnail(const QString& path, const int requestedSize, [[maybe_unused]] const ThumbnailSource source)
{
	assert_and_return_r(requestedSize > 0, {});

	const QFileInfo file{ path };
	const QDateTime modified = file.lastModified();
	if (!modified.isValid()) // No such file
		return {};

	const QString cacheFolder = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + QStringLiteral("/thumbnails/");
	const QString fileName = cacheFileName(file.absoluteFilePath());
	const int smallestSize = std::min(requestedSize, cacheFolders.back().size);
	for (const CacheFolder& folder : cacheFolders)
	{
		if (folder.size < smallestSize)
			continue;

		// Opened here: a reader given a missing file by name retries it with every image format's extension appended
		QFile thumbnailFile{ cacheFolder + folder.name + '/' + fileName };
		if (!thumbnailFile.open(QIODevice::ReadOnly))
			continue;

		const QImage image = QImageReader{ &thumbnailFile, "png" }.read();
		if (!image.isNull() && isCurrent(image, thumbnailFile.fileName(), modified))
			return image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
	}

	return {};
}
#endif
