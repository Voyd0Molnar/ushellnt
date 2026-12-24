# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

# What every test gets, set once for a whole folder of tests after they are
# all added (cmake_language(DEFER CALL ushellnt_finish_tests) at the top of a
# CMakeLists.txt that adds tests), so a test added later needs nothing extra:
#
# - its own folders (test-data/<test>: state, config,
#   reports) and its own control socket: tests can run side by side
#   (ctest -j) and never meet the user's own shell or files. Provider pipes
#   already carry the host's process id (serviceregistry.cpp), test servers
#   listen on a free port, global hotkeys are never taken offscreen
#   (hotkey.cpp): no test needs a RESOURCE_LOCK today. One that comes to
#   need one (a fixed port, something of the whole desktop) gets
#   set_tests_properties(<test> PROPERTIES RESOURCE_LOCK <what>).
# - USHELLNT_TEST_TIMEOUT_SCALE, for a slow machine (a virtual machine, a busy
#   build host): ctest's TIMEOUT of each test times this, and the test
#   programs get it as USHELLNT_TEST_SLOW, which stretches their waits for a
#   condition (tests/testtime.h) - never what they check. 1 by default.
#   USHELLNT_TEST_SLOW in the environment when CMake configures sets it
#   (tools\build-windows.cmd configures every time):
#
#     set USHELLNT_TEST_SLOW=3
#     tools\build-windows.cmd
#
#   or cmake -DUSHELLNT_TEST_TIMEOUT_SCALE=3. Without either, a
#   USHELLNT_TEST_SLOW given to ctest alone stretches the tests' own waits
#   but not ctest's TIMEOUTs.
# - USHELLNT_LANGUAGE=en: the shell in English on a machine in any language,
#   as the tests compare its words.
# - USHELLNT_LAUNCH_FAKE=1: a link a widget opens (Qt.openUrlExternally) is
#   only recorded (core/host/caller.h) - no test starts a browser or an app.
# - USHELLNT_HERMETIC=1, always (a test cannot take it away; the source
#   check refuses a test that tries): the machine is left alone even where a
#   test sets no switch of its own, or unsets one in a cleanup - dry-run
#   stand-ins under the test's state folder, no real program, browser,
#   Settings page, sound, network host, taskbar, tray, volume, brightness,
#   media session, virtual desktop, keyboard layout, autostart, fonts or
#   PowerShell profile (core/common/hermetic.h; the whole list in
#   docs/test-matrix.md, "Hermetic by default").
# - USHELLNT_INSTANCE=ushellnt-test-<build>-<test>: the guard's and the
#   host's single-instance name (core/common/singleinstance.h) is the test's
#   own - a test never meets the shell running in the same session, or
#   another test. A test may set its own.
# - USHELLNT_TEXT_SCALE=1: Windows' text size never reaches the tests'
#   measurements (core/host/systemprefs.h). A test may set its own.
# - LABELS, added to a test's own: "unit" (a Qt Test program without a
#   window), "host" (one that starts a shell host offscreen: QML engine,
#   providers as processes) or "binary" (the shipped programs themselves,
#   or a tool such as lupdate). ctest -L unit runs the quick ones only.
# - RESOURCE_GROUPS "heavy:1" for every test that starts a host offscreen
#   (the "host" ones, and the "binary" ones with an offscreen platform):
#   with ctest --resource-spec-file <build>/ctest-resources.json at most
#   USHELLNT_HEAVY_TESTS (2) of them run at once, and the light ones fill
#   the rest of -j. Without that option ctest ignores RESOURCE_GROUPS, so
#   a run that does not ask is unchanged. tools\build-windows.cmd asks:
#   four whole shells side by side in a slow virtual machine starve each
#   other's waits.

set(USHELLNT_TEST_TIMEOUT_SCALE 1 CACHE STRING
    "Stretch test timeouts this many times (a whole number), for slow machines")
