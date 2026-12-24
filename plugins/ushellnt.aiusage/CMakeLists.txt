# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

# The name must match "entry.library" in plugin.json.
# apiusage.cpp: the OpenAI and Anthropic APIs (Qt Network) with the keys
# from the core's secrets store (ushellnt_common).
qt_add_plugin(ushellnt_aiusage SHARED aiusage.cpp apiusage.h apiusage.cpp)
target_link_libraries(ushellnt_aiusage PRIVATE Qt6::Core Qt6::Network Qt6::RemoteObjects ushellnt_sdk ushellnt_common)
