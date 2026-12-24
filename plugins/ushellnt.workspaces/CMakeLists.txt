# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

# The name must match "entry.library" in plugin.json.
qt_add_plugin(ushellnt_workspaces SHARED workspaces.cpp backend.h fake.cpp glazewm.cpp komorebi.cpp hyprland.cpp i3.cpp)
find_package(Qt6 REQUIRED COMPONENTS Network)
target_link_libraries(ushellnt_workspaces PRIVATE Qt6::Core Qt6::Network Qt6::RemoteObjects ushellnt_sdk)
if(WIN32)
    target_sources(ushellnt_workspaces PRIVATE windesktops.cpp)
    target_link_libraries(ushellnt_workspaces PRIVATE ole32 user32 advapi32)
elseif(NOT APPLE)
    find_package(Qt6 REQUIRED COMPONENTS DBus)
    target_sources(ushellnt_workspaces PRIVATE kde.cpp)
    target_link_libraries(ushellnt_workspaces PRIVATE Qt6::DBus)
endif()
