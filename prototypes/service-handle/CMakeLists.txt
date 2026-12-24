# SPDX-License-Identifier: MPL-2.0
# Throw-away prototype: how a widget consumes a service from another process.
cmake_minimum_required(VERSION 3.21)
project(service_handle_spike LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
find_package(Qt6 REQUIRED COMPONENTS Core Qml RemoteObjects)
qt_standard_project_setup()

# Provider implementing media/1.0
qt_add_executable(spike-provider provider.cpp)
qt6_add_repc_sources(spike-provider media.rep)
target_include_directories(spike-provider PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
target_link_libraries(spike-provider PRIVATE Qt6::Core Qt6::RemoteObjects)

# Provider implementing a newer "1.1" (one property more), own folder so the
# generated rep_media_source.h does not clash
add_subdirectory(v11)

# Host: QML consumer, static (repc 1.0 replica) or dynamic replica
qt_add_executable(spike-host host.cpp)
qt6_add_repc_replicas(spike-host media.rep mediav10.rep)
target_include_directories(spike-host PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
target_link_libraries(spike-host PRIVATE Qt6::Core Qt6::Qml Qt6::RemoteObjects)
