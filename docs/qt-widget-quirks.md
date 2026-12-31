# Qt widget quirks

Known `QWidget` traps, and undocumented behavior that code built on this library relies on.

## QSplitter: hidden panes

- A hidden pane keeps its size across `saveState()` and `restoreState()`: `saveState()` writes the stored size of every pane,
  hidden or not, and `restoreState()` stores it back into a pane that is hidden at that moment, which then takes that size on
  `show()`. `CPersistenceEnabler` saves splitters this way, so a pane hidden when the window closes reopens at its old size in
  a later launch, whenever it is shown.
  - Undocumented: read in `qsplitter.cpp` of Qt 6.11 (`saveState()`, `QSplitterPrivate::setSizes_helper()`). The documentation
    only says that a hidden pane's space is reinstated by `show()`, within one run.
  - If a Qt version stops doing this, the pane comes back at its minimum size, or collapsed where the splitter allows that.
    The remedy is to save the pane's size separately before hiding it, and to apply it with `setSizes()` after showing it.
  - `sizes()` is no substitute for `saveState()`: it reports 0 for a hidden pane.
  - Dragging a handle while a pane is hidden records every pane's size anew from its last geometry
    (`QSplitter::moveSplitter()`); what a hidden pane keeps then was not checked. A two-pane splitter has no handle to drag
    while one of its panes is hidden.

## `QPlainTextEdit`'s vertical scroll value is not a stable position

- The value counts visual lines. A paragraph that is not laid out yet counts as one, however many lines it wraps to, and
  paragraphs are laid out as they come into view. The same value is another place once more text is laid out.
- Another width or wrap mode sets every paragraph back to one line. The value is clamped to the shorter range before Qt
  reads the top line, so the view can jump to the end of the text. Another font keeps the old counts until each paragraph is
  laid out again; when they shrink, the same clamping can move the view.
  - Undocumented: read in `qplaintextedit.cpp` of Qt 6.12 (`QPlainTextEditPrivate::adjustScrollbars()`,
    `QPlainTextDocumentLayoutPrivate::relayout()`).
- Save and restore a position in the text instead: `CPlainTextEditWithLineNumbers::topPosition()` and `scrollTo()`. That class
  also keeps its top line in place when its width or font changes.
