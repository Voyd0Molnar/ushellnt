# SPDX-License-Identifier: MPL-2.0
qt_add_executable(spike-provider-11 ../provider.cpp)
qt6_add_repc_sources(spike-provider-11 ../media.1.1-test.rep ../mediav10.rep)
target_compile_definitions(spike-provider-11 PRIVATE SPIKE_V11)
target_include_directories(spike-provider-11 PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
target_link_libraries(spike-provider-11 PRIVATE Qt6::Core Qt6::RemoteObjects)
