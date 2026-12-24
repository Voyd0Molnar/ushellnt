# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

cmake_minimum_required(VERSION 3.21)
project(ushellnt VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Only LGPL modules (see LICENSING.md).
find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Network Qml Quick RemoteObjects)
qt_standard_project_setup(REQUIRES 6.8)
# Optional: the translations (i18n/, below) need Qt's lupdate and lrelease
# (qttools, in aqtinstall's default modules). Without them: English only.
find_package(Qt6 6.8 QUIET OPTIONAL_COMPONENTS LinguistTools)

if(MSVC)
    # C4702 (unreachable code) comes from Qt's headers during code generation,
    # where /external:W0 does not reach.
    add_compile_options(/W4 /utf-8 /permissive- /external:anglebrackets /external:W0 /wd4702)
    # What the Windows App Certification Kit's binary analysis looks for in
    # the Store package (tools/run-wack.cmd): address space randomisation
    # with high entropy, no execution from data pages, Control Flow Guard
    # (compiled in and marked at link), and on x64 the shadow stack (CET).
    # /DYNAMICBASE and /NXCOMPAT are link.exe's defaults; written out so a
    # flag set elsewhere cannot drop them unseen. Not /Qspectre: it needs
    # Visual Studio's Spectre-mitigated libraries, an optional component.
    add_compile_options($<$<CONFIG:Release,RelWithDebInfo>:/guard:cf>)
    add_link_options(/DYNAMICBASE /NXCOMPAT /HIGHENTROPYVA $<$<CONFIG:Release,RelWithDebInfo>:/guard:cf>)
    if(CMAKE_CXX_COMPILER_ARCHITECTURE_ID STREQUAL "x64")
        add_link_options(/CETCOMPAT)
    endif()
else()
    add_compile_options(-Wall -Wextra)
endif()
if(WIN32)
    # windows.h without its min and max macros, which break std::min/std::max
    # (C2589). Not WIN32_LEAN_AND_MEAN: two dozen files rely on what it
    # strips (shellapi, ole2, mmsystem, winspool) arriving through windows.h.
    add_compile_definitions(NOMINMAX)
endif()

# Which build (core/common/edition.h, docs/store-compliance.md): "store",
# the Microsoft Store's MSIX, kept to the Store's policies; "github", the zip
# on GitHub Releases, which also has what the Store would refuse.
set(USHELLNT_EDITION store CACHE STRING "Which build: store (the Microsoft Store's MSIX) or github (the GitHub Releases zip)")
set_property(CACHE USHELLNT_EDITION PROPERTY STRINGS store github)
if(USHELLNT_EDITION STREQUAL "github")
    add_compile_definitions(USHELLNT_EDITION_GITHUB)
elseif(NOT USHELLNT_EDITION STREQUAL "store")
    message(FATAL_ERROR "USHELLNT_EDITION must be store or github, not ${USHELLNT_EDITION}")
endif()
message(STATUS "uShellNT edition: ${USHELLNT_EDITION}")

# Programs and provider libraries side by side, so the host finds
# ushellnt-provider and the providers' libraries next to itself.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

# Where `cmake --install` puts the programs; the shell's plugins and themes go
# beside them (core/host/main.cpp looks next to the program).
set(USHELLNT_INSTALL_BINDIR bin)

# The fonts that come with the shell (assets/fonts: Inter, Symbols Nerd
# Font, their licences) beside the programs, in a build as in a package:
# the shell loads them from <program>/fonts (core/host/fonts.cpp).
file(COPY assets/fonts/ DESTINATION ${CMAKE_BINARY_DIR}/bin/fonts)

# The official plugins' QML compiled in the background once the bars are on
# screen, so a panel's first opening after an install or update does not
# stutter (core/host/qmlprewarm.h). On for Release builds and packages.
if(CMAKE_BUILD_TYPE MATCHES "^(Release|RelWithDebInfo|MinSizeRel)$")
    set(_precompile_default ON)
else()
    set(_precompile_default OFF)
endif()
option(USHELLNT_PRECOMPILE_PLUGINS "Compile the official plugins' QML ahead of its first use" ${_precompile_default})
message(STATUS "uShellNT: official plugins' QML compiled ahead: ${USHELLNT_PRECOMPILE_PLUGINS}")

# Off for a package build (tools/package-windows.cmd): the tests are not shipped.
option(USHELLNT_BUILD_TESTS "Build the tests" ON)
# On for a package build: the tool that makes the MSIX package's pictures.
option(USHELLNT_PACKAGING_TOOLS "Build the packaging tools (tools/msix-assets)" OFF)
# On in the development VM's build (tools/build-windows.cmd): the VM's own
# tools - tools/winvm/touch, a made-up touch screen for
# tools/winvm/touch-tour.ps1. Never installed, staged or packaged.
option(USHELLNT_BUILD_DEVTOOLS "Build the development VM's tools (tools/winvm/touch)" OFF)

enable_testing()
# Every test: its own state folder and control socket, so ctest -j can run
# them side by side; timeouts stretched on slow machines.
include(cmake/UShellNTTests.cmake)

