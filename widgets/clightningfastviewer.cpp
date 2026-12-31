#include "clightningfastviewer.h"
#include "searchmatchstyle.h"
#include "assert/advanced_assert.h"

DISABLE_COMPILER_WARNINGS
#include <QApplication>
#include <QByteArrayView>
#include <QClipboard>
#include <QEvent>
#include <QFontDatabase>
#include <QFontInfo>
#include <QFontMetrics>
#include <QFontMetricsF>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPalette>
#include <QRegularExpression>
#include <QScrollBar>
#include <QStringView>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <iterator>
#include <limits>
#include <memory>
#include <tuple>
#include <type_traits>

using GlyphSubstitution::isPrintableAscii;

static constexpr char hexChars[] = "0123456789ABCDEF";
static constexpr int autoScrollIntervalMs = 50;
// Characters between the column checkpoints of a line
static constexpr qsizetype columnCheckpointInterval = 4096;

namespace Layout {
	static constexpr int OFFSET_SUFFIX_CHARS = 1; // ":"
	static constexpr int HEX_CHARS_PER_BYTE = 3; // "XX "
	static constexpr int HEX_BYTES_PER_GROUP = 8;
	static constexpr int HEX_MIDDLE_EXTRA_SPACE = 1; // Extra space after each group
	static constexpr int HEX_GROUP_CHARS = HEX_BYTES_PER_GROUP * HEX_CHARS_PER_BYTE + HEX_MIDDLE_EXTRA_SPACE;
	static constexpr int HEX_ASCII_SEPARATOR_CHARS = 2; // The separator is technically " | ",
	// but we get the space on the left by default due to it being included with every byte via HEX_CHARS_PER_BYTE
	static constexpr int LABEL_LEFT_PADDING_PIXELS = 2;  // Between the column's left edge and a line label
	static constexpr int LABEL_RIGHT_PADDING_PIXELS = 2; // Between a line label and the column's right edge
	static constexpr int CONTENT_LEFT_MARGIN_PIXELS = 4; // Between the line label column and the content
	static constexpr int TEXT_HORIZONTAL_MARGIN_CHARS = 2;
	// Below this, QPalette::AlternateBase is too close to Base to read as a band
	static constexpr int MIN_BAND_LIGHTNESS_DELTA = 10;
	// Band on a dark surface: an absolute lift plus a share of the surface's own lightness, so the darkest themes get the smallest one
	static constexpr int BAND_LIGHTNESS_LIFT = 20;
	static constexpr int BAND_LIGHTNESS_LIFT_PERCENT = 80;
	// Band on a light surface: a share off every channel, which leaves hue and saturation untouched
	static constexpr int BAND_SHADE_PERCENT = 12;

	// Line width used when word wrap is off: never reached, and constant, so resizing cannot invalidate the index.
	static constexpr qsizetype NO_WRAP_COLUMNS = std::numeric_limits<qsizetype>::max();
}

namespace {

struct LabelColors
{
	QColor band;
	QColor text;
};

// A shade is a share of each channel; a lift cannot be, since a near-black surface has almost nothing to scale.
QColor bandColorFor(const QColor& surface)
{
	int h, s, l, a;
	surface.getHsl(&h, &s, &l, &a);

	if (l >= 128)
	{
		const float shade = (100 - Layout::BAND_SHADE_PERCENT) / 100.0f;
		return QColor::fromRgbF(surface.redF() * shade, surface.greenF() * shade, surface.blueF() * shade, surface.alphaF());
	}

	// Below mid-lightness HSL saturation tracks the chroma-to-lightness ratio, so raising l alone preserves the surface's tint.
	// l < 128 here, so the lift cannot overshoot 255.
	return QColor::fromHsl(h, s, l + Layout::BAND_LIGHTNESS_LIFT + l * Layout::BAND_LIGHTNESS_LIFT_PERCENT / 100, a).toRgb();
}

// The theme's alternate surface where the style sets one apart from Base, otherwise a shade derived from Base
LabelColors labelColors(const QPalette& palette)
{
	const QColor base = palette.color(QPalette::Base);
	const QColor alternate = palette.color(QPalette::AlternateBase);

	const QColor band = qAbs(alternate.lightness() - base.lightness()) >= Layout::MIN_BAND_LIGHTNESS_DELTA
		? alternate
		: bandColorFor(base);

	// Qt derives PlaceholderText from Text at 50% alpha where a palette leaves it unset, so any palette yields dim text here
	return { .band = band, .text = palette.color(QPalette::PlaceholderText) };
}

// Never fewer than one, so an empty count still reserves a digit
int decimalDigits(qsizetype value)
{
	int digits = 1;
	for (; value >= 10; value /= 10)
		++digits;

	return digits;
}

int lineLabelColumnWidth(int digits, int charWidth)
{
	return Layout::LABEL_LEFT_PADDING_PIXELS + digits * charWidth + Layout::LABEL_RIGHT_PADDING_PIXELS;
}

} // namespace

// True for characters that must be painted as a stand-in: no glyph, or a glyph that shows nothing.
static bool isSubstituted(QChar ch)
{
	const char16_t code = ch.unicode();
	if (code < 0x20 || code == 0x7F || (code >= 0x80 && code <= 0x9F))
		return true;
	if (code == 0xA0 || code == 0xAD) // No-break space and soft hyphen: nominally printable, invisible in practice
		return true;

	const auto category = ch.category();
	return category == QChar::Other_Format || category == QChar::Separator_Line || category == QChar::Separator_Paragraph;
}

static QFont scaledToCapitalHeight(QFont font, const QFont& reference)
{
	const int referenceHeight = QFontMetrics{ reference }.boundingRect(QChar{ 'M' }).height();
	const int fontHeight = QFontMetrics{ font }.boundingRect(QChar{ 'M' }).height();
	if (fontHeight <= 0)
		return font;

	const qreal ratio = qreal(referenceHeight) / qreal(fontHeight);
	// A font sized in pixels reports no point size
	if (font.pointSizeF() > 0)
		font.setPointSizeF(font.pointSizeF() * ratio);
	else
		font.setPixelSize(qRound(font.pixelSize() * ratio));
	return font;
}

QFont CLightningFastViewerWidget::preferredFixedFont(const QFont& reference)
{
	// The system fixed font is a poor default for a data view - Courier New on Windows, covering neither the stand-in glyphs nor much else.
#if defined _WIN32
	static const char* const preferredFamilies[] = { "Cascadia Mono", "Consolas" };
#elif defined __APPLE__
	static const char* const preferredFamilies[] = { "SF Mono", "Menlo", "Monaco" };
#else
	static const char* const preferredFamilies[] = { "DejaVu Sans Mono", "Noto Sans Mono", "Liberation Mono" };
#endif

	for (const char* const family : preferredFamilies)
	{
		const QString familyName = QString::fromLatin1(family);
		const QFont candidate{ familyName };
		const QFontInfo info{ candidate };

		// QFont substitutes silently for a family that is not installed, and QFontInfo reports what was actually resolved
		if (info.family().compare(familyName, Qt::CaseInsensitive) == 0 && info.fixedPitch())
			return scaledToCapitalHeight(candidate.resolve(reference), reference);
	}

	return scaledToCapitalHeight(QFontDatabase::systemFont(QFontDatabase::FixedFont), reference);
}

CLightningFastViewerWidget::CLightningFastViewerWidget(QWidget* parent)
	: QAbstractScrollArea(parent), _fontMetrics(font())
{
	setFont(preferredFixedFont(font()));
	updateFontMetrics(); // Not redundant with the FontChange handler: setFont skips the event when the font already equals the new one

	setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
	setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
	setFocusPolicy(Qt::StrongFocus);
	setMouseTracking(true);
	viewport()->setMouseTracking(true);

	_scrollBarMarks = new CScrollBarMarks{ *verticalScrollBar(), [this](int64_t offset) { return static_cast<double>(lineOfOffset(offset)) / qMax<qsizetype>(totalLines(), 1); }, SearchMatchStyle::scrollBarMarks };
}

void CLightningFastViewerWidget::setData(const QByteArray& bytes)
{
	_mode = Mode::Hex;
	_data = bytes;
	_text.clear();
	_logicalLineCount = 0;

	contentChanged();
}

void CLightningFastViewerWidget::setText(const QString& text)
{
	_mode = Mode::Text;
	_text = text;
	_data.clear();

	// The largest number the labels will show. Counted here rather than while indexing: the index is built to a wrap width the label column takes its share of.
	// Counted as char16_t, not QChar: std::count only takes its vectorized path over integral elements.
	const char16_t* const chars = reinterpret_cast<const char16_t*>(_text.constData());
	_logicalLineCount = std::count(chars, chars + _text.size(), u'\n') + (_text.isEmpty() || _text.endsWith(u'\n') ? 0 : 1);

	contentChanged();
}

void CLightningFastViewerWidget::setWordWrap(bool enabled)
{
	if (_wordWrap == enabled)
		return;

	_wordWrap = enabled;
	rebuildLineIndexIfNeeded();
	updateLayoutAndScrollBars();
	viewport()->update();
}

void CLightningFastViewerWidget::setTabWidth(int columns)
{
	const int tabWidth = qMax(1, columns);
	if (_tabWidth == tabWidth)
		return;

	_tabWidth = tabWidth;
	_wrappedForMaxColumns = -1;
	rebuildLineIndexIfNeeded();
	updateLayoutAndScrollBars();
	viewport()->update();
}

