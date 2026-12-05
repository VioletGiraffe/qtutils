#include "csettingsdialog.h"

#include "csettingsnotifier.h"
#include "csettingspage.h"
#include "assert/advanced_assert.h"

DISABLE_COMPILER_WARNINGS
#include <QAbstractScrollArea>
#include <QDialogButtonBox>
#include <QKeySequence>
#include <QList>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QShortcut>
#include <QSplitter>
#include <QStackedWidget>
#include <QVBoxLayout>
RESTORE_COMPILER_WARNINGS

#include <cstdlib>

// Moves the tab stops inside container to directly after anchor, keeping their focus chain order
static void moveTabStopsAfter(QWidget* anchor, QWidget* container)
{
	QList<QWidget*> tabStops;
	for (QWidget* w = container->nextInFocusChain(); w != container; w = w->nextInFocusChain())
	{
		// Widgets with a focus proxy are skipped: setTabOrder() on a compound widget moves its proxied children along
		if (container->isAncestorOf(w) && (w->focusPolicy() & Qt::TabFocus) && !w->focusProxy())
			tabStops.push_back(w);
	}

	QWidget* previous = anchor;
	for (QWidget* tabStop : tabStops)
	{
		QWidget::setTabOrder(previous, tabStop);
		previous = tabStop;
	}
}

CSettingsDialog::CSettingsDialog(QWidget *parent) noexcept :
	QDialog(parent)
{
	setWindowTitle(tr("Settings"));

	// Pages arrive after construction, so the automatic adjustSize() on first show is what fits the dialog to them.
	// A minimum rather than resize(): resize() sets WA_Resized, which suppresses that.
	setMinimumSize(600, 400);

	QSplitter* splitter = new QSplitter(Qt::Horizontal, this);
	splitter->setOpaqueResize(false);
	splitter->setChildrenCollapsible(false);

	_pageList = new QListWidget(splitter);
	_pageList->setSizeAdjustPolicy(QAbstractScrollArea::AdjustToContents);
	_pageList->setResizeMode(QListWidget::Adjust);
	_pageList->setStyleSheet("QListWidget::item { padding: 6px; }");

	_pages = new QStackedWidget(splitter);
	_pages->setMinimumWidth(50);

	splitter->addWidget(_pageList);
	splitter->addWidget(_pages);
	// The list doesn't expand, the settings pane does
	splitter->setStretchFactor(0, 0);
	splitter->setStretchFactor(1, 1);

	_buttonBox = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, this);

	const QKeySequence wipeShortcut{ "Ctrl+Shift+W" };
	new QShortcut(wipeShortcut, this, this, &CSettingsDialog::wipeSettings);
	QPushButton* wipeButton = _buttonBox->addButton(tr("Reset all program settings..."), QDialogButtonBox::ResetRole);
	wipeButton->setToolTip(tr("Resets every setting, not only this page's, and closes the program (%1)").arg(wipeShortcut.toString(QKeySequence::NativeText)));
	connect(wipeButton, &QPushButton::clicked, this, &CSettingsDialog::wipeSettings);

	QVBoxLayout* layout = new QVBoxLayout(this);
	layout->addWidget(splitter);
	layout->addWidget(_buttonBox);

	connect(_pageList, &QListWidget::currentItemChanged, this, &CSettingsDialog::pageChanged);
	connect(_buttonBox, &QDialogButtonBox::accepted, this, &CSettingsDialog::accept);
	connect(_buttonBox, &QDialogButtonBox::rejected, this, &CSettingsDialog::reject);
}

CSettingsDialog& CSettingsDialog::addSettingsPage(CSettingsPage* page, const QString &pageName)
{
	_pages->addWidget(page);

	QListWidgetItem * item = new QListWidgetItem(pageName.isEmpty() ? page->windowTitle() : pageName);
	item->setData(Qt::UserRole, _pages->count()-1);
	_pageList->addItem(item);
	_pageList->adjustSize();

	return *this;
}

void CSettingsDialog::showEvent(QShowEvent* event)
{
	QDialog::showEvent(event);

	if (_firstShow)
	{
		// Page widgets follow the button box in the focus chain: pages are added after construction.
		// One order serves every page: Tab skips widgets on hidden pages.
		moveTabStopsAfter(_pageList, _pages);

		_pageList->setFocus();
		_pageList->setCurrentItem(_pageList->item(0));
		_firstShow = false;
	}
}

void CSettingsDialog::pageChanged(QListWidgetItem * item)
{
	if (!item)
		return;

	const int pageIndex = item->data(Qt::UserRole).toInt();
	_pages->setCurrentIndex(pageIndex);
}

void CSettingsDialog::wipeSettings()
{
	const QString title = tr("Reset all program settings");
	const QString text = tr("Reset all program settings to their defaults?\nThe program will close.");
	if (QMessageBox::question(this, title, text, QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes)
	{
		QSettings{}.clear();
		// Skips the normal exit: it would save the current state back into the wiped settings
		_Exit(0);
	}
}

void CSettingsDialog::accept()
{
	for (int i = 0; i < _pages->count(); ++i)
	{
		CSettingsPage * page = dynamic_cast<CSettingsPage*>(_pages->widget(i));
		if (!page)
		{
			assert_unconditional_r("page was null!");
			continue;
		}
		page->acceptSettings();
	}

	CSettingsNotifier::instance().notifySettingsChanged();

	QDialog::accept();
}

void CSettingsDialog::reject()
{
	for (int i = 0; i < _pages->count(); ++i)
	{
		CSettingsPage * page = dynamic_cast<CSettingsPage*>(_pages->widget(i));
		if (!page)
		{
			assert_unconditional_r("page was null!");
			continue;
		}
		page->rejectSettings();
	}

	QDialog::reject();
}