# The plugin SDK (docs/plugin-api.md, "Building outside the source tree"):
# ushellnt_add_provider() for native providers, here and in a plugin's own
# build against the installed SDK. The core API version comes from
# core/host/manifest.h, the one place it is written.
set(USHELLNT_SDK_INTERFACE_DIR ${PROJECT_SOURCE_DIR}/sdk/interfaces)
include(cmake/UShellNTProvider.cmake)
file(STRINGS core/host/manifest.h _api REGEX "kApi(Major|Minor|Patch) = [0-9]+")
string(REGEX REPLACE ".*kApiMajor = ([0-9]+).*kApiMinor = ([0-9]+).*kApiPatch = ([0-9]+).*" "\\1.\\2.\\3"
    USHELLNT_API_VERSION "${_api}")
add_subdirectory(sdk/interfaces)
if(WIN32) # assets/brand/ushellnt.rc: the version in the programs' properties
    add_compile_definitions($<$<COMPILE_LANGUAGE:RC>:USHELLNT_RC_MAJOR=${PROJECT_VERSION_MAJOR}>
        $<$<COMPILE_LANGUAGE:RC>:USHELLNT_RC_MINOR=${PROJECT_VERSION_MINOR}>
        $<$<COMPILE_LANGUAGE:RC>:USHELLNT_RC_PATCH=${PROJECT_VERSION_PATCH}>)
endif()
add_subdirectory(core)
add_subdirectory(plugins)

