# SPDX-License-Identifier: MPL-2.0
# Throw-away Win32 prototypes, roadmap stage 0.0. Plain Win32, no Qt.
# Build on Windows with MSVC, or on Linux with MinGW-w64 (build-cross.sh).
cmake_minimum_required(VERSION 3.21)
project(ushellnt_win32_prototypes LANGUAGES CXX)

if(NOT WIN32)
    message(FATAL_ERROR "Windows only: build on Windows, or use build-cross.sh on Linux")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_compile_definitions(UNICODE _UNICODE NOMINMAX _CRT_SECURE_NO_WARNINGS
                        _WIN32_WINNT=0x0A00 WINVER=0x0A00 NTDDI_VERSION=0x0A000006)

if(MSVC)
    add_compile_options(/W4 /utf-8 /permissive-)
    # No VC++ redistributable needed in the VM
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
else()
    add_compile_options(-Wall -Wextra -Wno-missing-field-initializers -Wno-cast-function-type)
    # wmain + no MinGW DLLs to copy into the VM
    add_link_options(-municode -static)
endif()

set(libs user32 gdi32 shell32 shcore dwmapi ole32 oleaut32 windowscodecs propsys)
foreach(name appbar-probe guard tray-host tray-uia foreground-probe icon-probe hotkey-probe)
    add_executable(${name} ${name}.cpp common.h)
    target_link_libraries(${name} PRIVATE ${libs})
endforeach()
