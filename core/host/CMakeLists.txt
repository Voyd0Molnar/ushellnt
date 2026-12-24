# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

# A library, so the tests link the same code as the program.
qt_add_library(ushellnt_host STATIC
    manifest.h manifest.cpp
    pluginregistry.h pluginregistry.cpp
    plugininstall.h plugininstall.cpp
    archive.h archive.cpp
    scaffold.h scaffold.cpp
    devmode.h devmode.cpp
    layout.h layout.cpp
    layouteditor.h layouteditor.cpp
    bugreport.h bugreport.cpp
    modes.h modes.cpp
    presets.h presets.cpp
    trial.h trial.cpp
    scratchpads.h scratchpads.cpp
    layoutio.h layoutio.cpp
    yasbimport.h yasbimport.cpp
    presetshare.h presetshare.cpp
    redact.h redact.cpp
    providertext.h providertext.cpp
    timezones.h timezones.cpp
    kiosk.h kiosk.cpp
    hookthread.h hookthread.cpp
    policy.h policy.cpp registrykey.h
    installjob.h installjob.cpp
    netgate.h netgate.cpp
    control.h control.cpp
    fonts.h fonts.cpp
    sounds.h sounds.cpp
    hotkey.h hotkey.cpp
    shortcuts.h shortcuts.cpp
    surface.h surface.cpp
    appbar.h appbar.cpp
    noexplorer.h noexplorer.cpp
    wallpaper.h wallpaper.cpp
    autohide.h autohide.cpp
    host.h host.cpp
    watchdog.h watchdog.cpp
    stoppedplugins.h stoppedplugins.cpp
    systemprefs.h systemprefs.cpp
    systemevents.h systemevents.cpp
    graphicsrecovery.h graphicsrecovery.cpp
    plainlook.h plainlook.cpp
    screenrescue.h screenrescue.cpp
    serviceregistry.h serviceregistry.cpp
    panels.h panels.cpp
    osd.h osd.cpp
    screenplace.h screenplace.cpp
    qmlprewarm.h qmlprewarm.cpp
    notices.h notices.cpp
    jobs.h jobs.cpp
    shellwork.h shellwork.cpp
    windowlook.h windowlook.cpp
    permissions.h permissions.cpp
    autostart.h autostart.cpp
    storelicence.h storelicence.cpp
    packageupdate.h packageupdate.cpp
    startuptimeline.h startuptimeline.cpp
    geometrydump.h geometrydump.cpp
    caller.h caller.cpp
)

# QML module UShellNT: the core's API for plugins.
qt_add_qml_module(ushellnt_host
    URI UShellNT
    VERSION 1.0
    OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/qml/UShellNT
    SOURCES
        shell.h shell.cpp
        services.h services.cpp
        winnumbers.h winnumbers.cpp
        barfocus.h barfocus.cpp
        noactivate.h noactivate.cpp
        command.h command.cpp
        pluginindex.h pluginindex.cpp
        controlcenter.h controlcenter.cpp
        mycards.h mycards.cpp
        notificationcenter.h notificationcenter.cpp
        translations.h translations.cpp
        secretstore.h secretstore.cpp
        scratchpadlist.h scratchpadlist.cpp
        windowpreview.h windowpreview.cpp
    QML_FILES
        qml/WidgetSlot.qml
        qml/ErrorTile.qml
        qml/WidgetMenu.qml
        qml/SandboxFrame.qml
        qml/EditControls.qml
        qml/ModePill.qml
        qml/TrialBar.qml
        qml/KioskExit.qml
        qml/PresetThumbnail.qml
        qml/SettingsForm.qml
        qml/GlassSlider.qml
        qml/Osd.qml
        qml/Notice.qml
        qml/SecretsForm.qml
    RESOURCES
        default-layout.json
        safe-layout.json
        presets/deckle.json
        presets/dock.json
        presets/gloss.json
        presets/islands.json
        presets/jig.json
        presets/menubar-dock.json
        presets/nacre.json
        presets/nord-night.json
        presets/tallow.json
        presets/taskbar.json
        presets/wallpaper.json
)