void CLightningFastViewerWidget::contentChanged()
{
	endDrag(); // The selection a drag was building goes away with the content

	// Keyboard navigation never sets a region, so copying has to find a usable one from the start
	_selection = Selection{ .region = (_mode == Mode::Hex) ? Region::Hex : Region::Ascii };
	_hexSearchText.clear();
	_foldedData.clear();
	_matchCounting.reset();
	_currentMatch.reset();
	_scrollBarMarks->setMarks(nullptr, std::nullopt);
	_lineOffsets.clear();
	_logicalLineNumbers.clear();
	_columnCheckpoints.clear();
	_maxLineColumns = 0;
	_wrappedForMaxColumns = -1;

	verticalScrollBar()->setValue(0);
	horizontalScrollBar()->setValue(0);

	rebuildLineIndexIfNeeded();
	updateLayoutAndScrollBars();
	viewport()->update();
}

void CLightningFastViewerWidget::paintEvent(QPaintEvent*)
{
	QPainter painter(viewport());
	painter.setFont(_paintFont);

	const qsizetype firstLine = verticalScrollBar()->value();
	const qsizetype lastLine = qMin(firstLine + visibleLines() + 2, totalLines());

	const std::optional<MatchRange> match = markedMatch();
	_scrollBarMarks->setMarks(_highlightCountedMatches ? countedMatches() : nullptr, match);

	const qsizetype matchLine = match ? lineOfOffset(match->start) : -1;
	if (matchLine >= firstLine && matchLine < lastLine)
		painter.fillRect(0, static_cast<int>(matchLine - firstLine) * _lineHeight, viewport()->width(), _lineHeight, SearchMatchStyle::currentLineBand(palette().color(QPalette::Base)));

	int y = 0;
	if (_mode == Mode::Hex)
	{
		const HexColors colors = hexColors(palette());
		for (qsizetype line = firstLine; line < lastLine; ++line, y += _lineHeight)
			drawHexLine(painter, colors, line * _bytesPerLine, y);
	}
	else
	{
		const TextColors colors = textColors(palette());
		for (qsizetype line = firstLine; line < lastLine; ++line, y += _lineHeight)
			drawTextLine(painter, colors, line, y);
	}

	if (match && match->length > 0)
		drawCurrentMatchFrame(painter, *match, firstLine, lastLine);

	drawLineLabelColumn(painter, firstLine, lastLine);
}

void CLightningFastViewerWidget::drawCurrentMatchFrame(QPainter& painter, MatchRange match, qsizetype firstLine, qsizetype lastLine)
{
	const qsizetype matchEnd = match.start + match.length;
	const int originX = contentOriginX();
	const auto frameCells = [&](qsizetype line, int fromX, int toX) {
		SearchMatchStyle::drawCurrentFrame(painter, QRect{ originX + fromX, static_cast<int>(line - firstLine) * _lineHeight, toX - fromX, _lineHeight });
	};

	const qsizetype lastMatchLine = qMin(lineOfOffset(matchEnd - 1), lastLine - 1);
	for (qsizetype line = qMax(lineOfOffset(match.start), firstLine); line <= lastMatchLine; ++line)
	{
		if (_mode == Mode::Hex)
		{
			const qsizetype lineStart = line * _bytesPerLine;
			const qsizetype firstByte = qMax<qsizetype>(match.start - lineStart, 0);
			const qsizetype lastByte = qMin(matchEnd - lineStart, _bytesPerLine) - 1;
			frameCells(line, hexColumnX(firstByte), hexColumnX(lastByte) + 2 * _charWidth);
			frameCells(line, _asciiStart + static_cast<int>(firstByte) * _charWidth, _asciiStart + static_cast<int>(lastByte + 1) * _charWidth);
		}
		else
		{
			const auto [fromColumn, toColumn] = matchColumnsInLine(line, match);
			frameCells(line, static_cast<int>(fromColumn) * _charWidth, static_cast<int>(toColumn) * _charWidth);
		}
	}
}

void CLightningFastViewerWidget::drawLineLabelColumn(QPainter& painter, qsizetype firstLine, qsizetype lastLine)
{
	const LabelColors colors = labelColors(palette());
	painter.fillRect(0, 0, _lineLabelColumnWidth, viewport()->height(), colors.band);
	painter.setPen(colors.text);

	const int labelRight = _lineLabelColumnWidth - Layout::LABEL_RIGHT_PADDING_PIXELS;

	int y = 0;
	for (qsizetype line = firstLine; line < lastLine; ++line, y += _lineHeight)
	{
		QString label;
		if (_mode == Mode::Hex)
			label = QString::number(line * _bytesPerLine) + QChar(':');
		else if (line == 0 || _logicalLineNumbers[line] != _logicalLineNumbers[line - 1])
			label = QString::number(_logicalLineNumbers[line]);
		else
			continue; // A wrapped continuation carries no number of its own

		// Right-aligned, and the font is fixed pitch, so the character count places the left edge
		painter.drawText(labelRight - static_cast<int>(label.size()) * _charWidth, y + _fontMetrics.ascent(), label);
	}
}

void CLightningFastViewerWidget::resizeEvent(QResizeEvent* event)
{
	QAbstractScrollArea::resizeEvent(event);
	_geometrySettled = true;
	rebuildLineIndexIfNeeded();
	updateLayoutAndScrollBars();
}

bool CLightningFastViewerWidget::event(QEvent* event)
{
	switch (event->type())
	{
	case QEvent::FontChange:
	{
		updateFontMetrics();
		rebuildLineIndexIfNeeded();
		updateLayoutAndScrollBars();
		viewport()->update();
		break;
	}
	case QEvent::Show:
	{
		assert_r(QFontInfo{ font() }.fixedPitch());
		break;
	}
	default:
		break;
	}

	return QAbstractScrollArea::event(event);
}

void CLightningFastViewerWidget::mousePressEvent(QMouseEvent* event)
{
	if (event->button() == Qt::LeftButton)
	{
		const Region region = (_mode == Mode::Hex) ? selectionRegionAtPos(event->pos()) : Region::Ascii;
		const qsizetype offset = (_mode == Mode::Hex) ? hexPosToOffset(event->pos(), region) : textPosToOffset(event->pos());
		if (offset >= 0)
		{
			// A click selects the cell, and anchors the drag that may follow
			_selection.selectRange(offset, 1, region);
			_dragPos = event->pos();
			_dragging = true;
			viewport()->update();
		}
	}
}

void CLightningFastViewerWidget::mouseMoveEvent(QMouseEvent* event)
{
	updateCursorShape(event->pos());

	if (!_dragging)
		return;

	if (!(event->buttons() & Qt::LeftButton)) // The grab can end without a release event, e.g. when a modal dialog opens over the drag
	{
		endDrag();
		return;
	}

	_dragPos = event->pos();
	extendSelectionToDragPos();

	// A stationary pointer produces no further move events, so scrolling past an edge has to come from a timer
	if (viewport()->rect().contains(_dragPos))
		stopAutoScroll();
	else if (_autoScrollTimer == 0)
		_autoScrollTimer = startTimer(autoScrollIntervalMs);
}

void CLightningFastViewerWidget::mouseReleaseEvent(QMouseEvent* event)
{
	if (event->button() == Qt::LeftButton)
		endDrag();
}

void CLightningFastViewerWidget::contextMenuEvent(QContextMenuEvent* event)
{
	const std::unique_ptr<QMenu> menu{ createStandardContextMenu() };
	menu->exec(event->globalPos());
}

QMenu* CLightningFastViewerWidget::createStandardContextMenu()
{
	auto* menu = new QMenu(this);

	const auto addCopyAction = [&](const QString& text, Region format) {
		menu->addAction(text, this, [this, format] { copySelection(format); })->setEnabled(_selection.hasSelection());
	};

	// Both columns show the same bytes, so either rendering is worth offering whichever one the selection was made in
	if (_mode == Mode::Hex)
	{
		addCopyAction(tr("Copy as Hex"), Region::Hex);
		addCopyAction(tr("Copy as Text"), Region::Ascii);
	}
	else
		addCopyAction(tr("Copy"), Region::Ascii);

	menu->addSeparator();
	menu->addAction(tr("Select All"), this, [this] { selectAll(); });
	return menu;
}

void CLightningFastViewerWidget::timerEvent(QTimerEvent* event)
{
	if (event->timerId() != _autoScrollTimer)
	{
		QAbstractScrollArea::timerEvent(event);
		return;
	}

	// A stationary pointer sends no move event, so a grab lost without a release would scroll on unchecked
	if (!(QApplication::mouseButtons() & Qt::LeftButton))
	{
		endDrag();
		return;
	}

	autoScroll();
	extendSelectionToDragPos();
}

void CLightningFastViewerWidget::extendSelectionToDragPos()
{
	// The hit test needs a position inside the viewport: clamping is what makes a drag past an edge reach the row or column at that edge
	const QRect rect = viewport()->rect();
	const QPoint pos{ qBound(rect.left(), _dragPos.x(), rect.right()), qBound(rect.top(), _dragPos.y(), rect.bottom()) };

	const qsizetype offset = (_mode == Mode::Hex) ? hexPosToOffset(pos, _selection.region) : textPosToOffset(pos);
	if (offset < 0 || offset == _selection.cursor)
		return;

	_selection.extendTo(offset);
	viewport()->update();
}

