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
