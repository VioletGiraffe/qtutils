#include "cscrollbarmarks.h"

DISABLE_COMPILER_WARNINGS
#include <QColor>
#include <QCursor>
#include <QEvent>
#include <QHelpEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>
#include <QPoint>
#include <QScrollBar>
#include <QStyle>
#include <QStyleOptionSlider>
#include <QTimer>
#include <QToolTip>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <cstdlib>
#include <utility>

// How far a mark reaches above and below its row
static constexpr int MarkOverhang = 1;
static constexpr int CurrentMarkOverhang = 3;
// Of marks that are still moving
static constexpr qreal FadedOpacity = 0.3;
// How far the mouse may be from a mark's row to hover or click it
static constexpr int HitTolerance = 5;
// Between the marks of the other ranges and the sides of the scroll bar
static constexpr int SideMargin = 2;

// More ranges than this are not looked up one by one: the ones in the same pixel row are skipped by binary search
static constexpr size_t MaxRangesLookedUp = 10'000;

// The least time between the updates that follow a scroll range changing all the time
static constexpr std::chrono::milliseconds UpdateInterval{ 250 };

static QStyleOptionSlider styleOptionOf(const QScrollBar& scrollBar)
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
	return option;
}

static QRect grooveOf(const QScrollBar& scrollBar)
{
	const QStyleOptionSlider option = styleOptionOf(scrollBar);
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
	connect(&scrollBar, &QScrollBar::valueChanged, this, &CScrollBarMarks::updateHovered);
}

void CScrollBarMarks::setMarks(std::shared_ptr<const MatchList> ranges, std::optional<MatchRange> current)
{
	const size_t rangeCount = ranges ? ranges->size() : 0;
	const bool rangesChanged = ranges != _ranges || rangeCount != _rangeCount;
	if (!rangesChanged && current == _current)
		return;

	if (ranges != _ranges)
		_rows.clear();
	_currentRowOutdated |= current != _current;

	_ranges = std::move(ranges);
	_rangeCount = rangeCount;
	_current = current;
	_rowsOutdated |= rangesChanged;
	if (_layoutSettleTime.count() == 0 || !_rebuildTimer->isActive()) // Active: the layout may still be settling
		_rebuildTimer->start(0);
}

bool CScrollBarMarks::eventFilter(QObject* watched, QEvent* event)
{
	switch (event->type())
	{
	case QEvent::Resize:
		setGeometry(_scrollBar.rect());
		_rowsOutdated = true;
		_rebuildTimer->start(_layoutSettleTime);
		break;
	case QEvent::MouseButtonPress:
	case QEvent::MouseButtonDblClick:
	{
		const auto& mouseEvent = *static_cast<const QMouseEvent*>(event);
		trackMouse(mouseEvent);
		const std::optional<Hit> hit = mouseEvent.button() == Qt::LeftButton ? hitAt(mouseEvent.position().toPoint()) : std::nullopt;
		_pressTaken = hit.has_value();
		if (!hit)
			break;

		_interaction.onClicked(markOf(*hit));
		return true;
	}
	case QEvent::MouseMove:
	{
		const auto& mouseEvent = *static_cast<const QMouseEvent*>(event);
		trackMouse(mouseEvent);
		_pressTaken = _pressTaken && mouseEvent.buttons().testFlag(Qt::LeftButton);
		if (_pressTaken)
			return true;
		break;
	}
	case QEvent::MouseButtonRelease:
	{
		const auto& mouseEvent = *static_cast<const QMouseEvent*>(event);
		trackMouse(mouseEvent);
		if (_pressTaken && mouseEvent.button() == Qt::LeftButton)
		{
			_pressTaken = false;
			return true;
		}
		break;
	}
	case QEvent::Leave:
		_mousePos.reset();
		updateHovered();
		break;
	case QEvent::ToolTip:
	{
		const auto& helpEvent = *static_cast<const QHelpEvent*>(event);
		const std::optional<Hit> hit = hitAt(helpEvent.pos());
		if (!hit || !_interaction.toolTip)
			break;

		const QRect markArea{ 0, _groove.top() + hit->row - HitTolerance, width(), 2 * HitTolerance + 1 };
		QToolTip::showText(helpEvent.globalPos(), _interaction.toolTip(markOf(*hit)), &_scrollBar, markArea);
		return true;
	}
	default:
		break;
	}
	return QWidget::eventFilter(watched, event);
}

void CScrollBarMarks::setInteraction(Interaction interaction)
{
	_interaction = std::move(interaction);
	_scrollBar.setMouseTracking(_interaction.onClicked != nullptr);
	_mousePos.reset();
	updateHovered();
}

std::optional<CScrollBarMarks::Hit> CScrollBarMarks::hitAt(QPoint pos) const
{
	if (!_interaction.onClicked || !isVisible() || !_groove.contains(pos))
		return std::nullopt;

	const QStyleOptionSlider option = styleOptionOf(_scrollBar);
	if (_scrollBar.style()->hitTestComplexControl(QStyle::CC_ScrollBar, &option, pos, &_scrollBar) == QStyle::SC_ScrollBarSlider)
		return std::nullopt;

	const int mouseRow = pos.y() - _groove.top();
	const bool currentClickable = _currentRow >= 0 && !_currentRowOutdated;
	if (currentClickable && std::abs(mouseRow - _currentRow) <= CurrentMarkOverhang)
		return Hit{ .row = _currentRow, .isCurrent = true };

	for (int distance = 0; distance <= HitTolerance; ++distance)
	{
		for (const int row : { mouseRow - distance, mouseRow + distance })
		{
			if (currentClickable && row == _currentRow)
				return Hit{ .row = row, .isCurrent = true };
			if (row >= 0 && row < static_cast<int>(_rows.size()) && _rows[static_cast<size_t>(row)].rangeCount > 0)
				return Hit{ .row = row };
		}
	}
	return std::nullopt;
}

