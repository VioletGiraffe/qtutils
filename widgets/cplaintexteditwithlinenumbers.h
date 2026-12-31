#pragma once
#include "compiler/compiler_warnings_control.h"

DISABLE_COMPILER_WARNINGS
#include <QPlainTextEdit>
RESTORE_COMPILER_WARNINGS

class CPlainTextEditWithLineNumbers : public QPlainTextEdit
{
public:
	explicit CPlainTextEditWithLineNumbers(QWidget *parent = nullptr) noexcept;

	void lineNumberAreaPaintEvent(QPaintEvent *event);
	[[nodiscard]] int lineNumberAreaWidth() const;

	struct TextPosition
	{
		int blockNumber = 0;
		int positionInBlock = 0;
	};

	// The start of the line at the top of the view. The scroll bar's value is no substitute for it once the text is replaced or wraps anew:
	// it counts lines, and a paragraph that is not laid out yet counts as one.
	[[nodiscard]] TextPosition topPosition() const;
	// Brings the line that holds the position to the top, or the closest one in a text that has become shorter
	void scrollTo(TextPosition position);

protected:
	void resizeEvent(QResizeEvent *event) override;
	void changeEvent(QEvent *event) override;

private:
	// Wrapping the text anew changes how many lines are above the view, and a scroll range that gets shorter would move the view
	template <typename Change>
	void keepTopLineDuring(Change change);
	[[nodiscard]] bool isInTopLine(TextPosition position) const;

	void updateLineNumberAreaWidth();
	void updateLineNumberAreaGeometry();
	// Mirrors the viewport update QPlainTextEdit reports: dy is the distance it scrolled, 0 for a repaint in place
	void updateLineNumberArea(const QRect& rect, int dy);

private:
	QWidget *_lineNumberArea = nullptr;
	// The position keepTopLineDuring() last kept in the top line. Kept again while it is there: going by the line's start each time,
	// many changes in a row would move the view up to the paragraph's start.
	TextPosition _keptPosition;
	int _lineNumberAreaWidth = 0; // the viewport's left margin, and so the number area's width
};
