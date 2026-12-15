#pragma once

#include "compiler/compiler_warnings_control.h"

DISABLE_COMPILER_WARNINGS
#include <QDialog>
#include <QString>
RESTORE_COMPILER_WARNINGS

#include <span>

class QVBoxLayout;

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

	// Widgets added here appear between the version and the copyright lines.
	[[nodiscard]] QVBoxLayout& customContentLayout();

	// Appends a list of third-party components to customContentLayout(), each a link to its project.
	void addAcknowledgements(std::span<const Acknowledgement> acknowledgements);

private:
	QVBoxLayout* _customContentLayout = nullptr;
};
