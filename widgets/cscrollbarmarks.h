#pragma once

#include "compiler/compiler_warnings_control.h"
#include "findresult.h"

DISABLE_COMPILER_WARNINGS
#include <QColor>
#include <QElapsedTimer>
#include <QPoint>
#include <QRect>
#include <QString>
#include <QWidget>
RESTORE_COMPILER_WARNINGS

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

class QMouseEvent;
class QPainter;
class QScrollBar;
class QTimer;

// Marks over a vertical scroll bar showing where in the content some ranges are, such as search matches, with a larger mark for the current one.
// Several kinds of marks: one object for each, over the same scroll bar. Later ones paint over earlier ones. Only one of them can be clickable.
// None while all of the content is in view, with nothing to scroll.
// A child of the scroll bar, which keeps the mouse input except on the marks setInteraction() makes clickable.
class CScrollBarMarks final : public QWidget
{
public:
	// How far down the content a position is: from 0 at the top to 1 at the bottom
	using PlaceOf = std::function<double (int64_t position)>;

	struct Colors
	{
		QColor mark;
		QColor current;
		QColor currentFrame;
	};

	struct Mark
	{
		MatchRange firstRange;
		size_t rangeCount = 0; // Ranges too close together to have marks of their own share one. The current range's mark stands for it alone.
	};

	struct Interaction
	{
		std::function<void (const Mark& mark)> onClicked;
		std::function<QString (const Mark& mark)> toolTip; // Optional
	};

	// layoutSettleTime: after a change of the scroll range or the bar's size, no place is looked up until this long has passed without another.
	// For content laid out in steps, where a lookup would finish the layout at once. Zero: the marks are updated every now and then while the range keeps changing.
	CScrollBarMarks(QScrollBar& scrollBar, PlaceOf placeOf, const Colors& colors, std::chrono::milliseconds layoutSettleTime = {});

	// ranges: ordered, each marked at its start; null for none. The same list may have grown since the last call.
	// current: need not be among 'ranges'
	// Call with none when the content changes, before returning to the event loop: positions are looked up later, from a timer.
	// Cheap when nothing changed, so it may be called on every paint.
	void setMarks(std::shared_ptr<const MatchList> ranges, std::optional<MatchRange> current);

	// While the content is being laid out, the marks move as the scroll range changes: they are faded from its first change until the layout is done.
	// Not needed with a layoutSettleTime.
	void setLayoutInProgress(bool inProgress);

	// Makes the marks clickable; empty to leave all mouse input to the scroll bar.
	// A mark also takes the clicks close to it, but none on the slider, which stays draggable, or on the scroll bar's buttons.
	void setInteraction(Interaction interaction);

protected:
	bool eventFilter(QObject* watched, QEvent* event) override;
	void paintEvent(QPaintEvent* event) override;

private:
	// A mark under the mouse
	struct Hit
	{
		int row = 0;
		bool isCurrent = false;

		[[nodiscard]] bool operator==(const Hit&) const = default;
	};

	// The ranges starting in one pixel row of the groove
	struct Row
	{
		size_t firstRange = 0;
		size_t rangeCount = 0;
	};

	// The clickable mark at a point of the scroll bar or close to it. The nearest one, but where the current mark is painted, it covers the others.
	[[nodiscard]] std::optional<Hit> hitAt(QPoint pos) const;
	[[nodiscard]] Mark markOf(Hit hit) const;
	void trackMouse(const QMouseEvent& event);
	// Marks and the slider can move under a mouse at rest
	void updateHovered();

	void paintMarks(QPainter& painter) const;

	void onContentLayoutChanged();
	void rebuild();
	void rebuildRows();
	// In the groove
	[[nodiscard]] int rowOf(int64_t position) const;

private:
	QScrollBar& _scrollBar;
	const PlaceOf _placeOf;
	const Colors _colors;
	const std::chrono::milliseconds _layoutSettleTime;
	QTimer* _rebuildTimer = nullptr;
	QElapsedTimer _sinceRebuild;

	std::shared_ptr<const MatchList> _ranges;
	size_t _rangeCount = 0; // Of _ranges when it was last set
	std::optional<MatchRange> _current;

	bool _layoutInProgress = false;
	bool _faded = false;

	Interaction _interaction;
	std::optional<QPoint> _mousePos; // None outside the scroll bar and while a button is down
	std::optional<Hit> _hovered;
	bool _pressTaken = false; // From a press on a mark until its release

	// As of the last rebuild
	QRect _groove;
	std::vector<Row> _rows; // One per pixel row of the groove; empty once they refer to a list that is no longer set
	bool _rowsOutdated = true;
	int _currentRow = -1;
	bool _currentRowOutdated = false; // Of another range than _current: painted until the rebuild, but not clickable
};
