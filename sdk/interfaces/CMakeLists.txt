# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

# Every frozen interface version, compiled twice by repc:
#   ushellnt_interfaces_source   for providers (rep_<file>_source.h)
#   ushellnt_interfaces_replica  for the host   (rep_<file>_replica.h), plus a
#     table the service registry uses to acquire them by name and version.
#
# Replicas must stay the most-derived class: Qt Remote Objects maps property
# updates through the replica's own metaobject, and a subclass with one more
# property got wrong values (2026-11-28). `available` is added in QML instead
# (core/host/serviceregistry.cpp).
file(GLOB _reps CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*_*_*.rep)

qt_add_library(ushellnt_interfaces_source STATIC)
qt6_add_repc_sources(ushellnt_interfaces_source ${_reps})
target_include_directories(ushellnt_interfaces_source PUBLIC ${CMAKE_CURRENT_BINARY_DIR})
target_link_libraries(ushellnt_interfaces_source PUBLIC Qt6::Core Qt6::RemoteObjects)
set_target_properties(ushellnt_interfaces_source PROPERTIES POSITION_INDEPENDENT_CODE ON)

qt_add_library(ushellnt_interfaces_replica STATIC)
qt6_add_repc_replicas(ushellnt_interfaces_replica ${_reps})

set(_includes "")
set(_entries "")
foreach(_rep IN LISTS _reps)
    get_filename_component(_base ${_rep} NAME_WE)               # sysstats_1_0
    string(REGEX MATCH "^(.+)_([0-9]+)_([0-9]+)$" _ ${_base})
    set(_name ${CMAKE_MATCH_1})
    set(_major ${CMAKE_MATCH_2})
    set(_minor ${CMAKE_MATCH_3})
    file(STRINGS ${_rep} _classLine REGEX "^class [A-Za-z0-9_]+")
    string(REGEX REPLACE "^class ([A-Za-z0-9_]+).*" "\\1" CLASS "${_classLine}")
    string(APPEND _includes "#include \"rep_${_base}_replica.h\"\n")
    string(APPEND _entries "    {\"${_name}\", ${_major}, ${_minor}, \"${CLASS}\", [](QRemoteObjectNode *n) -> QRemoteObjectReplica * { auto *r = new ${CLASS}Replica; r->setNode(n); return r; }},\n")
endforeach()
configure_file(interfaces.cpp.in ${CMAKE_CURRENT_BINARY_DIR}/interfaces.cpp @ONLY)
target_sources(ushellnt_interfaces_replica PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/interfaces.h ${CMAKE_CURRENT_BINARY_DIR}/interfaces.cpp)
target_include_directories(ushellnt_interfaces_replica PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_BINARY_DIR})
target_link_libraries(ushellnt_interfaces_replica PUBLIC Qt6::Core Qt6::RemoteObjects)
