# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

# The name must match "entry.library" in plugin.json.
qt_add_plugin(ushellnt_recent SHARED recent.cpp destlist.h fileicons.h)
target_link_libraries(ushellnt_recent PRIVATE Qt6::Core Qt6::RemoteObjects ushellnt_sdk)
if(WIN32)
    target_link_libraries(ushellnt_recent PRIVATE ole32 shell32 shlwapi propsys ushellnt_common Qt6::Gui)
endif()
