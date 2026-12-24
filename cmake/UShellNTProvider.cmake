# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

# ushellnt_add_provider: a native provider plugin, in µShellNT's source tree
# or outside it against the installed SDK (find_package(UShellNT COMPONENTS
# SDK), cmake/UShellNTConfig.cmake.in). Part of the SDK: installed with it.
#
#   ushellnt_add_provider(<target>
#       SOURCES <file>...
#       INTERFACES <name>_<major>_<minor>...   e.g. power_1_0
#       [OUTPUT_DIRECTORY <dir>])
#
# <target> must equal "entry.library" in plugin.json. INTERFACES are the
# frozen .rep files the provider publishes (sdk/interfaces); each is compiled
# with repc into rep_<name>_<major>_<minor>_source.h. Inside the source tree
# every interface is compiled once already (ushellnt_interfaces_source) and
# INTERFACES is only checked.
#
# Outside the tree the library is written next to the plugin's plugin.json
# (OUTPUT_DIRECTORY, default: the folder of the calling CMakeLists.txt), where
# the shell looks for a plugin's library (ServiceRegistry::libraryPath), so
# `ushellnt dev <folder>` and `ushellnt install <folder>` take the folder as
# it is. Inside the tree it goes beside ushellnt-provider, like the official
# providers.
#
# Providers are loaded by µShellNT's own ushellnt-provider: build with the
# Qt version the shell ships (UShellNT_QT_VERSION; the major and minor must
# match, Qt's plugin loader refuses others).

function(ushellnt_add_provider target)
    cmake_parse_arguments(PARSE_ARGV 1 arg "" "OUTPUT_DIRECTORY" "SOURCES;INTERFACES")
    if(arg_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "ushellnt_add_provider(${target}): unknown arguments ${arg_UNPARSED_ARGUMENTS}")
    endif()
    if(NOT arg_SOURCES)
        message(FATAL_ERROR "ushellnt_add_provider(${target}): SOURCES is required")
    endif()
    if(NOT arg_INTERFACES)
        message(FATAL_ERROR "ushellnt_add_provider(${target}): INTERFACES is required, e.g. INTERFACES power_1_0")
    endif()
    if(NOT USHELLNT_SDK_INTERFACE_DIR)
        message(FATAL_ERROR "ushellnt_add_provider: no SDK - find_package(UShellNT REQUIRED COMPONENTS SDK) first")
    endif()

    set(_reps "")
    foreach(_interface IN LISTS arg_INTERFACES)
        if(NOT _interface MATCHES "^[a-z][a-z0-9]*_[0-9]+_[0-9]+$")
            message(FATAL_ERROR "ushellnt_add_provider(${target}): \"${_interface}\" is not <name>_<major>_<minor>, e.g. power_1_0")
        endif()
        set(_rep "${USHELLNT_SDK_INTERFACE_DIR}/${_interface}.rep")
        if(NOT EXISTS "${_rep}")
            file(GLOB _known RELATIVE "${USHELLNT_SDK_INTERFACE_DIR}" "${USHELLNT_SDK_INTERFACE_DIR}/*_*_*.rep")
            string(REPLACE ".rep" "" _known "${_known}")
            message(FATAL_ERROR "ushellnt_add_provider(${target}): this SDK has no interface ${_interface}. "
                "It has: ${_known}")
        endif()
        list(APPEND _reps "${_rep}")
    endforeach()

    qt_add_plugin(${target} SHARED ${arg_SOURCES})
    target_link_libraries(${target} PRIVATE Qt6::Core Qt6::RemoteObjects)
    if(TARGET ushellnt_sdk)
        # In µShellNT's source tree: every interface is compiled already.
        target_link_libraries(${target} PRIVATE ushellnt_sdk)
    else()
        qt6_add_repc_sources(${target} ${_reps})
        target_include_directories(${target} PRIVATE ${CMAKE_CURRENT_BINARY_DIR}) # rep_*_source.h
        target_link_libraries(${target} PRIVATE UShellNT::sdk)
        if(arg_OUTPUT_DIRECTORY)
            set(_out "${arg_OUTPUT_DIRECTORY}")
        else()
            set(_out "${CMAKE_CURRENT_SOURCE_DIR}")
        endif()
        # $<1:…>: no per-configuration subfolder (Debug/, Release/) with
        # multi-configuration generators: the shell looks in one place. The
        # file name is CMake's default for a shared library, which is what
        # the shell looks for: <target>.dll, lib<target>.so.
        set_target_properties(${target} PROPERTIES
            LIBRARY_OUTPUT_DIRECTORY "$<1:${_out}>"
            RUNTIME_OUTPUT_DIRECTORY "$<1:${_out}>")
    endif()
endfunction()
