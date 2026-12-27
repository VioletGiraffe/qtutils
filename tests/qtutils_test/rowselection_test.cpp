#include "qtcore_helpers/rowselection.hpp"
#include "qtcore_helpers/catch_qt.hpp"


// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QItemSelection>
#include <QItemSelectionModel>
#include <QList>
#include <QModelIndex>
#include <QObject>
#include <QStandardItem>
#include <QStandardItemModel>
RESTORE_COMPILER_WARNINGS

#include <functional>
#include <set>
#include <vector>

using Rows = std::vector<QModelIndex>;
using RowSet = std::set<QModelIndex, std::less<>>;

// Ten top-level rows of two columns; rows 2 and 3 hold five rows each
static void fillModel(QStandardItemModel& model)
{
	const auto newRow = [] { return QList<QStandardItem*>{ new QStandardItem, new QStandardItem }; };
	for (int row = 0; row < 10; ++row)
	{
		const QList<QStandardItem*> items = newRow();
		model.appendRow(items);
		if (row == 2 || row == 3)
		{
			for (int child = 0; child < 5; ++child)
				items.front()->appendRow(newRow());
		}
	}
}

static Rows rowsOf(const QStandardItemModel& model, const std::vector<int>& rows, const QModelIndex& parent = {})
{
	Rows indexes;
	for (const int row : rows)
		indexes.push_back(model.index(row, 0, parent));
	return indexes;
}

static RowSet rowSet(const QItemSelection& selection)
{
	RowSet rows;
	for (const QModelIndex& index : selection.indexes())
		rows.insert(index.siblingAtColumn(0));
	return rows;
}

// Records what a selection model's signal reports
struct SignalRecord
{
	explicit SignalRecord(const QItemSelectionModel& selectionModel)
	{
		QObject::connect(&selectionModel, &QItemSelectionModel::selectionChanged, &context, [this](const QItemSelection& s, const QItemSelection& d) {
			++count;
			selected = rowSet(s);
			deselected = rowSet(d);
		});
	}

	int count = 0;
	RowSet selected, deselected;
	QObject context;
};

TEST_CASE("selectOnlyRows: same selection and same single signal as ClearAndSelect", "[rowselection]")
{
	QStandardItemModel model;
	fillModel(model);
	const QModelIndex parent = model.index(2, 0), otherParent = model.index(3, 0);

	Rows mixed = rowsOf(model, { 1, 2 });
	for (const Rows& children : { rowsOf(model, { 0, 1, 4 }, parent), rowsOf(model, { 2, 3 }, otherParent) })
		mixed.insert(mixed.end(), children.begin(), children.end());

	const std::vector<Rows> selections{
		{},
		rowsOf(model, { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9 }),
		rowsOf(model, { 0, 2, 4, 5, 6, 9 }),
		rowsOf(model, { 1, 3, 7, 8 }),
		rowsOf(model, { 0, 1, 2, 3, 4 }, parent),
		rowsOf(model, { 0, 1, 2, 3, 4 }, otherParent),
		mixed
	};

	for (size_t from = 0; from < selections.size(); ++from)
	{
		for (size_t to = 0; to < selections.size(); ++to)
		{
			CAPTURE(from, to);
			QItemSelectionModel actual{ &model }, expected{ &model };
			for (QItemSelectionModel* selectionModel : { &actual, &expected })
			{
				for (const QModelIndex& row : selections[from])
					selectionModel->select(row, QItemSelectionModel::Select | QItemSelectionModel::Rows);
				selectionModel->setCurrentIndex(model.index(5, 0), QItemSelectionModel::NoUpdate);
			}

			const SignalRecord actualSignal{ actual }, expectedSignal{ expected };
			selectOnlyRows(actual, selections[to]);

			QItemSelection wanted;
			for (const QModelIndex& row : selections[to])
				wanted.select(row, row);
			expected.select(wanted, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);

			CHECK(rowSet(actual.selection()) == rowSet(expected.selection()));
			CHECK(actual.selection().indexes().size() == expected.selection().indexes().size()); // All columns
			CHECK(actual.currentIndex() == model.index(5, 0));
			CHECK(actualSignal.count == (from == to ? 0 : 1));
			CHECK(actualSignal.selected == expectedSignal.selected);
			CHECK(actualSignal.deselected == expectedSignal.deselected);
		}
	}
}

