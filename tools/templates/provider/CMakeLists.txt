# SPDX-License-Identifier: @LICENSE@

# Builds on its own against µShellNT's SDK:
#   cmake -S . -B build -DCMAKE_PREFIX_PATH="<Qt>;<the SDK's folder>"
#   cmake --build build
# The library lands next to plugin.json, so the folder is the plugin:
# `ushellnt dev .` tries it in the running shell, `ushellnt install .` adds it.
#
# Or inside µShellNT's source tree: put this folder in plugins/ and configure
# the tree as usual (plugins/CMakeLists.txt picks up every folder with a
# CMakeLists.txt).
#
# The target's name must match "entry.library" in plugin.json; INTERFACES
# the services in "provides" (power/1.0 is power_1_0).
cmake_minimum_required(VERSION 3.21)
if(NOT COMMAND ushellnt_add_provider)
    project(@LIB@ LANGUAGES CXX)
    set(CMAKE_CXX_STANDARD 20)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    find_package(Qt6 6.8 REQUIRED COMPONENTS Core RemoteObjects)
    qt_standard_project_setup(REQUIRES 6.8)
    find_package(UShellNT 0.1 REQUIRED COMPONENTS SDK)
endif()

ushellnt_add_provider(@LIB@ SOURCES provider.cpp INTERFACES power_1_0)
