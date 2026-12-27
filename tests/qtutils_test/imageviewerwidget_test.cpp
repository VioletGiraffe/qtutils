#include "widgets/cimageviewerwidget.h"
#include "qtcore_helpers/catch_qt.hpp"


// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QByteArray>
#include <QFile>
#include <QImage>
#include <QRect>
#include <QSize>
#include <QString>
#include <QTemporaryDir>
RESTORE_COMPILER_WARNINGS

#include <optional>

// 64x32, a red frame and a blue one
static const QByteArray twoFrameGif = QByteArray::fromBase64(
	"R0lGODlhQAAgAIEAAP8AAAAAAAAAAAAAACH/C05FVFNDQVBFMi4wAwEAAAAh+QQAZAAAACwAAAAAQAAgAAAISwABCBxIsKDBgwgTKlzIsKHDhxAjSpxIsaLFixgzatzI"
	"saPHjyBDihxJsqTJkyhTqlzJsqXLlzBjypxJs6bNmzhz6tzJs6fPnyADAgAh+QQBZAABACwAAAAAQAAgAIEAAP8AAAAAAAAAAAAISwABCBxIsKDBgwgTKlzIsKHDhxAj"
	"SpxIsaLFixgzatzIsaPHjyBDihxJsqTJkyhTqlzJsqXLlzBjypxJs6bNmzhz6tzJs6fPnyADAgA7");
// 64x32, red
static const QByteArray singleFrameGif = QByteArray::fromBase64(
	"R0lGODlhQAAgAIEAAP8AAAAAAAAAAAAAACH/C05FVFNDQVBFMi4wAwEAAAAh+QQAZAAAACwAAAAAQAAgAEAISwABCBxIsKDBgwgTKlzIsKHDhxAjSpxIsaLFixgzatzI"
	"saPHjyBDihxJsqTJkyhTqlzJsqXLlzBjypxJs6bNmzhz6tzJs6fPnyADAgA7");

TEST_CASE("Image view shrinks an animation's frames with Area and still images with Auto", "[imageviewer]")
{
	QTemporaryDir folder;
	REQUIRE(folder.isValid());
	const auto savedAs = [&folder](const QString& name, const QByteArray& contents) {
		QFile file{ folder.filePath(name) };
		REQUIRE(file.open(QFile::WriteOnly));
		REQUIRE(file.write(contents) == contents.size());
		return file.fileName();
	};

	CImageViewerWidget view;
	std::optional<ScaleFilter> requestedFilter;
	view.setImageScaler([&requestedFilter](QImage& dest, const QImage& source, const QRect& srcRect, const ScaleFilter filter) {
		requestedFilter = filter;
		scaleWithQt(dest, source, srcRect, filter);
	});
	// The image is not scaled again if neither it nor viewSize has changed since the last call: the result is empty then
	const auto filterPaintedWith = [&](const QSize& viewSize) {
		requestedFilter.reset();
		view.resize(viewSize);
		view.fitToWindow();
		(void)view.grab();
		return requestedFilter;
	};

	SECTION("Animation")
	{
		REQUIRE(view.displayImage(savedAs(QStringLiteral("two.gif"), twoFrameGif)));
		view.stepToNextFrame();
		CHECK(filterPaintedWith({ 8, 4 }) == ScaleFilter::Area);
		CHECK(filterPaintedWith({ 128, 64 }) == ScaleFilter::Auto); // Enlarged
	}

	SECTION("Single-frame GIF")
	{
		REQUIRE(view.displayImage(savedAs(QStringLiteral("one.gif"), singleFrameGif)));
		// Before the view finds out that there is no second frame, and after
		REQUIRE(view.isAnimated());
		CHECK(filterPaintedWith({ 8, 4 }) == ScaleFilter::Auto);
		view.stepToNextFrame();
		REQUIRE_FALSE(view.isAnimated());
		CHECK(filterPaintedWith({ 12, 6 }) == ScaleFilter::Auto);
	}
}