// Cells to scroll per tick: none while pos is within [min, max], one just outside it, more the further out, never more than a page
static int autoScrollCells(int pos, int min, int max, int cellSize, int cellsPerPage)
{
	if (pos < min)
		return -qMin(1 + (min - pos) / cellSize, cellsPerPage);
	if (pos > max)
		return qMin(1 + (pos - max) / cellSize, cellsPerPage);

	return 0;
}

void CLightningFastViewerWidget::autoScroll()
{
	const QRect rect = viewport()->rect();

	verticalScrollBar()->setValue(verticalScrollBar()->value()
		+ autoScrollCells(_dragPos.y(), rect.top(), rect.bottom(), _lineHeight, visibleLines()));
	horizontalScrollBar()->setValue(horizontalScrollBar()->value()
		+ autoScrollCells(_dragPos.x(), rect.left(), rect.right(), _charWidth, rect.width() / _charWidth) * _charWidth);
}

void CLightningFastViewerWidget::stopAutoScroll()
{
	if (_autoScrollTimer == 0)
		return;

	killTimer(_autoScrollTimer);
	_autoScrollTimer = 0;
}

void CLightningFastViewerWidget::endDrag()
{
	_dragging = false;
	stopAutoScroll();
}

void CLightningFastViewerWidget::mouseDoubleClickEvent(QMouseEvent* event)
{
	if (event->button() == Qt::LeftButton)
	{
		if (_mode == Mode::Hex)
		{
			const Region region = selectionRegionAtPos(event->pos());
			const qsizetype offset = hexPosToOffset(event->pos(), region);
			if (offset >= 0 && offset < _data.size())
			{
				const qsizetype lineStart = (offset / _bytesPerLine) * _bytesPerLine;
				_selection.selectRange(lineStart, qMin(_bytesPerLine, _data.size() - lineStart), region);
				_dragPos = event->pos();
				_dragging = true;
				viewport()->update();
			}
		}
		else
		{
			const qsizetype offset = textPosToOffset(event->pos());
			if (offset >= 0 && offset < _text.size())
			{
				const QChar* const chars = _text.constData(); // QString::operator[] is the detaching overload here

				qsizetype start = offset;
				qsizetype end = offset + 1;

				while (start > 0 && chars[start - 1].isLetterOrNumber())
					--start;
				while (end < _text.size() && chars[end].isLetterOrNumber())
					++end;

				_selection.selectRange(start, end - start, Region::Ascii);
				_dragPos = event->pos();
				_dragging = true;
				viewport()->update();
			}
		}
	}
}

void CLightningFastViewerWidget::keyPressEvent(QKeyEvent* event)
{
	bool shiftPressed = event->modifiers() & Qt::ShiftModifier;
	bool ctrlPressed = event->modifiers() & Qt::ControlModifier;

	if (ctrlPressed && event->key() == Qt::Key_C)
	{
		copySelection(_selection.region);
		return;
	}

	if (ctrlPressed && event->key() == Qt::Key_A)
	{
		selectAll();
		return;
	}

	const qsizetype maxOffset = (_mode == Mode::Hex) ? _data.size() - 1 : _text.size() - 1;
	if (maxOffset < 0) // Empty content
	{
		QAbstractScrollArea::keyPressEvent(event);
		return;
	}

	const qsizetype cursorPos = _selection.hasCursor() ? _selection.cursor : 0;
	qsizetype newPos = cursorPos;
	qsizetype stickyColumn = -1; // Only a vertical move sets this, carrying the cursor's column to the line it lands on

	// Vertical movement follows the display column: a tab or a wide character makes it differ from the offset within the line
	const auto verticalMove = [&](qsizetype lineDelta) {
		if (_mode == Mode::Hex)
			return qBound(qsizetype(0), cursorPos + lineDelta * _bytesPerLine, maxOffset);

		stickyColumn = _selection.desiredColumn;
		return offsetLinesAway(cursorPos, lineDelta, stickyColumn);
	};

	switch (event->key())
	{
	case Qt::Key_Left:
		newPos = qMax(qsizetype(0), cursorPos - 1);
		break;
	case Qt::Key_Right:
		newPos = qMin(maxOffset, cursorPos + 1);
		break;
	case Qt::Key_Up:
		newPos = verticalMove(-1);
		break;
	case Qt::Key_Down:
		newPos = verticalMove(1);
		break;
	case Qt::Key_PageUp:
		newPos = verticalMove(-visibleLines());
		break;
	case Qt::Key_PageDown:
		newPos = verticalMove(visibleLines());
		break;
	case Qt::Key_Home:
		if (ctrlPressed)
		{
			newPos = 0;
		}
		else if (_mode == Mode::Hex)
		{
			newPos = (cursorPos / _bytesPerLine) * _bytesPerLine;
		}
		else
		{
			// Find start of current line
			const qsizetype currentLine = findLineContainingOffset(cursorPos);
			if (currentLine >= 0)
			{
				newPos = _lineOffsets[currentLine];
			}
		}
		break;
	case Qt::Key_End:
		if (ctrlPressed)
		{
			newPos = maxOffset;
		}
		else if (_mode == Mode::Hex)
		{
			qsizetype lineStart = (cursorPos / _bytesPerLine) * _bytesPerLine;
			newPos = qMin(maxOffset, lineStart + _bytesPerLine - 1);
		}
		else
		{
			// Find end of current line
			const qsizetype currentLine = findLineContainingOffset(cursorPos);
			if (currentLine >= 0)
			{
				newPos = qMin(maxOffset, _lineOffsets[currentLine + 1] - 1);
			}
		}
		break;
	default:
		QAbstractScrollArea::keyPressEvent(event);
		return;
	}

	if (newPos != cursorPos)
	{
		if (shiftPressed)
			_selection.extendTo(newPos, stickyColumn);
		else
			_selection.placeCursor(newPos, stickyColumn);

		ensureVisible(newPos);
		viewport()->update();
	}
}

qsizetype CLightningFastViewerWidget::totalLines() const
{
	if (_mode == Mode::Hex)
	{
		if (_data.isEmpty())
			return 0;
		return (_data.size() + _bytesPerLine - 1) / _bytesPerLine;
	}
	else
	{
		return _lineOffsets.empty() ? 0 : static_cast<qsizetype>(_lineOffsets.size()) - 1; // The last entry is the end sentinel
	}
}

int CLightningFastViewerWidget::visibleLines() const
{
	return viewport()->height() / _lineHeight;
}

void CLightningFastViewerWidget::calculateHexLayout()
{
	// Sized for the last byte's offset rather than the last line's: _bytesPerLine is derived from this count
	_nDigits = decimalDigits(_data.size() - 1);
	_lineLabelColumnWidth = lineLabelColumnWidth(_nDigits + Layout::OFFSET_SUFFIX_CHARS, _charWidth);

	const int availableWidth = visibleContentWidth();
	// The minimum stands even when it overflows the viewport: the horizontal scroll bar covers the excess
	int optimalBytesPerLine = 4;
	LineLayout optimalLayout = calculateHexLineLayout(optimalBytesPerLine);

	for (int candidate = 4; candidate <= 128; candidate += 4)
	{
		const auto layout = calculateHexLineLayout(candidate);
		if (layout.totalWidth >= availableWidth)
			break;

		optimalBytesPerLine = candidate;
		optimalLayout = layout;
	}

	_bytesPerLine = optimalBytesPerLine;
	_asciiStart = optimalLayout.asciiStart;
}

CLightningFastViewerWidget::LineLayout CLightningFastViewerWidget::calculateHexLineLayout(int bytesPerLine) const
{
	const int hexWidth = (bytesPerLine * Layout::HEX_CHARS_PER_BYTE + Layout::HEX_MIDDLE_EXTRA_SPACE * ((bytesPerLine - 1) / Layout::HEX_BYTES_PER_GROUP)) * _charWidth;

	LineLayout layout;
	layout.asciiStart = hexWidth + Layout::HEX_ASCII_SEPARATOR_CHARS * _charWidth;
	layout.totalWidth = layout.asciiStart + bytesPerLine * _charWidth;

	return layout;
}

const QColor& CLightningFastViewerWidget::HexColors::forByte(uint8_t byte) const
{
	if (byte == 0x00)
		return null;
	if (byte == 0xFF)
		return filler;
	if (byte == 0x20 || (byte >= 0x09 && byte <= 0x0D))
		return whitespace;
	if (byte < 0x20 || byte == 0x7F)
		return control;
	if (byte >= 0x80)
		return nonAscii;

	return printable;
}

CLightningFastViewerWidget::HexColors CLightningFastViewerWidget::hexColors(const QPalette& palette)
{
	const bool darkBackground = palette.color(QPalette::Base).lightness() < 128;

	return {
		.null = palette.color(QPalette::PlaceholderText),
		.whitespace = darkBackground ? QColor(0x7F, 0xD0, 0x7F) : QColor(0x18, 0x78, 0x18),
		.printable = palette.color(QPalette::Text),
		.control = darkBackground ? QColor(0x6F, 0xD0, 0xD0) : QColor(0x10, 0x68, 0x68),
		.nonAscii = darkBackground ? QColor(0xD8, 0xB0, 0x60) : QColor(0x8A, 0x5A, 0x00),
		.filler = darkBackground ? QColor(0xD0, 0x80, 0xC0) : QColor(0x9A, 0x0F, 0x7A),
		.separator = palette.color(QPalette::PlaceholderText),
		.highlights = highlightColors(palette)
	};
}

int CLightningFastViewerWidget::hexColumnX(qsizetype byteInLine) const
{
	return static_cast<int>(byteInLine * Layout::HEX_CHARS_PER_BYTE + byteInLine / Layout::HEX_BYTES_PER_GROUP) * _charWidth;
}

