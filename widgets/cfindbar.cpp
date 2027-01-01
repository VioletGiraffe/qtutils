#include "cfindbar.h"
#include "cfadingnotice.h"
#include "cfindmatchespopup.h"
#include "chistorycombobox.h"
#include "assert/advanced_assert.h"
#include "theme/colorutils.h"
#include "utils/painterutils.h"

DISABLE_COMPILER_WARNINGS
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QLocale>
#include <QMargins>
#include <QPalette>
#include <QRegularExpression>
#include <QSettings>
#include <QSignalBlocker>
#include <QTimer>
#include <QToolButton>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <chrono>
#include <utility>

static constexpr QMargins barMargins{ 8, 4, 8, 4 };
static constexpr std::chrono::milliseconds countStepBudget{ 150 }; // The longest a count holds up the window's events
static constexpr std::chrono::milliseconds progressDelay{ 500 }; // A shorter search or count finishes without showing its progress
static constexpr std::chrono::milliseconds backgroundProgressInterval{ 200 }; // Only for showing the progress while a step takes long, e.g. reading from a slow drive: the bar is notified when a step ends

static QString readFailedMessage()
{
	return CFindBar::tr("The file could not be read");
}

CFindBar::CFindBar(const Keys& keys, QString settingsRootKey, QWidget* parent) :
	QFrame(parent),
	_settingsRootKey{ std::move(settingsRootKey) }
{
	const auto createAction = [this](const QString& text, const QKeySequence& key, auto onTriggered) {
		auto* action = new QAction{ text, this };
		action->setShortcut(key);
		connect(action, &QAction::triggered, this, onTriggered);
		return action;
	};
	_findAction = createAction(tr("Find"), keys.find, [this] { activate(); });
	_findNextAction = createAction(tr("Find Next"), keys.findNext, [this] { findMatch(false); });
	_findPreviousAction = createAction(tr("Find Previous"), keys.findPrevious, [this] { findMatch(true); });

	auto* layout = new QHBoxLayout(this);
	layout->setContentsMargins(barMargins);
	layout->setSpacing(2);

	// The pattern field has a fixed width and the spare width goes before the close button: status text changes never move the find buttons
	_patternBox = new CHistoryComboBox{ this };
	_patternBox->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
	_patternBox->setMinimumContentsLength(20);
	_patternBox->setCompleter(nullptr);
	_patternBox->lineEdit()->setPlaceholderText(tr("Find"));
	_patternBox->lineEdit()->setClearButtonEnabled(true);
	layout->addWidget(_patternBox);

	const auto addToolButton = [&](const QString& glyph, const QString& toolTip) {
		auto* button = new QToolButton;
		button->setText(glyph);
		button->setToolTip(toolTip);
		button->setAutoRaise(true);
		button->setFocusPolicy(Qt::NoFocus); // the pattern field keeps the keyboard
		layout->addWidget(button);
		return button;
	};

	// Tooltips are in sentence case, the actions' menu texts in title case
	const auto addFindButton = [&](const QString& glyph, const QString& toolTip, QAction* action) {
		const QString key = action->shortcut().toString(QKeySequence::NativeText);
		auto* button = addToolButton(glyph, key.isEmpty() ? toolTip : tr("%1 (%2)").arg(toolTip, key));
		connect(button, &QToolButton::clicked, action, &QAction::trigger);
	};
	addFindButton(QStringLiteral("˄"), tr("Find previous"), _findPreviousAction);
	addFindButton(QStringLiteral("˅"), tr("Find next"), _findNextAction);

	_countLabel = new QLabel;
	layout->addWidget(_countLabel);

	const QString listMatchesText = tr("Show &list") + QStringLiteral(" ≡");
	_listMatchesButton = addToolButton(listMatchesText, tr("List the matches (%1)").arg(QKeySequence::mnemonic(listMatchesText).toString(QKeySequence::NativeText)));
	_listMatchesButton->setEnabled(false);
	connect(_listMatchesButton, &QToolButton::clicked, this, &CFindBar::toggleMatchList);

	_statusLabel = new QLabel;

	const auto addOptionBox = [&](const QString& text, const QString& settingName, bool checkedByDefault = false) {
		auto* box = new QCheckBox{ text };
		box->setFocusPolicy(Qt::NoFocus); // the pattern field keeps the keyboard; the mnemonics toggle the boxes
		box->setChecked(checkedByDefault);
		if (!_settingsRootKey.isEmpty())
		{
			const QString settingKey = _settingsRootKey + '/' + settingName;
			box->setChecked(QSettings{}.value(settingKey, checkedByDefault).toBool());
			connect(box, &QCheckBox::toggled, this, [settingKey](bool checked) { QSettings{}.setValue(settingKey, checked); });
		}
		layout->addWidget(box);
		return box;
	};
	_caseSensitiveBox = addOptionBox(tr("Match &case"), QStringLiteral("CaseSensitive"));
	_wholeWordsBox = addOptionBox(tr("&Whole words"), QStringLiteral("WholeWords"));
	_regexBox = addOptionBox(tr("Re&gex"), QStringLiteral("Regex"));
	_highlightAllBox = addOptionBox(tr("&Highlight all"), QStringLiteral("HighlightAll"), /*checkedByDefault=*/true);

	for (QCheckBox* const box : { _caseSensitiveBox, _wholeWordsBox, _regexBox })
		connect(box, &QCheckBox::toggled, this, &CFindBar::clearStatus);

	// A shown count belongs to the pattern and options in the bar.
	// A running count applies the box at its next step; a stopped one takes a single step, without resuming.
	connect(_highlightAllBox, &QCheckBox::toggled, this, [this] {
		if (!_countLabel->text().isEmpty() && !_searchTimer->isActive())
			showMatchCount(countMatchesUntil(QDeadlineTimer{}));
	});

	layout->addWidget(_statusLabel);
	layout->addStretch();

	auto* const closeButton = addToolButton(QStringLiteral("✕"), tr("Close (Esc)"));
	connect(closeButton, &QToolButton::clicked, this, &CFindBar::deactivate);

	if (!_settingsRootKey.isEmpty())
		_patternBox->setSettingsKeyForHistoryPersistence(_settingsRootKey + QStringLiteral("/Expressions"));

	connect(_patternBox, &CHistoryComboBox::itemActivated, this, [this](const QString&, Qt::KeyboardModifiers modifiers) {
		findMatch(modifiers.testFlag(Qt::ShiftModifier));
	});
	connect(_patternBox, &QComboBox::editTextChanged, this, &CFindBar::clearStatus);

	_searchTimer = new QTimer{ this };
	connect(_searchTimer, &QTimer::timeout, this, &CFindBar::continueSearch);

	hide();
}

