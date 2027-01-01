#include "clightningfastviewer.h"
#include "cfadingnotice.h"
#include "searchmatchstyle.h"
#include "assert/advanced_assert.h"
#include "text/cbackgroundtextsearch.h"
#include "text/cbytesource.h"
#include "text/clinebreakindex.h"
#include "text/ctextblock.h"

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
#include <QMetaObject>
#include <QMouseEvent>
#include <QPainter>
#include <QPalette>
#include <QRegularExpression>
#include <QScrollBar>
#include <QStringView>
#include <QWheelEvent>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <limits>
#include <memory>
#include <utility>

using GlyphSubstitution::isPrintableAscii;
using GlyphSubstitution::isSubstituted;

static constexpr char hexChars[] = "0123456789ABCDEF";
static constexpr int autoScrollIntervalMs = 50;
// Below the limit of int, so that adding a few pages to the scroll bar's value cannot overflow
static constexpr int maxScrollSteps = std::numeric_limits<int>::max() - 1'000'000;
// Bytes or characters that one copy may put on the clipboard
static constexpr qsizetype maxCopiedSize = 64 * 1024 * 1024;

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

// From the line breaks at the start of the text
int64_t estimatedLineCount(const CByteSource& bytes, const CTextBlockDecoder& decoder)
{
	const int64_t sampleSize = std::min<int64_t>(bytes.size(), 64 * 1024);
	const std::optional<CTextBlock> sample = sampleSize > 0 ? CTextBlock::read(bytes, decoder, 0, sampleSize) : std::nullopt;
	return sample ? sample->lineBreakCount(0, sampleSize) * bytes.size() / sampleSize + 1 : 1;
}

} // namespace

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
	: QAbstractScrollArea(parent), _fontMetrics(font()), _characterColumns{ QFontMetrics{ font() } }, _text{ _characterColumns }
{
	setFont(preferredFixedFont(font()));
	updateFontMetrics(); // Not redundant with the FontChange handler: setFont skips the event when the font already equals the new one

	setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
	setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
	setFocusPolicy(Qt::StrongFocus);
	setMouseTracking(true);
	viewport()->setMouseTracking(true);

	_scrollBarMarks = new CScrollBarMarks{ *verticalScrollBar(), [this](int64_t offset) {
		// As far down as the scroll bar takes it
		return _text.isPaged() ? static_cast<double>(offset) / static_cast<double>(contentSize()) : static_cast<double>(lineOfOffset(offset)) / static_cast<double>(qMax<qsizetype>(totalLines(), 1));
	}, SearchMatchStyle::scrollBarMarks };

	connect(verticalScrollBar(), &QScrollBar::actionTriggered, this, &CLightningFastViewerWidget::onScrollBarAction);
}

CLightningFastViewerWidget::~CLightningFastViewerWidget() = default;

void CLightningFastViewerWidget::setData(const QByteArray& bytes)
{
	setData(std::make_shared<const CByteArraySource>(bytes));
}

void CLightningFastViewerWidget::setData(std::shared_ptr<const CByteSource> bytes)
{
	_mode = Mode::Hex;
	_backgroundSearch = std::make_unique<CBackgroundTextSearch>(bytes, CTextBlockDecoder::latin1(), CTextMatcher::WordChars::Ascii, CBackgroundTextSearch::LineCount::Off, backgroundStepNotifier());
	_bytes = std::move(bytes);
	_text.setText({});

	contentChanged();
}

void CLightningFastViewerWidget::setText(const QString& text)
{
	_mode = Mode::Text;
	_text.setText(text);
	_backgroundSearch.reset();
	_bytes.reset();

	contentChanged();
}

void CLightningFastViewerWidget::setText(std::shared_ptr<const CByteSource> bytes, const CTextBlockDecoder& decoder, int64_t eagerlyCountedSize)
{
	_mode = Mode::Text;
	_backgroundSearch = std::make_unique<CBackgroundTextSearch>(bytes, decoder, CTextMatcher::WordChars::Unicode, CBackgroundTextSearch::LineCount::On, backgroundStepNotifier());
	_lineCountTarget = eagerlyCountedSize;
	_estimatedLineCount = estimatedLineCount(*bytes, decoder);
	_text.setSource(std::move(bytes), decoder);
	_bytes.reset();

	contentChanged();
}

std::function<void ()> CLightningFastViewerWidget::backgroundStepNotifier()
{
	return [this] { // Runs on the search's thread
		QMetaObject::invokeMethod(this, [this] { onBackgroundStepFinished(); }, Qt::QueuedConnection);
	};
}

void CLightningFastViewerWidget::onBackgroundStepFinished()
{
	if (_onBackgroundSearchAdvanced)
		_onBackgroundSearchAdvanced(); // First: a search goes on before the line count does

	if (!_text.isPaged())
		return;

	continueLineCount(false);
	if (lineNumberColumnWidth() != _lineLabelColumnWidth)
	{
		rebuildLineIndexIfNeeded();
		updateLayoutAndScrollBars();
		viewport()->update();
	}
}

