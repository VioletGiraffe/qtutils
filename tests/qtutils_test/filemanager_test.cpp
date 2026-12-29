#include "utils/filemanager.h"
#include "qtcore_helpers/catch_qt.hpp"


// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QAbstractButton>
#include <QApplication>
#include <QDesktopServices>
#include <QDir>
#include <QElapsedTimer>
#include <QList>
#include <QMessageBox>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>
RESTORE_COMPILER_WARNINGS

#include <algorithm>

namespace {

// Takes the place of the file manager for the folders opened through QDesktopServices
class OpenedFolders final : public QObject
{
	Q_OBJECT

public:
	OpenedFolders() { QDesktopServices::setUrlHandler(QStringLiteral("file"), this, "open"); }
	~OpenedFolders() override { QDesktopServices::unsetUrlHandler(QStringLiteral("file")); }

	Q_INVOKABLE void open(const QUrl& url) { paths.push_back(url.toLocalFile()); }

	QStringList paths;
};

struct ShownMessage
{
	QString text;
	qsizetype numButtons = 0;
	int count = 0;
};

} // namespace

static constexpr QMessageBox::StandardButton OpenFolderButton = QMessageBox::NoButton; // It is not a standard button

// Reveals path, and clicks a button of the message box that opens
static ShownMessage revealAndAnswer(const QString& path, QMessageBox::StandardButton answer)
{
	QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);

	ShownMessage shown;
	QTimer::singleShot(0, qApp, [&shown, answer] {
		auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
		if (!box)
			return;

		++shown.count;
		shown.text = box->text();
		const QList<QAbstractButton*> buttons = box->buttons();
		shown.numButtons = buttons.size();
		const auto button = std::ranges::find(buttons, answer, [box](QAbstractButton* b) { return box->standardButton(b); });
		CHECK(button != buttons.end());
		if (button != buttons.end())
			(*button)->click();
		else
			box->close();
	});
	revealInFileManagerInteractive(path, nullptr);
	QCoreApplication::processEvents();
	return shown;
}

TEST_CASE("Revealing a missing file says so and offers to open its folder", "[filemanager]")
{
	const QTemporaryDir folder;
	REQUIRE(folder.isValid());
	const QString path = folder.filePath(QStringLiteral("missing.txt"));
	OpenedFolders opened;

	SECTION("Cancel opens nothing")
	{
		const ShownMessage message = revealAndAnswer(path, QMessageBox::Cancel);
		CHECK(message.count == 1);
		CHECK(message.text.contains(QDir::toNativeSeparators(path)));
		CHECK(message.numButtons == 2);
		CHECK(opened.paths.isEmpty());
	}
	SECTION("The other button opens the folder")
	{
		CHECK(revealAndAnswer(path, OpenFolderButton).count == 1);

		// Outside Windows and macOS the folder is opened after a short delay
		QElapsedTimer timer;
		timer.start();
		while (opened.paths.isEmpty() && timer.elapsed() < 5000)
			QCoreApplication::processEvents();
		CHECK(opened.paths == QStringList{ QDir(folder.path()).absolutePath() });
	}
}

TEST_CASE("Revealing a file whose folder is missing too only says so", "[filemanager]")
{
	const QTemporaryDir folder;
	REQUIRE(folder.isValid());
	const QString path = folder.filePath(QStringLiteral("missing/file.txt"));
	OpenedFolders opened;

	const ShownMessage message = revealAndAnswer(path, QMessageBox::Ok);
	CHECK(message.count == 1);
	CHECK(message.text.contains(QDir::toNativeSeparators(path)));
	CHECK(message.numButtons == 1);
	CHECK(opened.paths.isEmpty());
}

#include "filemanager_test.moc"
