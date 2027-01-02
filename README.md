# qtutils

Reusable Qt Core/Gui/Widgets facilities for application plumbing, dialogs, diagnostics, and custom widgets. The library targets C++23 and Qt 6.8+, and depends on `cpputils` plus the header-only `cpp-template-utils`.

## Facilities

### Application UI and dialogs

| Header | Facility |
|---|---|
| `appdialogs/caboutdialog.h` | About dialog populated from `QApplication` metadata, build date/time, and optional application version/copyright values. Shows the application's icon, on Windows the executable's if the application sets none. Credits Qt; `addAcknowledgements()` adds more third-party components to that list, with links and licenses. `customContentLayout()` accepts application-specific widgets, placed between the list and the copyright line. |
| `dialogs/csimpleprogressdialog.h` | Cancellable progress dialog with configurable text/range and optional automatic show-on-progress and close-on-completion behavior. |
| `dialogs/messagedialog.h` | Arbitrary-label question boxes returning the selected option index, and OK-only notices; either can carry long selectable details that scroll instead of growing off-screen. |
| `appdialogs/csettingspage.h`, `appdialogs/csettingsdialog.h` | Abstract settings-page contract and a multi-page settings dialog that applies every page, announces the change through `CSettingsNotifier`, manages focus order, and offers an explicit wipe-and-exit button and shortcut. |
| `appdialogs/csettingsnotifier.h` | Application-wide `settingsChanged` signal for state derived from stored settings. |
| `appdialogs/reportbugdialog.h` | Bug-report dialog showing a supplied logger's contents for copying, with a button opening the application's issue tracker. |
| `ui/ui-inspector/cuiinspector.h` | Live widget/layout hierarchy inspector with property details, refresh/filter controls, selection highlighting, and focus-change reporting. |
| `ui/widget-gallery/cwidgetgallery.h` | Scrollable page of every commonly used stock control, in the states a style draws separately, for finding what a custom style or stylesheet does not cover; a colour scheme strip drives `CThemeController` so the same page can be read in both polarities. `CWidgetGalleryWindow` adds the menu bar, toolbar, dock widget and status bar, and `showNew()` opens one as a self-deleting window. |

### Settings, history, and logging

| Header | Facility |
|---|---|
| `settings/csettings.h` | Thin `QSettings` wrapper with process-wide application, organization, and format overrides plus value/key/clear operations. |
| `historylist/chistorylist.h` | Bounded, deduplicating generic history with cursor navigation, bulk assignment, endpoint queries, and iteration. |
| `widgets/chistorycombobox.h` | Editable most-recent-first history combo box: the owner records entries, `maxCount()` caps them; Enter activation signaling, previous-item selection, optional editor clearing, optional sizing to the current text, and `QSettings` persistence. |
| `logger/cloggerinterface.h`, `logger/cloggerinmemory.h` | Logger interface, per-type singleton accessor, and thread-safe bounded in-memory logger that snapshots its retained lines. |
| `logger/scopedapplicationlog.h` | `ScopedApplicationLog`: keeps Qt messages and failed `AdvancedAssert` assertions in the in-memory log returned by `applicationLog()`, for `ReportBugDialog` to show. |

### Input and widgets

