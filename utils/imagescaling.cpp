#include "imagescaling.h"
#include "assert/advanced_assert.h"

#include <algorithm>

void scaleWithQt(QImage& dest, const QImage& source, const QRect& srcRect, ScaleFilter filter)
{
	const Qt::TransformationMode mode = filter == ScaleFilter::NearestNeighbor ? Qt::FastTransformation : Qt::SmoothTransformation;
	dest = (srcRect.isEmpty() ? source : source.copy(srcRect)).scaled(dest.size(), Qt::IgnoreAspectRatio, mode);
}

ScaleFilter displayScaleFilter(QSize srcSize, QSize destSize, qreal devicePixelRatio)
{
	const qreal magnification = std::min(qreal(destSize.width()) / srcSize.width(), qreal(destSize.height()) / srcSize.height()) / devicePixelRatio;
	return magnification >= 3.0 ? ScaleFilter::NearestNeighbor : ScaleFilter::Auto;
}

void resizeForDisplay(QImage& dest, const QImage& source, const QRect& srcRect, qreal devicePixelRatio, const ImageScaleFunction& scaler)
{
	assert_and_return_r(scaler, );
	scaler(dest, source, srcRect, displayScaleFilter(srcRect.isEmpty() ? source.size() : srcRect.size(), dest.size(), devicePixelRatio));
}
