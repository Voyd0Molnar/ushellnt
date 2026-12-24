# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

# Code the host and the provider host share.
qt_add_library(ushellnt_common STATIC
    crashlog.h crashlog.cpp
    droppaths.h
    edition.h
    guardpolicy.h guardpolicy.cpp
    guardwatch.h guardwatch.cpp
    hermetic.h hermetic.cpp
    leakwatch.h leakwatch.cpp
    leftovers.h leftovers.cpp
    logredact.h logredact.cpp
    sessionend.h sessionend.cpp
    shellstate.h shellstate.cpp
    statefile.h statefile.cpp
    secrets.h secrets.cpp
    singleinstance.h singleinstance.cpp
    taskbar.h taskbar.cpp
    wakeups.h wakeups.cpp
    winhandles.h)
target_include_directories(ushellnt_common PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(ushellnt_common PUBLIC Qt6::Core)
if(WIN32)
    # Shell helpers for the official Windows providers.
    target_sources(ushellnt_common PRIVATE winshell.h winshell.cpp)
    target_link_libraries(ushellnt_common PUBLIC Qt6::Gui dbghelp shell32 user32 ole32 propsys)
    # secrets.cpp: Credential Manager (CredReadW, CredWriteW).
    target_link_libraries(ushellnt_common PUBLIC advapi32)
    # leftovers.cpp: a mode's power plan put back (PowerSetActiveScheme).
    target_link_libraries(ushellnt_common PUBLIC powrprof)
endif()
