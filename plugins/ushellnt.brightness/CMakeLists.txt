# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

# The name must match "entry.library" in plugin.json.
qt_add_plugin(ushellnt_brightness SHARED brightness.cpp)
target_link_libraries(ushellnt_brightness PRIVATE Qt6::Core Qt6::RemoteObjects ushellnt_sdk)
if(WIN32)
    target_link_libraries(ushellnt_brightness PRIVATE dxva2 user32 ole32 oleaut32 wbemuuid)
else()
    find_package(Qt6 REQUIRED COMPONENTS DBus)
    target_link_libraries(ushellnt_brightness PRIVATE Qt6::DBus)
endif()
