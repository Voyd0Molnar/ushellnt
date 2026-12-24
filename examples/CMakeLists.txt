# SPDX-License-Identifier: CC0-1.0

# A plugin author's project, against µShellNT's SDK and nothing else from the
# source tree - the SDK consumer test (`sdk-consumer` in core/host/CMakeLists.txt)
# configures, builds and tests this folder:
#
#   cmake -S examples -B build-examples -DCMAKE_PREFIX_PATH="<Qt>;<the SDK's folder>"
#   cmake --build build-examples && ctest --test-dir build-examples
#
# - example.pomodoro (QML: nothing to build) is checked as the plugin index
#   would, warnings counted;
# - the provider template, filled in the way `ushellnt new provider` fills it,
#   is built on its own with ushellnt_add_provider() and checked with its
#   library next to its manifest. USHELLNT_TEMPLATES names the templates'
#   folder (the SDK's templates/ when not given).
cmake_minimum_required(VERSION 3.21)
project(ushellnt_examples LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Qt6 6.8 REQUIRED COMPONENTS Core RemoteObjects)
qt_standard_project_setup(REQUIRES 6.8)
find_package(UShellNT 0.1 REQUIRED COMPONENTS SDK)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
enable_testing()

message(STATUS "µShellNT SDK ${UShellNT_VERSION}: core API ${UShellNT_API_VERSION}, Qt ${UShellNT_QT_VERSION}")

add_test(NAME example-pomodoro-passes-check
    COMMAND Python3::Interpreter -I ${USHELLNT_SDK_CHECK_PLUGIN} --strict ${CMAKE_CURRENT_SOURCE_DIR}/example.pomodoro)

# The provider template as `ushellnt new provider example.made-provider` makes it.
if(NOT USHELLNT_TEMPLATES)
    get_filename_component(USHELLNT_TEMPLATES "${USHELLNT_SDK_SCHEMA_DIR}/../templates" ABSOLUTE)
endif()
set(ID example.made-provider)
set(NAME "Made provider")
set(TYPE MadeProvider)
set(LIB example_made_provider)
set(LICENSE CC0-1.0)
string(REGEX MATCH "^[0-9]+\\.[0-9]+" API "${UShellNT_API_VERSION}")
set(API "^${API}")
set(_made ${CMAKE_CURRENT_BINARY_DIR}/${ID})
file(GLOB _files RELATIVE ${USHELLNT_TEMPLATES}/provider ${USHELLNT_TEMPLATES}/provider/*)
foreach(_file IN LISTS _files)
    configure_file(${USHELLNT_TEMPLATES}/provider/${_file} ${_made}/${_file} @ONLY)
endforeach()
add_subdirectory(${_made} ${CMAKE_CURRENT_BINARY_DIR}/made-provider-build)

add_test(NAME made-provider-passes-check
    COMMAND Python3::Interpreter -I ${USHELLNT_SDK_CHECK_PLUGIN} --strict ${_made})