| Header | Facility |
|---|---|
| `mouseclickdetector/cmouseclickdetector.h` | Global or directly notified event filter that disambiguates single and double left-clicks per object and emits their positions. |
| `widgets/cclickablelabel.h` | `QLabel` emitting single- and double-click signals with global positions. |
| `widgets/clineedit.h` | `QLineEdit` with configurable queued select-all-on-focus behavior. |
| `widgets/ccollapsiblesection.h` | Title row that shows and hides the widget below it. |
| `widgets/clabelelided.h` | Label that paints elided text, in the middle unless told otherwise, and automatically shows the full text as a tooltip only when elided. |
| `widgets/cplaintexteditwithlinenumbers.h` | `QPlainTextEdit` with a synchronized line-number gutter. |
| `widgets/chighlightoverlay.h` | Frame and tint in the palette's accent colour over the whole of a parent widget, marking it as the target of something pending such as a hovering drag; transparent to the mouse. |
| `widgets/cfadingnotice.h` | Enlarged one-line message over part of a parent widget, in the content's inverse colours, that holds for a moment and fades out, or stays until hidden; transparent to the mouse. |
| `widgets/cimageviewerwidget.h` | Image view with Ctrl+wheel zoom, drag panning, fit-to-window and actual-pixels modes, an injectable scaler, decoder and display color converter, nearest-neighbor scaling once source pixels are large on screen, animated image playback with pause and frame stepping, clipboard copy, and an info strip with a navigator while the view can pan. |
| `widgets/ccharactercolumns.h` | The display columns that a character takes in a fixed-pitch font, tabs included. |
| `widgets/clightningfastviewer.h` | Read-only text and hex viewer that indexes visual lines instead of laying out a document, so large files open at once, and reads content of any size as it is shown; stands in CP437 glyphs for non-printable characters, colours hex bytes by class, and offers word wrap, a wrap-aware line number column, selection, keyboard navigation, clipboard, and literal or regex search with optional wrap-around, reporting a match found after wrapping, plus deadline-bounded match counting that resumes across calls, listing, describing and selecting the counted matches, and highlighting of the current and counted matches. |
| `widgets/clightningfastviewer_glyphs.h` | `CLightningFastViewerWidget`'s stand-in glyph tables: CP437 shapes for control characters and DEL, a shape family per high nibble for bytes 0x80-0xFF, kept only where the current font draws them one grid column wide. |
| `widgets/cwrappedtext.h` | A text split into visual lines of a given width in columns, for a view in a fixed-pitch font; maps between offsets, lines and columns, fast in long lines too. |
| `widgets/cpagedtext.h` | A text of any size split into visual lines, read a page at a time around the position in view, or held whole. |
| `widgets/cfindbar.h` | Find bar searching through a replaceable `CFindBar::SearchInterface`: pattern history, previous and next, case, whole-word, regex and highlight-all toggles, a match counter, counting in timed steps with a progress notice, and match highlighting, a status for misses, a fading notice over the content on wrap-around, a popup list of the matches, optional `QSettings` persistence; its find actions carry host-chosen keys. |
| `widgets/searchinterfaces.h` | `CFindBar::SearchInterface` implementations for `QTextEdit`, `QPlainTextEdit` and `CLightningFastViewerWidget`. |
| `widgets/searchmatchstyle.h` | Colours, frame and scroll context marking the current and the other search matches, shared by the views `CFindBar` searches. |
| `widgets/cbackgroundtextlayout.h` | Lays out the wrapped text of a `QPlainTextEdit` in the background, so that its line count, slider and scroll bar marks settle without scrolling through the text. |
| `widgets/cscrollbarmarks.h` | Marks over a vertical scroll bar showing where in the content some ranges are, such as search matches, with a larger mark for the current one; fast for millions of ranges. Optionally clickable, with tooltips. The host maps content positions to their place in the content, picks the colours and decides what a click does. |
| `widgets/cfindmatchespopup.h` | `CFindBar`'s popup list of matches: numbered rows with each match's location and an excerpt, selecting the current row's match in the host as the row changes. Its item view keeps nothing per row, for millions of matches. |
| `widgets/findresult.h` | Search outcome (not found, found, found after wrapping around, a regex search that failed, a read failure, or still searching), match count, the resumable count of one pattern's matches, and the match ranges and descriptions a match list needs, shared by `CLightningFastViewerWidget` and `CFindBar::SearchInterface`. |
| `widgets/cpersistenceenabler.h` | Event-filter helper that restores and saves widget geometry, `QMainWindow` state, the sizes of named splitters inside the widget and, unless turned off, the column widths, order and sort indicator of named item views, through `QSettings`, with delayed first-show restoration by default. |
| `widgets/ctabstrip.h` | Tab bar with `QTabBar`'s index-based interface whose tabs wrap into rows at its width and keep their order: push buttons a stylesheet can style, each with a close button, reordered by dragging. |
| `widgets/layouts/cflowlayout.h` | Height-for-width layout that wraps items into rows using explicit, inherited, or style spacing; an item wider than a row is narrowed to it. |
| `widgets/layouts/coverlaylayout.h` | Expanding layout that gives every child the same geometry, stacking items over one another. |