void CLightningFastViewerWidget::drawHexLine(QPainter& painter, const HexColors& colors, qsizetype offset, int y)
{
	if (offset >= _data.size())
		return;

	const int originX = contentOriginX();
	const int baseline = y + _fontMetrics.ascent();

	const qsizetype lineBytes = qMin(static_cast<qsizetype>(_bytesPerLine), _data.size() - offset);
	const char* const dataPtr = _data.constData(); // QByteArray::operator[] is the detaching overload here

	painter.setPen(colors.separator);
	painter.drawText(originX + _asciiStart - _charWidth * Layout::HEX_ASCII_SEPARATOR_CHARS, baseline, QStringLiteral("|"));

	// Both columns paint in runs of one colour, so a stretch of same-class bytes costs one drawText rather than one per byte.
	int runX = 0;
	QColor runColor;
	Highlight runHighlight = Highlight::None;

	_paintScratch.resize(0);

	const auto flushRun = [&] {
		if (_paintScratch.isEmpty())
			return;

		if (runHighlight != Highlight::None)
			painter.fillRect(originX + runX, y, static_cast<int>(_paintScratch.size()) * _charWidth, _lineHeight, colors.highlights.fill(runHighlight));

		painter.setPen(runColor);
		painter.drawText(originX + runX, baseline, _paintScratch);
		_paintScratch.resize(0);
	};

	// columnX gives the x of the byte that opens a run; appendByte adds the byte's own characters, and any spacing that precedes them within a run.
	const auto paintColumn = [&](auto&& columnX, auto&& appendByte) {
		for (qsizetype i = 0; i < lineBytes; ++i)
		{
			const uint8_t byte = static_cast<uint8_t>(dataPtr[offset + i]);
			const Highlight highlight = highlightAt(offset + i);
			const QColor color = highlight == Highlight::None ? colors.forByte(byte) : colors.highlights.text(highlight);

			if (!_paintScratch.isEmpty() && (color != runColor || highlight != runHighlight))
				flushRun();

			if (_paintScratch.isEmpty())
			{
				runX = columnX(i);
				runColor = color;
				runHighlight = highlight;
			}

			appendByte(i, byte);
		}

		flushRun();
	};

	// The gap between groups goes into the run as a second space, so one run can span it
	paintColumn(
		[this](qsizetype i) { return hexColumnX(i); },
		[this](qsizetype i, uint8_t byte) {
			if (!_paintScratch.isEmpty())
			{
				if ((i % Layout::HEX_BYTES_PER_GROUP) == 0)
					_paintScratch += QChar(' ');
				_paintScratch += QChar(' ');
			}

			_paintScratch += QChar(hexChars[byte >> 4]);
			_paintScratch += QChar(hexChars[byte & 0x0F]);
		});

	paintColumn(
		[this](qsizetype i) { return _asciiStart + static_cast<int>(i) * _charWidth; },
		[this](qsizetype, uint8_t byte) { _paintScratch += _glyphs.byCode[byte]; });
}

CLightningFastViewerWidget::TextColors CLightningFastViewerWidget::textColors(const QPalette& palette)
{
	return {
		.text = palette.color(QPalette::Text),
		.highlights = highlightColors(palette)
	};
}

void CLightningFastViewerWidget::drawTextLine(QPainter& painter, const TextColors& colors, qsizetype lineIndex, int y)
{
	const qsizetype lineEnd = _lineOffsets[lineIndex + 1];
	const qsizetype textLength = _text.size();
	const QChar* const textChars = _text.constData(); // QString::operator[] is the detaching overload here

	const int baseline = y + _fontMetrics.ascent();
	const int originX = contentOriginX();
	const qsizetype firstVisibleColumn = qMax(0, -originX / _charWidth);

	const ColumnPosition start = measuringStart(lineIndex, [firstVisibleColumn](const ColumnPosition& position) { return position.column <= firstVisibleColumn; });
	qsizetype column = start.column;
	qsizetype runStart = -1; // Offset where the pending run of literal ASCII begins; -1 when there is no pending run
	qsizetype runColumn = 0;
	Highlight runHighlight = Highlight::None;

	const auto fill = [&](qsizetype fromColumn, qsizetype toColumn, Highlight highlight) {
		painter.fillRect(originX + int(fromColumn) * _charWidth, y, int(toColumn - fromColumn) * _charWidth, _lineHeight, colors.highlights.fill(highlight));
	};

	const auto drawChars = [&](const QChar* chars, qsizetype count, qsizetype atColumn, Highlight highlight) {
		_paintScratch.resize(count);
		std::copy_n(chars, count, _paintScratch.data());
		painter.setPen(highlight == Highlight::None ? colors.text : colors.highlights.text(highlight));
		painter.drawText(originX + int(atColumn) * _charWidth, baseline, _paintScratch);
	};

	const auto flushRun = [&] {
		if (runStart < 0)
			return;

		if (runHighlight != Highlight::None)
			fill(runColumn, column, runHighlight);

		drawChars(textChars + runStart, column - runColumn, runColumn, runHighlight);
		runStart = -1;
	};

	const int viewportWidth = viewport()->width();

	for (qsizetype offset = start.offset; offset < lineEnd; ++offset)
	{
		if (originX + int(column) * _charWidth >= viewportWidth) // Columns only grow, so nothing past here is visible
			break;

		const QChar ch = textChars[offset];
		const int columns = columnsForChar(ch, offset + 1 < textLength ? textChars[offset + 1] : QChar(), column);
		if (columns == 0)
			continue;

		if (column + columns <= firstVisibleColumn)
		{
			column += columns;
			continue;
		}

		const Highlight highlight = highlightAt(offset);

		// Literal ASCII accumulates into a run: one drawText for the whole stretch instead of one per character
		if (isPrintableAscii(ch.unicode()))
		{
			if (runStart >= 0 && highlight != runHighlight)
				flushRun();

			if (runStart < 0)
			{
				runStart = offset;
				runColumn = column;
				runHighlight = highlight;
			}

			++column;
			continue;
		}

		flushRun();

		if (highlight != Highlight::None)
			fill(column, column + columns, highlight);

		if (ch != QChar('\t')) // A tab paints nothing, it only advances to its stop
		{
			if (isSubstituted(ch))
			{
				const QChar substitute = _glyphs.substituteFor(ch);
				drawChars(&substitute, 1, column, highlight);
			}
			else
				drawChars(textChars + offset, ch.isHighSurrogate() && offset + 1 < textLength ? 2 : 1, column, highlight);
		}

		column += columns;
	}

	flushRun();

	// A line terminator has no columns of its own, so a highlight spanning lines would otherwise break at every line end
	if (const Highlight highlight = textChars[lineEnd - 1] == u'\n' ? highlightAt(lineEnd - 1) : Highlight::None; highlight != Highlight::None)
		fill(column, column + 1, highlight);
}

int CLightningFastViewerWidget::contentOriginX() const
{
	return _lineLabelColumnWidth + Layout::CONTENT_LEFT_MARGIN_PIXELS - horizontalScrollBar()->value();
}

int CLightningFastViewerWidget::visibleContentWidth() const
{
	return qMax(0, viewport()->width() - _lineLabelColumnWidth - Layout::CONTENT_LEFT_MARGIN_PIXELS);
}

void CLightningFastViewerWidget::updateLayoutAndScrollBars()
{
	if (_mode == Mode::Hex)
		calculateHexLayout();

	verticalScrollBar()->setRange(0, static_cast<int>(qMax<qsizetype>(0, totalLines() - visibleLines())));
	verticalScrollBar()->setPageStep(visibleLines());
	verticalScrollBar()->setSingleStep(1);

	const qsizetype contentWidth = (_mode == Mode::Hex)
		? _asciiStart + _charWidth * _bytesPerLine
		: (_maxLineColumns + Layout::TEXT_HORIZONTAL_MARGIN_CHARS) * _charWidth;

	const int visibleWidth = visibleContentWidth();
	horizontalScrollBar()->setRange(0, static_cast<int>(qMax<qsizetype>(0, contentWidth - visibleWidth)));
	horizontalScrollBar()->setPageStep(visibleWidth);
	horizontalScrollBar()->setSingleStep(_charWidth);
}

CLightningFastViewerWidget::Region CLightningFastViewerWidget::regionAtPos(const QPoint& pos) const
{
	if (pos.x() < _lineLabelColumnWidth)
		return Region::Offset;

	const int x = pos.x() - contentOriginX();
	if (x < _asciiStart - _charWidth * Layout::HEX_ASCII_SEPARATOR_CHARS)
		return Region::Hex;
	if (x >= _asciiStart)
		return Region::Ascii;
	return Region::None;
}

CLightningFastViewerWidget::Region CLightningFastViewerWidget::selectionRegionAtPos(const QPoint& pos) const
{
	const Region region = regionAtPos(pos);
	// An x left of the hex column clamps to the line's first byte, which is what a click on a label selects
	return region == Region::Offset ? Region::Hex : region;
}