void CLightningFastViewerWidget::continueLineCount(bool retryAfterFailure)
{
	_backgroundSearch->continueLineCount(_lineCountTarget, retryAfterFailure);
	if (_text.numberLines(_backgroundSearch->lineBreaks()))
		viewport()->update();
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
	if (_characterColumns.tabWidth() == tabWidth)
		return;

	_characterColumns.setTabWidth(tabWidth);
	_text.dropLines();
	rebuildLineIndexIfNeeded();
	updateLayoutAndScrollBars();
	viewport()->update();
}

void CLightningFastViewerWidget::contentChanged()
{
	endDrag(); // The selection a drag was building goes away with the content

	// Keyboard navigation never sets a region, so copying has to find a usable one from the start
	_selection = Selection{ .region = (_mode == Mode::Hex) ? Region::Hex : Region::Ascii };
	_shownBytes = {};
	_matchCounting.reset();
	_currentMatch.reset();
	_scrollBarMarks->setMarks(nullptr, std::nullopt);
	_topPosition = 0;
	_lastTopPosition = 0;
	_loadedRange = {};
	_wheelDelta = 0;
	_linesPerScrollStep = 1; // A paged text does not set it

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

	const qsizetype firstLine = firstVisibleLine();
	const qsizetype lastLine = qMin(firstLine + visibleLines() + 2, totalLines());

	const std::optional<MatchRange> match = markedMatch();
	_scrollBarMarks->setMarks(_highlightCountedMatches ? countedMatches() : nullptr, match);

	const auto drawReadFailure = [&] {
		painter.setPen(palette().color(QPalette::Text));
		painter.drawText(viewport()->rect(), Qt::AlignCenter, tr("The file could not be read"));
	};
	if (_text.isPaged() && !_visibleTextLoaded)
	{
		drawReadFailure();
		return;
	}

	const qsizetype matchLine = match ? lineOfOffset(match->start) : -1;
	if (matchLine >= firstLine && matchLine < lastLine)
		painter.fillRect(0, static_cast<int>(matchLine - firstLine) * _lineHeight, viewport()->width(), _lineHeight, SearchMatchStyle::currentLineBand(palette().color(QPalette::Base)));

	int y = 0;
	if (_mode == Mode::Text)
	{
		const TextColors colors = textColors(palette());
		for (qsizetype line = firstLine; line < lastLine; ++line, y += _lineHeight)
			drawTextLine(painter, colors, line, y);
	}
	else if (firstLine < lastLine)
	{
		const HexColors colors = hexColors(palette());
		const qsizetype firstByte = firstLine * _bytesPerLine;
		if (const std::optional<QByteArray>& bytes = bytesToShow(firstByte, qMin(lastLine * _bytesPerLine, contentSize()) - firstByte))
		{
			for (qsizetype line = firstLine; line < lastLine; ++line, y += _lineHeight)
				drawHexLine(painter, colors, QByteArrayView{ *bytes }.sliced((line - firstLine) * _bytesPerLine), line * _bytesPerLine, y);
		}
		else
			drawReadFailure();
	}

	if (match && match->length > 0 && firstLine < lastLine)
		drawCurrentMatchFrame(painter, *match, firstLine, lastLine);

	drawLineLabelColumn(painter, firstLine, lastLine);
}

void CLightningFastViewerWidget::drawCurrentMatchFrame(QPainter& painter, MatchRange match, qsizetype firstLine, qsizetype lastLine)
{
	// Only the lines painted are sure to be loaded
	const int64_t paintedEnd = _mode == Mode::Hex ? lastLine * _bytesPerLine : _text.lineEnd(lastLine - 1);
	const int64_t matchEnd = std::min<int64_t>(match.start + match.length, paintedEnd);
	if (match.start >= matchEnd)
		return;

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
			const qsizetype lastByte = qMin<qsizetype>(matchEnd - lineStart, _bytesPerLine) - 1;
			frameCells(line, hexColumnX(firstByte), hexColumnX(lastByte) + 2 * _charWidth);
			frameCells(line, _asciiStart + static_cast<int>(firstByte) * _charWidth, _asciiStart + static_cast<int>(lastByte + 1) * _charWidth);
		}
		else
		{
			const auto [fromColumn, toColumn] = _text.columnsOfRange(line, match.start, matchEnd);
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
		else if (const std::optional<int64_t> lineNumber = _text.line(line).logicalLineNumber())
			label = QString::number(*lineNumber);
		else
			continue;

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

	scrollByLines(autoScrollCells(_dragPos.y(), rect.top(), rect.bottom(), _lineHeight, visibleLines()));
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
			if (offset >= 0 && offset < contentSize())
			{
				const qsizetype lineStart = (offset / _bytesPerLine) * _bytesPerLine;
				_selection.selectRange(lineStart, qMin(_bytesPerLine, contentSize() - lineStart), region);
				_dragPos = event->pos();
				_dragging = true;
				viewport()->update();
			}
		}
		else
		{
			const qsizetype offset = textPosToOffset(event->pos());
			if (offset >= 0 && offset < contentSize())
			{
				const auto [first, last] = _text.wordAt(offset);
				_selection.selectRange(first, last - first + 1, Region::Ascii);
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

	const qsizetype maxOffset = contentSize() - 1;
	if (maxOffset < 0) // Empty content
	{
		QAbstractScrollArea::keyPressEvent(event);
		return;
	}

	static constexpr int navigationKeys[]{ Qt::Key_Left, Qt::Key_Right, Qt::Key_Up, Qt::Key_Down, Qt::Key_PageUp, Qt::Key_PageDown, Qt::Key_Home, Qt::Key_End };
	if (std::ranges::find(navigationKeys, event->key()) == std::end(navigationKeys))
	{
		QAbstractScrollArea::keyPressEvent(event);
		return;
	}

	const qsizetype cursorPos = _selection.hasCursor() ? _selection.cursor : 0;
	const bool toTextEnd = ctrlPressed && (event->key() == Qt::Key_Home || event->key() == Qt::Key_End); // Wherever the cursor is
	if (_mode == Mode::Text && !toTextEnd)
	{
		const bool byPage = event->key() == Qt::Key_PageUp || event->key() == Qt::Key_PageDown;
		if (!loadTextAround(cursorPos, byPage ? visibleLines() : 1))
			return;
	}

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
		newPos = _mode == Mode::Hex ? qMax(qsizetype(0), cursorPos - 1) : _text.previousCharacter(cursorPos);
		break;
	case Qt::Key_Right:
		newPos = _mode == Mode::Hex ? qMin(maxOffset, cursorPos + 1) : _text.nextCharacter(cursorPos);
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
			const qsizetype currentLine = _text.lineOfPosition(cursorPos);
			if (currentLine >= 0)
			{
				newPos = _text.lineStart(currentLine);
			}
		}
		break;
	case Qt::Key_End:
		if (ctrlPressed)
		{
			newPos = lastCellOffset();
		}
		else if (_mode == Mode::Hex)
		{
			qsizetype lineStart = (cursorPos / _bytesPerLine) * _bytesPerLine;
			newPos = qMin(maxOffset, lineStart + _bytesPerLine - 1);
		}
		else
		{
			// Find end of current line
			const qsizetype currentLine = _text.lineOfPosition(cursorPos);
			if (currentLine >= 0)
			{
				newPos = _text.previousCharacter(_text.lineEnd(currentLine));
			}
		}
		break;
	default:
		assert_unconditional_r("Not a navigation key");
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
	loadVisibleText(); // The cursor can be far from the text shown
}

