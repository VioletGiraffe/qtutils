#pragma once

#include "compiler/compiler_warnings_control.h"
#include "findresult.h"

DISABLE_COMPILER_WARNINGS
#include <QColor>
#include <QRect>
#include <QWidget>
RESTORE_COMPILER_WARNINGS

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

class QScrollBar;
class QTimer;

// Marks over a vertical scroll bar showing where in the content some ranges are, such as search matches, with a larger mark for the current one.
// Several kinds of marks: one object for each, over the same scroll bar. Later ones paint over earlier ones.
// None while all of the content is in view, with nothing to scroll.
// A child of the scroll bar, transparent to the mouse.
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

	// layoutSettleTime: after a change of the scroll range or the bar's size, no place is looked up until this long has passed without another.
	// For content laid out in steps, where a lookup would finish the layout at once.
	CScrollBarMarks(QScrollBar& scrollBar, PlaceOf placeOf, const Colors& colors, std::chrono::milliseconds layoutSettleTime = {});

	// ranges: ordered, each marked at its start; null for none. The same list may have grown since the last call.
	// current: the start of the current range, which need not be among 'ranges'
	// Call with none when the content changes, before returning to the event loop: positions are looked up later, from a timer.
	// Cheap when nothing changed, so it may be called on every paint.
	void setMarks(std::shared_ptr<const MatchList> ranges, std::optional<int64_t> current);

protected:
	bool eventFilter(QObject* watched, QEvent* event) override;
	void paintEvent(QPaintEvent* event) override;

private:
	void onContentLayoutChanged();
	void rebuild();
	void rebuildMarkedRows();
	// In the groove
	[[nodiscard]] int rowOf(int64_t position) const;

private:
	QScrollBar& _scrollBar;
	const PlaceOf _placeOf;
	const Colors _colors;
	const std::chrono::milliseconds _layoutSettleTime;
	QTimer* _rebuildTimer = nullptr;

	std::shared_ptr<const MatchList> _ranges;
	size_t _rangeCount = 0; // Of _ranges when it was last set
	std::optional<int64_t> _current;

	// As of the last rebuild
	QRect _groove;
	std::vector<bool> _markedRows; // One per pixel row of the groove
	bool _markedRowsOutdated = true;
	int _currentRow = -1;
};