qsizetype CLightningFastViewerWidget::hexPosToOffset(const QPoint& pos, Region region) const
{
	if (_data.isEmpty())
		return -1;

	const int line = (pos.y() / _lineHeight) + verticalScrollBar()->value();
	if (line < 0 || line >= totalLines())
		return -1;

	const int x = pos.x() - contentOriginX();

	qsizetype lineOffset = line * _bytesPerLine;
	qsizetype byteInLine = 0;

	if (region == Region::Hex)
	{
		// Inverse of hexColumnX()
		// The gap following a group counts inside that group's span: a click on it clamps to the group's last byte
		const int cell = x / _charWidth;
		const int group = cell / Layout::HEX_GROUP_CHARS;
		const int byteInGroup = qMin((cell - group * Layout::HEX_GROUP_CHARS) / Layout::HEX_CHARS_PER_BYTE, Layout::HEX_BYTES_PER_GROUP - 1);
		byteInLine = qBound(0, group * Layout::HEX_BYTES_PER_GROUP + byteInGroup, _bytesPerLine - 1);
	}
	else if (region == Region::Ascii)
	{
		byteInLine = qBound(0, (x - _asciiStart) / _charWidth, _bytesPerLine - 1);
	}
	else
	{
		return -1;
	}

	qsizetype offset = lineOffset + byteInLine;
	return qMin(offset, (qsizetype)_data.size() - 1);
}

qsizetype CLightningFastViewerWidget::textPosToOffset(const QPoint& pos) const
{
	const qsizetype line = pos.y() / _lineHeight + verticalScrollBar()->value();
	if (line < 0 || line >= totalLines())
		return -1;

	return offsetAtColumn(line, qMax<qsizetype>(0, (pos.x() - contentOriginX()) / _charWidth));
}

template <typename IsReached>
CLightningFastViewerWidget::ColumnPosition CLightningFastViewerWidget::measuringStart(qsizetype line, IsReached isReached) const
{
	const ColumnPosition lineStart{ .offset = _lineOffsets[line], .column = 0 };
	const qsizetype lineEnd = _lineOffsets[line + 1];
	if (lineEnd - lineStart.offset <= columnCheckpointInterval)
		return lineStart;

	const auto first = std::ranges::upper_bound(_columnCheckpoints, lineStart.offset, {}, &ColumnPosition::offset);
	const auto firstPast = std::partition_point(first, _columnCheckpoints.end(), [&](const ColumnPosition& checkpoint) {
		return checkpoint.offset < lineEnd && isReached(checkpoint);
	});
	return firstPast == first ? lineStart : *std::prev(firstPast);
}

qsizetype CLightningFastViewerWidget::offsetAtColumn(qsizetype line, qsizetype targetColumn) const
{
	const qsizetype lineEnd = _lineOffsets[line + 1];
	const qsizetype textLength = _text.size();
	const QChar* const chars = _text.constData();

	const ColumnPosition start = measuringStart(line, [targetColumn](const ColumnPosition& position) { return position.column <= targetColumn; });
	qsizetype column = start.column;
	for (qsizetype offset = start.offset; offset < lineEnd; ++offset)
	{
		const int columns = columnsForChar(chars[offset], offset + 1 < textLength ? chars[offset + 1] : QChar(), column);
		if (columns == 0)
			continue;

		if (targetColumn < column + columns)
			return offset;

		column += columns;
	}

	return lineEnd - 1;
}

qsizetype CLightningFastViewerWidget::columnOfOffset(qsizetype line, qsizetype offset) const
{
	const qsizetype textLength = _text.size();
	const QChar* const chars = _text.constData();

	const ColumnPosition start = measuringStart(line, [offset](const ColumnPosition& position) { return position.offset <= offset; });
	qsizetype column = start.column;
	for (qsizetype i = start.offset; i < offset; ++i)
		column += columnsForChar(chars[i], i + 1 < textLength ? chars[i + 1] : QChar(), column);

	return column;
}

qsizetype CLightningFastViewerWidget::offsetLinesAway(qsizetype fromOffset, qsizetype lineDelta, qsizetype& column) const
{
	const qsizetype currentLine = findLineContainingOffset(fromOffset);
	if (currentLine < 0)
		return fromOffset;

	if (column < 0)
		column = columnOfOffset(currentLine, fromOffset);

	const qsizetype targetLine = qBound(qsizetype(0), currentLine + lineDelta, totalLines() - 1);
	return targetLine == currentLine ? fromOffset : offsetAtColumn(targetLine, column);
}

std::pair<qsizetype, qsizetype> CLightningFastViewerWidget::matchColumnsInLine(qsizetype line, MatchRange match) const
{
	const qsizetype lineEnd = _lineOffsets[line + 1];
	const qsizetype matchEnd = qMin<qsizetype>(match.start + match.length, lineEnd);
	const qsizetype from = columnOfOffset(line, qMax<qsizetype>(match.start, _lineOffsets[line]));
	const bool coversLineBreak = matchEnd == lineEnd && _text[lineEnd - 1] == u'\n';
	return { from, columnOfOffset(line, matchEnd) + (coversLineBreak ? 1 : 0) };
}

void CLightningFastViewerWidget::scrollToMatch(MatchRange match)
{
	const qsizetype line = lineOfOffset(match.start);
	if (line < 0)
		return;

	const int firstVisibleLine = verticalScrollBar()->value();
	if (line < firstVisibleLine || line >= firstVisibleLine + visibleLines())
		verticalScrollBar()->setValue(static_cast<int>(line - SearchMatchStyle::contextAbove(visibleLines())));

	if (_mode == Mode::Hex)
		return; // The hex layout is fitted to the viewport width

	const auto [fromColumn, toColumn] = matchColumnsInLine(line, match);
	const int fromX = static_cast<int>(fromColumn) * _charWidth;
	const int matchWidth = static_cast<int>(toColumn - fromColumn) * _charWidth;
	const int firstVisibleX = horizontalScrollBar()->value();
	const int visibleWidth = visibleContentWidth();
	if (fromX < firstVisibleX || fromX + matchWidth > firstVisibleX + visibleWidth)
		horizontalScrollBar()->setValue(fromX - qMax(0, visibleWidth - matchWidth) / 2);
}

qsizetype CLightningFastViewerWidget::lineOfOffset(qsizetype offset) const
{
	return _mode == Mode::Hex ? offset / _bytesPerLine : findLineContainingOffset(offset);
}

void CLightningFastViewerWidget::ensureVisible(qsizetype offset)
{
	const qsizetype line = lineOfOffset(offset);
	if (line < 0)
		return;

	const int firstVisibleLine = verticalScrollBar()->value();
	if (line < firstVisibleLine)
		verticalScrollBar()->setValue(static_cast<int>(line));
	else if (line >= firstVisibleLine + visibleLines())
		verticalScrollBar()->setValue(static_cast<int>(line - visibleLines() + 1));

	if (_mode == Mode::Hex)
		return; // The hex layout is fitted to the viewport width, so there is nothing to scroll to horizontally

	const int x = static_cast<int>(columnOfOffset(line, offset)) * _charWidth;
	const int firstVisibleX = horizontalScrollBar()->value();
	const int visibleWidth = visibleContentWidth();
	if (x < firstVisibleX)
		horizontalScrollBar()->setValue(x);
	else if (x + _charWidth > firstVisibleX + visibleWidth)
		horizontalScrollBar()->setValue(x + _charWidth - visibleWidth);
}

void CLightningFastViewerWidget::copySelection(Region format)
{
	if (!_selection.hasSelection())
		return;

	const qsizetype start = _selection.first();
	const qsizetype count = _selection.count();

	if (_mode == Mode::Text)
	{
		QApplication::clipboard()->setText(_text.mid(start, count));
		return;
	}

	const char* const bytes = _data.constData(); // QByteArray::operator[] is the detaching overload here

	if (format == Region::Hex)
	{
		QString hexStr;
		hexStr.reserve(count * Layout::HEX_CHARS_PER_BYTE);
		for (qsizetype i = 0; i < count; ++i)
		{
			const uint8_t byte = static_cast<uint8_t>(bytes[start + i]);
			if (i > 0)
				hexStr += ' ';
			hexStr += QChar(hexChars[byte >> 4]);
			hexStr += QChar(hexChars[byte & 0x0F]);
		}
		QApplication::clipboard()->setText(hexStr);
	}
	else
	{
		assert_r(format == Region::Ascii); // The menu offers only the two byte columns, and Ctrl+C passes the seeded region

		QString asciiStr;
		asciiStr.reserve(count);
		for (qsizetype i = 0; i < count; ++i)
		{
			const uint8_t byte = static_cast<uint8_t>(bytes[start + i]);
			asciiStr += isPrintableAscii(byte) ? QChar(byte) : QChar('.');
		}
		QApplication::clipboard()->setText(asciiStr);
	}
}

void CLightningFastViewerWidget::selectAll()
{
	const qsizetype size = contentSize();
	if (size == 0)
		return;

	_selection.selectRange(0, size, (_mode == Mode::Hex) ? Region::Hex : Region::Ascii);
	viewport()->update();
}

CLightningFastViewerWidget::Highlight CLightningFastViewerWidget::highlightAt(qsizetype offset) const
{
	// Only the cursor block can overlap the current match, which paints over it: the cursor stands at the match start anyway
	if (const std::optional<MatchRange> match = markedMatch(); match && offset >= match->start && offset < match->start + match->length)
		return Highlight::CurrentMatch;

	if (isSelected(offset))
		return Highlight::Selection;

	if (!_highlightCountedMatches || !_matchCounting)
		return Highlight::None;

	return matchesOverlapping(*_matchCounting->matches, offset, offset + 1).empty() ? Highlight::None : Highlight::OtherMatch;
}