void CLightningFastViewerWidget::wheelEvent(QWheelEvent* event)
{
	// The vertical scroll bar of a paged text counts bytes
	const int delta = event->angleDelta().y();
	if (!_text.isPaged() || qAbs(event->angleDelta().x()) > qAbs(delta))
	{
		QAbstractScrollArea::wheelEvent(event);
		return;
	}

	// As QScrollBar does it: pages with a modifier, no more than a page at a time, and a change of direction drops the started line
	const bool byPages = event->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier);
	if ((delta > 0 && _wheelDelta < 0) || (delta < 0 && _wheelDelta > 0))
		_wheelDelta = 0;
	_wheelDelta += delta * (byPages ? visibleLines() : QApplication::wheelScrollLines());
	const int lines = _wheelDelta / QWheelEvent::DefaultDeltasPerStep;
	_wheelDelta -= lines * QWheelEvent::DefaultDeltasPerStep;
	scrollByLines(-std::clamp(lines, -visibleLines(), visibleLines()));
	event->accept();
}

void CLightningFastViewerWidget::scrollContentsBy(int dx, int dy)
{
	QAbstractScrollArea::scrollContentsBy(dx, dy);

	// Else setTopPosition() has set the scroll bar
	if (_text.isPaged() && !_settingScrollRange && verticalScrollBar()->value() != scrollBarValueOf(_topPosition))
	{
		const int value = verticalScrollBar()->value();
		_topPosition = value == verticalScrollBar()->maximum() ? _lastTopPosition : value * _bytesPerScrollStep;
		loadVisibleText();
		// The line is shown from its start, and wrapping it anew must keep that part at the top. The scroll bar stays where the user has it.
		if (const qsizetype line = _text.lineOfPosition(_topPosition); line >= 0)
			_topPosition = _text.lineStart(line);
	}
}

void CLightningFastViewerWidget::onScrollBarAction(int action)
{
	if (!_text.isPaged())
		return;

	switch (action)
	{
	case QAbstractSlider::SliderSingleStepAdd:
		scrollByLines(1);
		break;
	case QAbstractSlider::SliderSingleStepSub:
		scrollByLines(-1);
		break;
	case QAbstractSlider::SliderPageStepAdd:
		scrollByLines(visibleLines());
		break;
	case QAbstractSlider::SliderPageStepSub:
		scrollByLines(-visibleLines());
		break;
	default:
		return; // The scroll bar's new value tells the position
	}
	verticalScrollBar()->setSliderPosition(verticalScrollBar()->value()); // In place of the one that the action set
}

void CLightningFastViewerWidget::scrollByLines(int lines)
{
	if (!_text.isPaged())
	{
		verticalScrollBar()->setValue(verticalScrollBar()->value() + lines);
		return;
	}

	if (_text.load(_topPosition, qMax(-lines, 0), qMax(lines, 0)))
		scrollToFirstLine(firstVisibleLine() + lines);
	else
		setTopPosition(_topPosition); // Tries to read the text shown again
}