# Translations (ROADMAP 1.0): i18n/ushellnt_<lang>.ts hold the words of the
# core and of the official plugins and themes (their QML and JS are read
# from disk at run time, so they are given here as SOURCES). lrelease
# compiles them into the shell as :/i18n/ushellnt_<lang>.qm, which
# core/host/translations.cpp loads; ushellnt_en.ts has only the English
# plural forms ("%n widget(s)"). `cmake --build . --target ushellnt_lupdate`
# brings the .ts files up to date with the sources (tools/check-translations.py
# says whether they are). A plugin of someone else's brings its own
# <folder>/i18n/*_<lang>.qm (core/host/translations.h).
set(USHELLNT_LANGUAGES pl de da ru) # English is the source language
if(TARGET Qt6::lupdate AND TARGET Qt6::lrelease)
    file(GLOB_RECURSE _i18n_sources CONFIGURE_DEPENDS
        ${PROJECT_SOURCE_DIR}/plugins/*.qml ${PROJECT_SOURCE_DIR}/plugins/*.js
        ${PROJECT_SOURCE_DIR}/themes/*.qml ${PROJECT_SOURCE_DIR}/themes/*.js)
    set(_ts_files "")
    foreach(_lang IN LISTS USHELLNT_LANGUAGES)
        list(APPEND _ts_files ${PROJECT_SOURCE_DIR}/i18n/ushellnt_${_lang}.ts)
    endforeach()
    qt_add_translations(ushellnt_host
        SOURCE_TARGETS ushellnt_host ushellnt_theme
        TS_FILES ${_ts_files}
        PLURALS_TS_FILE ${PROJECT_SOURCE_DIR}/i18n/ushellnt_en.ts
        SOURCES ${_i18n_sources}
        RESOURCE_PREFIX /i18n
        LUPDATE_TARGET ushellnt_lupdate
        LRELEASE_TARGET ushellnt_lrelease
        LUPDATE_OPTIONS -no-obsolete -locations none)
elseif(USHELLNT_REQUIRE_TRANSLATIONS)
    # A package in English only would be a silent loss (tools/package-windows.cmd sets this).
    message(FATAL_ERROR "Qt's Linguist tools (lupdate, lrelease) not found in ${CMAKE_PREFIX_PATH}: "
        "install Qt's qttools for this Qt, or configure without USHELLNT_REQUIRE_TRANSLATIONS")
else()
    message(STATUS "Qt's Linguist tools not found: uShellNT is built in English only")
endif()

if(USHELLNT_BUILD_TESTS)
    add_subdirectory(tests)
endif()

# The SDK, for plugins built outside this tree. Not in the shell's package
# (EXCLUDE_FROM_ALL): `cmake --install <build> --component sdk --prefix <dir>`
# writes <dir>/sdk with include/, interfaces/, schema/, tools/ (check-plugin.py)
# and lib/cmake/UShellNT (find_package(UShellNT COMPONENTS SDK), with
# CMAKE_PREFIX_PATH=<dir>/sdk). sdk.json says which shell, core API and Qt.
include(CMakePackageConfigHelpers)
set(_sdk_json "${CMAKE_BINARY_DIR}/sdk-export/sdk.json")
file(CONFIGURE OUTPUT ${_sdk_json} CONTENT
    "{\n  \"sdk\": \"${PROJECT_VERSION}\",\n  \"api\": \"${USHELLNT_API_VERSION}\",\n  \"qt\": \"${Qt6_VERSION}\"\n}\n" @ONLY)
write_basic_package_version_file(${CMAKE_BINARY_DIR}/sdk-export/UShellNTConfigVersion.cmake
    VERSION ${PROJECT_VERSION} COMPATIBILITY SameMinorVersion ARCH_INDEPENDENT)
# For this build tree: the source tree's sdk/ and tools/ (the SDK consumer test).
set(USHELLNT_SDK_ROOT_EXPR "${PROJECT_SOURCE_DIR}/sdk")
set(USHELLNT_SDK_TOOLS_EXPR "${PROJECT_SOURCE_DIR}/tools")
configure_file(cmake/UShellNTConfig.cmake.in ${CMAKE_BINARY_DIR}/sdk-export/UShellNTConfig.cmake @ONLY)
configure_file(cmake/UShellNTProvider.cmake ${CMAKE_BINARY_DIR}/sdk-export/UShellNTProvider.cmake COPYONLY)
# For the installed SDK: paths from lib/cmake/UShellNT up to sdk/.
set(USHELLNT_SDK_ROOT_EXPR "\${CMAKE_CURRENT_LIST_DIR}/../../..")
set(USHELLNT_SDK_TOOLS_EXPR "\${CMAKE_CURRENT_LIST_DIR}/../../../tools")
configure_file(cmake/UShellNTConfig.cmake.in ${CMAKE_BINARY_DIR}/sdk-install/UShellNTConfig.cmake @ONLY)
install(DIRECTORY sdk/include/ DESTINATION sdk/include COMPONENT sdk EXCLUDE_FROM_ALL)
install(DIRECTORY sdk/interfaces/ DESTINATION sdk/interfaces COMPONENT sdk EXCLUDE_FROM_ALL
    FILES_MATCHING PATTERN "*.rep" PATTERN "README.md")
install(DIRECTORY sdk/schema/ DESTINATION sdk/schema COMPONENT sdk EXCLUDE_FROM_ALL)
install(FILES tools/check-plugin.py tools/check-sources.py DESTINATION sdk/tools COMPONENT sdk EXCLUDE_FROM_ALL)
install(FILES ${_sdk_json} DESTINATION sdk COMPONENT sdk EXCLUDE_FROM_ALL)
install(FILES ${CMAKE_BINARY_DIR}/sdk-install/UShellNTConfig.cmake
    ${CMAKE_BINARY_DIR}/sdk-export/UShellNTConfigVersion.cmake cmake/UShellNTProvider.cmake
    DESTINATION sdk/lib/cmake/UShellNT COMPONENT sdk EXCLUDE_FROM_ALL)
install(DIRECTORY tools/templates/ DESTINATION sdk/templates COMPONENT sdk EXCLUDE_FROM_ALL)
if(USHELLNT_PACKAGING_TOOLS)
    add_subdirectory(tools/msix-assets)
endif()
if(USHELLNT_BUILD_DEVTOOLS AND WIN32)
    add_subdirectory(tools/winvm/touch)
endif()

# What a package carries besides the programs: the plugins' and themes' QML,
# manifests and assets (not their C++ or CMake files), the licences, and on
# Windows a qt.conf for the Qt that windeployqt puts beside the programs.
set(_assets PATTERN "*.json" PATTERN "*.qml" PATTERN "*.js" PATTERN "qmldir"
    PATTERN "*.svg" PATTERN "*.png" PATTERN "*.jpg" PATTERN "*.webp" PATTERN "*.ico"
    PATTERN "*.wav" PATTERN "*.ttf" PATTERN "*.otf")
if(WIN32)
    set(_otherOs PATTERN "ushellnt.linux.*" EXCLUDE)
else()
    set(_otherOs PATTERN "ushellnt.win.*" EXCLUDE)
endif()
install(DIRECTORY plugins/ DESTINATION ${USHELLNT_INSTALL_BINDIR}/plugins
    FILES_MATCHING ${_assets} ${_otherOs})
install(DIRECTORY themes/ DESTINATION ${USHELLNT_INSTALL_BINDIR}/themes
    FILES_MATCHING ${_assets})
install(FILES LICENSE LICENSING.md DESTINATION ${USHELLNT_INSTALL_BINDIR})
# Which edition a staged folder is: tools\msix-windows refuses to pack a
# GitHub edition into the Store's MSIX.
file(WRITE ${CMAKE_BINARY_DIR}/edition "${USHELLNT_EDITION}\n")
install(FILES ${CMAKE_BINARY_DIR}/edition DESTINATION ${USHELLNT_INSTALL_BINDIR})
install(DIRECTORY LICENSES/ DESTINATION ${USHELLNT_INSTALL_BINDIR}/LICENSES)
# Also the package's shared fonts (packaging/windows/AppxManifest.xml.in).
install(DIRECTORY assets/fonts/ DESTINATION ${USHELLNT_INSTALL_BINDIR}/fonts)
if(WIN32)
    install(FILES packaging/windows/qt.conf DESTINATION ${USHELLNT_INSTALL_BINDIR})
endif()