void CFindBar::setSearchInterface(std::unique_ptr<SearchInterface> searchInterface)
{
	clearStatus();
	_searchInterface = std::move(searchInterface);
	if (_searchInterface)
	{
		_searchInterface->setOnMatchPicked([this] {
			if (_pendingFind)
			{
				stopSearch(); // Its result would replace the picked match
				updateMatchCount();
			}
			else
				showMatchCount(countMatchesUntil(QDeadlineTimer{})); // Numbers the picked match
		});
		_searchInterface->setOnBackgroundSearchAdvanced([this] { continueSearch(); });
	}
}

void CFindBar::SearchInterface::pickMatch(MatchRange match)
{
	selectMatch(match);
	if (_onMatchPicked)
		_onMatchPicked();
}

void CFindBar::SearchInterface::setOnMatchPicked(std::function<void ()> onMatchPicked)
{
	_onMatchPicked = std::move(onMatchPicked);
}

QList<QAction*> CFindBar::findActions() const
{
	return { _findAction, _findNextAction, _findPreviousAction };
}

void CFindBar::activate()
{
	if (QWidget* const focused = QApplication::focusWidget(); focused && !isAncestorOf(focused))
		_focusBeforeActivation = focused;

	show();
	_patternBox->setFocus(Qt::ShortcutFocusReason);
	_patternBox->lineEdit()->selectAll();

	showMatchesInPlace();
}

void CFindBar::showMatchesInPlace()
{
	if (!_searchInterface || _patternBox->currentText().isEmpty())
		return;
	if (_pendingFind) // It shows the matches once it is done
		return;

	_statusLabel->clear();
	setPatternErrorTint(false);
	if (!showInvalidPatternError())
		updateMatchCount();
}

void CFindBar::clearStatus()
{
	if (_matchesPopup) // It lists the matches being cleared
		_matchesPopup->close();

	stopSearch();
	clearMatchCount();
	_statusLabel->clear();
	setPatternErrorTint(false);
	if (_searchInterface)
		_searchInterface->clearHighlights();
}

