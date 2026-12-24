# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

# MPRIS on D-Bus: Linux only. The name must match "entry.library".
if(WIN32 OR APPLE)
    return()
endif()
find_package(Qt6 REQUIRED COMPONENTS DBus Gui)
qt_add_plugin(ushellnt_linux_mpris SHARED mpris.cpp)
target_link_libraries(ushellnt_linux_mpris PRIVATE Qt6::Core Qt6::Gui Qt6::DBus Qt6::RemoteObjects ushellnt_sdk)
