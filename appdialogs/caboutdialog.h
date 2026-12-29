#pragma once

#include "compiler/compiler_warnings_control.h"

DISABLE_COMPILER_WARNINGS
#include <QDialog>
#include <QString>
RESTORE_COMPILER_WARNINGS

#include <span>

class QLabel;
class QVBoxLayout;

// Shows the application's icon: the one set with QApplication::setWindowIcon(), else, on Windows, the icon of the executable.
class CAboutDialog final : public QDialog
{
public:
	struct Acknowledgement {
		QString what;    // the role in the program, e.g. "Raw decoding"
		QString project; // the link text
		QString url;
		QString license; // optional
	};

	explicit CAboutDialog(QWidget *parent);
	explicit CAboutDialog(const QString& versionString, QWidget *parent, const QString& inceptionYear = QLatin1String(__DATE__).right(4), const QString& copyrightOwner = "Violet Giraffe");

	// Widgets added here appear between the acknowledgements and the copyright line.
	[[nodiscard]] QVBoxLayout& customContentLayout();

	// Adds third-party components to the list that starts with Qt, each a link to its project.
	void addAcknowledgements(std::span<const Acknowledgement> acknowledgements);

private:
	QLabel* _acknowledgements = nullptr;
	QVBoxLayout* _customContentLayout = nullptr;
};
