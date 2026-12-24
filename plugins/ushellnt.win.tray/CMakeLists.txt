# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

if(NOT WIN32)
    return()
endif()

# The name must match "entry.library" in plugin.json.
qt_add_plugin(ushellnt_win_tray SHARED tray.cpp)
target_link_libraries(ushellnt_win_tray PRIVATE
    Qt6::Core Qt6::Gui Qt6::RemoteObjects ushellnt_sdk ushellnt_common
    user32 shell32 ole32 propsys)