### Theming

| Header | Facility |
|---|---|
| `theme/cbasepalette.h` | Colour set shared by themed apps: authored core colours, derived ones that `resolvedPalette()` fills in when left unset, and the mapping onto `QPalette` roles. |
| `theme/cthemecontroller.h` | Persisted colour scheme preference (system, light or dark) and one theme name per polarity, in the application's own `QSettings` unless `setSettingsLocation` names another store; `selectedTheme()` resolves the stored name against the app's theme list; `selection()` and `setSelection()` save and restore the choices, for a dialog cancelled after applying them live; applies the polarity through `QStyleHints` and signals `themeChanged`. |
| `theme/cstylesheettokens.h` | Values for the `@name@` placeholders of a stylesheet, with one token per `CBasePalette` field on request; expansion fails on a placeholder that has no token. |
| `theme/colorutils.h` | Colour maths: sRGB mixing, WCAG luminance and contrast, readable text on a fill, a hue distinct from the palette's accents, a saturated colour reaching a target contrast against a background, and OKLCH conversion and an OKLCH colour reaching a target contrast. |
| `theme/csyntaxpalette.h` | Syntax highlighting colours derived from a `QPalette`: six hue families in two tiers of equal contrast, the keyword family in the accent's hue, the hues kept apart from each other, from red, and from a tinted text or background. Light and dark backgrounds have their own preferred hues, saturation and contrast. |
| `theme/ctintedsvgiconengine.h` | Icons and pixmaps from monochrome SVGs, rendered per size and DPR in a colour read from a provider at each render, so icons follow a live theme change. |
| `theme/cthemeiconhandler.h` | `themeicon:` virtual file scheme serving tinted copies of SVG resources, so stylesheet `url()`s can use theme-coloured glyphs; `themeIconUrl()` builds the URLs. Built on private Qt API. |
| `theme/cstylefixups.h` | Startup-installed fixes for what QSS cannot do: rounded combo popups, hover on splitter handles, a wider push-button focus frame, a list header's title kept clear of the sort mark. Parameters are read from a provider, so a theme change needs no reinstall. |
| `theme/widgetcolorreport.h` | Text report of what determines a widget's colours: style chain, stylesheets, colour scheme, Qt version, state and background attributes, the full palette with its explicitly set roles, the class palette, ancestors' palettes, and pixels sampled from the widget's rendering and from the screen. |

[`docs/qt-styling-quirks.md`](docs/qt-styling-quirks.md) lists known QSS and `QStyle` traps with their remedies.

### Icons, resources, sorting, and widget helpers

| Header | Facility |
|---|---|
| `utils/cexactsizeiconengine.h` | `QIconEngine` that renders each requested physical size directly from a source `QImage`, or from the best size of a source `QIcon`, and paints it without resampling. Preserves aspect ratio with transparent padding, enlarges a small source to the requested size or by the screen's scale only, keeps the latest two renders, and scales with the application's scaler (`utils/imagescaling.h`) or one of its own. |
| `utils/filemanager.h` | Reveals an entry selected in the platform file manager, through a link or at the link itself, with the platform's menu wording and, on request, a message for a missing entry that offers to open its folder; opens a folder's contents. Callers on Linux and FreeBSD need `QT += dbus`. |
| `utils/imagescaling.h` | `ScaleFilter` and the injectable `ImageScaleFunction`; `scaleWithQt`, one through `QImage::scaled`; `displayScaleFilter`, nearest neighbor from 3x logical magnification on screen, the caller's filter below; `resizeForDisplay`, a scale with that filter; `areaFilterIfShrinking`, `Area` to shrink and `Auto` to enlarge; `setApplicationImageScaler`, the scaler for icons, `scaledImage` and `scaledDownToFit`, which fits an image that is too large into a square. |
| `utils/naturalsorting/cnaturalsorterqcollator.h` | Locale-aware numeric `QStringView` ordering with case-sensitive and case-insensitive comparators, and one for map keys, backed by thread-local `QCollator`s. |
| `utils/painterutils.h` | `snappedToDevicePixel`: the nearest logical point on a whole device pixel of a painter's surface. `roundedUpTextWidth`: the width of a rect that holds text whole. |
| `utils/resources.h` | Reads a Qt resource into `QByteArray` or `QString`. |
| `utils/scoped_cursor.h` | `ScopedWaitCursor`: the application-wide wait cursor for the lifetime of a scope. |
| `utils/systemthumbnail.h` | The thumbnail the system's file manager shows for a file, as a `QImage`, else the reason there is none: cpputils' on Windows and macOS. On Linux and FreeBSD, the freedesktop.org thumbnail cache, else the installed thumbnailer for the file's type, sandboxed by bubblewrap where it works, optionally storing its result in the cache, or recording its failure there. |
| `widgets/wheelstepcounter.h` | `WheelStepCounter`: whole wheel steps from events of any resolution, for actions a wheel does in steps. |
| `widgets/widgetutils.h` | Recursive layout visibility, main-window/hierarchy lookup, non-invasive native owner handles, screen selection, centered geometry, and widget centering helpers; a callback on a window's first activation after the user returns from another application; sRGB window tagging on macOS; accepting a drop as a copy, whatever modifier keys are held; a system tray icon that is sharp at any display scale on Windows. |
| `string/stringutils.h` | Computes the zero-based line number at a `QString` position. |

