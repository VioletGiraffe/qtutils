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
// dest arrives in the source's format or in its premultiplied variant. An implementation may change its format or replace it,
// and only its pixels are defined on return: the source's device pixel ratio and color space may be missing.
using ImageScaleFunction = std::function<void (QImage& dest, const QImage& source, const QRect& srcRect, ScaleFilter filter)>;

// An ImageScaleFunction through QImage::scaled: Qt::FastTransformation for NearestNeighbor, Qt::SmoothTransformation otherwise. Replaces dest.
void scaleWithQt(QImage& dest, const QImage& source, const QRect& srcRect, ScaleFilter filter);

// Area if destSize is smaller than srcSize on either axis, otherwise Auto
[[nodiscard]] ScaleFilter areaFilterIfShrinking(QSize srcSize, QSize destSize) noexcept;

// The scaler for scaledImage(), scaledDownToFit() and CExactSizeIconEngine; scaleWithQt() until this is called, or if scaler is empty.
// Must be called before another thread scales images, and scaler must be thread-safe.
// Each binary that links this library has its own: a plugin does not get the application's.
void setApplicationImageScaler(ImageScaleFunction scaler);

// The image scaled to targetSize by the application's scaler with areaFilterIfShrinking()'s filter. The image itself if it has that size.
// The device pixel ratio and color space of the result are undefined.
[[nodiscard]] QImage scaledImage(const QImage& image, const QSize& targetSize);

// The image scaled down by scaledImage() to fit in a square of maxSize pixels; the image itself if it already fits
[[nodiscard]] QImage scaledDownToFit(const QImage& image, int maxSize);

// The filter for showing srcSize at destSize on a screen of devicePixelRatio: NearestNeighbor when magnifying 3x or more in logical
// pixels on both axes, since the source pixels then show plainly; filter otherwise.
[[nodiscard]] ScaleFilter displayScaleFilter(QSize srcSize, QSize destSize, qreal devicePixelRatio, ScaleFilter filter = ScaleFilter::Auto);

// Scales with displayScaleFilter()'s filter through scaler. Requires a scaler: scaleWithQt for Qt's own scaling.
void resizeForDisplay(QImage& dest, const QImage& source, const QRect& srcRect, qreal devicePixelRatio, const ImageScaleFunction& scaler,
	ScaleFilter filter = ScaleFilter::Auto);
