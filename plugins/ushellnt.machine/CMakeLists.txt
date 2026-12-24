# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

# The name must match "entry.library" in plugin.json.
qt_add_plugin(ushellnt_machine SHARED machine.cpp)
target_link_libraries(ushellnt_machine PRIVATE Qt6::Core Qt6::Network Qt6::RemoteObjects ushellnt_sdk)
if(WIN32)
    target_link_libraries(ushellnt_machine PRIVATE advapi32 netapi32 secur32 iphlpapi ws2_32)
endif()