[`docs/qt-icon-quirks.md`](docs/qt-icon-quirks.md) lists known `QIcon` and `QPixmap` traps with their remedies,
[`docs/qt-image-quirks.md`](docs/qt-image-quirks.md) those of `QImage` and `QImageReader`, and [`docs/qt-text-quirks.md`](docs/qt-text-quirks.md)
those of `QFontMetrics`, of case-insensitive search and of `QTextDocument`'s HTML and Markdown conversions, and [`docs/qt-io-quirks.md`](docs/qt-io-quirks.md)
those of `QFile`, `QFileInfo` and `QIODevice`, and [`docs/qt-widget-quirks.md`](docs/qt-widget-quirks.md) those of `QSplitter`.

### Qt/std interoperation and small helpers

The `qtcore_helpers/` headers must stay header-only and need only Qt Core: code built without Qt Gui, such as test builds, console applications and the libraries they link, includes them without linking qtutils, which needs Qt Gui and Widgets.

| Header | Facility |
|---|---|
| `qtcore_helpers/catch_qt.hpp` | Catch2 with printers and `std::ostream` operators for `QString`, `QStringView`, `QLatin1StringView`, `QByteArray`, `QChar` and `QSize`; test sources that use Qt include it instead of `catch.hpp`. |
| `qtcore_helpers/displayformatting.hpp` | Text for display: file sizes in IEC units, in full or as a short string with one-letter units, time intervals, the variant of a UI string for the platform built for, the system's name for the trash, and text that word wrap breaks only between its separator-delimited items. |
| `qtcore_helpers/qdatetime_helpers.hpp` | Converts between `QDateTime` and Unix `time_t` seconds. |
| `qtcore_helpers/qdebug_helpers.hpp` | `QDebug` output for `std::string` and hexadecimal `std::array` data. |
| `qtcore_helpers/qstring_hash.hpp` | `QStringHash`: transparent, avalanching rapidhash of the UTF-16 data; with `std::equal_to<>`, a `QString`-keyed hash map finds keys by `QStringView`. |
| `qtcore_helpers/qstring_helpers.hpp` | `QSL` and `QL1` aliases for `QStringLiteral` and `QLatin1String`. |
| `qtcore_helpers/qt_helpers.hpp` | `CR` assignment sink that asserts a Qt `connect()` result. |
| `qtcore_helpers/rowselection.hpp` | Reads and replaces an item view's selection of whole rows in near-linear time, with one `selectionChanged` signal, where `QItemSelectionModel` takes time quadratic in the number of selected ranges. |
| `qtcore_helpers/xdgkeyfile.hpp` | Reads the key files of freedesktop.org's Desktop Entry Specification (desktop entries, `mimeapps.list`, thumbnailer entries) into groups of raw values; unescapes string, list and localized values. |
| `std_helpers/qt_container_helpers.hpp` | Copying/moving conversion from Qt containers to `std::vector`, typed conversion, and conversion from simple standard containers to Qt containers. |
| `text/cbackgroundtextsearch.h` | Finds and counts matches, and counts lines, in a `CByteSource` on a thread of its own, with a callback for when there are results to take. |
| `text/cbytesource.h` | `CByteSource`: interface to content read a part at a time, such as a file too large to load. `CByteArraySource`: loaded content. `COffsetByteSource`: another source without its first bytes. |
| `text/clinebreakindex.h` | Line numbers of positions in a text read from a `CByteSource`, from line break counts that the owner adds a block at a time. |
| `text/ctextblock.h` | A part of a `CByteSource`'s text, read and split at character boundaries. |
| `text/ctextblockdecoder.h` | Decodes any part of a UTF-8, UTF-16, UTF-32, 8-bit or double-byte text on its own, finds the character boundaries around a position, and maps characters back to their bytes. |
| `text/ctextblocksearch.h` | Searches a `CByteSource` with a `CTextMatcher` a range at a time, so that memory use doesn't depend on the content's size. |
| `text/ctextmatcher.h` | Finds the matches of a literal or a regex in a text, forward or backward, with the case and whole-word options of `QTextDocument::FindFlags`. |
| `text/listmarkers.h` | Adds the list numbers and bullets that a browser leaves out of copied plain text, from the HTML copied with it. |
| `text/markdownimport.h` | Markdown into a `QTextDocument` without losing the text after an unclosed HTML tag, which Qt's import drops |
| `text/markdownwriter.h` | HTML to GitHub-flavored Markdown through `QTextDocument`, without line wrapping and with minimal escaping, for a supported subset of content; the result is checked by parsing it back. The rest goes to `QTextDocument::toMarkdown()`. |
| `windows/windowsutils.h` | Windows-only conversion of a `QString` path to a normalized null-terminated wide-character array, adding the extended-length prefix to drive-absolute paths. |

