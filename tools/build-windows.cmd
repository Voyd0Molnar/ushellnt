@rem SPDX-License-Identifier: MPL-2.0
@rem Builds uShellNT on Windows with MSVC and Qt. Needs Visual Studio 2022 or
@rem its Build Tools (C++ workload, brings CMake and Ninja) and Qt 6.8+ for
@rem msvc2022_64, e.g. from aqtinstall:
@rem   aqt install-qt windows desktop 6.8.3 win64_msvc2022_64 -O C:\Qt -m qtremoteobjects qtshadertools
@rem
@rem   tools\build-windows.cmd [Qt folder] [output folder]
@rem   defaults: C:\Qt\6.8.3\msvc2022_64 and %LOCALAPPDATA%\ushellnt-build
@rem
@rem Then run: <output>\bin\ushellnt.exe --plugins <repo>\plugins --plugins <repo>\themes
@echo off
setlocal
set "SRC=%~dp0.."
set "QTDIR=%~1"
if "%QTDIR%"=="" set "QTDIR=C:\Qt\6.8.3\msvc2022_64"
set "OUT=%~2"
if "%OUT%"=="" set "OUT=%LOCALAPPDATA%\ushellnt-build"
if not exist "%QTDIR%\bin\qmake.exe" (
    echo Qt not found in %QTDIR%
    exit /b 1
)

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
if "%VSDIR%"=="" (
    echo No Visual Studio with the C++ tools found.
    exit /b 1
)
call "%VSDIR%\Common7\Tools\VsDevCmd.bat" -arch=amd64 -host_arch=amd64 -no_logo || exit /b 1

rem Sources on a share (\\host\...) are copied to a local folder first: Qt's
rem build steps run with the source folder as current directory, which CMD
rem cannot do for UNC paths. A Samba share can report file times hours off,
rem so the copy goes by content (sync-tree.ps1): only changed files get a new
rem time, and the build stays incremental. USHELLNT_CLEAN=1 builds from scratch.
if "%SRC:~0,2%"=="\\" (
    powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0sync-tree.ps1" "%SRC%" "%OUT%-src" || exit /b 1
    set "SRC=%OUT%-src"
)
set "CLEAN="
if "%USHELLNT_CLEAN%"=="1" set "CLEAN=--clean-first"
rem The development build has the VM's own tools (tools/winvm/touch, for
rem tools/winvm/touch-tour.ps1); a package build never does.
rem Linked whole each time, as the package is: patched in place by an incremental
rem link, two tests came out calling address 0 at their start (2026-12-24).
set "LINK_DEV=/debug /INCREMENTAL:NO"
cmake -S "%SRC%" -B "%OUT%" -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_PREFIX_PATH="%QTDIR%" -DUSHELLNT_BUILD_DEVTOOLS=ON ^
    "-DCMAKE_EXE_LINKER_FLAGS_RELWITHDEBINFO=%LINK_DEV%" "-DCMAKE_SHARED_LINKER_FLAGS_RELWITHDEBINFO=%LINK_DEV%" ^
    "-DCMAKE_MODULE_LINKER_FLAGS_RELWITHDEBINFO=%LINK_DEV%" || exit /b 1
rem -k 0: one run shows every file that does not compile, not just the first.
cmake --build "%OUT%" %CLEAN% -- -k 0 || exit /b 1
set "PATH=%QTDIR%\bin;%PATH%"
rem All cores, but at most USHELLNT_HEAVY_TESTS (2) tests that start a whole
rem host at once (ctest-resources.json, cmake/UShellNTTests.cmake): four
rem shells side by side starve each other's waits in a slow virtual machine.
rem The order stays ctest's own, the same every run.
if not defined CTEST_PARALLEL_LEVEL set "CTEST_PARALLEL_LEVEL=%NUMBER_OF_PROCESSORS%"
rem The quick loop: USHELLNT_RERUN_FAILED=1 runs only what failed last time
rem (ctest --rerun-failed), USHELLNT_TESTS=<regex> only the tests it names;
rem a whole run, without either, is what says a build is green.
set "CTEST_SELECT="
if defined USHELLNT_TESTS set CTEST_SELECT=-R "%USHELLNT_TESTS%"
if "%USHELLNT_RERUN_FAILED%"=="1" if exist "%OUT%\Testing\Temporary\LastTestsFailed.log" set "CTEST_SELECT=--rerun-failed"
ctest --test-dir "%OUT%" %CTEST_SELECT% --output-on-failure --timeout 300 --resource-spec-file "%OUT%\ctest-resources.json" --output-junit "%OUT%\ctest.xml"
set "CTEST_STATUS=%ERRORLEVEL%"
rem One screen of causes: <output>\failures.txt (the first failure line of each
rem failed test, Actual/Expected, where), then the slowest tests.
set "PY="
for /f "tokens=1* delims==" %%a in ('findstr /b /c:"Python3_EXECUTABLE:" "%OUT%\CMakeCache.txt" 2^>nul') do set "PY="%%b""
if not defined PY (where py >nul 2>&1 && set "PY=py -3")
if not defined PY (where python >nul 2>&1 && set "PY=python")
if defined PY (
    %PY% -I "%SRC%\tools\test-summary.py" "%OUT%" "%SRC%"
) else (
    echo No Python found: no test summary. The whole log: %OUT%\Testing\Temporary\LastTest.log
)
exit /b %CTEST_STATUS%
