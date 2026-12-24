# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

# No console window on Windows: autostart runs it. Its log is guard.log in
# the state folder.
qt_add_executable(ushellnt-guard WIN32 main.cpp storeupdate.h storeupdate.cpp)
target_link_libraries(ushellnt-guard PRIVATE Qt6::Core ushellnt_common)
if(WIN32)
    # storeupdate.cpp: the Store installs a staged update through C++/WinRT
    # (Windows.Services.Store), the Store edition only.
    target_link_libraries(ushellnt-guard PRIVATE windowsapp)
    target_sources(ushellnt-guard PRIVATE ${PROJECT_SOURCE_DIR}/core/common/dpiaware.manifest
        ${PROJECT_SOURCE_DIR}/assets/brand/ushellnt.rc)
    set_source_files_properties(storeupdate.cpp PROPERTIES COMPILE_OPTIONS "/bigobj")
endif()
install(TARGETS ushellnt-guard RUNTIME DESTINATION ${USHELLNT_INSTALL_BINDIR})

cmake_language(DEFER CALL ushellnt_finish_tests) # cmake/UShellNTTests.cmake

# Three quick crashes, then safe mode naming the plugin that was loading.
# No display needed.
set(_tests ${PROJECT_SOURCE_DIR}/core/host/tests)
add_test(NAME guard-starts-safe-mode-after-three-crashes
    COMMAND ushellnt-guard
        --plugins ${PROJECT_SOURCE_DIR}/plugins --plugins ${PROJECT_SOURCE_DIR}/themes
        --layout ${_tests}/layout.json --grab ${CMAKE_CURRENT_BINARY_DIR}/grab --crash-after 300
    WORKING_DIRECTORY ${_tests})
set_tests_properties(guard-starts-safe-mode-after-three-crashes PROPERTIES
    TIMEOUT 60
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_FORCE_STDERR_LOGGING=1"
    PASS_REGULAR_EXPRESSION "crash 3 of 3[^\n]*test\\.crash-after.*SAFE MODE - official plugins only; last loading: test\\.crash-after.*grabbed .*-left\\.png.*the shell quit"
    FAIL_REGULAR_EXPRESSION "giving up|cannot start")

# Signing out: the shell ending then is not a crash - not started again, the guard ends. The
# session end is pretended (USHELLNT_SESSION_ENDING), the leftovers run dry in a state folder of
# the test's own.
add_test(NAME guard-does-not-restart-while-the-session-ends
    COMMAND ushellnt-guard
        --plugins ${PROJECT_SOURCE_DIR}/plugins --plugins ${PROJECT_SOURCE_DIR}/themes
        --layout ${_tests}/layout.json --crash-after 300
    WORKING_DIRECTORY ${_tests})
set_tests_properties(guard-does-not-restart-while-the-session-ends PROPERTIES
    TIMEOUT 60
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_FORCE_STDERR_LOGGING=1;USHELLNT_INSTANCE=guard-session-end-test;USHELLNT_SESSION_ENDING=1;USHELLNT_LEFTOVERS_DRYRUN=1;USHELLNT_STATE_DIR=${CMAKE_CURRENT_BINARY_DIR}/session-end-state"
    PASS_REGULAR_EXPRESSION "started the shell.*the session is ending - not starting the shell again"
    FAIL_REGULAR_EXPRESSION "crash [0-9]+ of")