CScrollBarMarks::Mark CScrollBarMarks::markOf(Hit hit) const
{
	if (hit.isCurrent)
		return { .firstRange = *_current, .rangeCount = 1 };

	const Row& row = _rows[static_cast<size_t>(hit.row)];
	return { .firstRange = (*_ranges)[row.firstRange], .rangeCount = row.rangeCount };
}

void CScrollBarMarks::trackMouse(const QMouseEvent& event)
{
	_mousePos = event.buttons() == Qt::NoButton ? std::optional<QPoint>{ event.position().toPoint() } : std::nullopt;
	updateHovered();
}

void CScrollBarMarks::updateHovered()
{
	const std::optional<Hit> hit = _mousePos ? hitAt(*_mousePos) : std::nullopt;
	if (hit == _hovered)
		return;

	if (_hovered)
		QToolTip::hideText(); // It describes the mark hovered until now
	_hovered = hit;
	if (_hovered)
		_scrollBar.setCursor(Qt::PointingHandCursor);
	else
		_scrollBar.unsetCursor();
	update();
}

void CScrollBarMarks::setLayoutInProgress(bool inProgress)
{
	_layoutInProgress = inProgress;
	// Without waiting for the next update. The marks take their final places and full strength together.
	if (!inProgress && _faded)
		_rebuildTimer->start(0);
}

void CScrollBarMarks::onContentLayoutChanged()
{
	_rowsOutdated = true;
	if (_layoutInProgress && !_faded)
	{
		_faded = true;
		update();
	}

	if (_layoutSettleTime.count() > 0)
		_rebuildTimer->start(_layoutSettleTime);
	else if (!_rebuildTimer->isActive())
	{
		const std::chrono::milliseconds sinceRebuild = _sinceRebuild.isValid() ? std::chrono::milliseconds{ _sinceRebuild.elapsed() } : UpdateInterval;
		_rebuildTimer->start(std::max(UpdateInterval - sinceRebuild, std::chrono::milliseconds{}));
	}
}

void CScrollBarMarks::rebuild()
{
	_sinceRebuild.start();
	_faded = _faded && _layoutInProgress;
	_groove = grooveOf(_scrollBar);
	const bool anyMarks = _scrollBar.maximum() > _scrollBar.minimum() && _groove.height() > 0 && (_rangeCount > 0 || _current);
	setVisible(anyMarks);
	if (anyMarks)
	{
		if (_rowsOutdated)
			rebuildRows();
		_currentRow = _current ? rowOf(_current->start) : -1;
		_currentRowOutdated = false;
		update();
	}
	updateHovered();
}

void CScrollBarMarks::rebuildRows()
{
	_rowsOutdated = false;
	_rows.assign(static_cast<size_t>(_groove.height()), Row{});
	for (size_t i = 0; i < _rangeCount;)
	{
		const int rowIndex = rowOf((*_ranges)[i].start);
		Row& row = _rows[static_cast<size_t>(rowIndex)];
		const size_t firstRange = i;
		if (row.rangeCount == 0)
			row.firstRange = firstRange;

		++i;
		if (_rangeCount <= MaxRangesLookedUp)
		{
			++row.rangeCount;
			continue;
		}

		// On to the first range below this row, which requires the ranges to be ordered by place.
		// Those in side by side table cells are not: most marks of a column may be missing.
		for (size_t count = _rangeCount - i; count > 0;)
		{
			const size_t half = count / 2;
			if (rowOf((*_ranges)[i + half].start) <= rowIndex)
			{
				i += half + 1;
				count -= half + 1;
			}
			else
				count = half;
		}
		row.rangeCount += i - firstRange;
	}
}

int CScrollBarMarks::rowOf(int64_t position) const
{
	return std::clamp(static_cast<int>(_placeOf(position) * _groove.height()), 0, _groove.height() - 1);
}

void CScrollBarMarks::paintEvent(QPaintEvent* /*event*/)
{
	QPainter painter{ this };
	if (!_faded)
	{
		paintMarks(painter);
		return;
	}

	// Faded as one picture: close marks overlap
	QPixmap picture{ size() * devicePixelRatioF() };
	picture.setDevicePixelRatio(devicePixelRatioF());
	picture.fill(Qt::transparent);
	{
		QPainter picturePainter{ &picture };
		paintMarks(picturePainter);
	}
	painter.setOpacity(FadedOpacity);
	painter.drawPixmap(0, 0, picture);
}

void CScrollBarMarks::paintMarks(QPainter& painter) const
{
	const auto fillRows = [&](int firstRow, int lastRow, int sideMargin, const QColor& color) {
		painter.fillRect(QRect{ QPoint{ sideMargin, _groove.top() + firstRow }, QPoint{ width() - 1 - sideMargin, _groove.top() + lastRow } }, color);
	};

	for (int row = 0; row < static_cast<int>(_rows.size()); ++row)
	{
		if (_rows[static_cast<size_t>(row)].rangeCount > 0)
			fillRows(row - MarkOverhang, row + MarkOverhang, SideMargin, _colors.mark);
	}

	if (_hovered && !_hovered->isCurrent)
		fillRows(_hovered->row - CurrentMarkOverhang, _hovered->row + CurrentMarkOverhang, 0, _colors.mark);

	if (_currentRow >= 0)
	{
		const int overhang = CurrentMarkOverhang + (_hovered && _hovered->isCurrent ? 1 : 0);
		fillRows(_currentRow - overhang, _currentRow + overhang, 0, _colors.currentFrame);
		fillRows(_currentRow - overhang + 1, _currentRow + overhang - 1, 0, _colors.current);
	}
}