int CLightningFastViewerWidget::scrollBarValueOf(int64_t topPosition) const
{
	return topPosition >= _lastTopPosition && _lastTopPosition > 0 ? verticalScrollBar()->maximum() : static_cast<int>(topPosition / _bytesPerScrollStep);
}

void CLightningFastViewerWidget::setTopPosition(int64_t position)
{
	_topPosition = std::min(position, _lastTopPosition);
	loadVisibleText();
	verticalScrollBar()->setValue(scrollBarValueOf(_topPosition));
	viewport()->update();
}

void CLightningFastViewerWidget::loadVisibleText()
{
	if (!_text.isPaged() || !_geometrySettled)
		return;

	const int linesAfter = visibleLines() + 2;
	_visibleTextLoaded = _text.load(_topPosition, 0, linesAfter);
	if (_visibleTextLoaded)
		_text.unloadFarFrom(_topPosition, 0, linesAfter);
	bool otherPagesLoaded = false; // Then the content can be read, and a line count that failed can go on
	if (const qsizetype lines = totalLines(); _visibleTextLoaded && lines > 0)
	{
		const std::pair loadedRange{ _text.lineStart(0), _text.lineEnd(lines - 1) };
		_lineCountTarget = std::max(_lineCountTarget, loadedRange.second);
		otherPagesLoaded = std::exchange(_loadedRange, loadedRange) != loadedRange;
	}
	continueLineCount(otherPagesLoaded);
	updateHorizontalScrollBar();
}

bool CLightningFastViewerWidget::loadTextAround(int64_t position, int lines)
{
	if (_text.load(position, lines, lines))
		return true;

	loadVisibleText();
	viewport()->update();
	return false;
}

qsizetype CLightningFastViewerWidget::totalLines() const
{
	if (_mode == Mode::Hex)
	{
		return (contentSize() + _bytesPerLine - 1) / _bytesPerLine;
	}
	else
	{
		return _text.lineCount();
	}
}

qsizetype CLightningFastViewerWidget::firstVisibleLine() const
{
	if (!_text.isPaged())
		return verticalScrollBar()->value() * _linesPerScrollStep;

	const qsizetype line = _text.lineOfPosition(_topPosition);
	if (line >= 0)
		return line;
	return totalLines() > 0 && _topPosition < _text.lineStart(0) ? -visibleLines() - 1 : totalLines();
}

void CLightningFastViewerWidget::scrollToFirstLine(qsizetype line)
{
	if (_text.isPaged())
	{
		if (totalLines() > 0)
			setTopPosition(_text.lineStart(std::clamp<qsizetype>(line, 0, totalLines() - 1)));
		return;
	}

	// The scroll bar bounds its value only after the conversion to int
	verticalScrollBar()->setValue(static_cast<int>(std::clamp<qsizetype>(line / _linesPerScrollStep, 0, verticalScrollBar()->maximum())));
}

const std::optional<QByteArray>& CLightningFastViewerWidget::bytesToShow(qsizetype offset, qsizetype count)
{
	if (_shownBytes.offset != offset || _shownBytes.count != count)
		_shownBytes = { .offset = offset, .count = count, .bytes = _bytes->read(offset, count) };

	return _shownBytes.bytes;
}

int CLightningFastViewerWidget::visibleLines() const
{
	return viewport()->height() / _lineHeight;
}

