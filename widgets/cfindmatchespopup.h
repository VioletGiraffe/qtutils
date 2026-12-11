#pragma once

#include "findresult.h"

DISABLE_COMPILER_WARNINGS
#include <QAbstractItemView>
#include <QElapsedTimer>
RESTORE_COMPILER_WARNINGS

#include <functional>
#include <memory>
#include <vector>

// A find bar's matches in a popup list, numbered from 1; a row shows the match's location and an excerpt with the match in bold.
//   A row's match is selected in the host when the row becomes current or is clicked; the list stays open for browsing.
//   Enter and double-click also close the list; Esc and a click outside it close it. Typing a number jumps to that row.
//   Rows are uniform and placed by arithmetic, so the view keeps nothing per row: QListView keeps two ints per row, and there can be millions.
//   Deletes itself once closed.
class CFindMatchesPopup final : public QAbstractItemView
{
public:
	using DescribeMatch = std::function<MatchDescription (MatchRange match)>;
	using SelectMatch = std::function<void (int64_t index, MatchRange match)>;

	// Requires at least one match. currentIndex: the row to start on, which is not selected in the host again; -1 for none.
	CFindMatchesPopup(std::shared_ptr<const std::vector<MatchRange>> matches, int64_t currentIndex, DescribeMatch describeMatch, SelectMatch selectMatch, QWidget* parent);

	// Shows the list in 'globalArea' against its 'anchorEdge', Qt::TopEdge or Qt::BottomEdge, as tall as the rows need up to the area's height
	void popUp(const QRect& globalArea, Qt::Edge anchorEdge);

	[[nodiscard]] QRect visualRect(const QModelIndex& index) const override;
	void scrollTo(const QModelIndex& index, ScrollHint hint = EnsureVisible) override;
	[[nodiscard]] QModelIndex indexAt(const QPoint& point) const override;
	// The digits typed in a row name the row: the default search would match the row numbers' text as prefixes, one row at a time
	void keyboardSearch(const QString& search) override;

protected:
	void keyPressEvent(QKeyEvent* event) override;
	void paintEvent(QPaintEvent* event) override;
	void scrollContentsBy(int dx, int dy) override;
	void updateGeometries() override;

	QModelIndex moveCursor(CursorAction cursorAction, Qt::KeyboardModifiers modifiers) override;
	[[nodiscard]] int horizontalOffset() const override;
	[[nodiscard]] int verticalOffset() const override;
	[[nodiscard]] bool isIndexHidden(const QModelIndex& index) const override;
	void setSelection(const QRect& rect, QItemSelectionModel::SelectionFlags command) override;
	[[nodiscard]] QRegion visualRegionForSelection(const QItemSelection& selection) const override;

private:
	// Rows that fit the viewport whole; at least one
	[[nodiscard]] int visibleRowCount() const;

private:
	const std::shared_ptr<const std::vector<MatchRange>> _matches; // Shared with the search that counted them, not copied: there can be millions
	const DescribeMatch _describeMatch;
	const SelectMatch _selectMatch;
	QString _typedNumber; // Digits typed within the keyboard input interval of each other
	QElapsedTimer _sinceTyped;
	int _rowHeight = 1; // The scroll bar counts rows, not pixels
};