bool CFindBar::eventFilter(QObject* watched, QEvent* event)
{
	const QEvent::Type type = event->type();
	if (watched == _matchesPopup)
	{
		if (type == QEvent::Hide)
			reserveListSpace({});
		return QFrame::eventFilter(watched, event);
	}

	if ((type != QEvent::ShortcutOverride && type != QEvent::KeyPress) || static_cast<QKeyEvent*>(event)->key() != Qt::Key_Escape || !isVisible())
		return QFrame::eventFilter(watched, event);

	// An accepted ShortcutOverride keeps the key from the window's shortcuts and delivers it as a KeyPress
	if (type == QEvent::KeyPress)
	{
		if (_searchTimer->isActive())
			stopSearch();
		else
			deactivate();
	}

	event->accept();
	return true;
}

void CFindBar::changeEvent(QEvent* event)
{
	QFrame::changeEvent(event);

	// The tint is derived from the palette
	if (event->type() == QEvent::PaletteChange && _patternErrorTint)
		setPatternErrorTint(true);
}

void CFindBar::showEvent(QShowEvent* event)
{
	QFrame::showEvent(event);

	// Reserved so the option boxes stay put as the count changes; measured here, once the bar has its final font
	_countLabel->setMinimumWidth(roundedUpTextWidth(_countLabel->font(), QStringLiteral("9999/9999+")));

	// Key events the focus widget and its parents ignore reach the window; installing again only moves the filter to the front
	window()->installEventFilter(this);
}

void CFindBar::deactivate()
{
	if (_focusBeforeActivation && isAncestorOf(QApplication::focusWidget()))
		_focusBeforeActivation->setFocus();
	clearStatus();
	hide();
}

void CFindBar::findMatch(bool backward)
{
	const QString pattern = _patternBox->currentText();
	if (pattern.isEmpty())
	{
		activate();
		return;
	}

	// Before the search: the status reports the result, and showing the bar shrinks the view the match gets scrolled into
	show();

	// Rebuilding the history rewrites the pattern text, and an edit clears the status: this one keeps the pattern, so the count goes on
	{
		const QSignalBlocker blocker{ _patternBox };
		_patternBox->addToHistory(pattern);
	}

	clearMatchCount();

	if (showInvalidPatternError())
		return;

	QTextDocument::FindFlags flags = optionFlags();
	flags.setFlag(QTextDocument::FindBackward, backward);
	FindResult result = FindResult::NotFound;
	if (_searchInterface)
		result = _regexBox->isChecked() ? _searchInterface->find(QRegularExpression{ pattern }, flags) : _searchInterface->find(pattern, flags);

	handleFindResult(result, backward);
}

void CFindBar::handleFindResult(FindResult result, bool backward)
{
	if (_pendingFind && result != FindResult::Searching) // The result made it obsolete
	{
		_searchInterface->stopFind();
		_pendingFind.reset();
	}

	switch (result)
	{
	case FindResult::Searching:
		_statusLabel->clear();
		setPatternErrorTint(false);
		if (!_pendingFind) // Else it goes on with its progress shown, as with Find Next held down
			startSearchTimer();
		_pendingFind = PendingFind{ .backward = backward };
		return;
	case FindResult::ReadFailed:
		stopSearch();
		_statusLabel->setText(readFailedMessage());
		return;
	case FindResult::NotFound:
	case FindResult::GaveUp:
		stopSearch();
		showNotFound(result == FindResult::GaveUp);
		return;
	case FindResult::FoundAfterWrapAround:
		showWrapAroundNotice(backward);
		[[fallthrough]];
	case FindResult::Found:
		_statusLabel->clear();
		setPatternErrorTint(false);
		break;
	}

	updateMatchCount();
}

void CFindBar::continueSearch()
{
	if (!_searchTimer->isActive()) // A step in the background can end after stopSearch()
		return;

	if (_pendingFind)
		continueFind();
	else
		continueMatchCount(QDeadlineTimer{ countStepBudget });
}

void CFindBar::continueFind()
{
	const FindResult result = _searchInterface->continueFind();
	if (result != FindResult::Searching)
	{
		const bool backward = std::exchange(_pendingFind, std::nullopt)->backward;
		stopSearch(); // The count that follows is timed anew
		handleFindResult(result, backward);
	}
	else if (progressDue())
		showProgress(tr("Searching: %1% ● Esc to stop").arg(static_cast<int>(_searchInterface->findProgress() * 100)));
}

bool CFindBar::showInvalidPatternError()
{
	if (!_regexBox->isChecked())
		return false;

	const QRegularExpression regex{ _patternBox->currentText() };
	if (regex.isValid())
		return false;

	_statusLabel->setText(tr("Invalid pattern: %1").arg(regex.errorString()));
	setPatternErrorTint(true);
	return true;
}