void CLightningFastViewerWidget::calculateHexLayout()
{
	// Sized for the last byte's offset rather than the last line's: _bytesPerLine is derived from this count
	_nDigits = decimalDigits(contentSize() - 1);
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

void CLightningFastViewerWidget::drawHexLine(QPainter& painter, const HexColors& colors, QByteArrayView bytes, qsizetype offset, int y)
{
	const int originX = contentOriginX();
	const int baseline = y + _fontMetrics.ascent();

	const qsizetype lineBytes = qMin(_bytesPerLine, bytes.size());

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
			const uint8_t byte = static_cast<uint8_t>(bytes[i]);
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
	const CPagedText::Line line = _text.line(lineIndex);
	const CWrappedText& text = line.text();
	const qsizetype lineEnd = text.lineEnd(line.index());
	const qsizetype textLength = text.text().size();
	const QChar* const textChars = text.text().constData();

	const int baseline = y + _fontMetrics.ascent();
	const int originX = contentOriginX();
	const qsizetype firstVisibleColumn = qMax(0, -originX / _charWidth);

	const CWrappedText::ColumnPosition start = text.positionBeforeColumn(line.index(), firstVisibleColumn);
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
		const int columns = _characterColumns.columnsForChar(ch, offset + 1 < textLength ? textChars[offset + 1] : QChar(), column);
		if (columns == 0)
			continue;

		if (column + columns <= firstVisibleColumn)
		{
			column += columns;
			continue;
		}

		const Highlight highlight = highlightAt(line.positionOf(offset));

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
	if (const Highlight highlight = textChars[lineEnd - 1] == u'\n' ? highlightAt(line.positionOf(lineEnd - 1)) : Highlight::None; highlight != Highlight::None)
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

	if (_text.isPaged())
		updatePagedScrollBar();
	else
		updateScrollBarByLines();
	updateHorizontalScrollBar();
}

void CLightningFastViewerWidget::updatePagedScrollBar()
{
	if (!_geometrySettled)
		return;

	// Unless the end of the text cannot be read: the rest may still be
	_lastTopPosition = _text.startOfLastLines(qMax(visibleLines(), 1)).value_or(qMax<int64_t>(contentSize() - 1, 0));
	_bytesPerScrollStep = _lastTopPosition / maxScrollSteps + 1;
	_settingScrollRange = true;
	verticalScrollBar()->setRange(0, static_cast<int>((_lastTopPosition + _bytesPerScrollStep - 1) / _bytesPerScrollStep));
	_settingScrollRange = false;
	setTopPosition(_topPosition);

	// The slider shows how much of the text is in view. Only the wheel over the scroll bar uses the single step: see onScrollBarAction().
	const qsizetype firstLine = firstVisibleLine();
	const qsizetype lastLine = qMin(firstLine + visibleLines(), totalLines() - 1);
	const int64_t visibleBytes = _visibleTextLoaded && lastLine > firstLine ? _text.lineStart(lastLine) - _text.lineStart(firstLine) : 0;
	const int pageStep = static_cast<int>(qMax<int64_t>(visibleBytes / _bytesPerScrollStep, 1));
	verticalScrollBar()->setPageStep(pageStep);
	verticalScrollBar()->setSingleStep(qMax(pageStep / qMax(visibleLines(), 1), 1));
}

void CLightningFastViewerWidget::updateScrollBarByLines()
{
	// A scroll bar's range is an int: in content of more lines than that, a step is several lines.
	// Scrolling reaches every line as long as a step is no more than the view shows: for hundreds of GB.
	const qsizetype topLine = firstVisibleLine();
	const qsizetype lastTopLine = qMax<qsizetype>(0, totalLines() - visibleLines());
	_linesPerScrollStep = lastTopLine / maxScrollSteps + 1;
	verticalScrollBar()->setRange(0, static_cast<int>((lastTopLine + _linesPerScrollStep - 1) / _linesPerScrollStep));
	scrollToFirstLine(topLine); // The same line, should _linesPerScrollStep have changed
	verticalScrollBar()->setPageStep(static_cast<int>(visibleLines() / _linesPerScrollStep));
	verticalScrollBar()->setSingleStep(1);
}

void CLightningFastViewerWidget::updateHorizontalScrollBar()
{
	const qsizetype contentWidth = (_mode == Mode::Hex)
		? _asciiStart + _charWidth * _bytesPerLine
		: (_text.maxLineColumns() + Layout::TEXT_HORIZONTAL_MARGIN_CHARS) * _charWidth;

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
	const qsizetype line = pos.y() / _lineHeight + firstVisibleLine();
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
	return qMin(offset, contentSize() - 1);
}

qsizetype CLightningFastViewerWidget::textPosToOffset(const QPoint& pos) const
{
	const qsizetype line = pos.y() / _lineHeight + firstVisibleLine();
	if (line < 0 || line >= totalLines())
		return -1;

	return _text.positionAtColumn(line, qMax<qsizetype>(0, (pos.x() - contentOriginX()) / _charWidth));
}

qsizetype CLightningFastViewerWidget::offsetLinesAway(qsizetype fromOffset, qsizetype lineDelta, qsizetype& column) const
{
	const qsizetype currentLine = _text.lineOfPosition(fromOffset);
	if (currentLine < 0)
		return fromOffset;

	if (column < 0)
		column = _text.columnOfPosition(currentLine, fromOffset);

	const qsizetype targetLine = qBound(qsizetype(0), currentLine + lineDelta, totalLines() - 1);
	return targetLine == currentLine ? fromOffset : _text.positionAtColumn(targetLine, column);
}

void CLightningFastViewerWidget::scrollToMatch(MatchRange match)
{
	if (_mode == Mode::Text && !loadTextAround(match.start, visibleLines()))
		return;
	const qsizetype line = lineOfOffset(match.start);
	if (line < 0)
		return;

	// Before scrolling, which changes the line's number in a paged text. The hex layout is fitted to the viewport width.
	const auto [fromColumn, toColumn] = _mode == Mode::Text ? _text.columnsOfRange(line, match.start, match.start + match.length) : std::pair<qsizetype, qsizetype>{};

	const qsizetype firstLine = firstVisibleLine();
	if (line < firstLine || line >= firstLine + visibleLines())
		scrollToFirstLine(line - SearchMatchStyle::contextAbove(visibleLines()));
	else
		loadVisibleText();

	if (_mode == Mode::Hex)
		return;

	const int fromX = static_cast<int>(fromColumn) * _charWidth;
	const int matchWidth = static_cast<int>(toColumn - fromColumn) * _charWidth;
	const int firstVisibleX = horizontalScrollBar()->value();
	const int visibleWidth = visibleContentWidth();
	if (fromX < firstVisibleX || fromX + matchWidth > firstVisibleX + visibleWidth)
		horizontalScrollBar()->setValue(fromX - qMax(0, visibleWidth - matchWidth) / 2);
}

qsizetype CLightningFastViewerWidget::lineOfOffset(qsizetype offset) const
{
	return _mode == Mode::Hex ? offset / _bytesPerLine : _text.lineOfPosition(offset);
}

void CLightningFastViewerWidget::ensureVisible(qsizetype offset)
{
	// With the lines between the top of the view and the offset loaded, those around it need not be
	const bool loadedFromTop = _text.lineOfPosition(offset) >= 0 && _text.lineOfPosition(_topPosition) >= 0;
	if (_mode == Mode::Text && !loadedFromTop && !loadTextAround(offset, visibleLines()))
		return;
	const qsizetype line = lineOfOffset(offset);
	if (line < 0)
		return;

	// Before scrolling, which changes the line's number in a paged text. The hex layout is fitted to the viewport width, so there is nothing to scroll to horizontally.
	const int x = _mode == Mode::Text ? static_cast<int>(_text.columnOfPosition(line, offset)) * _charWidth : 0;

	const qsizetype firstLine = firstVisibleLine();
	if (line < firstLine)
		scrollToFirstLine(line);
	else if (line >= firstLine + visibleLines())
		scrollToFirstLine(line - visibleLines() + _linesPerScrollStep);

	if (_mode == Mode::Hex)
		return;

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
	if (count > maxCopiedSize)
	{
		showNotice(tr("Too much to copy: the limit is %1 MB").arg(maxCopiedSize / (1024 * 1024)));
		return;
	}

	if (_mode == Mode::Text)
	{
		if (const std::optional<QString> text = _text.textBetween(start, start + count))
			QApplication::clipboard()->setText(*text);
		else
			showNotice(tr("The file could not be read"));
		return;
	}

	const std::optional<QByteArray> selectedBytes = _bytes->read(start, count);
	if (!selectedBytes)
	{
		showNotice(tr("The file could not be read"));
		return;
	}
	const QByteArrayView bytes{ *selectedBytes };

	if (format == Region::Hex)
	{
		QString hexStr;
		hexStr.reserve(count * Layout::HEX_CHARS_PER_BYTE);
		for (qsizetype i = 0; i < count; ++i)
		{
			const uint8_t byte = static_cast<uint8_t>(bytes[i]);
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
			const uint8_t byte = static_cast<uint8_t>(bytes[i]);
			asciiStr += isPrintableAscii(byte) ? QChar(byte) : QChar('.');
		}
		QApplication::clipboard()->setText(asciiStr);
	}
}

void CLightningFastViewerWidget::showNotice(const QString& message)
{
	if (!_notice)
		_notice = new CFadingNotice{ this };
	_notice->showMessage(message, viewport()->geometry());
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

void CLightningFastViewerWidget::rebuildLineIndexIfNeeded()
{
	if (_mode != Mode::Text)
		return;

	_lineLabelColumnWidth = lineNumberColumnWidth();

	if (!_geometrySettled)
		return;

	const qsizetype maxColumns = _wordWrap
		? qMax<qsizetype>(1, (visibleContentWidth() - _charWidth * Layout::TEXT_HORIZONTAL_MARGIN_CHARS) / _charWidth)
		: CWrappedText::noWrapping;
	_text.wrap(maxColumns);
}

int CLightningFastViewerWidget::lineNumberColumnWidth() const
{
	const int64_t maxLineNumber = _text.isPaged() ? std::max(_estimatedLineCount, _backgroundSearch->lineBreaks().countedLineBreaks() + 1) : _text.wholeText().logicalLineCount();
	return lineLabelColumnWidth(decimalDigits(maxLineNumber), _charWidth);
}

void CLightningFastViewerWidget::updateFontMetrics()
{
	_fontMetrics = QFontMetrics(font());
	_characterColumns.setFontMetrics(_fontMetrics);
	_lineHeight = _fontMetrics.height();
	_charWidth = _characterColumns.columnWidth();
	assert_r(_lineHeight > 0);

	// A character's exact width can be fractional: a long run drawn at that width would drift off the columns
	_paintFont = font();
	_paintFont.setLetterSpacing(QFont::AbsoluteSpacing, _charWidth - QFontMetricsF{ font() }.horizontalAdvance(u'0'));

	_glyphs = GlyphSubstitution::buildTable(_fontMetrics, _charWidth);
	_text.dropLines();
}

void CLightningFastViewerWidget::moveToStart()
{
	moveCursorTo(0);
}

void CLightningFastViewerWidget::moveToEnd()
{
	moveCursorTo(lastCellOffset());
}

int64_t CLightningFastViewerWidget::topPosition() const
{
	if (_text.isPaged())
		return _topPosition;

	const qsizetype line = firstVisibleLine();
	if (_mode == Mode::Hex)
		return line * _bytesPerLine;
	return line < totalLines() ? _text.lineStart(line) : 0;
}

void CLightningFastViewerWidget::scrollToPosition(int64_t position)
{
	if (contentSize() == 0)
		return;

	position = std::clamp<int64_t>(position, 0, contentSize() - 1);
	if (_mode == Mode::Text && !loadTextAround(position, 0))
		return;
	if (const qsizetype line = lineOfOffset(position); line >= 0)
		scrollToFirstLine(line);
}

qsizetype CLightningFastViewerWidget::lastCellOffset()
{
	const qsizetype last = qMax<qsizetype>(contentSize() - 1, 0);
	return _mode == Mode::Text && contentSize() > 0 && loadTextAround(last, 0) ? _text.characterStart(last) : last;
}

void CLightningFastViewerWidget::moveCursorTo(qsizetype offset)
{
	if (contentSize() == 0)
		return;

	_selection.placeCursor(offset);
	ensureVisible(offset);
	loadVisibleText();
	viewport()->update();
}

// The count of a literal searches this much between two checks of the deadline
static constexpr qsizetype countChunkSize = 1 << 20;

// Counts on from 'from' in chunks, checking the deadline between them. Returns the offset counting stopped at: text.size() when done.
static qsizetype countLiteralMatches(const CTextMatcher& matcher, const QString& text, qsizetype from, const CTextMatcher::OnMatch& onMatch, QDeadlineTimer deadline)
{
	while (from < text.size())
	{
		from = matcher.forEachMatch(text, from, std::min(text.size(), from + countChunkSize), onMatch).nextFrom;
		if (deadline.hasExpired())
			break;
	}

	return from;
}

// Nearest match to 'from' in the given direction. Only matches starting short of 'stopAt' count: below it forward, above it backward.
static CTextMatcher::Match nearestMatch(const CTextMatcher& matcher, const QString& text, qsizetype from, qsizetype stopAt, bool backward)
{
	return backward ? matcher.lastMatch(text, stopAt + 1, from + 1) : matcher.firstMatch(text, from, stopAt);
}

// The match searchFrom(from, stopAt) returns; with 'wrapAround', a miss searches again from the far end up to where the first search began.
// stopAt bounds the match starts: below it forward, above it backward. A searchFrom that cannot stop early may ignore it.
template <typename SearchFrom>
static std::pair<CTextMatcher::Match, FindResult> matchWithWrapAround(SearchFrom searchFrom, qsizetype from, qsizetype haystackSize, bool backward, bool wrapAround)
{
	const CTextMatcher::Match match = searchFrom(from, backward ? -1 : haystackSize);
	if (match.position >= 0)
		return { match, FindResult::Found };

	const qsizetype wrapFrom = backward ? haystackSize - 1 : 0;
	if (!wrapAround || from == wrapFrom) // A first search starting at the far end already covered everything
		return { match, match.gaveUp ? FindResult::GaveUp : FindResult::NotFound };

	const CTextMatcher::Match wrappedMatch = searchFrom(wrapFrom, from);
	if (wrappedMatch.position >= 0)
		return { wrappedMatch, FindResult::FoundAfterWrapAround };
	return { wrappedMatch, match.gaveUp || wrappedMatch.gaveUp ? FindResult::GaveUp : FindResult::NotFound };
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

template <typename SearchFrom>
FindResult CLightningFastViewerWidget::goToNearestMatch(SearchFrom searchFrom, bool backward, bool wrapAround)
{
	const qsizetype size = contentSize();
	const auto [match, result] = matchWithWrapAround(searchFrom, searchStartOffset(backward, size), size, backward, wrapAround);
	if (isFound(result))
		setCurrentMatch(match.position, match.length);
	return result;
}

FindResult CLightningFastViewerWidget::find(const QString& exp, QTextDocument::FindFlags options, bool wrapAround)
{
	if (exp.isEmpty())
		return FindResult::NotFound;

	if (const std::optional<FindResult> result = findCountedMatch(exp, options, wrapAround))
		return *result;

	if (searchesInBackground())
		return startBackgroundFind(exp, options, wrapAround);

	const bool backward = options & QTextDocument::FindBackward;
	const CTextMatcher matcher{ exp, options };
	return goToNearestMatch([&](qsizetype from, qsizetype stopAt) { return nearestMatch(matcher, _text.wholeText().text(), from, stopAt, backward); }, backward, wrapAround);
}

FindResult CLightningFastViewerWidget::find(const QRegularExpression& exp, QTextDocument::FindFlags options, bool wrapAround)
{
	if (!exp.isValid() || exp.pattern().isEmpty())
		return FindResult::NotFound;

	if (const std::optional<FindResult> result = findCountedMatch(withCaseSensitivity(exp, options), options, wrapAround))
		return *result;

	if (searchesInBackground())
		return startBackgroundFind(exp, options, wrapAround);

	const bool backward = options & QTextDocument::FindBackward;
	const CTextMatcher matcher{ exp, options };

	// The matches that a regex search for whole words steps through depend on where it starts, so after wrapping around there may be one where the first search found none
	const auto searchFrom = [&](qsizetype from, qsizetype /*stopAt*/) { return nearestMatch(matcher, _text.wholeText().text(), from, backward ? -1 : _text.wholeText().text().size(), backward); };
	return goToNearestMatch(searchFrom, backward, wrapAround);
}

FindResult CLightningFastViewerWidget::startBackgroundFind(const MatchCounting::Pattern& pattern, QTextDocument::FindFlags options, bool wrapAround)
{
	if (_matchCounting)
		_matchCounting->readFailed = false; // The count that follows the find tries again too

	const bool backward = options & QTextDocument::FindBackward;
	// A backward match may start at searchStartOffset(), and the search takes the position it must start before
	_backgroundSearch->startFind(pattern, options, searchStartOffset(backward, contentSize()) + (backward ? 1 : 0), wrapAround);
	return FindResult::Searching;
}

bool CLightningFastViewerWidget::searchesInBackground() const
{
	return _backgroundSearch != nullptr;
}

FindResult CLightningFastViewerWidget::continueFind()
{
	assert_and_return_r(_backgroundSearch && _backgroundSearch->findInProgress(), FindResult::NotFound);

	const auto [result, match] = _backgroundSearch->continueFind();
	if (isFound(result))
		setCurrentMatch(match.start, match.length);
	return result;
}

double CLightningFastViewerWidget::findProgress() const
{
	return _backgroundSearch ? _backgroundSearch->findProgress() : 0.0;
}

void CLightningFastViewerWidget::stopFind()
{
	if (_backgroundSearch)
		_backgroundSearch->stopFind();
}

void CLightningFastViewerWidget::setOnBackgroundSearchAdvanced(std::function<void ()> onAdvanced)
{
	_onBackgroundSearchAdvanced = std::move(onAdvanced);
}

MatchCount CLightningFastViewerWidget::countMatches(const QString& exp, QTextDocument::FindFlags options, QDeadlineTimer deadline)
{
	if (exp.isEmpty())
		return MatchCount{};

	MatchCounting& counting = matchCountingFor(exp, options);
	if (searchesInBackground())
		return continueBackgroundCount(counting);

	const CTextMatcher matcher{ exp, options };
	return continueMatchCount(counting, [&](qsizetype from, auto onMatch) { return countLiteralMatches(matcher, _text.wholeText().text(), from, onMatch, deadline); });
}

MatchCount CLightningFastViewerWidget::countMatches(const QRegularExpression& exp, QTextDocument::FindFlags options, QDeadlineTimer deadline)
{
	if (!exp.isValid() || exp.pattern().isEmpty())
		return MatchCount{};

	MatchCounting& counting = matchCountingFor(withCaseSensitivity(exp, options), options);
	if (searchesInBackground())
		return continueBackgroundCount(counting);

	const CTextMatcher matcher{ exp, options };
	return continueMatchCount(counting, [&](qsizetype from, auto onMatch) {
		// Checks the deadline between matches: a long stretch without one is searched to its end.
		// Never stops at 'from' itself: an empty match there is the one the call resumed at, and the next call would find it again.
		const auto [countedUpTo, gaveUp] = matcher.forEachMatch(_text.wholeText().text(), from, _text.wholeText().text().size(), onMatch, [from, deadline](qsizetype nextFrom) { return nextFrom > from && deadline.hasExpired(); });
		counting.gaveUp = gaveUp;
		return countedUpTo;
	});
}

MatchCount CLightningFastViewerWidget::continueBackgroundCount(MatchCounting& counting)
{
	const size_t storedBefore = counting.matches->size();
	_backgroundSearch->continueCount(counting);
	updateIfMoreMatchesShown(counting, storedBefore);
	return matchCountOf(counting);
}

void CLightningFastViewerWidget::updateIfMoreMatchesShown(const MatchCounting& counting, size_t storedBefore)
{
	if (_highlightCountedMatches && counting.matches->size() != storedBefore)
		viewport()->update();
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
		const qsizetype to = std::min<qsizetype>(matchEnd + contextLength, contentSize());
		QString excerpt = QString::fromLatin1(_bytes->read(from, to - from).value_or(QByteArray{}));
		for (QChar& ch : excerpt)
		{
			if (ch.unicode() < 0x20 || ch.unicode() >= 0x7F)
				ch = QLatin1Char{ '.' };
		}
		return { tr("offset %1").arg(match.start), excerpt, match.start - from, match.length };
	}

	const auto textBetween = [this](int64_t from, int64_t to) { return _text.textBetween(std::max<int64_t>(from, 0), std::min<int64_t>(to, contentSize())).value_or(QString{}); };
	const qsizetype contextSize = contextLength * CTextBlockDecoder::maxCharBytes; // Enough in bytes too
	const auto isLineBreak = [](QChar ch) { return ch == QLatin1Char{ '\n' } || ch == QLatin1Char{ '\r' }; };
	QString before = textBetween(match.start - contextSize, match.start).right(contextLength);
	before.remove(0, std::find_if(before.crbegin(), before.crend(), isLineBreak).base() - before.cbegin());
	QString after = textBetween(matchEnd, matchEnd + contextSize).left(contextLength);
	after.truncate(std::find_if(after.cbegin(), after.cend(), isLineBreak) - after.cbegin());
	const QString matchText = textBetween(match.start, matchEnd);

	QString location;
	if (_text.isPaged())
	{
		const std::optional<int64_t> lineBreaksBefore = _backgroundSearch->lineBreaks().lineBreaksBefore(match.start);
		location = lineBreaksBefore ? tr("line %1").arg(*lineBreaksBefore + 1) : tr("offset %1").arg(match.start);
	}
	else if (const qsizetype line = _text.lineOfPosition(match.start); line >= 0)
		location = tr("line %1").arg(_text.wholeText().logicalLineNumber(line));
	return { location, before + matchText + after, before.size(), matchText.size() };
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
	if (_mode == Mode::Hex)
		return _bytes ? static_cast<qsizetype>(_bytes->size()) : 0;
	return static_cast<qsizetype>(_text.size());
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

	updateIfMoreMatchesShown(counting, storedBefore);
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

	if (isFound(found->first))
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
