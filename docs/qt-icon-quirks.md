# Qt icon and pixmap quirks

Known `QIcon` and `QPixmap` traps with their remedies.

## Identity

- `QIcon::cacheKey()` identifies the icon engine instance, not the image. `QFileIconProvider` creates an engine per
  file, so files showing the same icon get distinct keys. Equal keys imply equal icons; unequal keys imply nothing.
- `QIcon::pixmap()` sets the device pixel ratio on its result. The DPR lives in the shared pixel data, so on a pixmap
  also held by `QPixmapCache` this detaches and copies the whole image, and the result's `QPixmap::cacheKey()` is
  unique per call.
- For content identity, hash the pixels (`QImage::constBits()`) together with the format and dimensions.

## Scaling

- `QIcon::paint` draws the engine's pixmap into the target rect with the painter's own render hints. Engines may return
  a pixmap far larger than requested - Windows file icons arrive at 256 px for any request above 48 px - so without
  `QPainter::SmoothPixmapTransform` the downscale is nearest-neighbour and diagonals turn jagged.
- Above a DPR of 1, `QIcon::paint` can resample an image that already has the exact size: it rounds the icon's size to
  logical pixels first, and the image is scaled to fit the rounded size, then stretched. It enlarges an image with too few
  pixels without smoothing (Qt 6.12.1). `CExactSizeIconEngine` renders the exact number of pixels and paints them 1:1.
- Whether `QIcon::pixmap()` returns more pixels than requested depends on the engine (Qt 6.11.2):
  - Windows file icons (`QWindowsFileIconEngine`): a native image-list size, never scaled.
  - macOS file icons (`QAppleFileIconEngine`): the system renders the `NSImage` at the requested size.
  - Theme icons (`QIconLoaderEngine`), SVG entries: rendered at the requested size.
  - Theme bitmap entries and `QPixmapIconEngine`: a larger bitmap downscaled with `QPixmap::scaled(..., Qt::SmoothTransformation)`.

  Only Windows file icons reach a caller's own downscaler at more than the requested size. Requesting a larger size to get
  a theme bitmap's native pixels would render SVG entries oversized: the public API does not tell the two apart.
- `SmoothPixmapTransform` is bilinear: 2x2 source pixels per destination pixel, so below 0.5x it skips source pixels
  and still aliases. For quality, downscale once with an area-averaging scaler (`QImage::scaled` with
  `Qt::SmoothTransformation`) and draw the result unscaled.

## Windows tray

`QSystemTrayIcon` gives Windows an icon that is too large when the scaling is above 100% (Qt 6.12.1). `QWindowsSystemTrayIcon::createIcon()` takes the
small icon size, which is already in screen pixels, and `QIcon::pixmap(size)` multiplies it by the device pixel ratio again: 25 px instead of 20
at 125%. Set the icon returned by `WidgetUtils::iconForSystemTray()`. It has a single frame of the right size: `QIcon` never enlarges a
frame, so exactly that one is passed on.