TEST_CASE("selectOnlyRows: one range per run of adjacent rows", "[rowselection]")
{
	QStandardItemModel model;
	fillModel(model);
	QItemSelectionModel selectionModel{ &model };

	selectOnlyRows(selectionModel, rowsOf(model, { 0, 1, 2, 5, 7, 8 }));
	CHECK(selectionModel.selection().size() == 3);

	// The last row of one parent and the next row number under another are not adjacent
	Rows acrossParents = rowsOf(model, { 0, 1 }, model.index(2, 0));
	acrossParents.push_back(model.index(2, 0, model.index(3, 0)));
	selectOnlyRows(selectionModel, acrossParents);
	CHECK(selectionModel.selection().size() == 2);
}

TEST_CASE("selectOnlyRows: later changes start from the new selection", "[rowselection]")
{
	QStandardItemModel model;
	fillModel(model);
	QItemSelectionModel selectionModel{ &model };
	selectionModel.select(QItemSelection{ model.index(0, 0), model.index(9, 1) }, QItemSelectionModel::Select);
	selectOnlyRows(selectionModel, rowsOf(model, { 1, 3, 5 }));

	const SignalRecord signal{ selectionModel };
	selectionModel.select(model.index(3, 0), QItemSelectionModel::Toggle | QItemSelectionModel::Rows);
	CHECK(selectedRowIndexes(selectionModel) == rowsOf(model, { 1, 5 }));
	CHECK(signal.count == 1);
	CHECK(signal.selected.empty());
	CHECK(signal.deselected == RowSet{ model.index(3, 0) });
}

// SelectCurrent is the command of a Shift+click
TEST_CASE("selectOnlyRows: a Shift+click replaces or keeps the rows", "[rowselection]")
{
	QStandardItemModel model;
	fillModel(model);
	QItemSelectionModel selectionModel{ &model };
	const QItemSelection shiftClickRange{ model.index(7, 0), model.index(8, 1) };
	const Rows rows = rowsOf(model, { 1, 3 });

	for (const bool alreadySelected : { false, true })
	{
		CAPTURE(alreadySelected);
		const auto selectWithShiftClick = [&](const OnShiftClick onShiftClick, const OnShiftClick before) {
			selectionModel.clearSelection();
			if (alreadySelected)
				selectOnlyRows(selectionModel, rows, before);
			selectOnlyRows(selectionModel, rows, onShiftClick);
			CHECK(selectedRowIndexes(selectionModel) == rows);
			selectionModel.select(shiftClickRange, QItemSelectionModel::SelectCurrent | QItemSelectionModel::Rows);
			return selectedRowIndexes(selectionModel);
		};
		CHECK(selectWithShiftClick(OnShiftClick::ReplaceRows, OnShiftClick::KeepRows) == rowsOf(model, { 7, 8 }));
		CHECK(selectWithShiftClick(OnShiftClick::KeepRows, OnShiftClick::ReplaceRows) == rowsOf(model, { 1, 3, 7, 8 }));
	}
}

TEST_CASE("selectedRowIndexes: the rows selectedRows() returns", "[rowselection]")
{
	QStandardItemModel model;
	fillModel(model);
	QItemSelectionModel selectionModel{ &model };
	CHECK(selectedRowIndexes(selectionModel).empty());

	const QModelIndex parent = model.index(2, 0);
	selectionModel.select(QItemSelection{ model.index(0, 0), model.index(4, 1) }, QItemSelectionModel::Select);
	selectionModel.select(QItemSelection{ model.index(1, 0, parent), model.index(3, 1, parent) }, QItemSelectionModel::Select);
	selectionModel.select(model.index(3, 0), QItemSelectionModel::Deselect | QItemSelectionModel::Rows);

	const QModelIndexList expected = selectionModel.selectedRows();
	const Rows rows = selectedRowIndexes(selectionModel);
	CHECK(rows.size() == 7);
	CHECK(RowSet(rows.begin(), rows.end()) == RowSet(expected.begin(), expected.end()));
}
