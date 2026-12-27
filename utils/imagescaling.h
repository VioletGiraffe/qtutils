#pragma once

#include "compiler/compiler_warnings_control.h"

DISABLE_COMPILER_WARNINGS
#include <QImage>
#include <QRect>
#include <QSize>
RESTORE_COMPILER_WARNINGS

#include <functional>

// Auto is the scaler's own choice
enum class ScaleFilter { Auto, NearestNeighbor, Area, Bicubic, Lanczos3 };

// Scales srcRect of source into dest, which arrives at the target size. An empty srcRect means the whole source.
// An implementation may replace dest, so its format is not guaranteed on return.
using ImageScaleFunction = std::function<void (QImage& dest, const QImage& source, const QRect& srcRect, ScaleFilter filter)>;

// An ImageScaleFunction through QImage::scaled: Qt::FastTransformation for NearestNeighbor, Qt::SmoothTransformation otherwise. Replaces dest.
void scaleWithQt(QImage& dest, const QImage& source, const QRect& srcRect, ScaleFilter filter);

// The image scaled down to fit in a square of maxSize pixels, with scaleWithQt()'s smooth filter; the image itself if it already fits
[[nodiscard]] QImage scaledDownToFit(const QImage& image, int maxSize);

// The filter for showing srcSize at destSize on a screen of devicePixelRatio: NearestNeighbor when magnifying 3x or more in logical
// pixels on both axes, since the source pixels then show plainly; filter otherwise.
[[nodiscard]] ScaleFilter displayScaleFilter(QSize srcSize, QSize destSize, qreal devicePixelRatio, ScaleFilter filter = ScaleFilter::Auto);

// Scales with displayScaleFilter()'s filter through scaler. Requires a scaler: scaleWithQt for Qt's own scaling.
void resizeForDisplay(QImage& dest, const QImage& source, const QRect& srcRect, qreal devicePixelRatio, const ImageScaleFunction& scaler,
	ScaleFilter filter = ScaleFilter::Auto);