target_include_directories(ushellnt_host PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
# ushellnt/authproof.h: the provider handshake's arithmetic, shared with the
# provider processes (Qt Core only; not the rest of the SDK).
target_include_directories(ushellnt_host PRIVATE ${PROJECT_SOURCE_DIR}/sdk/include)
target_compile_definitions(ushellnt_host PUBLIC USHELLNT_VERSION="${PROJECT_VERSION}")
target_link_libraries(ushellnt_host PUBLIC
    Qt6::Core Qt6::Gui Qt6::Network Qt6::Qml Qt6::Quick Qt6::RemoteObjects
    ushellnt_interfaces_replica ushellnt_theme ushellnt_themeplugin ushellnt_common)

# caller.cpp: which plugin's code calls the core - the QML engine's own
# record of the running JavaScript, Qt's private API (QV4::ExecutionEngine::
# stackTrace). The package ships the Qt it was built with, so they match.
# Qt 6.8 defines Qt6::QmlPrivate with Qt6::Qml; later ones find it apart.
if(NOT TARGET Qt6::QmlPrivate)
    find_package(Qt6 REQUIRED COMPONENTS QmlPrivate)
endif()
target_link_libraries(ushellnt_host PRIVATE Qt6::QmlPrivate)

# plainlook.cpp: what kind of device draws (QRhi's driver info, rhi/qrhi.h),
# Qt's semi-public graphics API.
if(NOT TARGET Qt6::GuiPrivate)
    find_package(Qt6 REQUIRED COMPONENTS GuiPrivate)
endif()
target_link_libraries(ushellnt_host PRIVATE Qt6::GuiPrivate)

if(WIN32)
    target_link_libraries(ushellnt_host PUBLIC shell32 shlwapi user32 powrprof winmm ole32 oleaut32 dwmapi wtsapi32 advapi32 gdi32)
    # autostart.cpp: the Store package's startup task through C++/WinRT
    # (Windows.ApplicationModel.StartupTask), as the media provider does;
    # storelicence.cpp: the Store's licence (Windows.Services.Store).
    # packageupdate.cpp: a staged Store update (Windows.ApplicationModel's
    # PackageCatalog), the Store edition only. notices.cpp: asking Windows
    # for its notifications (UserNotificationListener) on the GUI thread.
    target_link_libraries(ushellnt_host PUBLIC windowsapp)
    set_source_files_properties(autostart.cpp storelicence.cpp packageupdate.cpp notices.cpp PROPERTIES COMPILE_OPTIONS "/bigobj")
endif()

# The official plugins' QML compiled ahead after the first frame
# (qmlprewarm.h, docs/lightness.md "Cold start"): what main() does by
# default; USHELLNT_QML_PREWARM=0/1 decides at run time.
if(USHELLNT_PRECOMPILE_PLUGINS)
    target_compile_definitions(ushellnt_host PRIVATE USHELLNT_QML_PREWARM)
endif()

qt_add_executable(ushellnt WIN32 main.cpp)
target_link_libraries(ushellnt PRIVATE ushellnt_host ushellnt_hostplugin)
if(WIN32)
    target_sources(ushellnt PRIVATE ${PROJECT_SOURCE_DIR}/assets/brand/ushellnt.rc) # the windows' icon
endif()

# `ushellnt msg …`: a small console client (Core + Network only), which
# also makes and checks plugins (`ushellnt new`, `ushellnt check`) from the
# templates in tools/templates, embedded so the Store package needs no
# other file.
qt_add_executable(ushellnt-msg msg.cpp control.h control.cpp scaffold.h scaffold.cpp plugininstall.h plugininstall.cpp
    archive.h archive.cpp
    manifest.h manifest.cpp
    policy.h policy.cpp # `ushellnt install` heeds the administrator's policy
    rescue.h rescue.cpp)
target_link_libraries(ushellnt-msg PRIVATE Qt6::Core Qt6::Network ushellnt_common)
if(WIN32)
    target_link_libraries(ushellnt-msg PRIVATE advapi32) # Control::connectToShell: the pipe owner's SID
    target_sources(ushellnt-msg PRIVATE ${PROJECT_SOURCE_DIR}/core/common/dpiaware.manifest
        ${PROJECT_SOURCE_DIR}/assets/brand/ushellnt.rc)
endif()
file(GLOB_RECURSE _templates CONFIGURE_DEPENDS RELATIVE ${PROJECT_SOURCE_DIR}/tools/templates
     ${PROJECT_SOURCE_DIR}/tools/templates/*/*)
list(TRANSFORM _templates PREPEND ${PROJECT_SOURCE_DIR}/tools/templates/)
# Data, not code: moc and the compiler leave the templates' sources alone.
set_source_files_properties(${_templates} PROPERTIES SKIP_AUTOGEN ON HEADER_FILE_ONLY ON)
qt_add_resources(ushellnt-msg plugin_templates
    PREFIX /templates
    BASE ${PROJECT_SOURCE_DIR}/tools/templates
    FILES ${_templates})
if(WIN32)
    # ushellnt.com next to ushellnt.exe: a command prompt prefers .com. Named
    # as something the build makes, so it is made again when it is gone (an
    # antivirus took it: the next build said "nothing to do").
    add_custom_command(TARGET ushellnt-msg POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:ushellnt-msg> $<TARGET_FILE_DIR:ushellnt-msg>/ushellnt.com
        BYPRODUCTS ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/ushellnt.com)
endif()

cmake_language(DEFER CALL ushellnt_finish_tests) # cmake/UShellNTTests.cmake

# The widget sandbox: one widget in a window, reloaded on save.
qt_add_executable(ushellnt-sandbox sandbox.cpp)
target_link_libraries(ushellnt-sandbox PRIVATE ushellnt_host ushellnt_hostplugin)
if(WIN32)
    target_sources(ushellnt-sandbox PRIVATE ${PROJECT_SOURCE_DIR}/assets/brand/ushellnt.rc)
endif()

# The shell, its command-line client and the widget sandbox (for plugin
# authors, docs/writing-widgets.md).
install(TARGETS ushellnt ushellnt-msg ushellnt-sandbox RUNTIME DESTINATION ${USHELLNT_INSTALL_BINDIR})
if(WIN32)
    install(FILES $<TARGET_FILE_DIR:ushellnt-msg>/ushellnt.com DESTINATION ${USHELLNT_INSTALL_BINDIR})
endif()

add_test(NAME sandbox-grabs-a-widget
    COMMAND ushellnt-sandbox ${PROJECT_SOURCE_DIR}/plugins/ushellnt.widget.clock --settings "{\"showSeconds\": true}"
            --grab ${CMAKE_CURRENT_BINARY_DIR}/sandbox-clock.png)
set_tests_properties(sandbox-grabs-a-widget PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_CONTROLS_STYLE=Basic"
    PASS_REGULAR_EXPRESSION "grabbed .*sandbox-clock\\.png"
    FAIL_REGULAR_EXPRESSION "cannot start|no widget|qml: .*Error|Error:")

# Plugin scaffolding (scaffold.h): every template makes a plugin that passes
# `ushellnt check` - a name with quotes in it too - and every official
# plugin and theme passes it, so the check never refuses what the schema
# (tools/check-manifests.py) accepts. Writes only into the build folder.
set(_scaffold ${CMAKE_CURRENT_BINARY_DIR}/scaffold)
add_test(NAME scaffold-clean COMMAND ${CMAKE_COMMAND} -E rm -rf ${_scaffold})
set_tests_properties(scaffold-clean PROPERTIES FIXTURES_SETUP scaffold)
set(_made)
foreach(_kind widget panel card theme provider)
    add_test(NAME scaffold-new-${_kind}
        COMMAND ushellnt-msg new ${_kind} test.made-${_kind} --name "Say \"${_kind}\"" --into ${_scaffold})
    set_tests_properties(scaffold-new-${_kind} PROPERTIES
        FIXTURES_REQUIRED scaffold
        FIXTURES_SETUP scaffold-made
        PASS_REGULAR_EXPRESSION "Made ${_kind} .*test\\.made-${_kind}"
        FAIL_REGULAR_EXPRESSION "problem")
    list(APPEND _made ${_scaffold}/test.made-${_kind})
endforeach()
add_test(NAME scaffold-checks-made-plugins COMMAND ushellnt-msg check ${_made})
set_tests_properties(scaffold-checks-made-plugins PROPERTIES
    FIXTURES_REQUIRED scaffold-made
    FAIL_REGULAR_EXPRESSION "problem|warning")
add_test(NAME scaffold-refuses-reserved-id COMMAND ushellnt-msg new widget ushellnt.widget.mine --into ${_scaffold})
set_tests_properties(scaffold-refuses-reserved-id PROPERTIES
    FIXTURES_REQUIRED scaffold
    WILL_FAIL TRUE)
# `ushellnt dev` checks the folder before it asks the running shell: a broken
# plugin never reaches it (no shell needed for this test).
add_test(NAME scaffold-dev-refuses-broken-folder
    COMMAND ushellnt-msg dev ${PROJECT_SOURCE_DIR}/tests/plugins-broken/bad.kind)
set_tests_properties(scaffold-dev-refuses-broken-folder PROPERTIES
    PASS_REGULAR_EXPRESSION "problem .*kind.*not loaded: the shell would refuse it")
file(GLOB _official LIST_DIRECTORIES true ${PROJECT_SOURCE_DIR}/plugins/ushellnt.* ${PROJECT_SOURCE_DIR}/themes/ushellnt.*)
add_test(NAME scaffold-checks-official-plugins COMMAND ushellnt-msg check ${_official})
set_tests_properties(scaffold-checks-official-plugins PROPERTIES FAIL_REGULAR_EXPRESSION "problem")
# The schema itself, for the official manifests and the templates - where
# Python has the jsonschema package.
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_FOUND)
    execute_process(COMMAND ${Python3_EXECUTABLE} -c "import jsonschema"
                    RESULT_VARIABLE _no_jsonschema OUTPUT_QUIET ERROR_QUIET)
    if(_no_jsonschema EQUAL 0)
        add_test(NAME manifests-match-schema
            COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tools/check-manifests.py ${PROJECT_SOURCE_DIR})
    endif()
    # The SDK's offline check (tools/check-plugin.py; jsonschema not needed):
    # its own cases, every official plugin and theme passes, every plugin a
    # template makes passes, and each broken sample in tests/plugins-broken
    # is refused for its reason.
    add_test(NAME plugin-check-self-test
        COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tools/check-plugin.py --self-test)
    # The winget and Scoop manifests' tool (tools/package-manifests.py): its
    # cases on made-up zips, then the templates in packaging/ on their own.
    add_test(NAME package-manifests-self-test
        COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tools/package-manifests.py --self-test)
    add_test(NAME package-manifests-templates
        COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tools/package-manifests.py --check)
    add_test(NAME plugin-check-official
        COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tools/check-plugin.py --official ${_official})
    add_test(NAME plugin-check-made-plugins
        COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tools/check-plugin.py ${_made})
    set_tests_properties(plugin-check-made-plugins PROPERTIES
        FIXTURES_REQUIRED scaffold-made
        FAIL_REGULAR_EXPRESSION "problem")
    file(GLOB _broken LIST_DIRECTORIES true ${PROJECT_SOURCE_DIR}/tests/plugins-broken/bad.*)
    add_test(NAME plugin-check-refuses-broken
        COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tools/check-plugin.py --expect-problem ${_broken})
endif()

# The SDK from outside: examples/ configured and built as a plugin author's
# project would be, against this build's SDK export (<build>/sdk-export,
# the same files `cmake --install --component sdk` installs) - the example
# widget checked, the provider template built on its own with
# ushellnt_add_provider(). Slow (a CMake project of its own): label sdk.
string(REPLACE ";" "$<SEMICOLON>" _sdk_prefix "${CMAKE_PREFIX_PATH}")
add_test(NAME sdk-consumer
    COMMAND ${CMAKE_CTEST_COMMAND}
        --build-and-test ${PROJECT_SOURCE_DIR}/examples ${CMAKE_BINARY_DIR}/sdk-consumer
        --build-generator ${CMAKE_GENERATOR}
        --build-options
            -DUShellNT_DIR=${CMAKE_BINARY_DIR}/sdk-export
            -DQt6_DIR=${Qt6_DIR}
            -DCMAKE_PREFIX_PATH=${_sdk_prefix}
            -DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}
            -DUSHELLNT_TEMPLATES=${PROJECT_SOURCE_DIR}/tools/templates
        --test-command ${CMAKE_CTEST_COMMAND} --output-on-failure)
set_tests_properties(sdk-consumer PROPERTIES TIMEOUT 900 LABELS sdk)

# Smoke tests: no display needed (offscreen platform, two virtual screens,
# the second at 150 %). Run with ctest.
set(_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests)
set(_plugins --plugins ${PROJECT_SOURCE_DIR}/plugins --plugins ${PROJECT_SOURCE_DIR}/themes)
add_test(NAME host-lists-plugins COMMAND ushellnt ${_plugins} --list-plugins)
set_tests_properties(host-lists-plugins PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    PASS_REGULAR_EXPRESSION "ok +ushellnt\\.dock.*ok +ushellnt\\.widget\\.clock")
add_test(NAME host-renders-dock-on-every-screen
    COMMAND ushellnt ${_plugins} --layout ${_tests}/layout.json --grab ${CMAKE_CURRENT_BINARY_DIR}/grab)
# The config file is given relative to the working directory: Qt splits the
# platform arguments at ':', which breaks on a Windows drive letter.
set_tests_properties(host-renders-dock-on-every-screen PROPERTIES
    WORKING_DIRECTORY ${_tests}
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen:configfile=two-screens.json;QT_FORCE_STDERR_LOGGING=1"
    PASS_REGULAR_EXPRESSION "sysstats/1\\.0 from ushellnt\\.sysstats available.*grabbed .*-left\\.png.*grabbed .*-right\\.png"
    FAIL_REGULAR_EXPRESSION "could not grab|failed to load|cannot start|cannot build the QML object|qml: .*Error|WidgetSlot.qml:[0-9]+: Error")