if("$ENV{USHELLNT_TEST_SLOW}" MATCHES "^[1-9][0-9]*$")
    set(USHELLNT_TEST_TIMEOUT_SCALE "$ENV{USHELLNT_TEST_SLOW}" CACHE STRING
        "Stretch test timeouts this many times (a whole number), for slow machines" FORCE)
endif()
if(NOT USHELLNT_TEST_TIMEOUT_SCALE MATCHES "^[1-9][0-9]*$")
    message(FATAL_ERROR "USHELLNT_TEST_TIMEOUT_SCALE must be a whole number from 1 up")
endif()
if(USHELLNT_TEST_TIMEOUT_SCALE GREATER 1)
    message(STATUS "Test timeouts stretched ${USHELLNT_TEST_TIMEOUT_SCALE} times")
endif()

# How many tests that start a whole host may run at once, when ctest is given
# the resource file below (ctest --resource-spec-file).
set(USHELLNT_HEAVY_TESTS 2 CACHE STRING
    "Tests that start a host offscreen run at most this many at once (with ctest --resource-spec-file)")
if(NOT USHELLNT_HEAVY_TESTS MATCHES "^[1-9][0-9]*$")
    message(FATAL_ERROR "USHELLNT_HEAVY_TESTS must be a whole number from 1 up")
endif()
file(CONFIGURE OUTPUT "${CMAKE_BINARY_DIR}/ctest-resources.json" CONTENT
    "{ \"version\": { \"major\": 1, \"minor\": 0 }, \"local\": [ { \"heavy\": [ { \"id\": \"0\", \"slots\": ${USHELLNT_HEAVY_TESTS} } ] } ] }\n")

# Tests in tests/ that run a shipped program or a tool, not only a Qt Test
# program of their own: "binary" (every test of core/host and core/guard is).
set(USHELLNT_BINARY_TESTS guardwatch translations-up-to-date)

