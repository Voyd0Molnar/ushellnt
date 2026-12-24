#!/usr/bin/env bash
# SPDX-License-Identifier: MPL-2.0
# Cross-builds the Win32 prototypes on Linux with MinGW-w64
# (Arch: sudo pacman -S mingw-w64-gcc). Output: <build dir>/*.exe
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
build=${1:-$here/build-mingw}
cmake -S "$here" -B "$build" -G Ninja \
    -DCMAKE_SYSTEM_NAME=Windows \
    -DCMAKE_CXX_COMPILER=x86_64-w64-mingw32-g++ \
    -DCMAKE_RC_COMPILER=x86_64-w64-mingw32-windres \
    -DCMAKE_BUILD_TYPE=Release
cmake --build "$build"
ls -1 "$build"/*.exe