### Taskbar progress

| Header | Facility |
|---|---|
| `taskbarprogress/taskbarprogress/ctaskbarprogress.h` | Native taskbar progress state/value abstraction. Windows implements normal, paused, error, indeterminate, and hidden states for one top-level window; macOS, Linux, and FreeBSD are currently no-ops. |
| `taskbarprogress/cprogressbartaskbar.h` | `QProgressBar` that mirrors its range, value, visibility, and state to a linked native taskbar button. |

### Linux AppImage

| Header | Facility |
|---|---|
| `appimage/appimagedesktopentry.h` | Installs and uninstalls the user's applications menu entry for the running AppImage: its own desktop file and icon, pointed at the AppImage file and hidden by `TryExec` once that file is gone. Adds a Help menu toggle, asks once whether to install, and refreshes an installed entry that no longer matches the AppImage. The entry's file ID is `QGuiApplication::desktopFileName()`. |

### Scripts

| Script | Purpose |
|---|---|
| `scripts/svg_to_icons.py` | Renders a square, full-bleed SVG into a Windows `.ico`, a macOS `.icns` or a 256 px Linux `.png`, chosen by the output's extension, each size rendered from the SVG, not scaled from another. The `.ico` has the sizes Windows draws an app icon at up to 64 px, and 256 for the larger ones, BMP below 256 and PNG at 256; those up to 20 px can come from a second, simplified SVG. The `.icns` places the SVG on Apple's icon grid. Needs Python with Pillow and `resvg-py`. |
| `scripts/run_tests.bat`, `scripts/run_tests.sh` | Build `tests/tests.pro`, the library with its dependencies and `qtutils_test`, then run the tests; CI runs them. The Qt kit comes from `QT_ROOT_DIR` or a git-ignored `scripts/local-env.ps1` / `local-env.sh`. |

## Building

Build `qtutils.pro` with qmake after making `cpputils` and `cpp-template-utils` available at the sibling paths expected by the project. The library links Qt Core, Gui, and Widgets; taskbar progress adds a native implementation only on Windows. The theming module, and any app including `theme/cthemeiconhandler.h`, needs Qt's private Core headers (`QT += core-private`); an app using `CTintedSvgIconEngine` must add `QT += svg` itself.
