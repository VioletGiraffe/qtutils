#include "caboutdialog.h"

DISABLE_COMPILER_WARNINGS
#include <QApplication>
#include <QDialogButtonBox>
#include <QFont>
#include <QHBoxLayout>
#include <QIcon>
#include <QImage>
#include <QLabel>
#include <QPainter>
#include <QPixmap>
#include <QStringBuilder>
#include <QVBoxLayout>
#include <QWidget>
RESTORE_COMPILER_WARNINGS

#include <string>
#include <utility>

#ifdef _WIN32
#include <Windows.h>
#include <shlobj_core.h>
#endif

namespace {

constexpr int ICON_SIZE = 96;

// Multipliers of the inherited UI font, so both lines follow the system font size.
constexpr qreal PROGRAM_NAME_FONT_SCALE = 1.75;
constexpr qreal COPYRIGHT_FONT_SCALE = 0.8;

void scaleFont(QWidget* widget, qreal factor)
{
	QFont font = widget->font();
	font.setPointSizeF(font.pointSizeF() * factor);
	widget->setFont(font);
}

// Null if the application has none
QIcon applicationIcon()
{
	QIcon icon = QApplication::windowIcon();
#ifdef _WIN32
	if (icon.isNull())
	{
		const std::wstring executable = QApplication::applicationFilePath().toStdWString();
		constexpr UINT LARGEST_FRAME = 256;
		HICON handle = nullptr;
		if (::SHDefExtractIconW(executable.c_str(), 0, 0, &handle, nullptr, LARGEST_FRAME) == S_OK) // S_FALSE: no icon in the file
		{
			icon = QPixmap::fromImage(QImage::fromHICON(handle));
			::DestroyIcon(handle);
		}
	}
#endif
	return icon;
}

// Paints the icon anew for the scaling of the screen it is on, which a QLabel's pixmap would not follow.
class IconWidget final : public QWidget
{
public:
	IconWidget(QIcon icon, QWidget* parent) : QWidget(parent), _icon(std::move(icon))
	{
		setFixedSize(ICON_SIZE, ICON_SIZE);
	}

protected:
	void paintEvent(QPaintEvent* /*event*/) override
	{
		QPainter painter(this);
		_icon.paint(&painter, rect());
	}

private:
	const QIcon _icon;
};

}

CAboutDialog::CAboutDialog(QWidget* parent) : CAboutDialog(QString{}, parent)
{
}

CAboutDialog::CAboutDialog(const QString& versionString, QWidget *parent, const QString& inceptionYear, const QString& copyrightOwner) :
	QDialog(parent)
{
	const QString displayName = QApplication::applicationDisplayName();
	setWindowTitle(tr("About %1").arg(displayName));

	const QIcon icon = applicationIcon();
	const Qt::Alignment headerAlignment = icon.isNull() ? Qt::AlignHCenter : Qt::AlignLeft; // Left: beside the icon

	QLabel* programName = new QLabel(displayName, this);
	programName->setAlignment(headerAlignment);
	scaleFont(programName, PROGRAM_NAME_FONT_SCALE);

	QString versionText = tr("Built on %1 at %2").arg(__DATE__, __TIME__);
	if (!versionString.isEmpty())
		versionText.prepend(tr("Version %1").arg(versionString) % '\n');

	QLabel* version = new QLabel(versionText, this);
	version->setAlignment(headerAlignment);

	// The LGPL requires Qt's copyright notice next to the application's own, and directions to the license
	_acknowledgements = new QLabel(tr("3rdparty acknowledgements:")
		% "<br/>" % tr("Application framework") % " - <a href=\"https://www.qt.io\">Qt " QT_VERSION_STR "</a>, © The Qt Company Ltd. and other contributors"
		" (<a href=\"https://www.gnu.org/licenses/lgpl-3.0.html\">LGPLv3</a>)", this);
	_acknowledgements->setTextFormat(Qt::RichText);
	_acknowledgements->setOpenExternalLinks(true);
	_acknowledgements->setAlignment(Qt::AlignLeft | Qt::AlignTop);

	QLabel* copyright = new QLabel("©" % inceptionYear % ' ' % copyrightOwner, this);
	copyright->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
	scaleFont(copyright, COPYRIGHT_FONT_SCALE);

	QDialogButtonBox* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

	// A nested layout otherwise takes the style's margins, indenting custom content relative to the dialog's own.
	_customContentLayout = new QVBoxLayout;
	_customContentLayout->setContentsMargins(0, 0, 0, 0);

	// The icon and the text meet at the center of the dialog: both sides have the same stretch factor
	QHBoxLayout* header = new QHBoxLayout;
	if (!icon.isNull())
	{
		header->addWidget(new IconWidget(icon, this), 1, Qt::AlignRight);
		header->addSpacing(10);
	}
	QVBoxLayout* headerText = new QVBoxLayout;
	headerText->addStretch();
	headerText->addWidget(programName);
	headerText->addWidget(version);
	headerText->addStretch();
	header->addLayout(headerText, 1);

	QVBoxLayout* layout = new QVBoxLayout(this);
	layout->addLayout(header);
	layout->addSpacing(20);
	layout->addWidget(_acknowledgements);
	layout->addLayout(_customContentLayout, 1); // takes the dialog's spare height: a gap when empty, room to grow when filled
	layout->addSpacing(33);
	layout->addWidget(copyright);
	layout->addWidget(buttons);

	// No resize(): an unresized widget takes its layout's size hint on first show, after the caller fills customContentLayout().
}

QVBoxLayout& CAboutDialog::customContentLayout()
{
	return *_customContentLayout;
}

void CAboutDialog::addAcknowledgements(std::span<const Acknowledgement> acknowledgements)
{
	QString text = _acknowledgements->text();
	for (const Acknowledgement& item : acknowledgements)
	{
		text += QString{ "<br/>%1 - <a href=\"%2\">%3</a>" }.arg(item.what.toHtmlEscaped(), item.url.toHtmlEscaped(), item.project.toHtmlEscaped());
		if (!item.license.isEmpty())
			text += " (" % item.license.toHtmlEscaped() % ')';
	}

	_acknowledgements->setText(text);
}
