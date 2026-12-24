# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

# The SDK's C++ headers, for native provider plugins.
add_library(ushellnt_sdk INTERFACE)
target_include_directories(ushellnt_sdk INTERFACE ${PROJECT_SOURCE_DIR}/sdk/include)
target_link_libraries(ushellnt_sdk INTERFACE Qt6::Core Qt6::RemoteObjects ushellnt_interfaces_source)

qt_add_executable(ushellnt-provider main.cpp)
target_link_libraries(ushellnt-provider PRIVATE
    Qt6::Core Qt6::RemoteObjects ushellnt_sdk ushellnt_common)
install(TARGETS ushellnt-provider RUNTIME DESTINATION ${USHELLNT_INSTALL_BINDIR})
