# Writing tests

The tests (tests/tst_*.cpp, run by ctest) run offscreen and hermetic
(`USHELLNT_HERMETIC=1`), on the mock provider; docs/test-coverage.md maps
what they reach.

## Qt 6.8

The Windows build, the Store and GitHub releases and the Windows VM's test
runs use **Qt 6.8.3**. A machine with a newer Qt builds and passes the same
tests, so a test that relies on newer Qt behaviour passes there and fails
only in the VM. Write for 6.8.3:

- **QML objects by name: `TestItems::findChild` (tests/testitems.h), not
  `QObject::findChild`.** On Qt 6.8 the delegates of a `Repeater`,
  `ListView`, `GridView`, `Instantiator` or `Loader` are child items of
  their parent item but not QObject children of what `findChild` starts
  from: a slot's tiles, a menu's rows, a list's buttons, the Keys panel's
  rows are not found from a bar, a popover or a panel's root. Newer Qt finds
  some of them. `TestItems::findChild<T *>(root, name)` and
  `TestItems::findChildren<T *>(root, name)` walk QObject children, child
  items, a window's content item and a popup's content item; `findItem` and
  `item` walk the item tree alone, the root included. VM runs 18 and 19
  failed in tst_workspaces, tst_startup and tst_getapps2 for this reason.
  `findChild` with `Qt::FindDirectChildrenOnly`, or by type alone on a C++
  object (`host->findChild<QTimer *>()`), stays as it is.
  `tools/check-sources.py` notes any other `findChild` by name in a test.
- **Waits: `TestTime::ms()` (tests/testtime.h).** Qt 6.8 has no
  `QTest::defaultTryTimeout`; the header gives `QTRY_*` without a timeout
  the 5 s scaled by `USHELLNT_TEST_SLOW` (3 in the VM), and `TestTime::ms`
  scales an explicit one.
- **APIs: none newer than 6.8** outside a `QT_VERSION_CHECK` guard;
  `tools/check-sources.py` lists the ones it knows (`QT_DENY`).

### What else differs on 6.8

Found in the VM runs and in a sweep of core/, plugins/ and tests/ against
the Qt 6.12 type information (no use of a newer API was left):

- **Popup windows** (`popupType: Popup.Window`): 6.8 sizes the window from
  the popup's implicit size, so a card that grows while open must keep its
  implicit size to the room (Popover does); a menu opened at a point is
  flipped around that point (put it below or above its button by its size,
  `popupAtButton`); the popup window takes the pointer's moves, so the item
  under it never hears the pointer leave (`PointerWatch`); a window counts
  as active while its transient child has the focus (test `focusWindow`).
- **QML lexer:** `short`, `int`, `long`, `double`, `float`, `boolean`,
  `byte`, `char` and `goto` are reserved in a .qml: as a function,
  property, id, variable or parameter name the engine refuses the whole
  file (check-sources: error). As a member (`modelData.short`) they pass,
  and a .js file is not read as QML.
- **moc:** a pointer to a forward-declared class in a `Q_INVOKABLE` fails
  on 6.8; include the class's header (PointerWatch).
- **Macros:** a braced list with a comma inside `Q_ARG`, `QVERIFY` or
  another Qt macro is split into two arguments; name the value first
  (check-sources: error).
- **Behaviour:** `QKeySequence` reads nothing from `" Ctrl + Alt + P"`
  (spaces round the pluses; `Shortcuts::parse` takes them out);
  `QQuickWindow::graphicsApi()` never says Software
  (`GraphicsRecovery::inSoftware()`).
- **Newer than 6.8, not to be used:** QML types `SearchField` (6.10),
  `ContextMenu` (6.9), `DelegateChooser` from QtQml.Models (6.9; on 6.8 it
  is in Qt.labs.qmlmodels), `SortFilterProxyModel` (6.10),
  `FlexboxLayout` (6.10), `RectangularShadow` (6.9), `SafeArea` (6.9),
  `FontInfo` (6.9), `TextSelection` (6.11), `DoubleSpinBox` (6.11);
  properties `delegateModelAccess` (6.10), `Flickable.acceptedButtons`
  (6.9), `ShapePath.trim` (6.10), the `PathRectangle` bevels (6.10),
  `Window.devicePixelRatio` (6.11), `Menu.separatorsCollapsible` (6.12),
  `Application.styleHints.accessibility` (6.10); `TextEdit.textEdited`
  (6.9). `Qt.color()` may be newer too: assign the name to a `color`
  property instead (Machine.qml's `tagColor`). In 6.8: `popupType`,
  `PathRectangle` with its radii, `Accessible.announce`, `Item.focusPolicy`
  (6.7), `font.features` and `Shape.CurveRenderer` (6.6).
- **Checking a QML name:** /usr/lib/qt6/qml/**/*.qmltypes give each
  property, method and signal a `revision` (256 x major + minor: 1545 is
  6.9) and each type its first version in `exports`; anything above 6.8
  is not in the Windows build. qmllint and the docs here are 6.12's.

## Compile before the VM

A VM run takes about three hours, and runs 20, 21 and 22 all stopped at
the compile step: one closing brace too many in a braced initializer, a
braced list split by the commas of `Q_ARG`, a header that only
forward-declared a class a `Q_INVOKABLE` used, a `std::unique_ptr` given to
a helper that took `QObject *`. Each is found in seconds by compiling the
changed sources for syntax only:

    python3 -I tools/syntax-check.py --changed-since main

It runs `g++ -fsyntax-only` (`clang++` when there is no `g++`) on each file,
several at once, with this machine's Qt 6 headers, the repo's include
folders, the Qt Remote Objects headers made by `repc` from
`sdk/interfaces/*.rep` and an empty stub for each `#include "<name>.moc"`.
It prints only the errors (`file:line: error: ...`), then
`N files: E errors, S skipped`, and exits 1 on an error. Name files instead
of `--changed-since`, or neither for every source (slow on a laptop: some
test files take ten seconds each); `--jobs N` sets how many run at once.

It does not replace the VM's build:

- **Windows-only code is not compiled.** The headers are Linux's, so a
  `#ifdef Q_OS_WIN` branch is skipped; a file CMake adds only inside
  `if(WIN32)`, or one that includes a Windows header outright (`windows.h`,
  `winrt/...`), is counted as "skipped (Windows only)".
- **The Qt is this machine's**, often newer than 6.8.3: an API added after
  6.8 compiles here (see "Qt 6.8" above, and `tools/check-sources.py`).
- **GCC is not MSVC**, and nothing is linked: a missing moc include or a
  symbol only one side defines shows up in the VM alone
  (`tools/check-sources.py` reads for the moc ones).
