# Qt I/O quirks

Known traps of `QFile` and `QIODevice`, with their remedies.

## Read errors

- `QFile::atEnd()` compares the position with the file's size, so it stays false after a failed read, while `readLine()` and `read()` return
  an empty array each time. `while (!file.atEnd())` then never ends, for example when a network drive drops out or another process has
  locked a part of the file (Qt 6.12.1).
- Read a file that fits in memory with one `readAll()`, check `error()`, and parse the result through a `QBuffer`. In a loop over a larger
  file, stop when a read returns nothing.
- After an error, `readAll()` returns the part of the file that it has read, which can be nothing. Only `error()` tells it from a complete file.