function(ushellnt_finish_tests)
    # The control socket's name: per test and per build folder (two builds
    # testing at once), short enough for a Unix socket path.
    string(SHA1 _build "${CMAKE_BINARY_DIR}")
    string(SUBSTRING "${_build}" 0 8 _build)
    get_property(_tests DIRECTORY PROPERTY TESTS)
    foreach(_test IN LISTS _tests)
        string(MAKE_C_IDENTIFIER "${_test}" _id)

        get_test_property(${_test} TIMEOUT _timeout)
        if(_timeout)
            math(EXPR _timeout "${_timeout} * ${USHELLNT_TEST_TIMEOUT_SCALE}")
            set_tests_properties(${_test} PROPERTIES TIMEOUT ${_timeout})
        endif()

        get_test_property(${_test} ENVIRONMENT _env)
        if(NOT _env)
            set(_env "")
        endif()
        # Everything a shell writes, under test-data/<test>: never the user's
        # own folders, never another test's. A test that sets one itself
        # (qputenv) still wins.
        set(_data "${CMAKE_CURRENT_BINARY_DIR}/test-data/${_test}")
        # The secrets store too: a test never reads or writes the user's
        # Credential Manager (core/common/secrets.h).
        list(FILTER _env EXCLUDE REGEX "^USHELLNT_(STATE_DIR|CONFIG_DIR|REPORT_DIR|TEST_SLOW|SECRETS_FAKE|HERMETIC)=")
        list(APPEND _env
            "USHELLNT_HERMETIC=1"
            "USHELLNT_STATE_DIR=${_data}/state"
            "USHELLNT_CONFIG_DIR=${_data}/config"
            "USHELLNT_REPORT_DIR=${_data}/reports"
            "USHELLNT_SECRETS_FAKE=${_data}/secrets.json")
        if(USHELLNT_TEST_TIMEOUT_SCALE GREATER 1)
            list(APPEND _env "USHELLNT_TEST_SLOW=${USHELLNT_TEST_TIMEOUT_SCALE}")
            # The providers' handshake answer too (2 s in the shell): many
            # test programs start providers at once on a slow machine.
            if(NOT _env MATCHES "USHELLNT_PROVIDER_AUTH_MS=")
                math(EXPR _auth "2000 * ${USHELLNT_TEST_TIMEOUT_SCALE}")
                list(APPEND _env "USHELLNT_PROVIDER_AUTH_MS=${_auth}")
            endif()
        endif()
        if(NOT _env MATCHES "USHELLNT_CONTROL=")
            list(APPEND _env "USHELLNT_CONTROL=ushellnt-test-${_build}-${_id}")
        endif()
        # The single-instance name too (the guard, the host): never the
        # user's running shell's, never another test's.
        if(NOT _env MATCHES "USHELLNT_INSTANCE=")
            list(APPEND _env "USHELLNT_INSTANCE=ushellnt-test-${_build}-${_id}")
        endif()
        # Text at 100 %, whatever Windows' text size: tests measure.
        if(NOT _env MATCHES "USHELLNT_TEXT_SCALE=")
            list(APPEND _env "USHELLNT_TEXT_SCALE=1")
        endif()
        # English, whatever the machine's display language: tests compare
        # the shell's own words (core/host/translations.h). A test may set
        # its own.
        if(NOT _env MATCHES "USHELLNT_LANGUAGE=")
            list(APPEND _env "USHELLNT_LANGUAGE=en")
        endif()
        # Offscreen on Windows, Qt's own font database looks for fonts in
        # <Qt>/lib/fonts, which an installed Qt has not ("Cannot find font
        # directory", once per test program): the shell's bundled fonts
        # instead - what the bars draw with, and a small folder to read.
        if(WIN32 AND _env MATCHES "QT_QPA_PLATFORM=offscreen" AND NOT _env MATCHES "QT_QPA_FONTDIR=")
            list(APPEND _env "QT_QPA_FONTDIR=${CMAKE_BINARY_DIR}/bin/fonts")
        endif()
        # Links opened from QML are only recorded, never opened.
        if(NOT _env MATCHES "USHELLNT_LAUNCH_FAKE=")
            list(APPEND _env "USHELLNT_LAUNCH_FAKE=1")
        endif()
        set_tests_properties(${_test} PROPERTIES ENVIRONMENT "${_env}")

        # What kind of test it is (LABELS, beside a test's own) and whether
        # it starts a whole host offscreen (RESOURCE_GROUPS heavy, unless it
        # names groups of its own).
        set(_offscreen FALSE)
        if(_env MATCHES "QT_QPA_PLATFORM=offscreen")
            set(_offscreen TRUE)
        endif()
        if(NOT CMAKE_CURRENT_SOURCE_DIR STREQUAL "${PROJECT_SOURCE_DIR}/tests" OR _test IN_LIST USHELLNT_BINARY_TESTS)
            set(_kind binary)
        elseif(_offscreen)
            set(_kind host)
        else()
            set(_kind unit)
        endif()
        get_test_property(${_test} LABELS _labels)
        if(NOT _labels)
            set(_labels "")
        endif()
        list(APPEND _labels ${_kind})
        list(REMOVE_DUPLICATES _labels)
        set_tests_properties(${_test} PROPERTIES LABELS "${_labels}")
        get_test_property(${_test} RESOURCE_GROUPS _groups)
        if(_offscreen AND NOT _groups)
            set_tests_properties(${_test} PROPERTIES RESOURCE_GROUPS "heavy:1")
        endif()
    endforeach()

    # The Qt Test programs of this folder: QTRY_* without a timeout of their
    # own wait 5 s times the scale too (tests/testtime.cpp).
    get_property(_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
    foreach(_target IN LISTS _targets)
        if(_target MATCHES "^tst_")
            target_sources(${_target} PRIVATE ${PROJECT_SOURCE_DIR}/tests/testtime.cpp)
        endif()
    endforeach()
endfunction()
