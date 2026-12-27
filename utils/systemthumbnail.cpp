#include "systemthumbnail.h"
#include "assert/advanced_assert.h"

#if defined _WIN32 || defined __APPLE__
#include <filesystem>
#else
#include "container/flat_map.hpp"
#include "qtcore_helpers/xdgkeyfile.hpp"
#include "system/shellwords.hpp"

DISABLE_COMPILER_WARNINGS
#include <QByteArray>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QLatin1StringView>
#include <QMimeDatabase>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>
#include <QStringList>
#include <QTemporaryDir>
#include <QTemporaryFile>
RESTORE_COMPILER_WARNINGS

#include <signal.h>
#include <sys/types.h>

#include <algorithm>
#include <array>
#include <expected>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>
#endif

#if defined _WIN32 || defined __APPLE__
std::expected<QImage, QString> systemThumbnail(const QString& path, const int requestedSize, const ThumbnailSource source, const std::atomic_bool* /*cancelled*/)
{
	assert_and_return_r(requestedSize > 0, std::unexpected{ QStringLiteral("requested size not positive") });

	const std::expected<SystemThumbnail, std::string> thumbnail = systemThumbnail(std::filesystem::path{ path.toStdU16String() }.make_preferred(), static_cast<uint32_t>(requestedSize), source);
	if (!thumbnail)
		return std::unexpected{ QString::fromStdString(thumbnail.error()) };

	// Copied: an image made over the pixels does not own them
	return QImage{ reinterpret_cast<const uchar*>(thumbnail->pixels.data()), static_cast<int>(thumbnail->width), static_cast<int>(thumbnail->height), QImage::Format_ARGB32_Premultiplied }.copy();
}
#else
namespace {

constexpr int thumbnailerTimeoutMs = 10'000;

// The standard's per-program folder for failure records. The program is this code: it decides which thumbnailer runs, and how.
// Bump the number when a change could make a recorded file succeed.
constexpr QLatin1StringView failFolder{ "fail/qtutils-thumbnail-factory-1" };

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

// The URI as GLib's g_filename_to_uri writes it: other programs file their thumbnails under its MD5
// Not QUrl: whether it escapes '[' and ']' in a path depends on the Qt version
[[nodiscard]] QByteArray fileUri(const QString& absolutePath)
{
	// What GLib 2.80 leaves unescaped besides the unreserved characters, which toPercentEncoding always keeps
	return "file://" + QFile::encodeName(absolutePath).toPercentEncoding("/!$&'()*+,:=@");
}

[[nodiscard]] QString cacheFileName(const QByteArray& uri)
{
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

// Null when the cache file is missing, unreadable or not current
[[nodiscard]] QImage currentCachedImage(const QString& cachePath, const QDateTime& fileModified)
{
	// Opened here: a reader given a missing file by name retries it with every image format's extension appended
	QFile cacheFile{ cachePath };
	if (!cacheFile.open(QIODevice::ReadOnly))
		return {};

	const QImage image = QImageReader{ &cacheFile, "png" }.read();
	return !image.isNull() && isCurrent(image, cachePath, fileModified) ? image : QImage{};
}

// MIME type -> its thumbnailer's command line: Exec's words, never empty, field codes unexpanded
using ThumbnailerCommandLines = flat_map<QString, QStringList>;

// dataFolders: the user's first. A file name hides the same name in a later folder.
[[nodiscard]] ThumbnailerCommandLines readThumbnailers(const QStringList& dataFolders)
{
	ThumbnailerCommandLines commandLines;
	QStringList readFileNames;
	for (const QString& dataFolder : dataFolders)
	{
		const QDir folder{ dataFolder + QStringLiteral("/thumbnailers") };
		for (const QString& fileName : folder.entryList({ QStringLiteral("*.thumbnailer") }, QDir::Files, QDir::Name))
		{
			if (readFileNames.contains(fileName))
				continue;

			readFileNames.push_back(fileName);
			const std::map<QString, XdgKeyFile::Group> groups = XdgKeyFile::read(folder.filePath(fileName));
			const auto group = groups.find(QStringLiteral("Thumbnailer Entry"));
			if (group == groups.end())
				continue;

			const XdgKeyFile::Group& keys = group->second;
			if (const QString tryExec = XdgKeyFile::unescapedString(keys.value(QStringLiteral("TryExec"))); !tryExec.isEmpty() && QStandardPaths::findExecutable(tryExec).isEmpty())
				continue;

			const std::optional<std::vector<std::string>> words = splitShellWords(XdgKeyFile::unescapedString(keys.value(QStringLiteral("Exec"))).toStdString());
			if (!words || words->empty())
				continue;

			QStringList commandLine;
			for (const std::string& word : *words)
				commandLine.push_back(QString::fromStdString(word));

			// The first thumbnailer read for a type is the one used
			for (const QString& mimeType : XdgKeyFile::unescapedList(keys.value(QStringLiteral("MimeType"))))
				commandLines.try_emplace(mimeType, commandLine);
		}
	}

	return commandLines;
}

// The command line of the thumbnailer for the file's MIME type, else for one of its aliases, else for one of its parent types.
// The error is the reason there is none.
[[nodiscard]] std::expected<QStringList, QString> thumbnailerCommandLineFor(const QString& path)
{
	const QMimeType type = QMimeDatabase{}.mimeTypeForFile(path);
	const QStringList typeNames = QStringList{ type.name() } + type.aliases() + type.allAncestors();
	const QStringList dataFolders = QStandardPaths::standardLocations(QStandardPaths::GenericDataLocation);

	static std::mutex mutex;
	static QStringList readFolders;
	static ThumbnailerCommandLines commandLines; // Of the thumbnailers in readFolders

	std::lock_guard locker{ mutex };
	if (dataFolders != readFolders)
	{
		commandLines = readThumbnailers(dataFolders);
		readFolders = dataFolders;
	}

	for (const QString& typeName : typeNames)
	{
		if (const QStringList* const commandLine = commandLines.find_value(typeName))
			return *commandLine;
	}

	return std::unexpected{ QStringLiteral("no thumbnailer for %1").arg(type.name()) };
}

// bubblewrap's arguments up to the command: the file system read-only, privateTmp as /tmp and the only writable folder, no network
// /tmp is mounted before readablePath: readablePath can be under /tmp
[[nodiscard]] QStringList sandboxArguments(const QString& readablePath, const QString& privateTmp)
{
	return {
		QStringLiteral("--ro-bind"), QStringLiteral("/"), QStringLiteral("/"),
		QStringLiteral("--dev"), QStringLiteral("/dev"),
		QStringLiteral("--proc"), QStringLiteral("/proc"),
		QStringLiteral("--bind"), privateTmp, QStringLiteral("/tmp"),
		QStringLiteral("--ro-bind"), readablePath, readablePath,
		QStringLiteral("--unshare-all"), QStringLiteral("--die-with-parent"), QStringLiteral("--new-session"),
		QStringLiteral("--"),
	};
}

// Empty when bubblewrap is missing, or cannot make this sandbox here, as where user namespaces or a new /proc are not allowed
[[nodiscard]] QString usableBubblewrap()
{
	static const QString bubblewrap = [] {
		const QString path = QStandardPaths::findExecutable(QStringLiteral("bwrap"));
		const QTemporaryDir probeFolder;
		if (path.isEmpty() || !probeFolder.isValid())
			return QString{};

		QProcess probe;
		probe.start(path, sandboxArguments(probeFolder.path(), probeFolder.path()) << QStringLiteral("true"));
		const bool works = probe.waitForFinished(5000) && probe.exitStatus() == QProcess::NormalExit && probe.exitCode() == 0;
		return works ? path : QString{};
	}();
	return bubblewrap;
}

// Exec's field codes: %i the file's path, %u its URI, %o the output file, %s the size, %% a percent sign; any other expands to nothing
[[nodiscard]] QString expandedWord(const QString& word, const QString& inputPath, const QByteArray& uri, const QString& outputPath, const int size)
{
	QString expanded;
	for (qsizetype i = 0; i < word.size(); ++i)
	{
		if (word[i] != '%' || i + 1 == word.size())
		{
			expanded += word[i];
			continue;
		}

		switch (word[++i].unicode())
		{
		case '%': expanded += '%'; break;
		case 'i': expanded += inputPath; break;
		case 'u': expanded += QString::fromLatin1(uri); break;
		case 'o': expanded += outputPath; break;
		case 's': expanded += QString::number(size); break;
		default: break;
		}
	}

	return expanded;
}

struct ThumbnailerFailure
{
	enum class Kind {
		FailedOnFile, // Exited with an error, crashed, or made no readable image
		NotRunToTheEnd, // Not started, timed out or cancelled
	};

	Kind kind;
	QString reason;
};

[[nodiscard]] std::unexpected<ThumbnailerFailure> notRunToTheEnd(QString reason)
{
	return std::unexpected{ ThumbnailerFailure{ ThumbnailerFailure::Kind::NotRunToTheEnd, std::move(reason) } };
}

[[nodiscard]] std::unexpected<ThumbnailerFailure> failedOnFile(QString reason)
{
	return std::unexpected{ ThumbnailerFailure{ ThumbnailerFailure::Kind::FailedOnFile, std::move(reason) } };
}

[[nodiscard]] std::expected<QImage, ThumbnailerFailure> runThumbnailer(const QStringList& commandLine, const QString& inputPath, const int size, const std::atomic_bool* cancelled)
{
	// A sandboxed thumbnailer gets the path a symlink leads to: bubblewrap refuses a symlink as a mount point, and the symlink
	// itself can be in a folder the sandbox hides, such as /tmp
	const QString bubblewrap = usableBubblewrap();
	const QString thumbnailerInput = bubblewrap.isEmpty() ? inputPath : QFileInfo{ inputPath }.canonicalFilePath();
	if (thumbnailerInput.isEmpty())
		return notRunToTheEnd(QStringLiteral("the file's canonical path is unknown"));

	// The output has GNOME's name in /tmp: Ubuntu's AppArmor profile lets evince-thumbnailer write nowhere else
	//   sandboxed - sandboxTmp is the sandbox's /tmp
	//   otherwise - outputFile, named as GNOME names the output of a thumbnailer it does not sandbox
	std::optional<QTemporaryDir> sandboxTmp;
	QTemporaryFile outputFile{ QDir::tempPath() + QStringLiteral("/.gnome_desktop_thumbnail.XXXXXX") };
	QString outputPath, thumbnailerOutputPath;
	if (!bubblewrap.isEmpty())
	{
		sandboxTmp.emplace();
		if (!sandboxTmp->isValid())
			return notRunToTheEnd(QStringLiteral("no temporary folder for the sandbox"));

		outputPath = sandboxTmp->filePath(QStringLiteral("gnome-desktop-thumbnailer.png"));
		thumbnailerOutputPath = QStringLiteral("/tmp/gnome-desktop-thumbnailer.png");
	}
	else
	{
		if (!outputFile.open())
			return notRunToTheEnd(QStringLiteral("no temporary file for the thumbnailer's output"));

		outputFile.close();
		outputPath = thumbnailerOutputPath = outputFile.fileName();
	}

	const QByteArray thumbnailerInputUri = fileUri(thumbnailerInput);
	QStringList arguments;
	for (const QString& word : commandLine)
		arguments.push_back(expandedWord(word, thumbnailerInput, thumbnailerInputUri, thumbnailerOutputPath, size));

	QString program = arguments.takeFirst();
	if (!bubblewrap.isEmpty())
	{
		arguments = sandboxArguments(thumbnailerInput, sandboxTmp->path()) + QStringList{ program } + arguments;
		program = bubblewrap;
	}

	QProcess process;
	process.setStandardOutputFile(QProcess::nullDevice());
	process.setStandardErrorFile(QProcess::nullDevice());
	// Killed as a process group: a thumbnailer that is a script has children of its own
	process.setUnixProcessParameters(QProcess::UnixProcessFlag::CreateNewSession);
	process.start(program, arguments);
	const QString& thumbnailerName = commandLine.front();
	if (!process.waitForStarted())
		return notRunToTheEnd(QStringLiteral("the thumbnailer %1 did not start: %2").arg(thumbnailerName, process.errorString()));

	QElapsedTimer running;
	running.start();
	while (!process.waitForFinished(100) && process.state() != QProcess::NotRunning)
	{
		const bool wasCancelled = cancelled && cancelled->load();
		if (wasCancelled || running.hasExpired(thumbnailerTimeoutMs))
		{
			// A pid of 0 would make kill() hit this process's own group
			if (const qint64 pid = process.processId(); pid > 0)
				::kill(-static_cast<pid_t>(pid), SIGKILL);
			process.waitForFinished();
			return notRunToTheEnd(wasCancelled ? QStringLiteral("cancelled")
				: QStringLiteral("the thumbnailer %1 timed out after %2 s").arg(thumbnailerName, QString::number(thumbnailerTimeoutMs / 1000)));
		}
	}

	if (process.exitStatus() != QProcess::NormalExit)
		return failedOnFile(QStringLiteral("the thumbnailer %1 crashed").arg(thumbnailerName));
	if (process.exitCode() != 0)
		return failedOnFile(QStringLiteral("the thumbnailer %1 exited with code %2").arg(thumbnailerName, QString::number(process.exitCode())));

	QImage image{ outputPath };
	if (image.isNull())
		return failedOnFile(QStringLiteral("the thumbnailer %1 made no readable image").arg(thumbnailerName));

	return image;
}

// Written to a temporary file, then renamed, as the standard requires; the folders and the file are the user's alone
// subfolder: a path under thumbnailsFolder, such as "large"
void storeInCache(QImage thumbnail, const QString& thumbnailsFolder, const QString& subfolder, const QString& fileName, const QByteArray& uri, const QDateTime& fileModified)
{
	constexpr QFile::Permissions ownerOnlyFolder = QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner;
	QDir{}.mkpath(QFileInfo{ thumbnailsFolder }.absolutePath());
	QString folder = thumbnailsFolder;
	QDir{}.mkdir(folder, ownerOnlyFolder);
	for (const QString& name : subfolder.split('/'))
	{
		folder += '/' + name;
		QDir{}.mkdir(folder, ownerOnlyFolder);
	}

	thumbnail.setText(QStringLiteral("Thumb::URI"), QString::fromLatin1(uri));
	thumbnail.setText(QStringLiteral("Thumb::MTime"), QString::number(fileModified.toSecsSinceEpoch()));
	const QString path = folder + '/' + fileName;
	QSaveFile file{ path };
	if (file.open(QIODevice::WriteOnly) && thumbnail.save(&file, "PNG") && file.commit())
		QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner);
}

}

