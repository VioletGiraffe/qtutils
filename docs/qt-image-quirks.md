# Qt image quirks

Known `QImage` and `QImageReader` traps with their remedies.

## Reading with QImageReader

- `QImageReader::text()` and `textKeys()` cut a key at its first `:` (Qt 6.12.1, `qt_getImageTextFromDescription`): a
  PNG's `Thumb::MTime` comes back as the key `Thumb`. The `QImage` that `read()` returns keeps the full keys: read the
  text from it.
- A `QImageReader` given a file name that cannot be opened tries the name again with every image format's extension
  appended. Open the file first and give the reader the device.
- An image read from a file named `*@2x.*` to `*@9x.*` gets that device pixel ratio (Qt 6.12.1, `QImageReader::read`),
  also through `QImage(path)` or a `QFile` given as the device. `size()` still counts pixels, but `QPainter::drawImage()`
  at a point draws an `@2x` image at half its size, and `scaled()` keeps the ratio. For a user's files, where the name has
  no such meaning, call `setDevicePixelRatio(1)` after reading.

## Format queries

- `QImage::isGrayscale()` reports the content, not the format (Qt 6.11.2):
  - 16-, 24- and 32-bit color formats: `allGray()`, a scan of every pixel for R == G == B. An RGB image of gray content
    reports true, and a large one costs a full scan per call.
  - `Format_Indexed8`: true when the color table is the gray ramp.
  - 64-bit and floating-point formats: always false, whatever the content.

  Never call it for the layout: read `pixelFormat()` (`colorModel()`, the channel sizes, `alphaUsage()`) instead. When
  the content is the question, call `allGray()` explicitly, off the paint path.
