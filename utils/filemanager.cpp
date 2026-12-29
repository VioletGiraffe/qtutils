#include "filemanager.h"
#include "desktopservices.h"
#include "dialogs/messagedialog.h"

DISABLE_COMPILER_WARNINGS
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QMessageBox>
#include <QObject>
#include <QProcess>
#include <QStringList>
#include <QUrl>

#if !defined Q_OS_WIN && !defined Q_OS_MACOS
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCall>
#include <QDBusPendingCallWatcher>
#endif
RESTORE_COMPILER_WARNINGS

#ifdef Q_OS_WIN
#include "system/shellidlist.hpp" // cpputils

#include <Windows.h>
#include <ShlObj.h>

#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#endif

namespace
{

void openContainingFolder(const QString& path)
{
	openUrl(QUrl::fromLocalFile(QFileInfo{ path }.absolutePath()));
}

} // namespace

bool revealInFileManager(const QString& path, const LinkHandling links)
{
	const QFileInfo fi{ path };
	// exists() follows links, so a link whose target is gone needs its own check
	const bool linkItself = links == LinkHandling::NoFollow && (fi.isSymLink() || fi.isJunction());
	if (!fi.exists() && !linkItself)
		return false;

	const QString revealedPath = links == LinkHandling::Follow ? fi.canonicalFilePath() : fi.absoluteFilePath();

#if defined Q_OS_WIN
	// Not explorer.exe /select: its command line splits a path at a comma unless quoted, and QProcess quotes only for spaces
	const QString nativePath = QDir::toNativeSeparators(revealedPath);
	const auto* nativePathW = reinterpret_cast<const wchar_t*>(nativePath.utf16());
	HRESULT shown = E_FAIL;
	PIDLIST_ABSOLUTE item = ILCreateFromPathW(nativePathW);
	if (!item)
		item = simpleParsedIdList(nativePathW);
	if (item)
	{
		// SHOpenFolderAndSelectItems requires COM; each successful init, S_FALSE included, needs an uninit
		const HRESULT comInitialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
		shown = SHOpenFolderAndSelectItems(item, 0, nullptr, 0);
		if (SUCCEEDED(comInitialized))
			CoUninitialize();
		ILFree(item);
	}
	if (FAILED(shown))
		openContainingFolder(revealedPath);
#elif defined Q_OS_MACOS
	if (!QProcess::startDetached(QStringLiteral("/usr/bin/open"), { QStringLiteral("-R"), revealedPath }))
		openContainingFolder(revealedPath);
#else
	// This D-Bus interface selects the item and activates a supported file manager if necessary. Construct the
	// call directly to avoid QDBusInterface's blocking introspection.
	QDBusMessage showItems = QDBusMessage::createMethodCall(QStringLiteral("org.freedesktop.FileManager1"), QStringLiteral("/org/freedesktop/FileManager1"),
		QStringLiteral("org.freedesktop.FileManager1"), QStringLiteral("ShowItems"));
	showItems.setArguments({ QStringList{ QUrl::fromLocalFile(revealedPath).toString() }, QString{} });

	// Activation can take seconds. qApp bounds the async watcher's lifetime and keeps the fallback on the GUI thread.
	auto* watcher = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(showItems), qApp);
	QObject::connect(watcher, &QDBusPendingCallWatcher::finished, qApp, [revealedPath](QDBusPendingCallWatcher* self) {
		if (self->isError())
			openContainingFolder(revealedPath);
		self->deleteLater();
	});
#endif

	return true;
}

void revealInFileManagerInteractive(const QString& path, QWidget* dialogParent, const LinkHandling links)
{
	if (revealInFileManager(path, links))
		return;

	const QString title = QObject::tr("File not found");
	const QString message = QObject::tr("This file or folder no longer exists:\n%1").arg(QDir::toNativeSeparators(path));
	const QString folderPath = QFileInfo{ path }.absolutePath();
	if (!QFileInfo{ folderPath }.isDir())
		QMessageBox::warning(dialogParent, title, message);
	else if (MessageDialog::question(dialogParent, title, message, { QObject::tr("Open Containing Folder") }, 0, true, QMessageBox::Warning))
		openUrl(QUrl::fromLocalFile(folderPath));
}

QString revealInFileManagerActionText()
{
#if defined Q_OS_WIN
	return QObject::tr("Open in Explorer");
#elif defined Q_OS_MACOS
	return QObject::tr("Reveal in Finder");
#else
	return QObject::tr("Show in file manager");
#endif
}

bool openFolderInFileManager(const QString& folderPath)
{
	if (!QFileInfo(folderPath).isDir())
		return false;

	openUrl(QUrl::fromLocalFile(folderPath));
	return true;
}
