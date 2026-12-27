#include "utils/cexactsizeiconengine.h"
#include "utils/imagescaling.h"
#include "qtcore_helpers/catch_qt.hpp"


// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QColor>
#include <QIcon>
#include <QImage>
#include <QPixmap>
#include <QRect>
#include <QSize>
RESTORE_COMPILER_WARNINGS

#include <optional>

TEST_CASE("displayScaleFilter switches to nearest neighbor at 3x logical magnification", "[imagescaling]")
{
	const QSize src{ 6, 3 };
	CHECK(displayScaleFilter(src, { 4, 3 }, 1.0) == ScaleFilter::Auto);
	CHECK(displayScaleFilter(src, { 18, 9 }, 1.0) == ScaleFilter::NearestNeighbor); // 3x on both axes
	CHECK(displayScaleFilter(src, { 18, 8 }, 1.0) == ScaleFilter::Auto);            // 3x on one axis only
	CHECK(displayScaleFilter(src, { 18, 9 }, 2.0) == ScaleFilter::Auto);            // 1.5x in logical pixels
	CHECK(displayScaleFilter(src, { 36, 18 }, 2.0) == ScaleFilter::NearestNeighbor);

	CHECK(displayScaleFilter(src, { 4, 3 }, 1.0, ScaleFilter::Area) == ScaleFilter::Area);
	CHECK(displayScaleFilter(src, { 18, 9 }, 1.0, ScaleFilter::Area) == ScaleFilter::NearestNeighbor);
}

TEST_CASE("scaledImage uses the application's scaler with Area to shrink and Auto to enlarge", "[imagescaling]")
{
	QImage source(6, 3, QImage::Format_RGB32);
	source.fill(Qt::red);
	source.setPixelColor(2, 1, Qt::blue);
	REQUIRE(scaledImage(source, { 4, 2 }) == source.scaled(4, 2, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)); // None set yet

	std::optional<ScaleFilter> requestedFilter;
	setApplicationImageScaler([&](QImage& dest, const QImage&, const QRect& srcRect, ScaleFilter filter) {
		CHECK(srcRect.isEmpty());
		requestedFilter = filter;
		dest.fill(Qt::green);
	});
	const auto filterFor = [&](const QSize& targetSize) {
		requestedFilter.reset();
		CHECK(scaledImage(source, targetSize).size() == targetSize);
		return requestedFilter;
	};
	CHECK(filterFor({ 4, 2 }) == ScaleFilter::Area);
	CHECK(filterFor({ 4, 3 }) == ScaleFilter::Area);
	CHECK(filterFor({ 12, 6 }) == ScaleFilter::Auto);
	CHECK_FALSE(filterFor({ 6, 3 })); // Not scaled
	CHECK(scaledImage(source, { 6, 3 }) == source);

	CHECK(scaledDownToFit(source, 4).pixelColor(0, 0) == Qt::green);
	CHECK(scaledDownToFit(source, 4).size() == QSize{ 4, 2 });
	const QIcon icon{ new CExactSizeIconEngine{ source, CExactSizeIconEngine::SmallSource::Enlarge } };
	CHECK(icon.pixmap(QSize{ 12, 6 }, 1.0).toImage().pixelColor(0, 0) == Qt::green);

	setApplicationImageScaler({});
	CHECK(scaledImage(source, { 4, 2 }) == source.scaled(4, 2, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
}

TEST_CASE("resizeForDisplay scales with displayScaleFilter's filter", "[imagescaling]")
{
	QImage source(6, 3, QImage::Format_RGB32);
	for (int y = 0; y < source.height(); ++y)
		for (int x = 0; x < source.width(); ++x)
			source.setPixelColor(x, y, QColor(x * 40, y * 80, (x + y) * 25));

	SECTION("Through the scaler, with its source rectangle")
	{
		std::optional<ScaleFilter> requestedFilter;
		QRect requestedRect;
		const ImageScaleFunction scaler = [&](QImage&, const QImage&, const QRect& srcRect, ScaleFilter filter) {
			requestedFilter = filter;
			requestedRect = srcRect;
		};

		const QRect srcRect{ 1, 0, 3, 3 };
		QImage dest(9, 9, QImage::Format_RGB32);
		resizeForDisplay(dest, source, srcRect, 1.0, scaler);
		CHECK(requestedFilter == ScaleFilter::NearestNeighbor);
		CHECK(requestedRect == srcRect);

		resizeForDisplay(dest, source, srcRect, 2.0, scaler);
		CHECK(requestedFilter == ScaleFilter::Auto);

		resizeForDisplay(dest, source, srcRect, 2.0, scaler, ScaleFilter::Area);
		CHECK(requestedFilter == ScaleFilter::Area);
	}

	SECTION("Through scaleWithQt")
	{
		const QImage fast = source.scaled(18, 9, Qt::IgnoreAspectRatio, Qt::FastTransformation);
		const QImage smooth = source.scaled(18, 9, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
		REQUIRE(fast != smooth);

		QImage dest(18, 9, QImage::Format_RGB32);
		resizeForDisplay(dest, source, {}, 1.0, scaleWithQt);
		CHECK(dest == fast);

		dest = QImage(18, 9, QImage::Format_RGB32);
		resizeForDisplay(dest, source, {}, 2.0, scaleWithQt);
		CHECK(dest == smooth);
	}
}
