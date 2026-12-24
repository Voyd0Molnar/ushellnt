# Contributing

## Sign-off (DCO)

µShellNT uses the [Developer Certificate of Origin](https://developercertificate.org/)
instead of a CLA. Sign off every commit:

```
git commit -s
```

which adds `Signed-off-by: Your Name <you@example.com>` and states that you
have the right to submit the change under the project's license.

## File headers

Every source file of the core, the SDK and the official plugins starts with
the SPDX identifier and the MPL-2.0 notice:

```cpp
// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
```

QML and `.rep` files use the same `//` comments. JSON files cannot hold
comments: a plugin's license is its manifest's `license` field.

## Rules that keep the core small

- New features go into plugins. A change to `core/` needs a reason why it
  cannot be a plugin.
- Built-in widgets use only the public SDK — no private core headers.
- A service interface's major version never changes in place: additions are
  fine, removals and type changes need a new major version (see
  [sdk/interfaces/README.md](sdk/interfaces/README.md)).
- No GPL-only Qt modules (see [LICENSING.md](LICENSING.md)).

## Code

- C++20, Qt 6.8 or newer, CMake.
- The name is written µShellNT, with a micro sign (U+00B5), wherever people
  read it: the interface, the documents, the Store, what `ushellnt msg`
  answers. Plain `uShellNT` stays in paths, registry keys, file formats, file
  names, logs and the `.cmd` files (a command prompt reads those in its own
  code page). `tools/check-translations.py` refuses the other spelling in the
  interface's strings.
- Windows builds use MSVC (C++/WinRT needs it). Linux builds use GCC or Clang.
- Widgets can be developed on Linux in the widget sandbox; providers and
  surfaces for Windows must be tested on Windows.
