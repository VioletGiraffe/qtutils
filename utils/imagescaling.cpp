#include "imagescaling.h"
#include "assert/advanced_assert.h"

#include <algorithm>
#include <utility>

static ImageScaleFunction g_applicationImageScaler = scaleWithQt;

void scaleWithQt(QImage& dest, const QImage& source, const QRect& srcRect, ScaleFilter filter)
{
	const Qt::TransformationMode mode = filter == ScaleFilter::NearestNeighbor ? Qt::FastTransformation : Qt::SmoothTransformation;
	dest = (srcRect.isEmpty() ? source : source.copy(srcRect)).scaled(dest.size(), Qt::IgnoreAspectRatio, mode);
}

ScaleFilter areaFilterIfShrinking(QSize srcSize, QSize destSize) noexcept
{
	return destSize.width() < srcSize.width() || destSize.height() < srcSize.height() ? ScaleFilter::Area : ScaleFilter::Auto;
}

void setApplicationImageScaler(ImageScaleFunction scaler)
{
	g_applicationImageScaler = scaler ? std::move(scaler) : ImageScaleFunction{ scaleWithQt };
}

QImage scaledImage(const QImage& image, const QSize& targetSize)
{
	if (image.size() == targetSize)
		return image;

	QImage scaled{ targetSize, image.format() };
	g_applicationImageScaler(scaled, image, QRect{}, areaFilterIfShrinking(image.size(), targetSize));
	return scaled;
}

QImage scaledDownToFit(const QImage& image, const int maxSize)
{
	if (image.width() <= maxSize && image.height() <= maxSize)
		return image;

	return scaledImage(image, image.size().scaled(maxSize, maxSize, Qt::KeepAspectRatio).expandedTo({ 1, 1 }));
}

ScaleFilter displayScaleFilter(QSize srcSize, QSize destSize, qreal devicePixelRatio, ScaleFilter filter)
{
	const qreal magnification = std::min(qreal(destSize.width()) / srcSize.width(), qreal(destSize.height()) / srcSize.height()) / devicePixelRatio;
	return magnification >= 3.0 ? ScaleFilter::NearestNeighbor : filter;
}

void resizeForDisplay(QImage& dest, const QImage& source, const QRect& srcRect, qreal devicePixelRatio, const ImageScaleFunction& scaler, ScaleFilter filter)
{
	assert_and_return_r(scaler, );
	scaler(dest, source, srcRect, displayScaleFilter(srcRect.isEmpty() ? source.size() : srcRect.size(), dest.size(), devicePixelRatio, filter));
}