const QBrush& CLightningFastViewerWidget::HighlightColors::fill(Highlight highlight) const
{
	assert_debug_only(highlight != Highlight::None);
	return highlight == Highlight::Selection ? selectionFill : highlight == Highlight::CurrentMatch ? currentMatchFill : otherMatchFill;
}

const QColor& CLightningFastViewerWidget::HighlightColors::text(Highlight highlight) const
{
	assert_debug_only(highlight != Highlight::None);
	return highlight == Highlight::Selection ? selectionText : SearchMatchStyle::text;
}

CLightningFastViewerWidget::HighlightColors CLightningFastViewerWidget::highlightColors(const QPalette& palette)
{
	return {
		.selectionFill = palette.highlight(),
		.selectionText = palette.highlightedText().color(),
		.currentMatchFill = SearchMatchStyle::currentFill,
		.otherMatchFill = SearchMatchStyle::otherFill,
	};
}

bool CLightningFastViewerWidget::isSelected(qsizetype offset) const
{
	// The cursor cell paints as a block: there is no caret
	if (!_selection.hasSelection())
		return offset == _selection.cursor;

	return offset >= _selection.first() && offset <= _selection.last();
}

int CLightningFastViewerWidget::columnsForChar(QChar ch, QChar next, qsizetype column) const
{
	const char16_t code = ch.unicode();
	if (isPrintableAscii(code)) [[likely]]
		return 1;

	switch (code)
	{
	case u'\n':
		return 0;
	case u'\r':
		return next == u'\n' ? 0 : 1; // A CR before LF is part of the line terminator, a lone CR is content
	case u'\t':
		return static_cast<int>(_tabWidth - column % _tabWidth);
	default:
		break;
	}

	if (code < 0x20 || code == 0x7F)
		return 1; // Painted as a stand-in glyph

	return columnsForNonAsciiChar(ch);
}

int CLightningFastViewerWidget::columnsForNonAsciiChar(QChar ch) const
{
	if (ch.isLowSurrogate())
		return 0; // The pair occupies the columns claimed by its high surrogate
	if (ch.isHighSurrogate())
		return 2; // Measuring would require the whole pair; non-BMP characters are double width in practice

	if (_charColumns.empty())
		_charColumns.resize(0x10000, 0);

	uint8_t& columns = _charColumns[ch.unicode()];
	if (columns == 0)
	{
		columns = isSubstituted(ch)
			? uint8_t{ 1 }
			: static_cast<uint8_t>(qBound(1, (_fontMetrics.horizontalAdvance(ch) + _charWidth / 2) / _charWidth, 255));
	}

	return columns;
}

void CLightningFastViewerWidget::rebuildLineIndexIfNeeded()
{
	if (_mode != Mode::Text)
		return;

	_lineLabelColumnWidth = lineLabelColumnWidth(decimalDigits(_logicalLineCount), _charWidth);

	if (!_geometrySettled)
		return;

	const qsizetype maxColumns = _wordWrap
		? qMax<qsizetype>(1, (visibleContentWidth() - _charWidth * Layout::TEXT_HORIZONTAL_MARGIN_CHARS) / _charWidth)
		: Layout::NO_WRAP_COLUMNS;

	if (maxColumns == _wrappedForMaxColumns)
		return;

	_wrappedForMaxColumns = maxColumns;
	_lineOffsets.clear();
	_logicalLineNumbers.clear();
	_columnCheckpoints.clear();
	_maxLineColumns = 0;

	const qsizetype textLength = _text.length();
	if (textLength == 0)
		return;

	qsizetype lineStart = 0;
	qsizetype column = 0;           // Columns occupied by the current line so far
	qsizetype breakPos = -1;        // Last position the current line may be broken after; -1 when there is none
	qsizetype columnsBeforeBreak = 0; // Excludes the break character itself, which is whitespace hanging past the margin

	_lineOffsets.push_back(0);
	_logicalLineNumbers.push_back(1);

	uint32_t logicalLine = 1;
	// Both pushes describe the line that starts at nextLineStart; a soft break carries the number of the line it continues
	const auto endLine = [&](qsizetype endedLineColumns, qsizetype nextLineStart, bool hardBreak) {
		_maxLineColumns = qMax(_maxLineColumns, endedLineColumns);
		_lineOffsets.push_back(nextLineStart);
		if (hardBreak)
			++logicalLine;
		_logicalLineNumbers.push_back(logicalLine);
		lineStart = nextLineStart;
		column = 0;
		breakPos = -1;
	};

	const QChar* const chars = _text.constData(); // QString::operator[] is the detaching overload here, and setText leaves _text shared

	for (qsizetype i = 0; i < textLength; ++i)
	{
		const QChar ch = chars[i];
		const int columns = columnsForChar(ch, i + 1 < textLength ? chars[i + 1] : QChar(), column);
		column += columns;

		if (ch == u'\n')
		{
			endLine(column, i + 1, true);
			continue;
		}

		if (ch == u' ' || ch == u'\t')
		{
			breakPos = i;
			columnsBeforeBreak = column - columns;
		}

		if (column > maxColumns && i > lineStart)
		{
			// Both branches rewind: a tab's width depends on the column it starts at, so the carried-over text is measured again against the new line
			if (breakPos > lineStart)
			{
				i = breakPos; // Must precede endLine, which clears breakPos
				endLine(columnsBeforeBreak, i + 1, false); // The character broken after stays on the line it ends
			}
			else
			{
				endLine(column - columns, i, false);
				--i;
			}
		}
	}

	_maxLineColumns = qMax(_maxLineColumns, column);
	if (_lineOffsets.back() != textLength)
		_lineOffsets.push_back(textLength);

	// One number per visual line. endLine pushed one more when the text ends on a line break, the sentinel taking that line's place.
	_logicalLineNumbers.resize(_lineOffsets.size() - 1);

	// Not in the loop above: one more test per character there makes indexing 7-14% slower for every text
	for (size_t line = 0; line + 1 < _lineOffsets.size(); ++line)
	{
		// Each checkpoint is measured from the one before it
		for (qsizetype offset = _lineOffsets[line] + columnCheckpointInterval; offset < _lineOffsets[line + 1]; offset += columnCheckpointInterval)
			_columnCheckpoints.push_back({ .offset = offset, .column = columnOfOffset(static_cast<qsizetype>(line), offset) });
	}
}

void CLightningFastViewerWidget::updateFontMetrics()
{
	_fontMetrics = QFontMetrics(font());
	_lineHeight = _fontMetrics.height();
	_charWidth = _fontMetrics.horizontalAdvance('0');
	assert_r(_lineHeight > 0 && _charWidth > 0);

	// A character's exact width can be fractional: a long run drawn at that width would drift off the columns
	_paintFont = font();
	_paintFont.setLetterSpacing(QFont::AbsoluteSpacing, _charWidth - QFontMetricsF{ font() }.horizontalAdvance(u'0'));

	_glyphs = GlyphSubstitution::buildTable(_fontMetrics, _charWidth);
	_charColumns.clear();
	_wrappedForMaxColumns = -1; // Measured column counts, and the wrap width itself, follow the font
}

qsizetype CLightningFastViewerWidget::findLineContainingOffset(qsizetype offset) const
{
	if (offset < 0 || offset >= _text.size())
		return -1;

	// The trailing sentinel guarantees a hit for any offset within the text
	const auto line = std::upper_bound(_lineOffsets.begin(), _lineOffsets.end(), offset);
	return line - _lineOffsets.begin() - 1;
}

void CLightningFastViewerWidget::moveToStart()
{
	moveCursorTo(0);
}

void CLightningFastViewerWidget::moveToEnd()
{
	moveCursorTo(qMax(qsizetype(0), contentSize() - 1));
}

void CLightningFastViewerWidget::moveCursorTo(qsizetype offset)
{
	_selection.placeCursor(offset);
	ensureVisible(offset);
	viewport()->update();
}

// Both ASCII and Latin-1 upper-case letters fold by the same bit, so this matches what QString case-insensitive comparison does over Latin-1
static constexpr char foldByte(char c)
{
	const uint8_t byte = static_cast<uint8_t>(c);
	const bool isUpper = (byte >= 'A' && byte <= 'Z') || (byte >= 0xC0 && byte <= 0xDE && byte != 0xD7);
	return isUpper ? static_cast<char>(byte + 0x20) : c;
}

// Folded copy of the same length, so a match offset in it is a match offset in the original
static QByteArray foldedBytes(const QByteArray& bytes)
{
	QByteArray folded;
	folded.resize(bytes.size());
	std::transform(bytes.cbegin(), bytes.cend(), folded.begin(), foldByte);

	return folded;
}

static bool isWordCharAt(const QString& haystack, qsizetype at)
{
	return haystack[at].isLetterOrNumber();
}

// Bytes are classified as ASCII: a hex view carries no encoding, so counting 0xC0 to 0xFF as letters would be a guess
static bool isWordCharAt(const QByteArray& haystack, qsizetype at)
{
	const uint8_t byte = static_cast<uint8_t>(haystack[at]);
	return (byte >= '0' && byte <= '9') || (byte >= 'A' && byte <= 'Z') || (byte >= 'a' && byte <= 'z');
}

// True when nothing word-like abuts the match on either side
template <typename Haystack>
static bool isWholeWordMatch(const Haystack& haystack, qsizetype pos, qsizetype len)
{
	return (pos == 0 || !isWordCharAt(haystack, pos - 1))
		&& (pos + len >= haystack.size() || !isWordCharAt(haystack, pos + len));
}

