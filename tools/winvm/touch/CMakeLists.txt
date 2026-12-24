# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

# ushellnt-touch: touch injection for the development VM, which has no touch
# screen (tools/winvm/touch-tour.ps1, docs/touch.md). Plain Win32, no Qt.
# A developer's tool: only with USHELLNT_BUILD_DEVTOOLS, no install rule,
# never staged or packaged (tools/check-staged.ps1 keeps it out).
add_executable(ushellnt-touch main.cpp)
target_compile_definitions(ushellnt-touch PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(ushellnt-touch PRIVATE user32)
if(MSVC)
    target_compile_options(ushellnt-touch PRIVATE /W4 /utf-8)
endif()
