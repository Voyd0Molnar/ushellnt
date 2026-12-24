# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

# The MSIX package's pictures from one square SVG or PNG
# (tools/msix-windows.cmd). A build tool: not installed, not shipped. An SVG
# needs Qt's svg image format plugin (Qt SVG), found where Qt is installed.
qt_add_executable(ushellnt-msix-assets main.cpp)
target_link_libraries(ushellnt-msix-assets PRIVATE Qt6::Gui)