// First match lying entirely in [from, end)
static qsizetype indexOfWithin(const QString& haystack, const QString& needle, qsizetype from, qsizetype end, Qt::CaseSensitivity cs)
{
	return QStringView{ haystack }.first(end).indexOf(needle, from, cs);
}

// Last match starting in [begin, from]. Requires from >= begin: a negative offset would search from the end.
static qsizetype lastIndexOfWithin(const QString& haystack, const QString& needle, qsizetype begin, qsizetype from, Qt::CaseSensitivity cs)
{
	const qsizetype matchPos = QStringView{ haystack }.sliced(begin).lastIndexOf(needle, from - begin, cs);
	return matchPos < 0 ? -1 : begin + matchPos;
}

// The byte overloads match only the exact bytes: QByteArray has no case-insensitive search, so a caller wanting one folds both sides first
static qsizetype indexOfWithin(const QByteArray& haystack, const QByteArray& needle, qsizetype from, qsizetype end, Qt::CaseSensitivity cs)
{
	assert_r(cs == Qt::CaseSensitive);
	return QByteArrayView{ haystack }.first(end).indexOf(needle, from);
}

static qsizetype lastIndexOfWithin(const QByteArray& haystack, const QByteArray& needle, qsizetype begin, qsizetype from, Qt::CaseSensitivity cs)
{
	assert_r(cs == Qt::CaseSensitive);
	const qsizetype matchPos = QByteArrayView{ haystack }.sliced(begin).lastIndexOf(needle, from - begin);
	return matchPos < 0 ? -1 : begin + matchPos;
}

// The matches find() stops at and countMatches() counts
// An empty match has nothing to show and nothing to step over: a regex allowing one would return the same position forever
template <typename Haystack>
static auto matchAcceptor(const Haystack& haystack, bool wholeWords)
{
	return [&haystack, wholeWords](qsizetype pos, qsizetype len) { return len > 0 && (!wholeWords || isWholeWordMatch(haystack, pos, len)); };
}

// Counts on from 'from' as a forward find() steps: past each accepted match, one position past each rejected one.
// Searches in chunks, checking the deadline between them. Returns the offset counting stopped at: haystack.size() when done.
template <typename Haystack, typename Needle, typename Accept, typename OnMatch>
static qsizetype countLiteralMatches(const Haystack& haystack, const Needle& needle, qsizetype from, Qt::CaseSensitivity cs, Accept accept, OnMatch onMatch, QDeadlineTimer deadline)
{
	constexpr qsizetype chunkSize = 1 << 20;

	while (from < haystack.size())
	{
		const qsizetype chunkEnd = std::min(haystack.size(), from + chunkSize);
		const qsizetype searchEnd = std::min(haystack.size(), chunkEnd + needle.size() - 1); // A match starting in the chunk may end past it
		for (;;)
		{
			const qsizetype matchPos = indexOfWithin(haystack, needle, from, searchEnd, cs);
			if (matchPos < 0 || matchPos >= chunkEnd)
				break;

			if (accept(matchPos, needle.size()))
			{
				onMatch(matchPos, needle.size());
				from = matchPos + needle.size();
			}
			else
				from = matchPos + 1;
		}

		from = std::max(from, chunkEnd);
		if (deadline.hasExpired())
			break;
	}

	return from;
}

// Counts on from 'from' as a forward find() steps, checking the deadline between matches: a long stretch without one runs to its end.
// Returns the offset counting stopped at: haystack.size() when done.
template <typename Accept, typename OnMatch>
static qsizetype countRegexMatches(const QRegularExpression& rx, const QString& haystack, qsizetype from, Accept accept, OnMatch onMatch, QDeadlineTimer deadline)
{
	for (auto it = rx.globalMatch(haystack, from); it.hasNext(); )
	{
		const QRegularExpressionMatch match = it.next();
		if (accept(match.capturedStart(), match.capturedLength()))
			onMatch(match.capturedStart(), match.capturedLength());

		// A global match started at the end of this one picks up where the iterator is.
		// Never stops at 'from' itself: an empty match there is the one the call resumed at, and the next call would find it again.
		if (match.capturedEnd() > from && deadline.hasExpired())
			return match.capturedEnd();
	}

	return haystack.size();
}

// Nearest match to 'from' in the given direction that 'accept' allows, stepping one position past each rejected match.
// Only matches starting short of 'stopAt' count: below it forward, above it backward.
// Returns {-1, 0} when no match is accepted.
template <typename Haystack, typename Needle, typename Accept>
static std::pair<qsizetype, qsizetype> acceptedLiteralMatch(
	const Haystack& haystack, const Needle& needle, qsizetype from, qsizetype stopAt, bool backward, Qt::CaseSensitivity cs, Accept accept)
{
	while (backward ? from > stopAt : from < stopAt)
	{
		const qsizetype matchPos = backward
			? lastIndexOfWithin(haystack, needle, stopAt + 1, from, cs)
			: indexOfWithin(haystack, needle, from, std::min(haystack.size(), stopAt + needle.size() - 1), cs);
		if (matchPos < 0)
			break;

		if (accept(matchPos, needle.size()))
			return { matchPos, needle.size() };

		from = backward ? matchPos - 1 : matchPos + 1;
	}

	return { -1, 0 };
}

// Accepted match nearest to 'from' in the given direction. QRegularExpression cannot search backwards, so both directions
// scan forward once, and 'accept' is applied inside that scan because a rejected match must not cost another one.
template <typename Accept>
static std::pair<qsizetype, qsizetype> acceptedRegexMatch(
	const QRegularExpression& rx, const QString& haystack, qsizetype from, bool backward, Accept accept)
{
	std::pair<qsizetype, qsizetype> found{ -1, 0 };

	for (auto it = rx.globalMatch(haystack, backward ? 0 : from); it.hasNext(); )
	{
		const QRegularExpressionMatch match = it.next();
		if (backward && match.capturedStart() > from)
			break;

		if (!accept(match.capturedStart(), match.capturedLength()))
			continue;

		found = { match.capturedStart(), match.capturedLength() };
		if (!backward)
			break;
	}

	return found;
}

// The match searchFrom(from, stopAt) returns; with 'wrapAround', a miss searches again from the far end up to where the first search began.
// stopAt bounds the match starts: below it forward, above it backward. A searchFrom that cannot stop early may ignore it.
template <typename SearchFrom>
static std::tuple<qsizetype, qsizetype, FindResult> matchWithWrapAround(SearchFrom searchFrom, qsizetype from, qsizetype haystackSize, bool backward, bool wrapAround)
{
	const auto [pos, length] = searchFrom(from, backward ? -1 : haystackSize);
	if (pos >= 0)
		return { pos, length, FindResult::Found };

	const qsizetype wrapFrom = backward ? haystackSize - 1 : 0;
	if (!wrapAround || from == wrapFrom) // A first search starting at the far end already covered everything
		return { pos, length, FindResult::NotFound };

	const auto [wrappedPos, wrappedLength] = searchFrom(wrapFrom, from);
	return { wrappedPos, wrappedLength, wrappedPos >= 0 ? FindResult::FoundAfterWrapAround : FindResult::NotFound };
}

std::optional<MatchRange> CLightningFastViewerWidget::currentMatch() const
{
	if (_currentMatch && !_selection.hasSelection() && _selection.cursor == _currentMatch->start)
		return _currentMatch;

	return std::nullopt;
}

std::optional<MatchRange> CLightningFastViewerWidget::markedMatch() const
{
	return _currentMatchMarked ? currentMatch() : std::nullopt;
}

void CLightningFastViewerWidget::setCurrentMatch(qsizetype start, qsizetype length)
{
	_currentMatch = MatchRange{ start, length };
	_currentMatchMarked = true;
	_selection.selectRange(start, 0, Region::Ascii);
	scrollToMatch(*_currentMatch);
	viewport()->update();
}

qsizetype CLightningFastViewerWidget::searchStartOffset(bool backward, qsizetype haystackSize) const
{
	if (const std::optional<MatchRange> match = currentMatch())
		return backward ? match->start - 1 : match->start + match->length;

	if (!_selection.hasCursor())
		return backward ? haystackSize - 1 : 0;

	if (!_selection.hasSelection())
		return _selection.cursor; // Nothing was matched yet, so the cursor's own position is still a candidate

	return backward ? _selection.first() - 1 : _selection.last() + 1;
}

const QString& CLightningFastViewerWidget::regexHaystack()
{
	if (_mode == Mode::Text)
		return _text;

	// Only a regex search needs the bytes as text, and it needs them all at once; literal search runs on _data itself
	if (_hexSearchText.isEmpty())
		_hexSearchText = QString::fromLatin1(_data);

	return _hexSearchText;
}

const QByteArray& CLightningFastViewerWidget::foldedData()
{
	if (_foldedData.isEmpty())
		_foldedData = foldedBytes(_data);

	return _foldedData;
}

template <typename Search>
auto CLightningFastViewerWidget::searchLiteral(const QString& exp, Qt::CaseSensitivity cs, Search search)
{
	using Result = std::invoke_result_t<Search&, const QString&, const QString&, Qt::CaseSensitivity>;
	if (_mode == Mode::Text)
		return std::optional<Result>{ search(_text, exp, cs) };

	// No byte can hold a character above U+00FF, and toLatin1 would fold one to '?' and match those bytes instead
	if (std::any_of(exp.cbegin(), exp.cend(), [](QChar ch) { return ch.unicode() > 0xFF; }))
		return std::optional<Result>{};

	// Hex mode searches the bytes themselves: converting the needle is free, converting the file would cost two bytes per byte on every call
	// Folding both sides puts a case-insensitive search on QByteArray's exact search
	// Folding is per byte, so offsets and the ASCII word classification both survive it
	return std::optional<Result>{ cs == Qt::CaseSensitive
		? search(_data, exp.toLatin1(), Qt::CaseSensitive)
		: search(foldedData(), foldedBytes(exp.toLatin1()), Qt::CaseSensitive) };
}

