#include "cscrollbarmarks.h"

DISABLE_COMPILER_WARNINGS
#include <QColor>
#include <QEvent>
#include <QPainter>
#include <QPoint>
#include <QScrollBar>
#include <QStyle>
#include <QStyleOptionSlider>
#include <QTimer>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <utility>

// How far a mark reaches above and below its row
static constexpr int MarkOverhang = 1;
static constexpr int CurrentMarkOverhang = 3;
// Between the marks of the other ranges and the sides of the scroll bar
static constexpr int SideMargin = 2;

// More ranges than this are not looked up one by one: the ones in the same pixel row are skipped by binary search
static constexpr size_t MaxRangesLookedUp = 10'000;

static QRect grooveOf(const QScrollBar& scrollBar)
{
	QStyleOptionSlider option;
	option.initFrom(&scrollBar);
	option.subControls = QStyle::SC_None;
	option.orientation = scrollBar.orientation();
	option.minimum = scrollBar.minimum();
	option.maximum = scrollBar.maximum();
	option.sliderPosition = scrollBar.sliderPosition();
	option.sliderValue = scrollBar.value();
	option.singleStep = scrollBar.singleStep();
	option.pageStep = scrollBar.pageStep();
	return scrollBar.style()->subControlRect(QStyle::CC_ScrollBar, &option, QStyle::SC_ScrollBarGroove, &scrollBar);
}

CScrollBarMarks::CScrollBarMarks(QScrollBar& scrollBar, PlaceOf placeOf, const Colors& colors, std::chrono::milliseconds layoutSettleTime) :
	QWidget{ &scrollBar },
	_scrollBar{ scrollBar },
	_placeOf{ std::move(placeOf) },
	_colors{ colors },
	_layoutSettleTime{ layoutSettleTime },
	_rebuildTimer{ new QTimer{ this } }
{
	setAttribute(Qt::WA_TransparentForMouseEvents);
	setGeometry(scrollBar.rect());
	hide();

	_rebuildTimer->setSingleShot(true);
	connect(_rebuildTimer, &QTimer::timeout, this, &CScrollBarMarks::rebuild);
	scrollBar.installEventFilter(this);
	connect(&scrollBar, &QScrollBar::rangeChanged, this, &CScrollBarMarks::onContentLayoutChanged);
}

void CScrollBarMarks::setMarks(std::shared_ptr<const MatchList> ranges, std::optional<int64_t> current)
{
	const size_t rangeCount = ranges ? ranges->size() : 0;
	const bool rangesChanged = ranges != _ranges || rangeCount != _rangeCount;
	if (!rangesChanged && current == _current)
		return;

	_ranges = std::move(ranges);
	_rangeCount = rangeCount;
	_current = current;
	_markedRowsOutdated |= rangesChanged;
	if (!_rebuildTimer->isActive()) // Active: the layout may still be settling
		_rebuildTimer->start(0);
}

bool CScrollBarMarks::eventFilter(QObject* watched, QEvent* event)
{
	if (event->type() == QEvent::Resize)
	{
		setGeometry(_scrollBar.rect());
		onContentLayoutChanged();
	}
	return QWidget::eventFilter(watched, event);
}

void CScrollBarMarks::onContentLayoutChanged()
{
	_markedRowsOutdated = true;
	_rebuildTimer->start(_layoutSettleTime);
}

void CScrollBarMarks::rebuild()
{
	_groove = grooveOf(_scrollBar);
	const bool anyMarks = _scrollBar.maximum() > _scrollBar.minimum() && _groove.height() > 0 && (_rangeCount > 0 || _current);
	setVisible(anyMarks);
	if (!anyMarks)
		return;

	if (_markedRowsOutdated)
		rebuildMarkedRows();
	_currentRow = _current ? rowOf(*_current) : -1;
	update();
}

void CScrollBarMarks::rebuildMarkedRows()
{
	_markedRowsOutdated = false;
	_markedRows.assign(static_cast<size_t>(_groove.height()), false);
	for (size_t i = 0; i < _rangeCount;)
	{
		const int row = rowOf((*_ranges)[i].start);
		_markedRows[static_cast<size_t>(row)] = true;
		++i;
		if (_rangeCount <= MaxRangesLookedUp)
			continue;

		// On to the first range below this row, which requires the ranges to be ordered by place.
		// Those in side by side table cells are not: most marks of a column may be missing.
		for (size_t count = _rangeCount - i; count > 0;)
		{
			const size_t half = count / 2;
			if (rowOf((*_ranges)[i + half].start) <= row)
			{
				i += half + 1;
				count -= half + 1;
			}
			else
				count = half;
		}
	}
}

int CScrollBarMarks::rowOf(int64_t position) const
{
	return std::clamp(static_cast<int>(_placeOf(position) * _groove.height()), 0, _groove.height() - 1);
}

void CScrollBarMarks::paintEvent(QPaintEvent* /*event*/)
{
	QPainter painter{ this };
	const auto fillRows = [&](int firstRow, int lastRow, int sideMargin, const QColor& color) {
		painter.fillRect(QRect{ QPoint{ sideMargin, _groove.top() + firstRow }, QPoint{ width() - 1 - sideMargin, _groove.top() + lastRow } }, color);
	};

	for (int row = 0; row < static_cast<int>(_markedRows.size()); ++row)
	{
		if (_markedRows[static_cast<size_t>(row)])
			fillRows(row - MarkOverhang, row + MarkOverhang, SideMargin, _colors.mark);
	}

	if (_currentRow >= 0)
	{
		fillRows(_currentRow - CurrentMarkOverhang, _currentRow + CurrentMarkOverhang, 0, _colors.currentFrame);
		fillRows(_currentRow - CurrentMarkOverhang + 1, _currentRow + CurrentMarkOverhang - 1, 0, _colors.current);
	}
}