void CFindBar::showNotFound(bool gaveUp)
{
	clearMatchCount();
	_statusLabel->setText(gaveUp ? tr("Nothing found: the regex may be too complex") : tr("Not found"));
	setPatternErrorTint(true);
}

CFadingNotice* CFindBar::notice()
{
	if (!_notice)
	{
		QWidget* const host = parentWidget();
		assert_and_return_r(host, nullptr);
		_notice = new CFadingNotice{ host };
		connect(this, &QObject::destroyed, _notice, &QObject::deleteLater); // the host may outlive the bar
	}

	return _notice;
}

void CFindBar::showWrapAroundNotice(bool backward)
{
	CFadingNotice* const wrapAroundNotice = notice();
	if (!wrapAroundNotice)
		return;

	const QString message = backward ? tr("Search restarted from the bottom") : tr("Search restarted from the top");
	wrapAroundNotice->showMessage(QStringLiteral("↻  ") + message, contentArea());
	_progressShown = false;
}

bool CFindBar::progressDue() const
{
	return _searchElapsed.durationElapsed() >= progressDelay && (_progressShown || !_notice || !_notice->isVisible());
}

void CFindBar::showProgress(const QString& message)
{
	CFadingNotice* const progressNotice = notice();
	if (!progressNotice)
		return;

	progressNotice->showMessage(message, contentArea(), CFadingNotice::Duration::UntilHidden);
	_progressShown = true;
}

void CFindBar::hideProgress()
{
	if (!_progressShown)
		return;

	_notice->hide();
	_progressShown = false;
}

QRect CFindBar::contentArea() const
{
	QWidget* const host = parentWidget();
	assert_and_return_r(host, {});

	// findMatch() may have just shown the bar: its geometry is final once the host's layout has run
	if (QLayout* const hostLayout = host->layout())
		hostLayout->activate();

	const QRect bar = geometry();
	const QRect above{ QPoint{ 0, 0 }, QPoint{ host->width() - 1, bar.top() - 1 } };
	const QRect below{ QPoint{ 0, bar.bottom() + 1 }, host->rect().bottomRight() };
	return above.height() >= below.height() ? above : below;
}

static constexpr int64_t matchExcerptContextLength = 60;

void CFindBar::toggleMatchList()
{
	if (_matchesPopup)
	{
		_matchesPopup->close();
		return;
	}

	assert_and_return_r(parentWidget() && _searchInterface, );

	std::shared_ptr<const MatchList> matches = _searchInterface->countedMatches();
	if (!matches || matches->empty())
		return;

	QRect popupArea = contentArea();
	const bool contentAbove = popupArea.bottom() < geometry().top();
	// Half the content's height at most, against the bar
	if (contentAbove)
		popupArea.setTop(popupArea.bottom() + 1 - popupArea.height() / 2);
	else
		popupArea.setHeight(popupArea.height() / 2);
	popupArea.moveTopLeft(parentWidget()->mapToGlobal(popupArea.topLeft()));

	_matchesPopup = new CFindMatchesPopup{
		std::move(matches),
		_matchCount.number - 1,
		[this](MatchRange match) { return _searchInterface->describeMatch(match, matchExcerptContextLength); },
		[this](int64_t index, MatchRange match) {
			_searchInterface->selectMatch(match);
			_matchCount.number = index + 1;
			showMatchCount(_matchCount);
		},
		this
	};
	_matchesPopup->popUp(popupArea, contentAbove ? Qt::BottomEdge : Qt::TopEdge);

	_matchesPopup->installEventFilter(this); // Its Hide releases the space
	// No more than fits: a larger minimum size would enlarge the host's window, which stays that way
	const QLayout* const hostLayout = parentWidget()->layout();
	const int spareHeight = hostLayout ? std::max(parentWidget()->height() - hostLayout->totalMinimumSize().height(), 0) : 0;
	const int listSpace = std::min(_matchesPopup->height(), spareHeight);
	reserveListSpace(contentAbove ? QMargins{ 0, listSpace, 0, 0 } : QMargins{ 0, 0, 0, listSpace });

	// The current match may have been in the space the list took. The complete count numbers it only while the cursor has not left it.
	if (_matchCount.number > 0 && countMatchesUntil(QDeadlineTimer{}).number == _matchCount.number)
		_searchInterface->selectMatch((*_searchInterface->countedMatches())[static_cast<size_t>(_matchCount.number - 1)]);
}

