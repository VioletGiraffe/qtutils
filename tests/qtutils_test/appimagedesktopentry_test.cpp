#ifdef __linux__ // AppImages exist only there
#include "appimage/appimagedesktopentry.h"
#include "qtcore_helpers/catch_qt.hpp"


// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QByteArray>
#include <QColor>
#include <QCoreApplication>
#include <QDateTime>
#include <QFile>
#include <QFileDevice>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QString>
#include <QTemporaryDir>
RESTORE_COMPILER_WARNINGS

namespace {

const QString EntryId = QStringLiteral("qtutils-test-entry");

QByteArray contents(const QString& path)
{
	QFile file{ path };
	REQUIRE(file.open(QFile::ReadOnly));
	return file.readAll();
}

void write(const QString& path, const QByteArray& data)
{
	QFile file{ path };
	REQUIRE(file.open(QFile::WriteOnly));
	REQUIRE(file.write(data) == data.size());
}

class ScopedVariable
{
public:
	ScopedVariable(const char* name, const QByteArray& value) :
		_name{ name }, _wasSet{ qEnvironmentVariableIsSet(name) }, _previous{ qgetenv(name) }
	{
		qputenv(name, value);
	}
	~ScopedVariable()
	{
		if (_wasSet)
			qputenv(_name, _previous);
		else
			qunsetenv(_name);
	}
	ScopedVariable(const ScopedVariable&) = delete;
	ScopedVariable& operator=(const ScopedVariable&) = delete;

private:
	const char* const _name;
	const bool _wasSet;
	const QByteArray _previous;
};

// Makes this process look like it runs from an AppImage, with the user's data in a temporary folder.
// The AppImage's folder is the one of the test executable: runningAppImagePath() requires the executable to be inside.
class FakeAppImage
{
public:
	FakeAppImage()
	{
		REQUIRE(dataFolder.isValid());
		QGuiApplication::setDesktopFileName(EntryId);
		package("1.0", 16, Qt::red);
	}
	~FakeAppImage()
	{
		QFile::remove(packagedEntry);
		QFile::remove(packagedIcon);
		QGuiApplication::setDesktopFileName(_previousDesktopFileName);
	}
	FakeAppImage(const FakeAppImage&) = delete;
	FakeAppImage& operator=(const FakeAppImage&) = delete;

	void package(const QByteArray& version, int iconSize, const QColor& iconColor) const
	{
		write(packagedEntry, "[Desktop Entry]\nType=Application\nName=Test\nExec=Test %F\nIcon=" + EntryId.toUtf8()
			+ "\nX-AppImage-Version=" + version + '\n');
		QImage icon{ iconSize, iconSize, QImage::Format_RGB32 };
		icon.fill(iconColor);
		REQUIRE(icon.save(packagedIcon));
	}
	[[nodiscard]] QString installedIcon(int size) const
	{
		return dataFolder.filePath(QStringLiteral("icons/hicolor/%1x%1/apps/%2.png").arg(size).arg(EntryId));
	}

	const QTemporaryDir dataFolder;
	const QString packagedEntry = QCoreApplication::applicationDirPath() + '/' + EntryId + ".desktop";
	const QString packagedIcon = QCoreApplication::applicationDirPath() + '/' + EntryId + ".png";
	const QString installedEntry = dataFolder.filePath("applications/" + EntryId + ".desktop");

private:
	const QString _previousDesktopFileName = QGuiApplication::desktopFileName();
	const ScopedVariable _dataHome{ "XDG_DATA_HOME", dataFolder.path().toUtf8() };
	const ScopedVariable _appDir{ "APPDIR", QCoreApplication::applicationDirPath().toUtf8() };
	const ScopedVariable _appImage{ "APPIMAGE", "/apps/Test.AppImage" };
	// Hides update-desktop-database: it would still be running when dataFolder is deleted
	const ScopedVariable _path{ "PATH", dataFolder.path().toUtf8() };
};

} // namespace

TEST_CASE("Desktop entry refresh installs nothing by itself", "[appimagedesktopentry]")
{
	const FakeAppImage appImage;
	REQUIRE(AppImageDesktopEntry::runningFromAppImage());

	AppImageDesktopEntry::refreshIfOutdated();
	CHECK(!QFileInfo::exists(appImage.installedEntry));
}

TEST_CASE("Desktop entry refresh of an installed entry", "[appimagedesktopentry]")
{
	const FakeAppImage appImage;
	REQUIRE(AppImageDesktopEntry::install());
	const QByteArray installed = contents(appImage.installedEntry);
	REQUIRE(installed.contains("X-AppImage-Version=1.0\n"));
	REQUIRE(contents(appImage.installedIcon(16)) == contents(appImage.packagedIcon));

	SECTION("a matching entry is not rewritten")
	{
		const QDateTime longAgo = QDateTime::currentDateTime().addYears(-1);
		for (const QString& path : { appImage.installedEntry, appImage.installedIcon(16) })
		{
			QFile file{ path };
			REQUIRE(file.open(QFile::ReadWrite));
			REQUIRE(file.setFileTime(longAgo, QFileDevice::FileModificationTime));
		}

		AppImageDesktopEntry::refreshIfOutdated();
		CHECK(QFileInfo{ appImage.installedEntry }.lastModified() < longAgo.addDays(1));
		CHECK(QFileInfo{ appImage.installedIcon(16) }.lastModified() < longAgo.addDays(1));
	}

	SECTION("a new version replaces the entry and an icon of another size")
	{
		appImage.package("2.0", 32, Qt::red);
		AppImageDesktopEntry::refreshIfOutdated();
		CHECK(contents(appImage.installedEntry).contains("X-AppImage-Version=2.0\n"));
		CHECK(contents(appImage.installedIcon(32)) == contents(appImage.packagedIcon));
		CHECK(!QFileInfo::exists(appImage.installedIcon(16)));
	}

	SECTION("a new icon alone is installed")
	{
		appImage.package("1.0", 16, Qt::blue);
		AppImageDesktopEntry::refreshIfOutdated();
		CHECK(contents(appImage.installedIcon(16)) == contents(appImage.packagedIcon));
	}

	SECTION("a deleted icon is restored")
	{
		REQUIRE(QFile::remove(appImage.installedIcon(16)));
		AppImageDesktopEntry::refreshIfOutdated();
		CHECK(contents(appImage.installedIcon(16)) == contents(appImage.packagedIcon));
	}

	SECTION("a manual edit is undone")
	{
		write(appImage.installedEntry, installed + "NoDisplay=true\n");
		AppImageDesktopEntry::refreshIfOutdated();
		CHECK(contents(appImage.installedEntry) == installed);
	}

	SECTION("a failed refresh keeps the installed entry and its icon")
	{
		const QByteArray installedIcon = contents(appImage.installedIcon(16));
		appImage.package("2.0", 32, Qt::blue);
		write(appImage.dataFolder.filePath("icons/hicolor/32x32"), "a file in place of the icon's folder");
		AppImageDesktopEntry::refreshIfOutdated();
		CHECK(contents(appImage.installedEntry) == installed);
		CHECK(contents(appImage.installedIcon(16)) == installedIcon);
	}

	SECTION("the entry of another AppImage file is left alone")
	{
		appImage.package("2.0", 32, Qt::blue);
		const ScopedVariable otherFile{ "APPIMAGE", "/apps/Other.AppImage" };
		AppImageDesktopEntry::refreshIfOutdated();
		CHECK(contents(appImage.installedEntry) == installed);
		CHECK(!QFileInfo::exists(appImage.installedIcon(32)));
	}
}
#endif