FindResult CLightningFastViewerWidget::find(const QString& exp, QTextDocument::FindFlags options, bool wrapAround)
{
	if (exp.isEmpty())
		return FindResult::NotFound;

	if (const std::optional<FindResult> result = findCountedMatch(exp, options, wrapAround))
		return *result;

	const bool backward = options & QTextDocument::FindBackward;
	const bool wholeWords = options & QTextDocument::FindWholeWords;
	const Qt::CaseSensitivity cs = (options & QTextDocument::FindCaseSensitively) ? Qt::CaseSensitive : Qt::CaseInsensitive;

	const auto match = searchLiteral(exp, cs, [&](const auto& haystack, const auto& needle, Qt::CaseSensitivity sensitivity) {
		const auto searchFrom = [&](qsizetype from, qsizetype stopAt) {
			return acceptedLiteralMatch(haystack, needle, from, stopAt, backward, sensitivity, matchAcceptor(haystack, wholeWords));
		};
		return matchWithWrapAround(searchFrom, searchStartOffset(backward, haystack.size()), haystack.size(), backward, wrapAround);
	});
	if (!match)
		return FindResult::NotFound;

	const auto [matchPos, matchLen, result] = *match;
	if (result == FindResult::NotFound)
		return result;

	setCurrentMatch(matchPos, matchLen);
	return result;
}

FindResult CLightningFastViewerWidget::find(const QRegularExpression& exp, QTextDocument::FindFlags options, bool wrapAround)
{
	if (!exp.isValid() || exp.pattern().isEmpty())
		return FindResult::NotFound;

	const QRegularExpression rx = withCaseSensitivity(exp, options);
	if (const std::optional<FindResult> result = findCountedMatch(rx, options, wrapAround))
		return *result;

	const bool backward = options & QTextDocument::FindBackward;
	const bool wholeWords = options & QTextDocument::FindWholeWords;
	const QString& haystack = regexHaystack();

	const auto searchFrom = [&](qsizetype from, qsizetype /*stopAt*/) { return acceptedRegexMatch(rx, haystack, from, backward, matchAcceptor(haystack, wholeWords)); };
	const auto [matchPos, matchLen, result] = matchWithWrapAround(searchFrom, searchStartOffset(backward, haystack.size()), haystack.size(), backward, wrapAround);
	if (result == FindResult::NotFound)
		return result;

	setCurrentMatch(matchPos, matchLen);
	return result;
}

MatchCount CLightningFastViewerWidget::countMatches(const QString& exp, QTextDocument::FindFlags options, QDeadlineTimer deadline)
{
	if (exp.isEmpty())
		return MatchCount{};

	const bool wholeWords = options & QTextDocument::FindWholeWords;
	const Qt::CaseSensitivity cs = (options & QTextDocument::FindCaseSensitively) ? Qt::CaseSensitive : Qt::CaseInsensitive;
	MatchCounting& counting = matchCountingFor(exp, options);

	const auto count = searchLiteral(exp, cs, [&](const auto& haystack, const auto& needle, Qt::CaseSensitivity sensitivity) {
		return continueMatchCount(counting, [&](qsizetype from, auto onMatch) {
			return countLiteralMatches(haystack, needle, from, sensitivity, matchAcceptor(haystack, wholeWords), onMatch, deadline);
		});
	});
	if (count)
		return *count;

	counting.countedUpTo = contentSize(); // 'exp' cannot occur in the content
	return matchCountOf(counting);
}

MatchCount CLightningFastViewerWidget::countMatches(const QRegularExpression& exp, QTextDocument::FindFlags options, QDeadlineTimer deadline)
{
	if (!exp.isValid() || exp.pattern().isEmpty())
		return MatchCount{};

	const bool wholeWords = options & QTextDocument::FindWholeWords;
	const QRegularExpression rx = withCaseSensitivity(exp, options);
	const QString& haystack = regexHaystack();

	return continueMatchCount(matchCountingFor(rx, options), [&](qsizetype from, auto onMatch) {
		return countRegexMatches(rx, haystack, from, matchAcceptor(haystack, wholeWords), onMatch, deadline);
	});
}

std::shared_ptr<const MatchList> CLightningFastViewerWidget::countedMatches() const
{
	return _matchCounting ? _matchCounting->matches : nullptr;
}

void CLightningFastViewerWidget::setMaxStoredMatches(size_t maxMatches)
{
	_maxStoredMatches = maxMatches;
}

MatchDescription CLightningFastViewerWidget::describeMatch(MatchRange match, qsizetype contextLength) const
{
	const qsizetype matchEnd = match.start + match.length;

	if (_mode == Mode::Hex)
	{
		const qsizetype from = std::max<qsizetype>(match.start - contextLength, 0);
		const qsizetype to = std::min<qsizetype>(matchEnd + contextLength, _data.size());
		QString excerpt = QString::fromLatin1(_data.mid(from, to - from));
		for (QChar& ch : excerpt)
		{
			if (ch.unicode() < 0x20 || ch.unicode() >= 0x7F)
				ch = QLatin1Char{ '.' };
		}
		return { tr("offset %1").arg(match.start), excerpt, match.start - from, match.length };
	}

	const auto isLineBreak = [](QChar ch) { return ch == QLatin1Char{ '\n' } || ch == QLatin1Char{ '\r' }; };
	qsizetype from = match.start;
	while (from > 0 && match.start - from < contextLength && !isLineBreak(_text[from - 1]))
		--from;
	qsizetype to = matchEnd;
	while (to < _text.size() && to - matchEnd < contextLength && !isLineBreak(_text[to]))
		++to;

	const qsizetype line = findLineContainingOffset(match.start);
	const QString location = line >= 0 ? tr("line %1").arg(_logicalLineNumbers[line]) : QString{};
	return { location, _text.mid(from, to - from), match.start - from, match.length };
}

void CLightningFastViewerWidget::selectMatch(MatchRange match)
{
	setCurrentMatch(match.start, match.length);
}

MatchCounting& CLightningFastViewerWidget::matchCountingFor(MatchCounting::Pattern pattern, QTextDocument::FindFlags options)
{
	if (!_matchCounting || !_matchCounting->isFor(pattern, options))
		_matchCounting.emplace(std::move(pattern), options, _maxStoredMatches);

	return *_matchCounting;
}

qsizetype CLightningFastViewerWidget::contentSize() const
{
	return _mode == Mode::Hex ? _data.size() : _text.size();
}

void CLightningFastViewerWidget::setCountedMatchesHighlighted(bool highlighted)
{
	if (_highlightCountedMatches == highlighted)
		return;

	_highlightCountedMatches = highlighted;
	viewport()->update();
}

void CLightningFastViewerWidget::setMatchMarkInteraction(CScrollBarMarks::Interaction interaction)
{
	_scrollBarMarks->setInteraction(std::move(interaction));
}

void CLightningFastViewerWidget::clearMatchMarks()
{
	_highlightCountedMatches = false;
	_currentMatchMarked = false;
	viewport()->update();
}

template <typename ScanFrom>
MatchCount CLightningFastViewerWidget::continueMatchCount(MatchCounting& counting, ScanFrom scanFrom)
{
	const size_t storedBefore = counting.matches->size();
	if (counting.countedUpTo < contentSize())
		counting.countedUpTo = scanFrom(counting.countedUpTo, [&counting](qsizetype start, qsizetype length) { counting.add(start, length); });

	if (_highlightCountedMatches && counting.matches->size() != storedBefore)
		viewport()->update();

	return matchCountOf(counting);
}

MatchCount CLightningFastViewerWidget::matchCountOf(const MatchCounting& counting) const
{
	const std::optional<MatchRange> current = currentMatch();
	return counting.count(contentSize(), current ? std::optional<int64_t>{ current->start } : std::nullopt);
}

std::optional<FindResult> CLightningFastViewerWidget::findCountedMatch(const MatchCounting::Pattern& pattern, QTextDocument::FindFlags options, bool wrapAround)
{
	if (!_matchCounting || !_matchCounting->isFor(pattern, options))
		return std::nullopt;

	const bool backward = options & QTextDocument::FindBackward;
	const qsizetype size = contentSize();
	// A backward match may start at searchStartOffset(), and findStored() takes the position it must start before
	const qsizetype from = searchStartOffset(backward, size) + (backward ? 1 : 0);
	const auto found = _matchCounting->findStored(from, backward, wrapAround, size);
	if (!found)
		return std::nullopt;

	if (found->first != FindResult::NotFound)
		setCurrentMatch(found->second.start, found->second.length);
	return found->first;
}

void CLightningFastViewerWidget::updateCursorShape(const QPoint& pos)
{
	bool overText = false;

	if (_mode == Mode::Hex)
	{
		Region region = regionAtPos(pos);
		overText = (region == Region::Hex || region == Region::Ascii);
	}
	else
	{
		overText = pos.x() >= _lineLabelColumnWidth && textPosToOffset(pos) >= 0;
	}

	viewport()->setCursor(overText ? Qt::IBeamCursor : Qt::ArrowCursor);
}