void CFindBar::reserveListSpace(const QMargins& space)
{
	layout()->setContentsMargins(barMargins + space);
	// At once: the match is scrolled into the content's new size
	layout()->activate();
	if (QLayout* const hostLayout = parentWidget()->layout())
		hostLayout->activate();
}

void CFindBar::clearMatchCount()
{
	_matchCount = {};
	_countLabel->clear();
	_listMatchesButton->setEnabled(false);
}

void CFindBar::showMatchCount(const MatchCount& count)
{
	_matchCount = count;
	if (count.total == 0 && !count.complete()) // A count in the background has nothing yet when it starts
		_countLabel->clear();
	else
	{
		const QString number = count.number > 0 ? QString::number(count.number) : QStringLiteral("?");
		_countLabel->setText(QStringLiteral("%1/%2%3").arg(number, QString::number(count.total), count.complete() ? QString{} : QStringLiteral("+")));
	}
	// The list covers the whole content only once the count does
	_listMatchesButton->setEnabled(count.stored > 0 && count.complete());
	if (count.readFailed)
		_statusLabel->setText(readFailedMessage());
	else if (count.gaveUp)
		_statusLabel->setText(tr("Matches may be missing: the regex may be too complex"));
	else if (count.stored < count.total)
		_statusLabel->setText(tr("Only the first %1 matches are highlighted and listed").arg(QLocale{}.toString(static_cast<qlonglong>(count.stored))));
}

void CFindBar::updateMatchCount()
{
	// The first step does the least work, so the found match is shown without waiting: continueSearch() does the rest
	continueMatchCount(QDeadlineTimer{});
}

MatchCount CFindBar::countMatchesUntil(QDeadlineTimer deadline)
{
	assert_and_return_r(_searchInterface, {});

	const QString pattern = _patternBox->currentText();
	const bool highlight = _highlightAllBox->isChecked();
	const QTextDocument::FindFlags flags = optionFlags();
	return _regexBox->isChecked() ? _searchInterface->countMatches(QRegularExpression{ pattern }, flags, deadline, highlight) : _searchInterface->countMatches(pattern, flags, deadline, highlight);
}

void CFindBar::continueMatchCount(QDeadlineTimer deadline)
{
	const MatchCount count = countMatchesUntil(deadline);
	showMatchCount(count);

	if (count.complete())
	{
		stopSearch();
		if (count.total == 0 && count.gaveUp)
			clearMatchCount(); // Find may have found a match that the count did not get to: the status set above is true either way
		else if (count.total == 0)
			showNotFound(false);
	}
	else if (count.readFailed)
		stopSearch();
	else if (!_searchTimer->isActive())
		startSearchTimer();
	else if (progressDue())
	{
		const int64_t percent = count.contentSize > 0 ? count.scanned * 100 / count.contentSize : 0;
		showProgress(tr("Counting matches: %1% ● %2 found ● Esc to stop").arg(percent).arg(QLocale{}.toString(static_cast<qlonglong>(count.total))));
	}
}

void CFindBar::startSearchTimer()
{
	// Each step returns to the event loop, which handles the window's events before the next one: a zero timer waits for them
	_searchTimer->start(_searchInterface->searchesInBackground() ? backgroundProgressInterval : std::chrono::milliseconds{ 0 });
	_searchElapsed.start();
}

void CFindBar::stopSearch()
{
	_searchTimer->stop();
	hideProgress();
	if (_pendingFind)
	{
		_searchInterface->stopFind();
		_pendingFind.reset();
	}
}

void CFindBar::setPatternErrorTint(bool on)
{
	_patternErrorTint = on;

	// The field, not the combo box: the combo box's palette propagates to its history popup
	QLineEdit* const field = _patternBox->lineEdit();
	QPalette fieldPalette; // No roles set: the field inherits every role but the tint
	if (on)
		fieldPalette.setColor(QPalette::Base, ColorUtils::mix(palette().color(QPalette::Base), QColor{ 0xE0, 0x30, 0x30 }, 0.35f));
	field->setPalette(fieldPalette);
	// windows11 paints no panel for a combo box's field, so the field fills its own background
	field->setAutoFillBackground(on);
}

QTextDocument::FindFlags CFindBar::optionFlags() const
{
	QTextDocument::FindFlags flags;
	flags.setFlag(QTextDocument::FindCaseSensitively, _caseSensitiveBox->isChecked());
	flags.setFlag(QTextDocument::FindWholeWords, _wholeWordsBox->isChecked());
	return flags;
}
