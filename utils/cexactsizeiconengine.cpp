#include "cexactsizeiconengine.h"

#include "assert/advanced_assert.h"
#include "utils/painterutils.h"

DISABLE_COMPILER_WARNINGS
#include <QApplication>
#include <QGuiApplication>
#include <QPainter>
#include <QPalette>
#include <QStyle>
#include <QStyleOption>
RESTORE_COMPILER_WARNINGS

#include <utility>

[[nodiscard]] static QImage smoothScaled(const QImage& image, const QSize& targetSize)
{
	return image.scaled(targetSize, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
}

CExactSizeIconEngine::CExactSizeIconEngine(QImage source, const SmallSource smallSource, ScaleFunction scale, QImage scaledCopy) :
	_source{ std::move(source) },
	_smallSource{ smallSource },
	_scale{ scale ? std::move(scale) : ScaleFunction{ smoothScaled } },
	_scaledCopy{ std::move(scaledCopy) }
{
	std::get<QImage>(_source).setDevicePixelRatio(1.0);
}

CExactSizeIconEngine::CExactSizeIconEngine(QIcon source, const SmallSource smallSource) :
	_source{ std::move(source) },
	_smallSource{ smallSource },
	_scale{ smoothScaled }
{
}

QIconEngine* CExactSizeIconEngine::clone() const
{
	return new CExactSizeIconEngine{ *this };
}

bool CExactSizeIconEngine::isNull()
{
	return std::visit([](const auto& source) { return source.isNull(); }, _source);
}

QPixmap CExactSizeIconEngine::scaledPixmap(const QSize& size, QIcon::Mode mode, QIcon::State state, qreal scale)
{
	if (isNull() || scale <= 0)
		return {};

	// QIcon::pixmap() re-derives the returned pixmap's dpr from its pixel count, and it comes back as `scale` only
	// if that count is exactly size * scale. Too few pixels lower the dpr instead of being upscaled, which shrinks
	// the icon rather than blurring it.
	const QSize targetSize = size * scale;

	// A consumer that names no size still needs an icon; 64x64 is what Qt hands a Wayland compositor that
	// advertised no preferred sizes.
	if (targetSize.isEmpty())
		return scaledPixmap(QSize{ 64, 64 }, mode, state, 1.0);

	const QPalette palette = QGuiApplication::palette();
	for (const Render& render : _latestRenders)
	{
		if (!render.pixmap.isNull() && render.pixmap.size() == targetSize && render.mode == mode && render.scale == scale && render.paletteKey == palette.cacheKey())
			return render.pixmap;
	}

	QPixmap pixmap = QPixmap::fromImage(renderFitted(size, scale, targetSize));
	if (mode != QIcon::Normal)
	{
		QStyleOption option;
		option.palette = palette;

		const QPixmap styled = QApplication::style()->generatedIconPixmap(mode, pixmap, &option);
		if (!styled.isNull())
			pixmap = styled;
	}
	pixmap.setDevicePixelRatio(scale);

	_latestRenders[_olderRender] = Render{ .pixmap = pixmap, .mode = mode, .scale = scale, .paletteKey = palette.cacheKey() };
	_olderRender = 1 - _olderRender;
	return pixmap;
}

QPixmap CExactSizeIconEngine::pixmap(const QSize& size, QIcon::Mode mode, QIcon::State state)
{
	return scaledPixmap(size, mode, state, 1.0);
}

void CExactSizeIconEngine::paint(QPainter* painter, const QRect& rect, QIcon::Mode mode, QIcon::State state)
{
	if (rect.isEmpty())
		return;

	const QPaintDevice* device = painter->device();
	const qreal dpr = device ? device->devicePixelRatio() : qApp->devicePixelRatio();
	// At a point, not into rect: rect need not be a whole number of screen pixels
	painter->drawPixmap(snappedToDevicePixel(*painter, rect.topLeft()), scaledPixmap(rect.size(), mode, state, dpr));
}

qsizetype CExactSizeIconEngine::heldImageBytes() const
{
	const QImage* const sourceImage = std::get_if<QImage>(&_source);
	qsizetype bytes = (sourceImage ? sourceImage->sizeInBytes() : 0) + _scaledCopy.sizeInBytes();
	for (const Render& render : _latestRenders)
		bytes += qsizetype{ render.pixmap.width() } * render.pixmap.height() * render.pixmap.depth() / 8;

	return bytes;
}

QImage CExactSizeIconEngine::renderFitted(const QSize& size, const qreal scale, const QSize& targetSize)
{
	QImage image;
	QSize logicalSize; // The source's own
	if (const QIcon* const icon = std::get_if<QIcon>(&_source))
	{
		image = icon->pixmap(size, scale).toImage();
		image.setDevicePixelRatio(1.0);
		logicalSize = icon->actualSize(size);
	}
	else
	{
		image = std::get<QImage>(_source);
		logicalSize = image.size();
	}

	QImage fitted;
	if (!image.isNull()) // An icon theme's file can be unreadable
	{
		const QSize maxSize = _smallSource == SmallSource::Enlarge ? targetSize : targetSize.boundedTo(logicalSize * scale);
		// QSize::scaled truncates, and an extreme aspect ratio fits into an icon-sized box at zero height.
		const QSize fittedSize = image.size().scaled(maxSize, Qt::KeepAspectRatio).expandedTo({ 1, 1 });

		fitted = _scaledCopy.size() == fittedSize ? std::exchange(_scaledCopy, {}) : _scale(image, fittedSize);
		assert_r(fitted.size() == fittedSize);
		fitted.setDevicePixelRatio(1.0);

		if (fitted.size() == targetSize)
			return fitted;
	}

	QImage padded{ targetSize, QImage::Format_ARGB32_Premultiplied };
	padded.fill(Qt::transparent);

	QPainter painter{ &padded };
	painter.drawImage(QPoint{ (targetSize.width() - fitted.width()) / 2, (targetSize.height() - fitted.height()) / 2 }, fitted);
	painter.end();

	return padded;
}
