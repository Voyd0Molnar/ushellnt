# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

if(NOT WIN32)
    return()
endif()

# The name must match "entry.library" in plugin.json. The type icons are the
# recent files provider's (fileicons.h): the same PNGs in the same cache.
qt_add_plugin(ushellnt_win_files SHARED files.cpp query.h ../ushellnt.recent/fileicons.h)
target_include_directories(ushellnt_win_files PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../ushellnt.recent)
target_link_libraries(ushellnt_win_files PRIVATE
    Qt6::Core Qt6::Gui Qt6::RemoteObjects ushellnt_sdk ushellnt_common shell32 ole32 user32 gdi32)
