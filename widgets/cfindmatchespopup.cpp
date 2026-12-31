#include "cfindmatchespopup.h"
#include "utils/painterutils.h"
#include "assert/advanced_assert.h"

DISABLE_COMPILER_WARNINGS
#include <QAbstractItemView>
#include <QAbstractListModel>
#include <QApplication>
#include <QCursor>
#include <QElapsedTimer>
#include <QKeyEvent>
#include <QMargins>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QScrollBar>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QVBoxLayout>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <limits>
#include <utility>

namespace {

// The display role holds the 1-based row number, which sizes the rows; the delegate paints the rest
class MatchListModel final : public QAbstractListModel
{
public:
	MatchListModel(int rowCount, QObject* parent) : QAbstractListModel{ parent }, _rowCount{ rowCount } {}

	[[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override { return parent.isValid() ? 0 : _rowCount; }

	[[nodiscard]] QVariant data(const QModelIndex& index, int role) const override
	{
		return role == Qt::DisplayRole && index.isValid() ? QVariant{ QString::number(index.row() + 1) } : QVariant{};
	}

private:
	const int _rowCount;
};

// Paints a row as its number, the match's location and an excerpt with the match in bold
class MatchRowDelegate final : public QStyledItemDelegate
{
public:
	using DescribeRow = std::function<MatchDescription (int row)>;

	MatchRowDelegate(DescribeRow describeRow, int rowCount, QObject* parent) :
		QStyledItemDelegate{ parent },
		_describeRow{ std::move(describeRow) },
		_rowCount{ rowCount }
	{}

	void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;

private:
	const DescribeRow _describeRow;
	const int _rowCount;
	mutable int _locationColumnWidth = -1; // Measured on the first paint
};

void MatchRowDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const
{
	QStyleOptionViewItem opt = option;
	initStyleOption(&opt, index);
	const QWidget* const widget = opt.widget;
	const QStyle* const style = widget ? widget->style() : QApplication::style();
	style->drawPrimitive(QStyle::PE_PanelItemViewItem, &opt, painter, widget);

	const bool selected = opt.state.testFlag(QStyle::State_Selected);
	const QColor textColor = opt.palette.color(selected ? QPalette::HighlightedText : QPalette::Text);
	const QColor dimColor = selected ? textColor : opt.palette.color(QPalette::PlaceholderText);

	const QFontMetrics metrics{ opt.font };
	QFont boldFont = opt.font;
	boldFont.setBold(true);
	const QFontMetrics boldMetrics{ boldFont };

	// Matches are in content order, so the last row has the widest line number or offset
	if (_locationColumnWidth < 0)
		_locationColumnWidth = roundedUpTextWidth(opt.font, _describeRow(_rowCount - 1).location);

	const int textMargin = style->pixelMetric(QStyle::PM_FocusFrameHMargin, nullptr, widget) + 1;
	const QRect textRect = opt.rect.adjusted(textMargin, 0, -textMargin, 0);
	const int gap = 2 * metrics.horizontalAdvance(QLatin1Char{ ' ' });
	const int numberColumnWidth = roundedUpTextWidth(opt.font, QString::number(_rowCount));
	int x = textRect.left();
	const auto remainingWidth = [&] { return std::max(textRect.right() + 1 - x, 0); };

	const auto drawText = [&](const QString& text, int width, Qt::Alignment alignment = Qt::AlignLeft) {
		painter->drawText(QRect{ x, textRect.top(), width, textRect.height() }, alignment | Qt::AlignVCenter, text);
		x += width;
	};

	const MatchDescription description = _describeRow(index.row());

	painter->save();
	painter->setFont(opt.font);
	painter->setPen(dimColor);
	drawText(QString::number(index.row() + 1), numberColumnWidth, Qt::AlignRight);
	x += gap;
	drawText(description.location, std::max(_locationColumnWidth, roundedUpTextWidth(opt.font, description.location)));
	x += gap;

	QString excerpt = description.excerpt;
	for (QChar& ch : excerpt)
	{
		if (ch.isSpace() || ch.category() == QChar::Other_Control) // Tabs and line breaks would break the row's single line
			ch = QLatin1Char{ ' ' };
	}

	const qsizetype matchStart = std::clamp<qsizetype>(description.matchStart, 0, excerpt.size());
	const QString before = excerpt.left(matchStart);
	const QString match = excerpt.mid(matchStart, description.matchLength);
	const QString after = excerpt.mid(matchStart + match.size());

	// The match keeps its place in view: the text before it is elided first
	const int matchWidth = std::min(roundedUpTextWidth(boldFont, match), remainingWidth());
	const QString shownBefore = metrics.elidedText(before, Qt::ElideLeft, remainingWidth() - matchWidth);

	painter->setPen(textColor);
	drawText(shownBefore, roundedUpTextWidth(opt.font, shownBefore));
	painter->setFont(boldFont);
	drawText(boldMetrics.elidedText(match, Qt::ElideRight, matchWidth), matchWidth);
	painter->setFont(opt.font);
	drawText(metrics.elidedText(after, Qt::ElideRight, remainingWidth()), remainingWidth());
	painter->restore();
}

// A list of uniform rows placed by arithmetic, so it keeps nothing per row: QListView keeps two ints per row, and there can be millions
class UniformRowListView final : public QAbstractItemView
{
public:
	using QAbstractItemView::QAbstractItemView;

	[[nodiscard]] QRect visualRect(const QModelIndex& index) const override;
	void scrollTo(const QModelIndex& index, ScrollHint hint = EnsureVisible) override;
	[[nodiscard]] QModelIndex indexAt(const QPoint& point) const override;
	// The digits typed in a row name the row: the default search would match the row numbers' text as prefixes, one row at a time
	void keyboardSearch(const QString& search) override;

protected:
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
	QString _typedNumber; // Digits typed within the keyboard input interval of each other
	QElapsedTimer _sinceTyped;
	int _rowHeight = 1; // The scroll bar counts rows, not pixels
};

} // namespace

CFindMatchesPopup::CFindMatchesPopup(std::shared_ptr<const MatchList> matches, int64_t currentIndex, DescribeMatch describeMatch, SelectMatch selectMatch, QWidget* parent) :
	QFrame{ parent }
{
	assert_r(matches && !matches->empty());
	assert_r(matches->size() <= static_cast<size_t>(std::numeric_limits<int>::max())); // QAbstractItemModel counts rows in int; the stored matches are capped well below

	// Not the list as the window: a scroll area drops the clicks outside it that close a popup
	setWindowFlags(Qt::Popup);
	setAttribute(Qt::WA_DeleteOnClose);
	setFrameShape(QFrame::StyledPanel);

	// The model first: the list's overrides require it
	_list = new UniformRowListView{ this };
	const auto rowCount = static_cast<int>(matches->size());
	_list->setModel(new MatchListModel{ rowCount, _list });
	_list->setItemDelegate(new MatchRowDelegate{ [matches, describe = std::move(describeMatch)](int row) { return describe((*matches)[static_cast<size_t>(row)]); }, rowCount, _list });
	_list->viewport()->setAttribute(Qt::WA_Hover); // Hover events repaint the row under the mouse
	_list->setSelectionMode(QAbstractItemView::SingleSelection);
	_list->setEditTriggers(QAbstractItemView::NoEditTriggers);
	_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	_list->installEventFilter(this);

	auto* const layout = new QVBoxLayout{ this };
	layout->setContentsMargins(4, 4, 4, 4);
	layout->addWidget(_list);

	// Before the connection below: the host already has this match selected
	if (currentIndex >= 0 && currentIndex < rowCount)
		_list->setCurrentIndex(_list->model()->index(static_cast<int>(currentIndex), 0));

	const auto selectRowMatch = [matches, select = std::move(selectMatch)](const QModelIndex& row) {
		if (row.isValid())
			select(row.row(), (*matches)[static_cast<size_t>(row.row())]);
	};
	connect(_list->selectionModel(), &QItemSelectionModel::currentRowChanged, this, selectRowMatch);
	connect(_list, &QAbstractItemView::clicked, this, selectRowMatch); // The current row too: the host may have scrolled away from its match
	connect(_list, &QAbstractItemView::doubleClicked, this, &QWidget::close);
}

void CFindMatchesPopup::popUp(const QRect& globalArea, Qt::Edge anchorEdge)
{
	const int rowHeight = _list->sizeHintForRow(0);
	// The default minimum is taller than a few rows: show() would enlarge the popup to it, past the anchor edge
	_list->setMinimumHeight(rowHeight + 2 * _list->frameWidth());

	const QMargins margins = layout()->contentsMargins();
	const int64_t fittedHeight = int64_t{ rowHeight } * _list->model()->rowCount() + 2 * _list->frameWidth() + 2 * frameWidth() + margins.top() + margins.bottom();
	QRect popupRect = globalArea;
	if (fittedHeight < popupRect.height())
	{
		if (anchorEdge == Qt::BottomEdge)
			popupRect.setTop(popupRect.bottom() + 1 - static_cast<int>(fittedHeight));
		else
			popupRect.setHeight(static_cast<int>(fittedHeight));
	}

	setGeometry(popupRect);
	show();
	_list->setFocus();
	if (_list->currentIndex().isValid())
		_list->scrollTo(_list->currentIndex(), QAbstractItemView::PositionAtCenter);
}

bool CFindMatchesPopup::eventFilter(QObject* watched, QEvent* event)
{
	if (watched != _list || event->type() != QEvent::KeyPress)
		return QFrame::eventFilter(watched, event);

	switch (static_cast<QKeyEvent*>(event)->key())
	{
	case Qt::Key_Return:
	case Qt::Key_Enter:
	case Qt::Key_Escape:
		close();
		return true;
	default:
		return QFrame::eventFilter(watched, event);
	}
}

void CFindMatchesPopup::mousePressEvent(QMouseEvent* event)
{
	// Qt would send a press that closes the popup on to the widget under it, whose content the host may have moved on closing.
	// Set for every press: Qt clears the attribute before each.
	setAttribute(Qt::WA_NoMouseReplay);
	QFrame::mousePressEvent(event);
}

QRect UniformRowListView::visualRect(const QModelIndex& index) const
{
	if (!index.isValid())
		return {};

	// A row far out of view sits just past the viewport's edge instead: its pixel offset can exceed int
	const int64_t top = int64_t{ index.row() - verticalScrollBar()->value() } * _rowHeight;
	return { 0, static_cast<int>(std::clamp<int64_t>(top, -_rowHeight, viewport()->height())), viewport()->width(), _rowHeight };
}

void UniformRowListView::scrollTo(const QModelIndex& index, ScrollHint hint)
{
	if (!index.isValid())
		return;

	const int row = index.row();
	const int firstVisible = verticalScrollBar()->value();
	const int visibleRows = visibleRowCount();
	switch (hint)
	{
	case EnsureVisible:
		if (row < firstVisible)
			verticalScrollBar()->setValue(row);
		else if (row >= firstVisible + visibleRows)
			verticalScrollBar()->setValue(row - visibleRows + 1);
		break;
	case PositionAtTop:
		verticalScrollBar()->setValue(row);
		break;
	case PositionAtBottom:
		verticalScrollBar()->setValue(row - visibleRows + 1);
		break;
	case PositionAtCenter:
		verticalScrollBar()->setValue(row - visibleRows / 2);
		break;
	}
}

QModelIndex UniformRowListView::indexAt(const QPoint& point) const
{
	if (point.y() < 0)
		return {};

	return model()->index(verticalScrollBar()->value() + point.y() / _rowHeight, 0); // Invalid past the last row
}

void UniformRowListView::keyboardSearch(const QString& search)
{
	if (_sinceTyped.isValid() && _sinceTyped.elapsed() > QApplication::keyboardInputInterval())
		_typedNumber.clear();
	_sinceTyped.start();
	_typedNumber += search;

	bool isNumber = false;
	const qlonglong number = _typedNumber.toLongLong(&isNumber);
	if (!isNumber || number < 1)
	{
		_typedNumber.clear();
		return;
	}

	setCurrentIndex(model()->index(static_cast<int>(std::min<qlonglong>(number, model()->rowCount())) - 1, 0));
}

void UniformRowListView::paintEvent(QPaintEvent* event)
{
	QStyleOptionViewItem rowOption;
	initViewItemOption(&rowOption);
	const QModelIndex current = currentIndex();
	const QModelIndex hovered = viewport()->underMouse() ? indexAt(viewport()->mapFromGlobal(QCursor::pos())) : QModelIndex{};

	QPainter painter{ viewport() };
	for (QModelIndex index = indexAt(event->rect().topLeft()); index.isValid(); index = index.siblingAtRow(index.row() + 1))
	{
		QStyleOptionViewItem option = rowOption;
		option.rect = visualRect(index);
		if (option.rect.top() > event->rect().bottom())
			break;

		option.state.setFlag(QStyle::State_Selected, selectionModel()->isSelected(index));
		option.state.setFlag(QStyle::State_MouseOver, index == hovered);
		option.state.setFlag(QStyle::State_HasFocus, index == current && hasFocus());
		itemDelegate()->paint(&painter, option, index);
	}
}

// The scroll bar counts rows: the default would scroll the viewport by that many pixels
void UniformRowListView::scrollContentsBy(int /*dx*/, int /*dy*/)
{
	viewport()->update();
}

void UniformRowListView::updateGeometries()
{
	_rowHeight = std::max(sizeHintForRow(0), 1);
	const int visibleRows = visibleRowCount();
	verticalScrollBar()->setRange(0, std::max(model()->rowCount() - visibleRows, 0));
	verticalScrollBar()->setPageStep(visibleRows);
	verticalScrollBar()->setSingleStep(1);
	QAbstractItemView::updateGeometries();
}

QModelIndex UniformRowListView::moveCursor(CursorAction cursorAction, Qt::KeyboardModifiers /*modifiers*/)
{
	// Without a current row, any move starts at the first one
	if (!currentIndex().isValid())
		return model()->index(0, 0);

	const int lastRow = model()->rowCount() - 1;
	const int row = currentIndex().row();
	switch (cursorAction)
	{
	case MoveUp:
	case MovePrevious:
		return model()->index(std::max(row - 1, 0), 0);
	case MoveDown:
	case MoveNext:
		return model()->index(std::min(row + 1, lastRow), 0);
	case MovePageUp:
		return model()->index(std::max(row - visibleRowCount(), 0), 0);
	case MovePageDown:
		return model()->index(std::min(row + visibleRowCount(), lastRow), 0);
	case MoveHome:
		return model()->index(0, 0);
	case MoveEnd:
		return model()->index(lastRow, 0);
	case MoveLeft:
	case MoveRight:
		break;
	}

	return currentIndex();
}

int UniformRowListView::horizontalOffset() const
{
	return 0;
}

// Saturated: millions of rows can pass int's pixel range
int UniformRowListView::verticalOffset() const
{
	return static_cast<int>(std::min<int64_t>(int64_t{ verticalScrollBar()->value() } * _rowHeight, std::numeric_limits<int>::max()));
}

bool UniformRowListView::isIndexHidden(const QModelIndex& /*index*/) const
{
	return false;
}

void UniformRowListView::setSelection(const QRect& rect, QItemSelectionModel::SelectionFlags command)
{
	// Single selection: the row at the rectangle's top
	if (const QModelIndex index = indexAt(rect.normalized().topLeft()); index.isValid())
		selectionModel()->select(index, command);
}

QRegion UniformRowListView::visualRegionForSelection(const QItemSelection& selection) const
{
	QRegion region;
	for (const QItemSelectionRange& range : selection)
	{
		// Only the rows in view: the rest are not drawn
		const int firstVisible = verticalScrollBar()->value();
		const int top = std::max(range.top(), firstVisible);
		const int bottom = std::min(range.bottom(), firstVisible + visibleRowCount());
		if (top <= bottom)
			region += visualRect(model()->index(top, 0)).united(visualRect(model()->index(bottom, 0)));
	}
	return region;
}

int UniformRowListView::visibleRowCount() const
{
	return std::max(viewport()->height() / _rowHeight, 1);
}
