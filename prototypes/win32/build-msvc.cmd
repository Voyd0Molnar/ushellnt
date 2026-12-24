@rem SPDX-License-Identifier: MPL-2.0
@rem Builds the Win32 prototypes inside Windows with MSVC. Needs Visual Studio
@rem 2022 or its Build Tools with the C++ workload (which brings CMake and
@rem Ninja). Works from a plain cmd or PowerShell: finds the compiler itself.
@rem
@rem   build-msvc.cmd [output folder]     (default: %LOCALAPPDATA%\ushellnt-proto)
@echo off
setlocal
set "SRC=%~dp0."
set "OUT=%~1"
if "%OUT%"=="" set "OUT=%LOCALAPPDATA%\ushellnt-proto"

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" (
    echo vswhere.exe not found: install Visual Studio Build Tools 2022 with the C++ workload.
    exit /b 1
)
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
if "%VSDIR%"=="" (
    echo No Visual Studio with the C++ tools found.
    exit /b 1
)
call "%VSDIR%\Common7\Tools\VsDevCmd.bat" -arch=amd64 -host_arch=amd64 -no_logo || exit /b 1

rem The sources may be on a read-only share: build in a local folder.
rem Start from scratch: the share folder changes from push to push, and CMake
rem refuses a cache made for another source folder.
if exist "%OUT%\build" rmdir /s /q "%OUT%\build"
cmake -S "%SRC%" -B "%OUT%\build" -G Ninja -DCMAKE_BUILD_TYPE=Release || exit /b 1
rem Always rebuild: a Samba share can report file times hours off, and then
rem ninja thinks the sources are older than the programs.
cmake --build "%OUT%\build" --clean-first || exit /b 1
copy /y "%OUT%\build\*.exe" "%OUT%\" >nul || (
    echo Copying failed: close the running prototypes first.
    exit /b 1
)
echo.
echo Built into %OUT%:
dir /b "%OUT%\*.exe"
