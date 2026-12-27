#pragma once

#include "compiler/compiler_warnings_control.h"

DISABLE_COMPILER_WARNINGS
#include <QIcon>
#include <QIconEngine>
#include <QImage>
#include <QPixmap>
RESTORE_COMPILER_WARNINGS

#include <array>
#include <functional>
#include <stddef.h>
#include <variant>

// Renders its source at the exact size in screen pixels each consumer asks for, and paints the result 1:1: QIcon::paint rounds the
// icon's size to logical pixels first, and then resamples a finished image to fit, or enlarges a small one without smoothing.
// One scale, straight from the original. The aspect ratio is preserved, the rest of the requested rect stays transparent.
// The DPR metadata of images, the source's and the scaler's, is ignored: they are treated as raw pixels.
// The application style generates mode variants; On and Off share the same source.
class CExactSizeIconEngine final : public QIconEngine
{
public:
	// Scales `source` to exactly `targetSize`, which already carries the source's aspect ratio.
	using ScaleFunction = std::function<QImage (const QImage& source, const QSize& targetSize)>;

	// What becomes of a source smaller than the requested size
	enum class SmallSource {
		Enlarge, // To the requested size
		KeepSize, // Its pixels are logical pixels: enlarged by the screen's scale only
	};

	// scale: scaledImage() if empty.
	// scaledCopy: scaledDownToFit() of the source, made on another thread for example. Used instead of `scale` for the first request of
	// its size: maxSize must be the side of the painted square in screen pixels, rounded to the nearest.
	explicit CExactSizeIconEngine(QImage source, SmallSource smallSource, ScaleFunction scale = {}, QImage scaledCopy = {});
	// For an icon with several sizes, or drawn at any size: it chooses the best one for a request, and scales that one down itself.
	// Not for Qt's Windows file icons with KeepSize: they report standard sizes, not the image's own, so a small one is enlarged to the requested size.
	explicit CExactSizeIconEngine(QIcon source, SmallSource smallSource);

	[[nodiscard]] QIconEngine* clone() const override;
	[[nodiscard]] bool isNull() override;

	// Neither actualSize() nor availableSizes() is overridden: the base actualSize() reports the requested size,
	// which is exactly what gets rendered, and an empty size list is what lets each consumer ask for the sizes it
	// needs - the XCB plugin falls back to 16/32/64/128, a Wayland compositor to the ones it advertised.
	[[nodiscard]] QPixmap scaledPixmap(const QSize& size, QIcon::Mode mode, QIcon::State state, qreal scale) override;
	[[nodiscard]] QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State state) override;

	void paint(QPainter* painter, const QRect& rect, QIcon::Mode mode, QIcon::State state) override;

	// The source image, the scaled copy and the renders kept. Grows as the icon is shown. The images inside a source QIcon are not counted.
	[[nodiscard]] qsizetype heldImageBytes() const;

private:
	// targetSize: `size` in screen pixels
	[[nodiscard]] QImage renderFitted(const QSize& size, qreal scale, const QSize& targetSize);

private:
	struct Render {
		QPixmap pixmap; // Null in an unused entry
		QIcon::Mode mode = QIcon::Normal;
		qreal scale = 0;
		qint64 paletteKey = 0; // The style can take a mode's colours from the palette, and so can a source QIcon
	};

	std::variant<QImage, QIcon> _source;
	SmallSource _smallSource;
	ScaleFunction _scale;
	QImage _scaledCopy; // Null once used
	// Two: an icon can be on screen at two sizes at once. No more: a view resized by dragging asks for a new size at every step.
	std::array<Render, 2> _latestRenders;
	size_t _olderRender = 0;
};