std::expected<QImage, QString> systemThumbnail(const QString& path, const int requestedSize, const ThumbnailSource source, const std::atomic_bool* cancelled)
{
	assert_and_return_r(requestedSize > 0, std::unexpected{ QStringLiteral("requested size not positive") });

	const QFileInfo file{ path };
	const QDateTime modified = file.lastModified();
	if (!modified.isValid())
		return std::unexpected{ QStringLiteral("no such file") };

	const QString thumbnailsFolder = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + QStringLiteral("/thumbnails");
	const QString absolutePath = file.absoluteFilePath();
	const QByteArray uri = fileUri(absolutePath);
	const QString fileName = cacheFileName(uri);
	const int smallestSize = std::min(requestedSize, cacheFolders.back().size);
	for (const CacheFolder& folder : cacheFolders)
	{
		if (folder.size < smallestSize)
			continue;

		if (const QImage image = currentCachedImage(thumbnailsFolder + '/' + folder.name + '/' + fileName, modified); !image.isNull())
			return image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
	}

	if (source == ThumbnailSource::CacheOnly)
		return std::unexpected{ QStringLiteral("not in the thumbnail cache") };
	// The standard has no thumbnails made of the cache's own files
	if (absolutePath.startsWith(thumbnailsFolder + '/'))
		return std::unexpected{ QStringLiteral("a file in the thumbnail cache has no thumbnail") };
	if (cancelled && cancelled->load())
		return std::unexpected{ QStringLiteral("cancelled") };

	if (!currentCachedImage(thumbnailsFolder + '/' + failFolder + '/' + fileName, modified).isNull())
		return std::unexpected{ QStringLiteral("a thumbnailer failure is recorded for this file") };

	std::expected<QStringList, QString> commandLine = thumbnailerCommandLineFor(absolutePath);
	if (!commandLine)
		return std::unexpected{ std::move(commandLine.error()) };

	const CacheFolder& folder = *std::ranges::find_if(cacheFolders, [smallestSize](const CacheFolder& f) { return f.size >= smallestSize; });
	std::expected<QImage, ThumbnailerFailure> made = runThumbnailer(*commandLine, absolutePath, folder.size, cancelled);
	if (!made)
	{
		// The standard records no failure for a file the program cannot read
		if (made.error().kind == ThumbnailerFailure::Kind::FailedOnFile && source == ThumbnailSource::CacheOrExtract && file.isReadable())
		{
			// The standard's empty PNG: Qt writes no image without pixels
			QImage failureRecord{ 1, 1, QImage::Format_ARGB32 };
			failureRecord.fill(Qt::transparent);
			storeInCache(std::move(failureRecord), thumbnailsFolder, failFolder, fileName, uri, modified);
		}
		return std::unexpected{ std::move(made.error().reason) };
	}

	QImage& image = *made;
	// A thumbnailer can ignore %s, and the cache holds no thumbnail larger than its folder's size
	if (image.width() > folder.size || image.height() > folder.size)
		image = image.scaled(folder.size, folder.size, Qt::KeepAspectRatio, Qt::SmoothTransformation);

	if (source == ThumbnailSource::CacheOrExtract)
		storeInCache(image, thumbnailsFolder, folder.name, fileName, uri, modified);

	return image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
}
#endif

QImage systemThumbnailWithin(const QString& path, const int maxSize, const ThumbnailSource source, const std::atomic_bool* cancelled)
{
	const QImage image = systemThumbnail(path, maxSize, source, cancelled).value_or(QImage{});
	if (image.width() <= maxSize && image.height() <= maxSize)
		return image;

	return image.scaled(maxSize, maxSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
}
