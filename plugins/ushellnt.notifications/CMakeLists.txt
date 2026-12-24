# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

# The name must match "entry.library" in plugin.json.
qt_add_plugin(ushellnt_notifications SHARED notifications.cpp notificationlist.h)
target_link_libraries(ushellnt_notifications PRIVATE Qt6::Core Qt6::RemoteObjects ushellnt_sdk)
if(WIN32)
    # ShellState::packaged(); UserNotificationListener through C++/WinRT
    # (the Windows SDK's headers).
    target_link_libraries(ushellnt_notifications PRIVATE ushellnt_common windowsapp)
    target_compile_options(ushellnt_notifications PRIVATE /bigobj)
endif()
