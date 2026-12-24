# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

find_package(Qt6 6.8 QUIET COMPONENTS Test)
if(NOT Qt6Test_FOUND)
    message(STATUS "Qt Test not found: unit tests are not built")
    return()
endif()

# Once all are added: each test its own state folder and control socket,
# timeouts stretched on slow machines, tests/testtime.cpp in every tst_.
cmake_language(DEFER CALL ushellnt_finish_tests) # cmake/UShellNTTests.cmake

qt_add_plugin(ushellnt_test_mock SHARED plugins/test.mock/mock.cpp)
target_link_libraries(ushellnt_test_mock PRIVATE Qt6::Core Qt6::Gui Qt6::RemoteObjects ushellnt_sdk)
# network/1 without hardware (tests/plugins/test.network): its own library,
# so the network widget's test needs nothing of the mock above.
qt_add_plugin(ushellnt_test_network SHARED plugins/test.network/network.cpp)
target_link_libraries(ushellnt_test_network PRIVATE Qt6::Core Qt6::RemoteObjects ushellnt_sdk)

qt_add_executable(tst_core tst_core.cpp)
target_compile_definitions(tst_core PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_core PRIVATE ushellnt_host Qt6::Test)
add_test(NAME core COMMAND tst_core)

# Windows' session and system messages mapped to SystemEvents without Windows (the displays dark and lit,
# unseen), the watchdog's grace after waking, and what a failed scene graph does (graphicsrecovery.h).
qt_add_executable(tst_systemevents tst_systemevents.cpp)
target_link_libraries(tst_systemevents PRIVATE ushellnt_host Qt6::Test)
add_test(NAME systemevents COMMAND tst_systemevents)
set_tests_properties(systemevents PROPERTIES TIMEOUT 60 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen;USHELLNT_RESYNC_SETTLE_MS=50")

qt_add_executable(tst_logredact tst_logredact.cpp)
target_link_libraries(tst_logredact PRIVATE ushellnt_common Qt6::Test)
add_test(NAME logredact COMMAND tst_logredact)

qt_add_executable(tst_statefile tst_statefile.cpp)
target_link_libraries(tst_statefile PRIVATE ushellnt_common Qt6::Test)
add_test(NAME statefile COMMAND tst_statefile)

# Providers' polling at the machine's pace, rows and properties sent only
# when changed, the wakeup counter (docs/power.md).
qt_add_executable(tst_power tst_power.cpp)
target_link_libraries(tst_power PRIVATE ushellnt_common ushellnt_sdk Qt6::Gui Qt6::Test)
add_test(NAME power COMMAND tst_power)

qt_add_executable(tst_apps tst_apps.cpp)
target_compile_definitions(tst_apps PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_apps PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_apps ushellnt-provider ushellnt_test_mock)
add_test(NAME apps-widget COMMAND tst_apps WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(apps-widget PROPERTIES TIMEOUT 300 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")

qt_add_executable(tst_thumbbuttons tst_thumbbuttons.cpp)
target_compile_definitions(tst_thumbbuttons PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_thumbbuttons PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_thumbbuttons ushellnt-provider ushellnt_test_mock)
add_test(NAME thumb-buttons COMMAND tst_thumbbuttons WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(thumb-buttons PROPERTIES TIMEOUT 300 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")

qt_add_executable(tst_windowpreview tst_windowpreview.cpp)
target_link_libraries(tst_windowpreview PRIVATE ushellnt_host Qt6::Test)
add_test(NAME window-preview COMMAND tst_windowpreview)
set_tests_properties(window-preview PROPERTIES TIMEOUT 120 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software")

qt_add_executable(tst_panels tst_panels.cpp)
target_compile_definitions(tst_panels PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_panels PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_panels ushellnt-provider ushellnt_processes ushellnt_sysstats)
add_test(NAME panels COMMAND tst_panels WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(panels PROPERTIES TIMEOUT 360 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")

qt_add_executable(tst_widgets tst_widgets.cpp)
target_compile_definitions(tst_widgets PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_widgets PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test Qt6::Network)
add_dependencies(tst_widgets ushellnt-provider ushellnt-msg ushellnt_test_mock ushellnt_sysstats ushellnt_power ushellnt_audio ushellnt_brightness)
# One test per test function (widgets.<function>), read from the source: no
# single entry runs for minutes, and ctest -j runs them side by side. A new
# function is picked up when CMake configures again (the file is a configure
# dependency). `ctest -R widgets` still runs all of them.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS tst_widgets.cpp)
file(STRINGS tst_widgets.cpp _lines REGEX "^(    void [A-Za-z0-9_]+\\(\\)|private slots:|private Q_SLOTS:)$")
set(_slots FALSE)
set(_widget_tests "")
foreach(_line IN LISTS _lines)
    if(_line MATCHES "slots:$|SLOTS:$")
        set(_slots TRUE)
    elseif(_slots AND _line MATCHES "^    void ([A-Za-z0-9_]+)\\(\\)$")
        set(_function ${CMAKE_MATCH_1})
        if(_function MATCHES "_data$" OR _function MATCHES "^(init|cleanup)(TestCase)?$")
            continue()
        endif()
        add_test(NAME widgets.${_function} COMMAND tst_widgets ${_function}
                 WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
        set_tests_properties(widgets.${_function} PROPERTIES TIMEOUT 120 LABELS widgets ENVIRONMENT
            "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")
        list(APPEND _widget_tests ${_function})
    endif()
endforeach()
list(LENGTH _widget_tests _count)
if(_count LESS 10)
    message(FATAL_ERROR "tst_widgets.cpp: found ${_count} test functions (${_widget_tests}) - did its layout change?")
endif()

# The test matrix: sleep and wake, unlock and RDP reconnects, display and scale
# changes, a full-screen app, Explorer starting again - bars back at their edges
# (docs/test-matrix.md has the manual Windows list).
qt_add_executable(tst_matrix tst_matrix.cpp)
target_compile_definitions(tst_matrix PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_matrix PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_matrix ushellnt-provider ushellnt_test_mock)
add_test(NAME matrix COMMAND tst_matrix WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(matrix PROPERTIES TIMEOUT 120 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic;USHELLNT_RESYNC_SETTLE_MS=50")

# Speed as a feature: every menu, popover, the palette and the Control Center opens in under 100 ms warm,
# 400 ms cold (USHELLNT_SPEED_SLACK=<factor> widens both on a slow machine, 1.5 by default where
# USHELLNT_TEST_SLOW is above 1; USHELLNT_TEST_NUMBERS=<folder>
# writes the times to menus.json).
qt_add_executable(tst_menus tst_menus.cpp)
target_compile_definitions(tst_menus PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_menus PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_menus ushellnt-provider ushellnt_test_mock)
add_test(NAME menus COMMAND tst_menus WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(menus PROPERTIES TIMEOUT 180 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")

# The MPRIS provider against a made-up player on a private D-Bus (Linux).
if(NOT WIN32 AND NOT APPLE)
    find_package(Qt6 REQUIRED COMPONENTS DBus)
    qt_add_executable(tst_mpris tst_mpris.cpp)
    target_compile_definitions(tst_mpris PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
    target_link_libraries(tst_mpris PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test Qt6::DBus)
    add_dependencies(tst_mpris ushellnt-provider ushellnt_linux_mpris)
    add_test(NAME mpris COMMAND tst_mpris WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
    set_tests_properties(mpris PROPERTIES TIMEOUT 120 ENVIRONMENT
        "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")
endif()

# Privacy indicators: the real privacy provider fed a made-up list, the widget in a dock.
qt_add_executable(tst_privacy tst_privacy.cpp)
target_compile_definitions(tst_privacy PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_privacy PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_privacy ushellnt-provider ushellnt_privacy)
add_test(NAME privacy COMMAND tst_privacy WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(privacy PROPERTIES TIMEOUT 120 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")

# "Report a problem": a running shell writes its report folder.
qt_add_executable(tst_bugreport tst_bugreport.cpp)
target_compile_definitions(tst_bugreport PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_bugreport PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_bugreport ushellnt-provider ushellnt_sysstats)
add_test(NAME bugreport COMMAND tst_bugreport WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(bugreport PROPERTIES TIMEOUT 120 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")

# `ushellnt msg`'s channel: this user's socket only, a request too long or not one,
# a silent client dropped, an unknown command, a locked layout the pipe cannot change.
qt_add_executable(tst_controlchannel tst_controlchannel.cpp)
target_compile_definitions(tst_controlchannel PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_controlchannel PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_test(NAME control-channel COMMAND tst_controlchannel WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(control-channel PROPERTIES TIMEOUT 120 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")

# Modes that give everything back (Cinema, Game), in a dry run for the system's settings;
# Game's quiet polling (a polling test widget, tests/pollers, and sysstats' interest), the
# shell's notices kept in a mode, Windows' notification state from a made-up one.
qt_add_executable(tst_modes tst_modes.cpp)
target_compile_definitions(tst_modes PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_modes PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_modes ushellnt-provider ushellnt_sysstats)
add_test(NAME modes COMMAND tst_modes WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(modes PROPERTIES TIMEOUT 120 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")

# The Linux tray provider (StatusNotifierItem) against a made-up app on a
# private D-Bus (Linux).
if(NOT WIN32 AND NOT APPLE)
    find_package(Qt6 REQUIRED COMPONENTS DBus)
    qt_add_executable(tst_sni tst_sni.cpp)
    target_compile_definitions(tst_sni PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
    target_link_libraries(tst_sni PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test Qt6::DBus)
    add_dependencies(tst_sni ushellnt-provider ushellnt_linux_sni)
    add_test(NAME sni COMMAND tst_sni WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
    set_tests_properties(sni PROPERTIES TIMEOUT 120 ENVIRONMENT
        "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")
endif()

# Presets made of parts and safe apply (a trial that goes back unless kept).
qt_add_executable(tst_presets tst_presets.cpp)
target_compile_definitions(tst_presets PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_presets PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_presets ushellnt-provider)
add_test(NAME presets COMMAND tst_presets WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(presets PROPERTIES TIMEOUT 120 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")

# The keys as a preset part: saved, applied on trial and put back, refused
# keys left out, the administrator's policy winning.
qt_add_executable(tst_presets2 tst_presets2.cpp)
target_compile_definitions(tst_presets2 PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_presets2 PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_presets2 ushellnt-provider)
add_test(NAME presets2 COMMAND tst_presets2 WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(presets2 PROPERTIES TIMEOUT 120 LABELS host RESOURCE_GROUPS "heavy:1" ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")

# Scratchpads: started, placed, put away and brought back through the mock's windows/1.2.
qt_add_executable(tst_scratchpads tst_scratchpads.cpp)
target_compile_definitions(tst_scratchpads PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_scratchpads PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_scratchpads ushellnt-provider ushellnt_test_mock)
add_test(NAME scratchpads COMMAND tst_scratchpads WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(scratchpads PROPERTIES TIMEOUT 120 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")

# The desktop without Explorer: room for the bars, wallpaper, keys, the offer to start it.
qt_add_executable(tst_noexplorer tst_noexplorer.cpp)
target_compile_definitions(tst_noexplorer PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_noexplorer PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_noexplorer ushellnt-provider ushellnt_test_mock)
add_test(NAME noexplorer COMMAND tst_noexplorer WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(noexplorer PROPERTIES TIMEOUT 120 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")

# Lock layout, export and import, the desktop saved as a preset.
qt_add_executable(tst_layoutio tst_layoutio.cpp)
target_compile_definitions(tst_layoutio PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_layoutio PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_layoutio ushellnt-provider)
add_test(NAME layoutio COMMAND tst_layoutio WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(layoutio PROPERTIES TIMEOUT 120 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")

# The layout editor on its own: undo gives a widget back whole, a burst of one
# setting is one step and few writes, a file read again leaves nothing to redo,
# a profile's changes stay out of the user's undo.
qt_add_executable(tst_layouteditor tst_layouteditor.cpp)
target_link_libraries(tst_layouteditor PRIVATE ushellnt_host Qt6::Test)
add_test(NAME layouteditor COMMAND tst_layouteditor)
set_tests_properties(layouteditor PROPERTIES TIMEOUT 60 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# Plugin archives unpacked on a thread of their own (core/host/installjob.h): the GUI
# thread keeps running, progress comes, one job at a time, a cancel or a bad archive leaves nothing.
qt_add_executable(tst_installjob tst_installjob.cpp)
target_link_libraries(tst_installjob PRIVATE ushellnt_host Qt6::Test)
add_test(NAME installjob COMMAND tst_installjob)
set_tests_properties(installjob PROPERTIES TIMEOUT 120)

# Kiosk mode: locked, its app kept running, reset, left with the code (dry run).
qt_add_executable(tst_kiosk tst_kiosk.cpp)
target_compile_definitions(tst_kiosk PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_kiosk PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_kiosk ushellnt-provider ushellnt_test_mock)
add_test(NAME kiosk COMMAND tst_kiosk WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(kiosk PROPERTIES TIMEOUT 120 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")

# Where my day went: timeuse/1 and its widget, the app in front made up.
qt_add_executable(tst_timeuse tst_timeuse.cpp)
target_compile_definitions(tst_timeuse PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_timeuse PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_timeuse ushellnt-provider ushellnt_timeuse)
add_test(NAME timeuse COMMAND tst_timeuse WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(timeuse PROPERTIES TIMEOUT 120 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")

# Remote hosts: remotes/1 from a made-up home folder, and in the command palette.
qt_add_executable(tst_remotes tst_remotes.cpp)
target_compile_definitions(tst_remotes PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_remotes PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_remotes ushellnt-provider ushellnt_remotes)
add_test(NAME remotes COMMAND tst_remotes WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(remotes PROPERTIES TIMEOUT 120 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")

# The command palette that learns: rank.js (order, decay, what is kept), the
# uses in the state dir, command plugins (tests/commands), background jobs
# ending in the shell's own notification.
qt_add_executable(tst_palette tst_palette.cpp)
target_compile_definitions(tst_palette PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_palette PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_palette ushellnt-provider)
add_test(NAME palette COMMAND tst_palette WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(palette PROPERTIES TIMEOUT 120 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")

# Command plugins, second part: the palette's search budget (searchguard.js),
# the calculator's parser (calc.js), the calculator in the palette and a
# plugin paused for searching too slowly (tests/commands2).
qt_add_executable(tst_palette2 tst_palette2.cpp)
target_compile_definitions(tst_palette2 PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_palette2 PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_palette2 ushellnt-provider)
add_test(NAME palette2 COMMAND tst_palette2 WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(palette2 PROPERTIES TIMEOUT 120 LABELS host RESOURCE_GROUPS "heavy:1" ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")

# The search: what Windows' index is asked, what a browser is started with, the list's groups, and
# the search with the real files provider looking in a made-up folder.
qt_add_executable(tst_search tst_search.cpp)
target_include_directories(tst_search PRIVATE ${PROJECT_SOURCE_DIR}/plugins/ushellnt.win.files)
target_compile_definitions(tst_search PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_search PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_search ushellnt-provider ushellnt_test_mock)
if(WIN32)
    add_dependencies(tst_search ushellnt_win_files)
endif()
add_test(NAME search COMMAND tst_search WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(search PROPERTIES TIMEOUT 180 LABELS host RESOURCE_GROUPS "heavy:1" ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")

# Keyboard: keyboard/1 and its widget with a made-up keyboard.
qt_add_executable(tst_keyboard tst_keyboard.cpp)
target_compile_definitions(tst_keyboard PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_keyboard PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_keyboard ushellnt-provider ushellnt_keyboard)
add_test(NAME keyboard COMMAND tst_keyboard WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(keyboard PROPERTIES TIMEOUT 120 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")

# A domain password's expiry from the directory's answers (made up): the computed time (fine-grained
# policies) first, then the user's PSO, then the domain's maximum age; never, smart card, change now; the
# last answer kept (dates only) and said "as of" away from the domain. The logic alone, no Windows.
qt_add_executable(tst_keyboard2 tst_keyboard2.cpp ${PROJECT_SOURCE_DIR}/plugins/ushellnt.keyboard/passwordexpiry.cpp)
target_include_directories(tst_keyboard2 PRIVATE ${PROJECT_SOURCE_DIR}/plugins/ushellnt.keyboard)
target_link_libraries(tst_keyboard2 PRIVATE Qt6::Core Qt6::Test)
add_test(NAME keyboard2 COMMAND tst_keyboard2)
set_tests_properties(keyboard2 PROPERTIES TIMEOUT 60)

# Deployment: the administrator's policy, the machine's layout, portable mode.
qt_add_executable(tst_deployment tst_deployment.cpp)
target_compile_definitions(tst_deployment PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_deployment PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_deployment ushellnt-provider)
add_test(NAME deployment COMMAND tst_deployment WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(deployment PROPERTIES TIMEOUT 120 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")

# The GitHub edition's parts in any build: the edition gate for both
# columns, a moved folder's start-at-sign-in value, the zip's scripts.
qt_add_executable(tst_githubedition tst_githubedition.cpp)
target_compile_definitions(tst_githubedition PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_githubedition PRIVATE ushellnt_host Qt6::Test)
add_test(NAME githubedition COMMAND tst_githubedition)
set_tests_properties(githubedition PROPERTIES TIMEOUT 60)

# The policy: the computer's part over the user's, fixed values refused,
# the plugin allow-list, a read-only layout offline, a change applied live.
qt_add_executable(tst_policy tst_policy.cpp)
target_compile_definitions(tst_policy PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_policy PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_policy ushellnt-provider)
add_test(NAME policy COMMAND tst_policy WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(policy PROPERTIES TIMEOUT 120 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")

# Workspaces: workspaces/1 against made-up servers of each backend, and its widget.
qt_add_executable(tst_workspaces tst_workspaces.cpp)
target_compile_definitions(tst_workspaces PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_workspaces PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test Qt6::Network)
find_package(Qt6 QUIET COMPONENTS WebSockets)
if(Qt6WebSockets_FOUND)
    target_compile_definitions(tst_workspaces PRIVATE HAVE_WEBSOCKETS)
    target_link_libraries(tst_workspaces PRIVATE Qt6::WebSockets)
endif()
if(NOT WIN32 AND NOT APPLE)
    find_package(Qt6 REQUIRED COMPONENTS DBus)
    target_link_libraries(tst_workspaces PRIVATE Qt6::DBus)
endif()
add_dependencies(tst_workspaces ushellnt-provider ushellnt_workspaces)
add_test(NAME workspaces COMMAND tst_workspaces WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(workspaces PROPERTIES TIMEOUT 180 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")

# First start: the welcome once, the keys, what is missing.
qt_add_executable(tst_welcome tst_welcome.cpp)
target_compile_definitions(tst_welcome PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_welcome PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_welcome ushellnt-provider)
add_test(NAME welcome COMMAND tst_welcome WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(welcome PROPERTIES TIMEOUT 180 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")

# Every panel in every language, in the product's own style: no text cut off.
qt_add_executable(tst_panellanguages tst_panellanguages.cpp)
target_compile_definitions(tst_panellanguages PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_panellanguages PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_panellanguages ushellnt-provider)
add_test(NAME panellanguages COMMAND tst_panellanguages WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(panellanguages PROPERTIES TIMEOUT 180 LABELS host RESOURCE_GROUPS "heavy:1" ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=FluentWinUI3")

# What a new user meets first: nothing "missing" while the services start, the bundled font's ordinary weight, the
# programs' icon. The font once more on Windows' own screen driver (no window is shown): only there it came out thin.
qt_add_executable(tst_firststart tst_firststart.cpp)
target_compile_definitions(tst_firststart PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_firststart PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_firststart ushellnt ushellnt-guard ushellnt-msg ushellnt-sandbox ushellnt-provider ushellnt_test_mock)
add_test(NAME firststart COMMAND tst_firststart WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(firststart PROPERTIES TIMEOUT 60 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")
if(WIN32)
    add_test(NAME firststart-fonts COMMAND tst_firststart nameWithAllWeights textIsNotThin
        WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
    set_tests_properties(firststart-fonts PROPERTIES TIMEOUT 30 ENVIRONMENT
        "QT_QPA_PLATFORM=windows;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")
endif()

# What is missing, the rest: location, a required key, hosts of turned-off plugins, the policy's; the way back.
qt_add_executable(tst_welcome2 tst_welcome2.cpp)
target_compile_definitions(tst_welcome2 PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_welcome2 PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_welcome2 ushellnt-provider)
add_test(NAME welcome2 COMMAND tst_welcome2 WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(welcome2 PROPERTIES TIMEOUT 180 LABELS host RESOURCE_GROUPS "heavy:1" ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")

# This machine at a glance: the machine provider reading a made-up system, the widget in a dock.
qt_add_executable(tst_machine tst_machine.cpp)
target_compile_definitions(tst_machine PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_machine PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_machine ushellnt-provider ushellnt_machine)
add_test(NAME machine COMMAND tst_machine WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(machine PROPERTIES TIMEOUT 120 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")

# AI usage: the real aiusage provider reading made-up Claude Code logs, the widget in a dock.
qt_add_executable(tst_aiusage tst_aiusage.cpp)
target_compile_definitions(tst_aiusage PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_aiusage PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_aiusage ushellnt-provider ushellnt_aiusage)
add_test(NAME aiusage COMMAND tst_aiusage WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(aiusage PROPERTIES TIMEOUT 120 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")

# AI usage, the provider alone (loaded in the test): aiusage/1.1's cost, limits and source, 1.0 still served,
# keys never in a log or a file, no API request on battery, Codex's percentages and its too-old logs.
qt_add_executable(tst_aiusage2 tst_aiusage2.cpp)
target_compile_definitions(tst_aiusage2 PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}"
    AIUSAGE_PLUGIN="$<TARGET_FILE:ushellnt_aiusage>")
target_link_libraries(tst_aiusage2 PRIVATE Qt6::Core Qt6::Network Qt6::RemoteObjects Qt6::Test ushellnt_sdk ushellnt_interfaces_replica)
add_dependencies(tst_aiusage2 ushellnt_aiusage)
add_test(NAME aiusage2 COMMAND tst_aiusage2)
set_tests_properties(aiusage2 PROPERTIES TIMEOUT 120)

# The secrets store on its fake: each plugin its own, nothing without the permission, never read back into QML, never in an export.
qt_add_executable(tst_secrets tst_secrets.cpp)
target_compile_definitions(tst_secrets PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_secrets PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_secrets ushellnt-provider)
add_test(NAME secrets COMMAND tst_secrets WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(secrets PROPERTIES TIMEOUT 120 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")

# Plugin index: PluginIndex with made-up plugins next to the real ones, the panel's plain words.
qt_add_executable(tst_pluginindex tst_pluginindex.cpp)
target_compile_definitions(tst_pluginindex PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_pluginindex PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_pluginindex ushellnt-provider)
add_test(NAME pluginindex COMMAND tst_pluginindex WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(pluginindex PROPERTIES TIMEOUT 120 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")

# The environment tag's bar tint: a menu bar and a dock tinted by the machine widget's tag.
qt_add_executable(tst_envtag tst_envtag.cpp)
target_compile_definitions(tst_envtag PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_envtag PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_envtag ushellnt-provider ushellnt_machine)
add_test(NAME envtag COMMAND tst_envtag WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(envtag PROPERTIES TIMEOUT 120 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")

# Bars kept to their monitor (serial, model, place), waiting while it is away; "Show this bar on".
qt_add_executable(tst_monitors tst_monitors.cpp)
target_compile_definitions(tst_monitors PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_monitors PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_monitors ushellnt-provider)
add_test(NAME monitors COMMAND tst_monitors WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(monitors PROPERTIES TIMEOUT 120 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")

# Popover placement and room (VM run 18, Qt 6.8): away from the bar, inside
# the monitor, a tall card kept to the room and scrolling, for Popup.Window
# and Popup.Item alike.
qt_add_executable(tst_popover2 tst_popover2.cpp)
target_compile_definitions(tst_popover2 PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_popover2 PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_popover2 ushellnt-provider)
add_test(NAME popover2 COMMAND tst_popover2 WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(popover2 PROPERTIES TIMEOUT 120 LABELS host RESOURCE_GROUPS "heavy:1" ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")

# Lightness at rest: the default layout keeps nothing repeating or animating
# once it settled; a locked session tells the sampling providers nobody looks.
qt_add_executable(tst_idle tst_idle.cpp)
target_compile_definitions(tst_idle PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_idle PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_idle ushellnt-provider ushellnt_test_mock ushellnt_test_network ushellnt_sysstats)
add_test(NAME idle COMMAND tst_idle WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(idle PROPERTIES TIMEOUT 120 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")

# The start-up's order: the bars draw before a slow provider answers; no panel and not the OSD's QML before the first frame.
qt_add_executable(tst_startup tst_startup.cpp)
target_compile_definitions(tst_startup PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_startup PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_startup ushellnt-provider ushellnt_test_mock)
add_test(NAME startup COMMAND tst_startup WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(startup PROPERTIES TIMEOUT 120 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")

# The start's timing: providers the bars ask for start after the first frame, one after another; `msg startup`'s phases.
qt_add_executable(tst_startup2 tst_startup2.cpp)
target_compile_definitions(tst_startup2 PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_startup2 PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_startup2 ushellnt-provider ushellnt_test_mock)
add_test(NAME startup-timing COMMAND tst_startup2 WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(startup-timing PROPERTIES TIMEOUT 120 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")

# Glass that holds up: text at 4.5:1 over light, dark and busy backdrops with the gloss, reflection and tint counted.
qt_add_executable(tst_glass tst_glass.cpp)
target_compile_definitions(tst_glass PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_glass PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_glass ushellnt-provider ushellnt_test_mock)
add_test(NAME glass COMMAND tst_glass WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(glass PROPERTIES TIMEOUT 120 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")

# One look from the first frame: every panel's first frame in the theme's colours, light and dark; cloaked until drawn;
# the bars, popovers, menus, toasts and the OSD shown clearing to the theme or transparent, never white.
qt_add_executable(tst_windowlook tst_windowlook.cpp)
target_compile_definitions(tst_windowlook PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_windowlook PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_windowlook ushellnt-provider ushellnt_processes ushellnt_sysstats ushellnt_test_mock)
add_test(NAME windowlook COMMAND tst_windowlook WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(windowlook PROPERTIES TIMEOUT 180 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")

# The controls' accent in the style the shell ships with (FluentWinUI3): in the windows open and in those made later,
# after a colour scheme, back to the theme's own, and after an accent of the user's.
qt_add_executable(tst_controlaccent tst_controlaccent.cpp)
target_compile_definitions(tst_controlaccent PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_controlaccent PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_controlaccent ushellnt-provider ushellnt_processes ushellnt_sysstats ushellnt_test_mock)
add_test(NAME controlaccent COMMAND tst_controlaccent WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(controlaccent PROPERTIES TIMEOUT 60 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=FluentWinUI3")

# The bars' settings page: height, icon size, magnify, the wheel on the bar (the mock's volume), in place, one undo step each.
qt_add_executable(tst_barsettings tst_barsettings.cpp)
target_compile_definitions(tst_barsettings PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_barsettings PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_barsettings ushellnt-provider ushellnt_test_mock ushellnt_sysstats ushellnt_power ushellnt_audio ushellnt_brightness)
add_test(NAME barsettings COMMAND tst_barsettings WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(barsettings PROPERTIES TIMEOUT 180 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")

# Bars that hide automatically: the strip, the delays, held by a popover and edit mode, full-screen apps, no room reserved, the tweak with one undo step.
qt_add_executable(tst_autohide tst_autohide.cpp)
target_compile_definitions(tst_autohide PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_autohide PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_autohide ushellnt-provider ushellnt_test_mock ushellnt_sysstats ushellnt_power ushellnt_audio ushellnt_brightness)
add_test(NAME autohide COMMAND tst_autohide WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(autohide PROPERTIES TIMEOUT 180 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")

# The Control Center's cards (from the manifests; hide and move, one undo step each) and the volume/brightness OSD on the mock.
qt_add_executable(tst_controlcenter tst_controlcenter.cpp)
target_compile_definitions(tst_controlcenter PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_controlcenter PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_controlcenter ushellnt-provider ushellnt_test_mock ushellnt_sysstats ushellnt_power ushellnt_audio ushellnt_brightness)
add_test(NAME controlcenter COMMAND tst_controlcenter WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(controlcenter PROPERTIES TIMEOUT 180 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")

# The network widget on the mock network/1: the connection on the bar, the card's
# metered note and Wi-Fi list, joining (a warning before an open network), the radio switches.
qt_add_executable(tst_network tst_network.cpp)
target_compile_definitions(tst_network PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_network PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_network ushellnt-provider ushellnt_test_network)
add_test(NAME network-widget COMMAND tst_network WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(network-widget PROPERTIES TIMEOUT 180 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")

# Narrator and the keyboard alone (docs/accessibility.md): every control Tab reaches in the
# panels has a role and a name, Tab goes round the Control Center and back, a bar tile says
# what its widget shows and Enter / Esc open and leave its card, Esc closes a panel, the OSD's
# words. The mock providers stand in for the machine.
qt_add_executable(tst_a11y2 tst_a11y2.cpp)
target_compile_definitions(tst_a11y2 PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_a11y2 PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_a11y2 ushellnt-provider ushellnt_test_mock ushellnt_sysstats ushellnt_power ushellnt_audio ushellnt_brightness)
add_test(NAME a11y2 COMMAND tst_a11y2 WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(a11y2 PROPERTIES TIMEOUT 240 LABELS host RESOURCE_GROUPS "heavy:1" ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")

# "Get apps", the rest of its ROADMAP item: installed by winget id or found by name and
# publisher in the Start menu's list, an update from a newer version (1.10 > 1.9), the category
# filter, the installed app's own icon, nothing fetched from the network. A made-up winget and
# the mock's Start menu; winget.js read by a plain QJSEngine.
qt_add_executable(tst_getapps2 tst_getapps2.cpp)
target_compile_definitions(tst_getapps2 PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_getapps2 PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_getapps2 ushellnt-provider ushellnt_test_mock)
add_test(NAME getapps2 COMMAND tst_getapps2 WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(getapps2 PROPERTIES TIMEOUT 180 LABELS host RESOURCE_GROUPS "heavy:1" ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")

# Plugins held to their manifests (core/host/caller.h): two made-up widgets, one asking for
# launch, processes and secrets, one for nothing - links (only recorded), programs, jobs,
# another plugin's secret, borrowing another plugin's rights; what the plugin index shows.
qt_add_executable(tst_permissions tst_permissions.cpp)
target_compile_definitions(tst_permissions PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_permissions PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_permissions ushellnt-provider ushellnt_test_mock)
add_test(NAME permissions COMMAND tst_permissions WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(permissions PROPERTIES TIMEOUT 120 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic;USHELLNT_LAUNCH_FAKE=1")

# The official plugins' QML compiled ahead (core/host/qmlprewarm.h): the plan, compiled not made, still told apart by the core.
qt_add_executable(tst_prewarm tst_prewarm.cpp)
target_compile_definitions(tst_prewarm PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_prewarm PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_prewarm ushellnt-provider ushellnt_test_mock)
add_test(NAME prewarm COMMAND tst_prewarm WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(prewarm PROPERTIES TIMEOUT 120 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic;USHELLNT_LAUNCH_FAKE=1")

# Windows' notifications in the notification centre (notifications/1, Windows made up): asked first, the cap, search, rules, the card.
qt_add_executable(tst_notifications tst_notifications.cpp)
target_compile_definitions(tst_notifications PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_notifications PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_notifications ushellnt-provider ushellnt_notifications ushellnt_test_mock ushellnt_sysstats ushellnt_power ushellnt_audio ushellnt_brightness)
add_test(NAME notifications COMMAND tst_notifications WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(notifications PROPERTIES TIMEOUT 180 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")

# `ushellnt msg` commands no other test asks: the version, themes, panels, plugins and
# colour schemes listed and picked, cleanup only listing, the taskbar given back, kiosk
# mode's answers while off, every usage line. One host, the mock provider behind it.
qt_add_executable(tst_msgcommands tst_msgcommands.cpp)
target_compile_definitions(tst_msgcommands PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_msgcommands PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_msgcommands ushellnt-provider ushellnt_test_mock ushellnt_sysstats)
add_test(NAME msgcommands COMMAND tst_msgcommands WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(msgcommands PROPERTIES TIMEOUT 120 LABELS host RESOURCE_GROUPS "heavy:1" ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")

# The shell's language: Windows' display language or the layout's "language", the core's
# and the official plugins' words in Polish, a plugin's own translation from its folder,
# all of it again at once when the language changes. A made-up plugin's .ts is compiled here.
qt_add_executable(tst_translations tst_translations.cpp)
target_compile_definitions(tst_translations PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_translations PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_translations ushellnt-provider)
if(TARGET Qt6::lrelease)
    qt_add_lrelease(TS_FILES i18n/example_pl.ts QM_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/i18n
        QM_FILES_OUTPUT_VARIABLE _example_qm LRELEASE_TARGET tst_translations_lrelease)
    add_dependencies(tst_translations tst_translations_lrelease)
    # QM_FILES_OUTPUT_VARIABLE is a list (MSVC run 9: a trailing empty item split the
    # definition and left its quote open - "missing source filename"): take the one file.
    list(FILTER _example_qm INCLUDE REGEX "\\.qm$")
    list(GET _example_qm 0 _example_qm_file)
    target_compile_definitions(tst_translations PRIVATE "TEST_PLUGIN_QM=\"${_example_qm_file}\"" USHELLNT_HAVE_TRANSLATIONS)
endif()
add_test(NAME translations COMMAND tst_translations WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
# Windows' display language in a test: Danish (as if the user's Windows were in Danish).
set_tests_properties(translations PROPERTIES TIMEOUT 120 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic;USHELLNT_LANGUAGE=da")

# The .ts files against the sources: nothing new left untranslated in Polish, nothing obsolete.
find_package(Python3 QUIET COMPONENTS Interpreter)
if(TARGET Qt6::lupdate AND Python3_FOUND)
    add_test(NAME translations-up-to-date
        COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tools/check-translations.py
                --lupdate $<TARGET_FILE:Qt6::lupdate>)
    set_tests_properties(translations-up-to-date PROPERTIES TIMEOUT 120)
endif()

# The at-rest measurement (docs/lightness.md, "How we measure") checked on made-up processes: its
# parameters, the files it writes and their numbers. Manual: skipped unless USHELLNT_MEASURE=1
# (ctest -L manual); nothing is measured, started or stopped. Paths reach it through the environment.
if(WIN32)
    find_program(USHELLNT_POWERSHELL NAMES powershell pwsh)
    if(USHELLNT_POWERSHELL)
        add_test(NAME measure-dry-run COMMAND ${CMAKE_COMMAND} -P ${CMAKE_CURRENT_SOURCE_DIR}/measure/dry-run.cmake)
        set_tests_properties(measure-dry-run PROPERTIES TIMEOUT 120 LABELS manual
            SKIP_REGULAR_EXPRESSION "SKIPPED: "
            ENVIRONMENT "USHELLNT_MEASURE_POWERSHELL=${USHELLNT_POWERSHELL};USHELLNT_MEASURE_SCRIPT=${PROJECT_SOURCE_DIR}/tools/measure-windows.ps1;USHELLNT_MEASURE_FAKE=${CMAKE_CURRENT_SOURCE_DIR}/measure/fake-processes.json;USHELLNT_MEASURE_OUT=${CMAKE_CURRENT_BINARY_DIR}/measure-dry-run")
    endif()
endif()

# recent/1.2's pieces: a made-up jump list DestList (pinned order, damaged ones refused), its compound
# file (Windows), file type icons cached by extension, and the provider serving 1.0, 1.1 and 1.2.
qt_add_executable(tst_recent tst_recent.cpp)
target_include_directories(tst_recent PRIVATE ${PROJECT_SOURCE_DIR}/plugins/ushellnt.recent)
target_compile_definitions(tst_recent PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}"
    RECENT_PLUGIN="$<TARGET_FILE:ushellnt_recent>")
target_link_libraries(tst_recent PRIVATE Qt6::Core Qt6::RemoteObjects Qt6::Test ushellnt_sdk ushellnt_interfaces_replica)
if(WIN32)
    # fileicons.h frees its icon with core/common's winhandles.h (header only here).
    target_include_directories(tst_recent PRIVATE ${PROJECT_SOURCE_DIR}/core/common)
    target_link_libraries(tst_recent PRIVATE Qt6::Gui ole32 shell32 user32)
endif()
add_dependencies(tst_recent ushellnt_recent)
add_test(NAME recent COMMAND tst_recent)
set_tests_properties(recent PROPERTIES TIMEOUT 60)

# windows/1.1 in the window list's rows: each window's own progress and badge, drawn and
# told to screen readers, and the button's most pressing one; the mock provider.
qt_add_executable(tst_recent2 tst_recent2.cpp)
target_compile_definitions(tst_recent2 PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_recent2 PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_recent2 ushellnt-provider ushellnt_test_mock)
add_test(NAME recent2 COMMAND tst_recent2 WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(recent2 PROPERTIES TIMEOUT 120 LABELS host RESOURCE_GROUPS "heavy:1" ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")

# The shell's own long work (ShellWork, Shell.work) on the apps widget's Start button or a button of its own:
# the parts put together, a background job of the host's, what a screen reader hears; the mock provider.
qt_add_executable(tst_jobsprogress tst_jobsprogress.cpp)
target_compile_definitions(tst_jobsprogress PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_jobsprogress PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_jobsprogress ushellnt-provider ushellnt_test_mock)
add_test(NAME jobsprogress COMMAND tst_jobsprogress WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(jobsprogress PROPERTIES TIMEOUT 120 LABELS host RESOURCE_GROUPS "heavy:1" ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")

# Resilience: the mock provider killed and held still (calm widgets, started again, back), a widget whose QML
# does not load and one whose script never ends (error tiles, the watchdog), a broken layout file (the last
# good copy; with none, the default layout and a notice). Test widgets in tests/faulty.
qt_add_executable(tst_resilience tst_resilience.cpp)
target_compile_definitions(tst_resilience PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_resilience PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_resilience ushellnt-provider ushellnt_test_mock)
add_test(NAME resilience COMMAND tst_resilience WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(resilience PROPERTIES TIMEOUT 180 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic;USHELLNT_WATCHDOG_MS=1000;USHELLNT_PROVIDER_HUNG_MS=1500;USHELLNT_PROVIDER_HEARTBEAT_MS=300")

# What a hostile or careless widget cannot do (docs/plugin-api.md, "What the shell stops"):
# Qt.quit, file: XHR, code from outside the plugins, dangerous links, a throw while starting,
# errors without end, a widget stopped for good until "Try again". Test widgets in tests/faulty.
qt_add_executable(tst_hostile tst_hostile.cpp)
target_compile_definitions(tst_hostile PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_hostile PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_hostile ushellnt-provider ushellnt_test_mock)
add_test(NAME hostile COMMAND tst_hostile WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(hostile PROPERTIES TIMEOUT 120 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic;USHELLNT_LAUNCH_FAKE=1;USHELLNT_ERROR_STORM=20")

# The provider handshake (docs/plugin-api.md, "Provider authentication"): HMAC known answers,
# the mock provider proving itself, a provider process with the wrong secret refused and reported.
qt_add_executable(tst_providerauth tst_providerauth.cpp)
target_compile_definitions(tst_providerauth PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_include_directories(tst_providerauth PRIVATE ${PROJECT_SOURCE_DIR}/sdk/include)
target_link_libraries(tst_providerauth PRIVATE ushellnt_host Qt6::Test)
add_dependencies(tst_providerauth ushellnt-provider ushellnt_test_mock)
add_test(NAME providerauth COMMAND tst_providerauth)
set_tests_properties(providerauth PROPERTIES TIMEOUT 120 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# A Store update while the shell runs (core/host/packageupdate.h): the staged update's offer, Restart now
# and the locked session's restart, "Updated to" once, the providers ended for it, the guard's exit code
# 74. A source of the test's own stands in for Windows' PackageCatalog; the Store is never asked.
qt_add_executable(tst_packageupdate tst_packageupdate.cpp)
target_compile_definitions(tst_packageupdate PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_packageupdate PRIVATE ushellnt_host Qt6::Test)
add_dependencies(tst_packageupdate ushellnt-provider ushellnt_test_mock)
add_test(NAME packageupdate COMMAND tst_packageupdate)
set_tests_properties(packageupdate PROPERTIES TIMEOUT 120 ENVIRONMENT "QT_QPA_PLATFORM=offscreen;USHELLNT_INSTANCE=tst-packageupdate")

# The tray provider's decisions that need no Windows (plugins/ushellnt.win.tray/traylogic.h): blinking
# against a meter's new pictures, balloons an app may show, tooltips made plain, second copies' ids.
qt_add_executable(tst_traylogic tst_traylogic.cpp)
target_include_directories(tst_traylogic PRIVATE ${PROJECT_SOURCE_DIR}/plugins/ushellnt.win.tray)
target_link_libraries(tst_traylogic PRIVATE Qt6::Core Qt6::Test)
add_test(NAME traylogic COMMAND tst_traylogic)
set_tests_properties(traylogic PROPERTIES TIMEOUT 30)

# The tray's stand-in taskbar passes messages on the way they came (passon.h), two windows of the test's own.
if(WIN32)
    qt_add_executable(tst_traypasson tst_traypasson.cpp)
    target_include_directories(tst_traypasson PRIVATE ${PROJECT_SOURCE_DIR}/plugins/ushellnt.win.tray)
    target_link_libraries(tst_traypasson PRIVATE Qt6::Core Qt6::Test user32)
    add_test(NAME traypasson COMMAND tst_traypasson)
    set_tests_properties(traypasson PROPERTIES TIMEOUT 30)
endif()

# The audio provider's decisions that need no Windows (plugins/ushellnt.audio/audiologic.h): sessions of
# ended apps dropped, unreadable session names replaced, per-process caches kept to the processes playing.
qt_add_executable(tst_audiologic tst_audiologic.cpp)
target_include_directories(tst_audiologic PRIVATE ${PROJECT_SOURCE_DIR}/plugins/ushellnt.audio)
target_link_libraries(tst_audiologic PRIVATE Qt6::Core Qt6::Test)
add_test(NAME audiologic COMMAND tst_audiologic)
set_tests_properties(audiologic PROPERTIES TIMEOUT 30)

# Files dropped on an app button (core/common/droppaths.h): the path rule, the quoting, which programs
# get files - the windows provider's launchWithFiles (windows/1.7) without Windows.
qt_add_executable(tst_droppaths tst_droppaths.cpp)
target_include_directories(tst_droppaths PRIVATE ${PROJECT_SOURCE_DIR}/core/common)
target_link_libraries(tst_droppaths PRIVATE Qt6::Core Qt6::Test)
add_test(NAME droppaths COMMAND tst_droppaths)
set_tests_properties(droppaths PROPERTIES TIMEOUT 30)

# What a shell gone for good left behind, given back by the guard (core/common/leftovers.h): the
# taskbar, a mode's power plan, hidden windows - dry runs in a temporary state folder.
qt_add_executable(tst_leftovers tst_leftovers.cpp)
target_link_libraries(tst_leftovers PRIVATE ushellnt_common Qt6::Test)
target_compile_definitions(tst_leftovers PRIVATE TASKBAR_SOURCE="${PROJECT_SOURCE_DIR}/core/common/taskbar.cpp")
add_test(NAME leftovers COMMAND tst_leftovers)
set_tests_properties(leftovers PROPERTIES TIMEOUT 30)

# Windows' own taskbar pins as Explorer lists them (core/common/winshell.h, Taskband's Favorites):
# made-up lists of real item ID lists and damaged ones; the registry is never read.
if(WIN32)
    qt_add_executable(tst_taskband tst_taskband.cpp)
    target_include_directories(tst_taskband PRIVATE ${PROJECT_SOURCE_DIR}/plugins/ushellnt.win.apps)
    target_link_libraries(tst_taskband PRIVATE ushellnt_common Qt6::Test)
    add_test(NAME taskband COMMAND tst_taskband)
    set_tests_properties(taskband PROPERTIES TIMEOUT 30)
endif()

# `ushellnt restore-taskbar` (core/host/rescue.h): a shell that answers, refuses, hangs or is not
# there - a stand-in shell, the taskbar and the leftovers as dry runs in a temporary state folder.
qt_add_executable(tst_rescue tst_rescue.cpp ${PROJECT_SOURCE_DIR}/core/host/rescue.cpp)
target_include_directories(tst_rescue PRIVATE ${PROJECT_SOURCE_DIR}/core/host)
target_link_libraries(tst_rescue PRIVATE ushellnt_common Qt6::Test)
add_test(NAME rescue COMMAND tst_rescue)
set_tests_properties(rescue PROPERTIES TIMEOUT 30)

# Never a desktop with nothing on it: no bar left gives Explorer's taskbar back, the first bar back
# hides it again, `msg taskbar give-back` holds until a restart, Win+L/R/X are never taken - the
# taskbar as a dry run, offscreen.
# The screens changing under the shell (docs/system-changes.md): a mirrored
# screen, a burst of screen changes laid out once, a screen away and back,
# a popover going with its bar, no taskbar back during the grace. Three
# offscreen screens (core/host/tests/mirrored-screens.json).
# A bar moved to another monitor on trial: Keep / Back on its new screen,
# back when the time is up or a monitor of the trial is unplugged (never
# onto one that is gone), Enter and Esc on the pill.
qt_add_executable(tst_trial2 tst_trial2.cpp)
target_compile_definitions(tst_trial2 PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_trial2 PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_trial2 ushellnt-provider ushellnt_test_mock)
add_test(NAME trial2 COMMAND tst_trial2 WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(trial2 PROPERTIES TIMEOUT 180 LABELS host RESOURCE_GROUPS "heavy:1" ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=mirrored-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic;USHELLNT_INSTANCE=tst-trial2;USHELLNT_TRIAL_SECONDS=2;USHELLNT_SCREEN_SETTLE_MS=50")

qt_add_executable(tst_screens2 tst_screens2.cpp)
target_compile_definitions(tst_screens2 PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_screens2 PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_screens2 ushellnt-provider ushellnt_test_mock)
add_test(NAME screens2 COMMAND tst_screens2 WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(screens2 PROPERTIES TIMEOUT 180 LABELS host RESOURCE_GROUPS "heavy:1" ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=mirrored-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic;USHELLNT_INSTANCE=tst-screens2")

qt_add_executable(tst_stranded tst_stranded.cpp)
target_compile_definitions(tst_stranded PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_stranded PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_stranded ushellnt-provider ushellnt_test_mock)
add_test(NAME stranded COMMAND tst_stranded WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(stranded PROPERTIES TIMEOUT 120 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic;USHELLNT_INSTANCE=tst-stranded")

# Sign-out and shutdown (core/common/sessionend.h): the steps in order, once, bounded in time; the
# records cleared so nothing is given back twice; no restart by the guard - fake steps, dry runs.
qt_add_executable(tst_sessionend tst_sessionend.cpp)
target_link_libraries(tst_sessionend PRIVATE ushellnt_common Qt6::Test)
add_test(NAME sessionend COMMAND tst_sessionend)
set_tests_properties(sessionend PROPERTIES TIMEOUT 30)

# The guard's decisions (core/common/guardpolicy.h) and one guard and one host per sign-in
# (core/common/singleinstance.h): exit codes, quitting unregisters the update restart, the restart
# command line, crash counts that decay, a second instance told apart - a mutex of the test's own name.
qt_add_executable(tst_guardpolicy tst_guardpolicy.cpp)
target_link_libraries(tst_guardpolicy PRIVATE ushellnt_common Qt6::Test)
add_test(NAME guardpolicy COMMAND tst_guardpolicy)
set_tests_properties(guardpolicy PROPERTIES TIMEOUT 30 ENVIRONMENT "USHELLNT_INSTANCE=tst-guardpolicy")

# The hermetic switch (core/common/hermetic.h): only "1" turns it on, a test's own switch wins, set but
# empty is not set, the stand-ins live in the state folder.
qt_add_executable(tst_hermetic tst_hermetic.cpp)
target_link_libraries(tst_hermetic PRIVATE ushellnt_common Qt6::Test)
add_test(NAME hermetic COMMAND tst_hermetic)
set_tests_properties(hermetic PROPERTIES TIMEOUT 30)

# The host keeps an eye on its guard (core/common/guardwatch.h): a process id believed only of the real
# parent, no new guard while the session ends or the shell quits, a few at most, and the guard binary in
# adopt mode watching this test as its "shell" and starting none.
qt_add_executable(tst_guardwatch tst_guardwatch.cpp)
target_compile_definitions(tst_guardwatch PRIVATE USHELLNT_GUARD_EXE="$<TARGET_FILE:ushellnt-guard>")
target_link_libraries(tst_guardwatch PRIVATE ushellnt_common Qt6::Test)
add_dependencies(tst_guardwatch ushellnt-guard)
add_test(NAME guardwatch COMMAND tst_guardwatch)
set_tests_properties(guardwatch PROPERTIES TIMEOUT 60 ENVIRONMENT "USHELLNT_INSTANCE=tst-guardwatch")

# A provider's words in the user's language (core/host/providertext.h): codes and their arguments, the
# English texts of frozen fields recognised, every code in i18n/ushellnt_pl.ts (read by the test itself).
qt_add_executable(tst_providertext tst_providertext.cpp ${PROJECT_SOURCE_DIR}/core/host/providertext.cpp)
target_include_directories(tst_providertext PRIVATE ${PROJECT_SOURCE_DIR}/core/host)
target_compile_definitions(tst_providertext PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_providertext PRIVATE Qt6::Core Qt6::Test)
add_test(NAME providertext COMMAND tst_providertext)
set_tests_properties(providertext PROPERTIES TIMEOUT 30)

# Ending threads: the host's keyboard-hook thread (core/host/hookthread.h, its
# loop only - no hook is set) and the providers' stopWorker() (sdk).
qt_add_executable(tst_hookthread tst_hookthread.cpp ${PROJECT_SOURCE_DIR}/core/host/hookthread.cpp)
target_include_directories(tst_hookthread PRIVATE ${PROJECT_SOURCE_DIR}/core/host ${PROJECT_SOURCE_DIR}/sdk/include)
target_link_libraries(tst_hookthread PRIVATE Qt6::Core Qt6::Test)
if(WIN32)
    target_link_libraries(tst_hookthread PRIVATE user32)
endif()
add_test(NAME hookthread COMMAND tst_hookthread)
set_tests_properties(hookthread PROPERTIES TIMEOUT 30)

# Keyboard shortcuts (core/host/shortcuts.h, docs/shortcuts.md): the defaults meet neither each
# other nor Windows' keys nor AltGr's; a chosen key is checked, kept in the layout and registered
# again at once; a key another program holds is said once; `msg keys` lists them all; the panel
# opens - offscreen, no key ever registered for real.
qt_add_executable(tst_shortcuts tst_shortcuts.cpp)
target_compile_definitions(tst_shortcuts PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_shortcuts PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_shortcuts ushellnt-provider ushellnt_test_mock)
add_test(NAME shortcuts COMMAND tst_shortcuts WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(shortcuts PROPERTIES TIMEOUT 120 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic;USHELLNT_INSTANCE=tst-shortcuts")

# The next meeting's calendar as offices write it (ical.js): TZID as an IANA id, a Windows name, a name only the
# file's VTIMEZONE knows, Outlook.com's UTC; floating times; a weekly meeting with EXDATE, moved and cancelled
# occurrences, UNTIL, COUNT, WKST; all-day events left out; the repeats capped. The microphone's key (the mock's
# device) said by the on-screen display, the problem report's key, both rebindable - offscreen, no key registered.
qt_add_executable(tst_meeting2 tst_meeting2.cpp)
target_compile_definitions(tst_meeting2 PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_meeting2 PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_meeting2 ushellnt-provider ushellnt_test_mock)
add_test(NAME meeting2 COMMAND tst_meeting2 WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(meeting2 PROPERTIES TIMEOUT 180 LABELS host RESOURCE_GROUPS "heavy:1" ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic;USHELLNT_INSTANCE=tst-meeting2")

# The notifications provider's decisions that need no Windows (plugins/ushellnt.notifications/notificationlist.h):
# a toast whose app name throws is still read, one entry per id, our own package's toasts left out, no list
# read while access is denied, the look slowing down while nothing changes; and the shell outside the Store
# package saying the package is needed. Dismissing (notifications/1.1's remove): Windows asked with its own id,
# only while allowed, a refusal caught; the centre asks for Windows' ones only and lets them go whatever the
# answer; the provider (its stand-in) still serves 1.0 next to 1.1. Windows is a stand-in; the user's
# notifications are never read or removed.
qt_add_executable(tst_notificationlist tst_notificationlist.cpp)
target_include_directories(tst_notificationlist PRIVATE ${PROJECT_SOURCE_DIR}/plugins/ushellnt.notifications)
target_compile_definitions(tst_notificationlist PRIVATE NOTIFICATIONS_PLUGIN="$<TARGET_FILE:ushellnt_notifications>"
    NOTIFICATIONS_SOURCE="${PROJECT_SOURCE_DIR}/plugins/ushellnt.notifications/notifications.cpp")
target_link_libraries(tst_notificationlist PRIVATE ushellnt_host ushellnt_sdk ushellnt_interfaces_replica Qt6::RemoteObjects Qt6::Test)
add_dependencies(tst_notificationlist ushellnt_notifications)
add_test(NAME notificationlist COMMAND tst_notificationlist)
set_tests_properties(notificationlist PROPERTIES TIMEOUT 60 ENVIRONMENT "QT_QPA_PLATFORM=offscreen;USHELLNT_HERMETIC=1;USHELLNT_INSTANCE=tst-notificationlist")
# Weeks without a restart: the edit tile's menu opened and closed 200 times leaves no Menu behind, a
# capped cache stays at its cap (sdk/include/ushellnt/lrucache.h), 50 resyncs with `msg colors` add no
# watcher or object, `msg reload` frees the old bars and their QML - offscreen, on the mock provider.
qt_add_executable(tst_leaks tst_leaks.cpp)
target_compile_definitions(tst_leaks PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_leaks PRIVATE ushellnt_host ushellnt_hostplugin ushellnt_sdk Qt6::Test)
add_dependencies(tst_leaks ushellnt-provider ushellnt_test_mock)
add_test(NAME leaks COMMAND tst_leaks WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(leaks PROPERTIES TIMEOUT 300 ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")

# Motion and blur that give way: every Theme.motion duration 0 with animations off; Windows' own blur behind the
# popovers only on 11 22H2+ and never with "drawn", transparency off, high contrast or the energy saver (the decision,
# not DWM); the card over it keeps 4.5:1; Nacre's text holds; magnify 1.3 under the pointer, the launch hop, a
# popover growing out of its bar - offscreen, on the mock provider.
qt_add_executable(tst_eyecandy tst_eyecandy.cpp)
target_compile_definitions(tst_eyecandy PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_eyecandy PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_eyecandy ushellnt-provider ushellnt_test_mock)
add_test(NAME eyecandy COMMAND tst_eyecandy WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(eyecandy PROPERTIES TIMEOUT 180 LABELS host RESOURCE_GROUPS "heavy:1" ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")

# Plugins switched without a restart (the plugin index's switch and its undo): a widget turned off leaves every bar at
# once (empty tiles, layout entries kept, no bar built again) and its Control Center card closes; the provider of its
# service stops once no plugin that is on needs it and is not restarted, keeps running while another one does, and
# starts again when one is turned on; a plugin the policy keeps off cannot be turned on - offscreen, on the mock's library.
qt_add_executable(tst_pluginlive tst_pluginlive.cpp)
target_compile_definitions(tst_pluginlive PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_pluginlive PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_pluginlive ushellnt-provider ushellnt_test_mock)
add_test(NAME pluginlive COMMAND tst_pluginlive WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(pluginlive PROPERTIES TIMEOUT 180 LABELS host RESOURCE_GROUPS "heavy:1" ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")

# 1.0 on hardware nobody saw: the plain look (software, a CPU device, slow frames, safe mode; "effects": "always";
# never in a test run unless USHELLNT_PLAIN_LOOK says so), a bar on no screen placed again or moved to the primary,
# `msg safe-mode`, and the problem report's summary.txt in the issue form's order - offscreen, on the mock provider.
qt_add_executable(tst_safety tst_safety.cpp)
target_compile_definitions(tst_safety PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_safety PRIVATE ushellnt_host ushellnt_hostplugin Qt6::Test)
add_dependencies(tst_safety ushellnt-provider ushellnt_test_mock)
add_test(NAME safety COMMAND tst_safety WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(safety PROPERTIES TIMEOUT 180 LABELS host RESOURCE_GROUPS "heavy:1" ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")

# Touch (docs/touch.md): a made-up touch screen on a real dock - a tap is a click, a finger held is the right click
# (the clock's menu, an app's menu at its button, the bar's menu, an edit-mode tile's menu), a tooltip shown for a
# finger, a swipe scrolls a long popover, a mouse held down opens nothing; `msg geometry` - offscreen, on the mock.
qt_add_executable(tst_touch tst_touch.cpp)
target_compile_definitions(tst_touch PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
# The system's own mouse click after a finger (QWindowSystemInterface).
if(NOT TARGET Qt6::GuiPrivate)
    find_package(Qt6 REQUIRED COMPONENTS GuiPrivate)
endif()
target_link_libraries(tst_touch PRIVATE ushellnt_host ushellnt_hostplugin Qt6::GuiPrivate Qt6::Test)
add_dependencies(tst_touch ushellnt-provider ushellnt_test_mock)
add_test(NAME touch COMMAND tst_touch WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/core/host/tests)
set_tests_properties(touch PROPERTIES TIMEOUT 180 LABELS host RESOURCE_GROUPS "heavy:1" ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Basic")

# The palette's small command plugins, each one's logic (.js) in a bare QJSEngine: characters by name, sums with dates,
# timers, the clipboard's text, a colour in other notations, and the table of Windows' Settings pages. tst_palette2 has them in the palette.
qt_add_executable(tst_command_symbols tst_command_symbols.cpp)
target_compile_definitions(tst_command_symbols PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_command_symbols PRIVATE Qt6::Qml Qt6::Test)
add_test(NAME command-symbols COMMAND tst_command_symbols)
qt_add_executable(tst_command_dates tst_command_dates.cpp)
target_compile_definitions(tst_command_dates PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_command_dates PRIVATE Qt6::Qml Qt6::Test)
add_test(NAME command-dates COMMAND tst_command_dates)
qt_add_executable(tst_command_timer tst_command_timer.cpp)
target_compile_definitions(tst_command_timer PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_command_timer PRIVATE Qt6::Qml Qt6::Test)
add_test(NAME command-timer COMMAND tst_command_timer)
qt_add_executable(tst_command_clipboard tst_command_clipboard.cpp)
target_compile_definitions(tst_command_clipboard PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_command_clipboard PRIVATE Qt6::Qml Qt6::Test)
add_test(NAME command-clipboard COMMAND tst_command_clipboard)
qt_add_executable(tst_command_colors tst_command_colors.cpp)
target_compile_definitions(tst_command_colors PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_command_colors PRIVATE Qt6::Qml Qt6::Test)
add_test(NAME command-colors COMMAND tst_command_colors)
qt_add_executable(tst_command_settings tst_command_settings.cpp)
target_compile_definitions(tst_command_settings PRIVATE TEST_SOURCE="${PROJECT_SOURCE_DIR}")
target_link_libraries(tst_command_settings PRIVATE Qt6::Qml Qt6::Test)
add_test(NAME command-settings COMMAND tst_command_settings)
