#pragma once

#include "compiler/compiler_warnings_control.h"

DISABLE_COMPILER_WARNINGS
#include <QAbstractItemModel>
#include <QItemSelection>
#include <QItemSelectionModel>
#include <QItemSelectionRange>
#include <QModelIndex>
#include <QSignalBlocker>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <functional>
#include <vector>

// Reading and replacing a selection of many rows. Qt keeps a selection as a list of ranges, and QItemSelectionModel's own functions take time
// quadratic in the number of ranges: select() compares each new range with each old one, selectedRows() searches all ranges for each row.
// These functions are for selections made of whole rows, and represent a row by its index in column 0.

namespace detail {

// One range, over all columns, per run of adjacent rows
[[nodiscard]] inline QItemSelection rangesOfRows(const std::vector<QModelIndex>& rows)
{
	QItemSelection ranges;
	for (size_t i = 0; i < rows.size(); )
	{
		const QModelIndex first = rows[i];
		const QModelIndex parent = first.parent();
		int lastRow = first.row();
		for (++i; i < rows.size() && rows[i].row() == lastRow + 1 && rows[i].parent() == parent; ++i)
			++lastRow;

		const QAbstractItemModel* model = first.model();
		ranges.push_back(QItemSelectionRange{ first, model->index(lastRow, model->columnCount(parent) - 1, parent) });
	}
	return ranges;
}

// The rows that are not among otherRows, in their order
[[nodiscard]] inline std::vector<QModelIndex> rowsMissingFrom(std::vector<QModelIndex> otherRows, std::vector<QModelIndex> rows)
{
	std::ranges::sort(otherRows, std::less{});
	std::erase_if(rows, [&otherRows](const QModelIndex& row) { return std::ranges::binary_search(otherRows, row, std::less{}); });
	return rows;
}

} // namespace detail

// The selected rows, in the order of the selection's ranges. Unlike QItemSelectionModel::selectedRows(), includes disabled and unselectable rows.
[[nodiscard]] inline std::vector<QModelIndex> selectedRowIndexes(const QItemSelectionModel& selectionModel)
{
	std::vector<QModelIndex> rows;
	for (const QItemSelectionRange& range : selectionModel.selection())
	{
		const QModelIndex parent = range.parent();
		for (int row = range.top(); row <= range.bottom(); ++row)
			rows.push_back(range.model()->index(row, 0, parent));
	}
	return rows;
}

// What a Shift+click in the view does with the rows selected before it. Qt replaces what the last selection command selected and keeps the rest.
enum class OnShiftClick
{
	ReplaceRows, // For a new selection: the rows count as one command, like a click
	KeepRows     // For restoring or narrowing the user's selection
};

// Selects rows and nothing else, as select() with ClearAndSelect | Rows does. The current index stays.
// rows must be selectable and hold no row twice. Pass adjacent rows one after another: each such run becomes one range.
inline void selectOnlyRows(QItemSelectionModel& selectionModel, const std::vector<QModelIndex>& rows, OnShiftClick onShiftClick = OnShiftClick::ReplaceRows)
{
	const std::vector<QModelIndex> previousRows = selectedRowIndexes(selectionModel);
	const QItemSelection selected = detail::rangesOfRows(detail::rowsMissingFrom(previousRows, rows));
	const QItemSelection deselected = detail::rangesOfRows(detail::rowsMissingFrom(rows, previousRows));

	{
		// select() compares the ranges only when there was a selection before, so the old one is cleared separately.
		// The signals of these steps are replaced with one that reports the whole change.
		const QSignalBlocker blocker{ &selectionModel };
		selectionModel.clearSelection();
		selectionModel.select(detail::rangesOfRows(rows), QItemSelectionModel::Select);
		if (onShiftClick == OnShiftClick::KeepRows)
			selectionModel.select(QItemSelection{}, QItemSelectionModel::Select); // Now the last command, one that selects nothing
	}
	if (!selected.empty() || !deselected.empty())
		emit selectionModel.selectionChanged(selected, deselected);
}
