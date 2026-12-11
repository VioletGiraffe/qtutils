#include "cfindmatchespopup.h"
#include "utils/painterutils.h"
#include "assert/advanced_assert.h"

DISABLE_COMPILER_WARNINGS
#include <QAbstractListModel>
#include <QApplication>
#include <QCursor>
#include <QKeyEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QScrollBar>
#include <QStyle>
#include <QStyledItemDelegate>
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

} // namespace

CFindMatchesPopup::CFindMatchesPopup(std::shared_ptr<const std::vector<MatchRange>> matches, int64_t currentIndex, DescribeMatch describeMatch, SelectMatch selectMatch, QWidget* parent) :
	QAbstractItemView{ parent },
	_matches{ std::move(matches) },
	_describeMatch{ std::move(describeMatch) },
	_selectMatch{ std::move(selectMatch) }
{
	assert_r(_matches && !_matches->empty());
	assert_r(_matches->size() <= static_cast<size_t>(std::numeric_limits<int>::max())); // QAbstractItemModel counts rows in int; the stored matches are capped well below

	// The overrides require the model: setWindowFlags lays the rows out when a style sheet applies
	const auto rowCount = static_cast<int>(_matches->size());
	setModel(new MatchListModel{ rowCount, this });
	setItemDelegate(new MatchRowDelegate{ [this](int row) { return _describeMatch((*_matches)[static_cast<size_t>(row)]); }, rowCount, this });

	setWindowFlags(Qt::Popup);
	setAttribute(Qt::WA_DeleteOnClose);
	viewport()->setAttribute(Qt::WA_Hover); // Hover events repaint the row under the mouse
	setSelectionMode(QAbstractItemView::SingleSelection);
	setEditTriggers(QAbstractItemView::NoEditTriggers);
	setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

	_rowHeight = std::max(sizeHintForRow(0), 1);

	// Before the connection below: the host already has this match selected
	if (currentIndex >= 0 && currentIndex < rowCount)
		setCurrentIndex(model()->index(static_cast<int>(currentIndex), 0));

	const auto selectRowMatch = [this](const QModelIndex& row) {
		if (row.isValid())
			_selectMatch(row.row(), (*_matches)[static_cast<size_t>(row.row())]);
	};
	connect(selectionModel(), &QItemSelectionModel::currentRowChanged, this, selectRowMatch);
	connect(this, &QAbstractItemView::clicked, this, selectRowMatch); // The current row too: the host may have scrolled away from its match
	connect(this, &QAbstractItemView::doubleClicked, this, &QWidget::close);
}

void CFindMatchesPopup::popUp(const QRect& globalArea, Qt::Edge anchorEdge)
{
	const int64_t rowsHeight = int64_t{ _rowHeight } * model()->rowCount() + 2 * frameWidth();
	QRect popupRect = globalArea;
	if (rowsHeight < popupRect.height())
	{
		if (anchorEdge == Qt::BottomEdge)
			popupRect.setTop(popupRect.bottom() + 1 - static_cast<int>(rowsHeight));
		else
			popupRect.setHeight(static_cast<int>(rowsHeight));
	}

	setGeometry(popupRect);
	show();
	if (currentIndex().isValid())
		scrollTo(currentIndex(), QAbstractItemView::PositionAtCenter);
}

void CFindMatchesPopup::keyPressEvent(QKeyEvent* event)
{
	switch (event->key())
	{
	case Qt::Key_Return:
	case Qt::Key_Enter:
	case Qt::Key_Escape:
		close();
		return;
	default:
		QAbstractItemView::keyPressEvent(event);
	}
}

QRect CFindMatchesPopup::visualRect(const QModelIndex& index) const
{
	if (!index.isValid())
		return {};

	// A row far out of view sits just past the viewport's edge instead: its pixel offset can exceed int
	const int64_t top = int64_t{ index.row() - verticalScrollBar()->value() } * _rowHeight;
	return { 0, static_cast<int>(std::clamp<int64_t>(top, -_rowHeight, viewport()->height())), viewport()->width(), _rowHeight };
}

void CFindMatchesPopup::scrollTo(const QModelIndex& index, ScrollHint hint)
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

QModelIndex CFindMatchesPopup::indexAt(const QPoint& point) const
{
	if (point.y() < 0)
		return {};

	return model()->index(verticalScrollBar()->value() + point.y() / _rowHeight, 0); // Invalid past the last row
}

void CFindMatchesPopup::keyboardSearch(const QString& search)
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

void CFindMatchesPopup::paintEvent(QPaintEvent* event)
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
void CFindMatchesPopup::scrollContentsBy(int /*dx*/, int /*dy*/)
{
	viewport()->update();
}

void CFindMatchesPopup::updateGeometries()
{
	_rowHeight = std::max(sizeHintForRow(0), 1);
	const int visibleRows = visibleRowCount();
	verticalScrollBar()->setRange(0, std::max(model()->rowCount() - visibleRows, 0));
	verticalScrollBar()->setPageStep(visibleRows);
	verticalScrollBar()->setSingleStep(1);
	QAbstractItemView::updateGeometries();
}

QModelIndex CFindMatchesPopup::moveCursor(CursorAction cursorAction, Qt::KeyboardModifiers /*modifiers*/)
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

int CFindMatchesPopup::horizontalOffset() const
{
	return 0;
}

// Saturated: millions of rows can pass int's pixel range
int CFindMatchesPopup::verticalOffset() const
{
	return static_cast<int>(std::min<int64_t>(int64_t{ verticalScrollBar()->value() } * _rowHeight, std::numeric_limits<int>::max()));
}

bool CFindMatchesPopup::isIndexHidden(const QModelIndex& /*index*/) const
{
	return false;
}

void CFindMatchesPopup::setSelection(const QRect& rect, QItemSelectionModel::SelectionFlags command)
{
	// Single selection: the row at the rectangle's top
	if (const QModelIndex index = indexAt(rect.normalized().topLeft()); index.isValid())
		selectionModel()->select(index, command);
}

QRegion CFindMatchesPopup::visualRegionForSelection(const QItemSelection& selection) const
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

int CFindMatchesPopup::visibleRowCount() const
{
	return std::max(viewport()->height() / _rowHeight, 1);
}
