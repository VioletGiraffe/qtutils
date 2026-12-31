#include "cbackgroundtextlayout.h"
#include "assert/advanced_assert.h"

DISABLE_COMPILER_WARNINGS
#include <QAbstractTextDocumentLayout>
#include <QDeadlineTimer>
#include <QPlainTextEdit>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QSizeF>
#include <QTextBlock>
#include <QTextDocument>
#include <QTimer>
RESTORE_COMPILER_WARNINGS

#include <utility>

// The longest a slice holds up the window's events, unless a single paragraph takes longer
static constexpr std::chrono::milliseconds SliceBudget{ 5 };
// Resizing a window changes the text's width many times in a row
static constexpr std::chrono::milliseconds SettleTime{ 200 };
static constexpr std::chrono::milliseconds SliderPollInterval{ 100 };
// Laying out a paragraph cannot be interrupted: longer ones are left until they come into view
static constexpr int MaxParagraphLength = 1'000'000;

CBackgroundTextLayout::CBackgroundTextLayout(QPlainTextEdit& view, std::function<void (bool running)> onRunningChanged) :
	QObject{ &view },
	_view{ view },
	_onRunningChanged{ std::move(onRunningChanged) },
	_timer{ new QTimer{ this } }
{
	_timer->setSingleShot(true);
	connect(_timer, &QTimer::timeout, this, &CBackgroundTextLayout::layOutSlice);
	// Emitted when paragraphs lose their layout, but not when they get one
	connect(view.document()->documentLayout(), &QAbstractTextDocumentLayout::update, this, [this] { startOver(SettleTime); });
}

void CBackgroundTextLayout::setEnabled(bool enabled)
{
	if (enabled == _enabled)
		return;

	_enabled = enabled;
	startOver({});
}

void CBackgroundTextLayout::setRunning(bool running)
{
	if (running == _running)
		return;

	_running = running;
	if (_onRunningChanged)
		_onRunningChanged(running);
}

void CBackgroundTextLayout::startOver(std::chrono::milliseconds delay)
{
	// Changing the wrap mode calls this again. So does a change of the width, also without line wrap.
	if (!_enabled || _view.lineWrapMode() == QPlainTextEdit::NoWrap)
	{
		_timer->stop();
		setRunning(false);
		return;
	}

	_nextBlock = 0;
	_timer->start(delay);
	setRunning(true);
}

void CBackgroundTextLayout::layOutSlice()
{
	// The growing line count would move the slider away from the mouse
	if (_view.verticalScrollBar()->isSliderDown())
	{
		_timer->start(SliderPollInterval);
		return;
	}

	auto* const layout = qobject_cast<QPlainTextDocumentLayout*>(_view.document()->documentLayout());
	assert_and_return_r(layout, );

	const QTextDocument& document = *_view.document();
	QScrollBar& scrollBar = *_view.verticalScrollBar();
	const QTextBlock topBlock = document.findBlockByLineNumber(scrollBar.value());
	const int lineInTopBlock = scrollBar.value() - topBlock.firstLineNumber();
	const QSizeF previousSize = layout->documentSize();
	{
		// The view updates its scroll bars on every change of the size: once per slice is enough
		const QSignalBlocker blocker{ layout };
		const QDeadlineTimer deadline{ SliceBudget };
		QTextBlock block = document.findBlockByNumber(_nextBlock);
		for (; block.isValid() && !deadline.hasExpired(); block = block.next())
		{
			if (block.isVisible() && block.length() <= MaxParagraphLength)
				layout->ensureBlockLayout(block);
		}

		if (block.isValid())
		{
			_nextBlock = block.blockNumber();
			_timer->start(0);
		}
	}

	if (layout->documentSize() != previousSize)
	{
		emit layout->documentSizeChanged(layout->documentSize());
		// The view follows a growing line count by itself. A smaller font lowers the count, and a range that gets shorter than the scroll bar's value moves the view.
		scrollBar.setValue(topBlock.firstLineNumber() + lineInTopBlock);
	}

	// Active: there is more text, or the new size has changed the text's width
	if (!_timer->isActive())
		setRunning(false);
}
