# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

# The name must match "entry.library" in plugin.json.
qt_add_plugin(ushellnt_privacy SHARED privacy.cpp)
target_link_libraries(ushellnt_privacy PRIVATE Qt6::Core Qt6::RemoteObjects ushellnt_sdk)
if(WIN32)
    target_link_libraries(ushellnt_privacy PRIVATE ole32 shell32 advapi32 ushellnt_common Qt6::Gui)
endif()
