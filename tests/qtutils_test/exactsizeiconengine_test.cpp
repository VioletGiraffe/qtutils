#include "utils/cexactsizeiconengine.h"
#include "utils/imagescaling.h"
#include "qtcore_helpers/catch_qt.hpp"


// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QIcon>
#include <QImage>
#include <QPainter>
#include <QPixmap>
#include <QPoint>
#include <QRandomGenerator>
#include <QRect>
#include <QSize>
RESTORE_COMPILER_WARNINGS

#include <utility>

using SmallSource = CExactSizeIconEngine::SmallSource;

static constexpr qreal screenScales[]{ 1.0, 1.25, 1.5, 1.75, 2.0 };

// Opaque noise: any resampling changes it
static QImage noise(const QSize size)
{
	QImage image{ size, QImage::Format_ARGB32_Premultiplied };
	QRandomGenerator random{ 1 };
	for (int y = 0; y < image.height(); ++y)
	{
		for (int x = 0; x < image.width(); ++x)
			image.setPixel(x, y, 0xFF000000u | (random.generate() & 0xFFFFFFu));
	}
	return image;
}

static QImage smoothScaled(const QImage& image, const QSize size)
{
	return image.scaled(size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
}

// The screen pixels of a square of `extent` logical pixels, painted as an item view paints an icon
static QImage painted(const QIcon& icon, const int extent, const qreal screenScale)
{
	static constexpr int margin = 8; // A whole number of screen pixels at every one of screenScales
	QImage screen{ QSize{ extent + 2 * margin, extent + 2 * margin } * screenScale, QImage::Format_ARGB32_Premultiplied };
	screen.setDevicePixelRatio(screenScale);
	screen.fill(Qt::transparent);
	{
		QPainter painter{ &screen };
		icon.paint(&painter, QRect{ margin, margin, extent, extent }, Qt::AlignCenter);
	}

	screen.setDevicePixelRatio(1.0);
	return screen.copy(QRect{ QPoint{ margin, margin } * screenScale, QSize{ extent, extent } * screenScale });
}

// The image alone, centred on a transparent square
static QImage centred(const QImage& image, const QSize square)
{
	QImage result{ square, QImage::Format_ARGB32_Premultiplied };
	result.fill(Qt::transparent);
	QPainter{ &result }.drawImage(QPoint{ (square.width() - image.width()) / 2, (square.height() - image.height()) / 2 }, image);
	return result;
}

TEST_CASE("Exact size icon: an image made for the screen is painted pixel for pixel", "[exactsizeicon]")
{
	const QSize shapes[]{ { 6000, 4000 }, { 4000, 6000 }, { 4032, 3024 }, { 1920, 1080 }, { 2000, 2000 }, { 1920, 803 }, { 4000, 3 } };
	for (const qreal screenScale : screenScales)
	{
		// 150 logical pixels are not a whole number of screen pixels at 1.25 and 1.75
		for (const int extent : { 16, 64, 96, 128, 150, 256 })
		{
			const QSize square = QSize{ extent, extent } * screenScale;
			for (const QSize shape : shapes)
			{
				INFO("Screen scale " << screenScale << ", extent " << extent << ", shape " << shape.width() << "x" << shape.height());
				const QImage image = noise(shape.scaled(square, Qt::KeepAspectRatio).expandedTo({ 1, 1 }));
				const QIcon icon{ new CExactSizeIconEngine{ image, SmallSource::KeepSize } };
				CHECK(painted(icon, extent, screenScale) == centred(image, square));
			}
		}
	}
}

TEST_CASE("Exact size icon: every size is scaled from the original", "[exactsizeicon]")
{
	const QImage original = noise({ 768, 512 });
	// Made for a screen of scale 1.5
	const QIcon icon{ new CExactSizeIconEngine{ original, SmallSource::KeepSize, {}, smoothScaled(original, { 192, 192 }) } };
	for (const qreal screenScale : screenScales)
	{
		INFO("Screen scale " << screenScale);
		const QSize square = QSize{ 128, 128 } * screenScale;
		CHECK(painted(icon, 128, screenScale) == centred(smoothScaled(original, square), square));
	}
}

TEST_CASE("Exact size icon: a scaled copy made beforehand is painted at its size only", "[exactsizeicon]")
{
	QImage copy{ 64, 64, QImage::Format_ARGB32_Premultiplied };
	copy.fill(Qt::red);
	const QImage original = noise({ 256, 256 });
	const QIcon icon{ new CExactSizeIconEngine{ original, SmallSource::KeepSize, {}, copy } };
	CHECK(painted(icon, 96, 1.0) == smoothScaled(original, { 96, 96 }));
	CHECK(painted(icon, 64, 1.0) == copy);
}

TEST_CASE("Exact size icon: scaledDownToFit() makes the copy the engine looks for", "[exactsizeicon]")
{
	int scalerCalls = 0;
	const auto countingScaler = [&scalerCalls](const QImage& source, const QSize& size) {
		++scalerCalls;
		return source.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
	};
	for (const QSize shape : { QSize{ 768, 512 }, QSize{ 431, 768 }, QSize{ 768, 768 }, QSize{ 1000, 2 } })
	{
		const QImage original = noise(shape);
		for (const qreal screenScale : { 1.0, 1.1, 1.15, 1.2, 1.25, 1.5, 1.75, 2.0 })
		{
			for (const int extent : { 64, 96, 128, 192, 227, 256 })
			{
				INFO("Screen scale " << screenScale << ", extent " << extent << ", shape " << shape.width() << "x" << shape.height());
				const QImage copy = scaledDownToFit(original, qRound(extent * screenScale));
				CExactSizeIconEngine engine{ original, SmallSource::KeepSize, countingScaler, copy };
				CHECK(!engine.scaledPixmap({ extent, extent }, QIcon::Normal, QIcon::Off, screenScale).isNull());
				CHECK(scalerCalls == 0);
			}
		}
	}
}

// A scaler may also convert the colours
TEST_CASE("Exact size icon: a custom scaler renders an image of the exact size too", "[exactsizeicon]")
{
	const auto inverting = [](const QImage& source, const QSize& size) {
		QImage result = source.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
		result.invertPixels();
		return result;
	};
	const QImage image = noise({ 64, 64 });
	const QIcon icon{ new CExactSizeIconEngine{ image, SmallSource::Enlarge, inverting } };
	CHECK(painted(icon, 64, 1.0) == inverting(image, { 64, 64 }));
}

TEST_CASE("Exact size icon: nothing is painted into an empty rect", "[exactsizeicon]")
{
	QImage screen{ 100, 100, QImage::Format_ARGB32_Premultiplied };
	screen.fill(Qt::transparent);
	const QImage blank = screen;
	QPainter painter{ &screen };
	QIcon{ new CExactSizeIconEngine{ noise({ 64, 64 }), SmallSource::KeepSize } }.paint(&painter, QRect{ 10, 10, 0, 32 }, Qt::AlignCenter);
	painter.end();
	CHECK(screen == blank);
}

TEST_CASE("Exact size icon: a small image is enlarged smoothly by the screen scale or to the whole size", "[exactsizeicon]")
{
	const QImage small = noise({ 48, 48 });
	const QIcon keepsSize{ new CExactSizeIconEngine{ small, SmallSource::KeepSize } };
	const QIcon fills{ new CExactSizeIconEngine{ small, SmallSource::Enlarge } };
	const QIcon wrapped{ new CExactSizeIconEngine{ QIcon{ QPixmap::fromImage(small) }, SmallSource::KeepSize } };
	for (const qreal screenScale : screenScales)
	{
		INFO("Screen scale " << screenScale);
		const QSize square = QSize{ 128, 128 } * screenScale;
		const QImage enlarged = centred(smoothScaled(small, small.size() * screenScale), square);
		CHECK(painted(keepsSize, 128, screenScale) == enlarged);
		CHECK(painted(wrapped, 128, screenScale) == enlarged);
		CHECK(painted(fills, 128, screenScale) == smoothScaled(small, square));
	}
}

TEST_CASE("Exact size icon: the best of an icon's own sizes is used", "[exactsizeicon]")
{
	const QImage small = noise({ 24, 24 }), large = noise({ 256, 256 });
	QIcon source;
	source.addPixmap(QPixmap::fromImage(small));
	source.addPixmap(QPixmap::fromImage(large));
	const QIcon icon{ new CExactSizeIconEngine{ source, SmallSource::KeepSize } };
	CHECK(painted(icon, 16, 1.5) == small);
	CHECK(painted(icon, 128, 1.0) == smoothScaled(large, { 128, 128 }));
	CHECK(painted(icon, 128, 2.0) == large);
}

TEST_CASE("Exact size icon: the held bytes cover the source and the unused scaled copy and the latest two renders", "[exactsizeicon]")
{
	const auto render = [](CExactSizeIconEngine& engine, const int extent) {
		CHECK(!engine.scaledPixmap({ extent, extent }, QIcon::Normal, QIcon::Off, 1.0).isNull());
	};
	static constexpr auto bytes = [](const qsizetype extent) { return extent * extent * 4; };

	const QImage original = noise({ 256, 256 });
	CExactSizeIconEngine engine{ original, SmallSource::KeepSize, {}, smoothScaled(original, { 64, 64 }) };
	CHECK(engine.heldImageBytes() == bytes(256) + bytes(64));
	render(engine, 96);
	CHECK(engine.heldImageBytes() == bytes(256) + bytes(64) + bytes(96));
	render(engine, 64); // Uses up the scaled copy
	CHECK(engine.heldImageBytes() == bytes(256) + bytes(96) + bytes(64));
	render(engine, 128);
	CHECK(engine.heldImageBytes() == bytes(256) + bytes(64) + bytes(128));

	CExactSizeIconEngine wrapped{ QIcon{ QPixmap::fromImage(original) }, SmallSource::KeepSize };
	CHECK(wrapped.heldImageBytes() == 0);
	render(wrapped, 64);
	CHECK(wrapped.heldImageBytes() == bytes(64));
}

TEST_CASE("Exact size icon: null without a source", "[exactsizeicon]")
{
	CHECK(QIcon{ new CExactSizeIconEngine{ QImage{}, SmallSource::KeepSize } }.isNull());
	CHECK(QIcon{ new CExactSizeIconEngine{ QIcon{}, SmallSource::KeepSize } }.isNull());
}
