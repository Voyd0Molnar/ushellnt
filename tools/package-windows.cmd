@rem SPDX-License-Identifier: MPL-2.0
@rem Stages uShellNT for a package: a Release build, `cmake --install` into one
@rem folder, then windeployqt once over it, so the shell, the guard and every
@rem provider process share one copy of Qt (ROADMAP 1.0). Needs what
@rem tools\build-windows.cmd needs.
@rem
@rem   tools\package-windows.cmd [x64|arm64] [store|github] [Qt folder] [output folder]
@rem   x64 (the default):  C:\Qt\6.8.3\msvc2022_64 and %LOCALAPPDATA%\ushellnt-package
@rem   arm64:              C:\Qt\6.8.3\msvc2022_arm64 and %LOCALAPPDATA%\ushellnt-package\arm64
@rem   store (the default): the Microsoft Store's edition, for the MSIX
@rem   github:             the GitHub Releases edition (docs/store-compliance.md),
@rem                       in %LOCALAPPDATA%\ushellnt-package-github (\arm64): the
@rem                       stage with the VC runtime in it (no Store framework
@rem                       outside a package) and README-first.txt, checked by
@rem                       tools\check-staged.cmd, zipped as
@rem                       uShellNT-<version>-github-<arch>.zip beside it with
@rem                       its SHA-256 in a .sha256 file - unpack anywhere and
@rem                       run uShellNT-<version>-<arch>\bin\ushellnt-guard.exe.
@rem                       It is not signed: SmartScreen warns at its first
@rem                       start (tools\package-github.cmd is the short form).
@rem
@rem arm64 is cross-built on an x64 Windows: Visual Studio's ARM64 C++ tools,
@rem Qt for msvc2022_arm64 and, for Qt's own tools (moc, qmlcachegen,
@rem windeployqt), the x64 Qt of the same version: USHELLNT_QT_HOST, by
@rem default msvc2022_64 beside the arm64 Qt. tools\README.md has the setup.
@rem
@rem Leaves <output>\stage (what goes into the MSIX: bin\ushellnt.exe and the
@rem rest), <output>\symbols (the PDBs, uploaded to the Store, not shipped) and
@rem <output>\build. Then check it: tools\check-staged.cmd <output>\stage,
@rem pack it: tools\msix-windows.cmd -Arch <arch>, and bundle both
@rem architectures for the Store: tools\msix-bundle.cmd
@echo off
setlocal
set "SRC=%~dp0.."
set "ARCH=x64"
set "EDITION=store"
:opts
if /i "%~1"=="arm64" (set "ARCH=arm64" & shift & goto :opts)
if /i "%~1"=="x64" (set "ARCH=x64" & shift & goto :opts)
if /i "%~1"=="store" (set "EDITION=store" & shift & goto :opts)
if /i "%~1"=="github" (set "EDITION=github" & shift & goto :opts)
set "QTDIR=%~1"
set "OUT=%~2"
set "PKG=%LOCALAPPDATA%\ushellnt-package"
if "%EDITION%"=="github" set "PKG=%LOCALAPPDATA%\ushellnt-package-github"
rem The Store's edition takes the VC runtime from the Store's framework; the
rem zip carries its own DLLs beside the programs (copied at the end from
rem Visual Studio's redistributable folder - windeployqt would only put the
rem vc_redist installer there, which a portable folder cannot use).

if "%ARCH%"=="arm64" goto :arm64setup
if "%QTDIR%"=="" set "QTDIR=C:\Qt\6.8.3\msvc2022_64"
if "%OUT%"=="" set "OUT=%PKG%"
if not exist "%QTDIR%\bin\windeployqt.exe" (
    echo Qt not found in %QTDIR%
    exit /b 1
)
set "VCTOOLS=Microsoft.VisualStudio.Component.VC.Tools.x86.x64"
set "VSARCH=amd64"
set DEPLOY="%QTDIR%\bin\windeployqt.exe"
set "CROSS="
set "TOOLS=ON"
goto :setup

:arm64setup
if "%QTDIR%"=="" set "QTDIR=C:\Qt\6.8.3\msvc2022_arm64"
if "%OUT%"=="" set "OUT=%PKG%\arm64"
set "QTHOST=%USHELLNT_QT_HOST%"
if "%QTHOST%"=="" for %%q in ("%QTDIR%\..") do set "QTHOST=%%~fq\msvc2022_64"
if not exist "%QTDIR%\lib\cmake\Qt6\qt.toolchain.cmake" (
    echo Qt for arm64 not found in %QTDIR%
    exit /b 1
)
if not exist "%QTHOST%\bin\windeployqt.exe" (
    echo The x64 Qt for the build tools not found in %QTHOST% ^(set USHELLNT_QT_HOST^)
    exit /b 1
)
rem The arm64 Qt's qtpaths is a script that runs the x64 one with the
rem arm64 Qt's paths; windeployqt reads them through it.
set "QTPATHS="
for %%p in (qtpaths.bat qtpaths6.bat) do if not defined QTPATHS if exist "%QTDIR%\bin\%%p" set "QTPATHS=%QTDIR%\bin\%%p"
if not defined QTPATHS (
    echo No qtpaths.bat in %QTDIR%\bin
    exit /b 1
)
set "VCTOOLS=Microsoft.VisualStudio.Component.VC.Tools.ARM64"
set "VSARCH=arm64"
set DEPLOY="%QTHOST%\bin\windeployqt.exe" --qtpaths "%QTPATHS%"
rem Qt's toolchain file picks the arm64 Qt and the host tools; the system
rem name makes CMake treat it as the cross build it is.
set CROSS="-DCMAKE_TOOLCHAIN_FILE=%QTDIR%\lib\cmake\Qt6\qt.toolchain.cmake" "-DQT_HOST_PATH=%QTHOST%" "-DQT_HOST_PATH_CMAKE_DIR=%QTHOST%\lib\cmake" -DCMAKE_SYSTEM_NAME=Windows -DCMAKE_SYSTEM_VERSION=10.0 -DCMAKE_SYSTEM_PROCESSOR=ARM64
rem The packaging tools run on this machine at packing time: the x64
rem package's build has them (tools\msix-windows.ps1 finds them there).
set "TOOLS=OFF"

:setup
set "BUILD=%OUT%\build"
set "STAGE=%OUT%\stage"
set "SYMBOLS=%OUT%\symbols"

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" (
    echo No Visual Studio Installer ^(vswhere.exe^): install Visual Studio 2022 or its Build Tools with the C++ workload.
    exit /b 1
)
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires %VCTOOLS% -property installationPath`) do set "VSDIR=%%i"
if "%VSDIR%"=="" (
    echo No Visual Studio with the C++ tools for %ARCH% found ^(%VCTOOLS%^).
    exit /b 1
)
call "%VSDIR%\Common7\Tools\VsDevCmd.bat" -arch=%VSARCH% -host_arch=amd64 -no_logo || exit /b 1

rem Sources on a share are copied to a local folder first (see build-windows.cmd).
if "%SRC:~0,2%"=="\\" (
    robocopy "%SRC%" "%OUT%-src" /MIR /NFL /NDL /NJH /NJS /NP /XD build .git >nul
    if errorlevel 8 exit /b 1
    set "SRC=%OUT%-src"
)
for %%d in ("%STAGE%" "%SYMBOLS%") do if exist %%d rmdir /s /q %%d

rem Release with full optimisation, plus PDBs for the Store's crash reports:
rem /Z7 keeps debug info in the objects (no shared compile PDB for Ninja's
rem parallel jobs), /DEBUG makes the PDB at link; /OPT:REF,ICF undo what
rem /DEBUG turns off.
set "LINK_REL=/DEBUG /OPT:REF /OPT:ICF /INCREMENTAL:NO"
cmake -S "%SRC%" -B "%BUILD%" -G Ninja -DCMAKE_BUILD_TYPE=Release ^
    -DCMAKE_PREFIX_PATH="%QTDIR%" -DCMAKE_INSTALL_PREFIX="%STAGE%" ^
    -DUSHELLNT_BUILD_TESTS=OFF -DUSHELLNT_EDITION=%EDITION% -DUSHELLNT_REQUIRE_TRANSLATIONS=ON ^
    -DUSHELLNT_PACKAGING_TOOLS=%TOOLS% ^
    "-DCMAKE_CXX_FLAGS_RELEASE=/O2 /Ob2 /DNDEBUG /Z7" ^
    "-DCMAKE_EXE_LINKER_FLAGS_RELEASE=%LINK_REL%" ^
    "-DCMAKE_SHARED_LINKER_FLAGS_RELEASE=%LINK_REL%" ^
    "-DCMAKE_MODULE_LINKER_FLAGS_RELEASE=%LINK_REL%" ^
    %CROSS% || exit /b 1
cmake --build "%BUILD%" --clean-first || exit /b 1
cmake --install "%BUILD%" || exit /b 1

rem Our own binaries, before windeployqt adds Qt's beside them.
set "BINS="
for %%f in ("%STAGE%\bin\*.exe" "%STAGE%\bin\*.dll") do call set "BINS=%%BINS%% "%%~ff""

rem One pass for all of them. --qmldir: every folder with QML the shell runs,
rem so only the modules they import are deployed (the core's own QML is
rem compiled into ushellnt.exe but its imports are not).
rem No VC runtime (the package depends on the VCLibs framework), no software
rem OpenGL and no d3dcompiler (Qt Quick draws with Direct3D 11 and its
rem shaders come compiled; Windows 10 and 11 carry d3dcompiler_47 anyway).
rem Qt's plugins go to qtplugins (qt.conf), apart from the shell's plugins.
%DEPLOY% --release --plugindir "%STAGE%\bin\qtplugins" ^
    --qmldir "%STAGE%\bin\plugins" --qmldir "%STAGE%\bin\themes" ^
    --qmldir "%SRC%\core\host\qml" --qmldir "%SRC%\core\theme" ^
    --qmldir "%SRC%\packaging\windows" ^
    --no-compiler-runtime --no-opengl-sw --no-system-d3d-compiler ^
    --translations en,pl,de,da,ru ^
    --exclude-plugins qicns,qtga,qwbmp,qopensslbackend ^
    %BINS% || exit /b 1

rem The PDBs leave the package for the symbols folder.
robocopy "%BUILD%\bin" "%SYMBOLS%" *.pdb /NFL /NDL /NJH /NJS /NP >nul
if errorlevel 8 exit /b 1
for /r "%STAGE%" %%f in (*.pdb) do del "%%f"

for /f "usebackq delims=" %%s in (`powershell -NoProfile -Command "'{0:N1} MB in {1} files' -f ((Get-ChildItem -Recurse -File '%STAGE%' | Measure-Object Length -Sum).Sum / 1MB), (Get-ChildItem -Recurse -File '%STAGE%').Count"`) do echo STAGED %ARCH% %EDITION% %%s: %STAGE%
if not "%EDITION%"=="github" exit /b 0

rem The GitHub edition runs outside a package: the VC runtime goes beside the
rem programs (app-local), from the toolset VsDevCmd set up, so the DLLs are
rem never older than what the programs were built with.
set "CRT="
for /d %%d in ("%VCToolsRedistDir%%ARCH%\Microsoft.VC*.CRT") do set "CRT=%%~fd"
if not defined CRT (
    echo No VC runtime for %ARCH% in "%VCToolsRedistDir%%ARCH%\Microsoft.VC*.CRT": Visual Studio's C++ tools for %ARCH% are missing.
    exit /b 1
)
robocopy "%CRT%" "%STAGE%\bin" *.dll /NFL /NDL /NJH /NJS /NP >nul
if errorlevel 8 exit /b 1
if not exist "%STAGE%\bin\vcruntime140.dll" (
    echo vcruntime140.dll did not reach %STAGE%\bin from %CRT%
    exit /b 1
)

rem What the user reads first, at the top of the zip's folder (beside bin\):
rem how to start it, the SmartScreen warning and the checksum, where the
rem settings live, and `ushellnt msg cleanup now` before deleting the folder.
copy /y "%SRC%\packaging\github\README-first.txt" "%STAGE%\README-first.txt" >nul || exit /b 1
rem The way back with a double click: Windows' taskbar, whatever state the
rem shell is in (`ushellnt restore-taskbar`, core/host/rescue.h).
copy /y "%SRC%\packaging\github\Restore-taskbar.cmd" "%STAGE%\Restore-taskbar.cmd" >nul || exit /b 1
rem The way back from a look or a plugin that goes wrong on this machine:
rem safe mode with a double click (docs/support.md).
copy /y "%SRC%\packaging\github\Safe-mode.cmd" "%STAGE%\Safe-mode.cmd" >nul || exit /b 1
rem Before the folder is deleted: what the shell set up in Windows undone,
rem the taskbar back, the Run value gone, the settings only if asked.
copy /y "%SRC%\packaging\github\Uninstall.cmd" "%STAGE%\Uninstall.cmd" >nul || exit /b 1
rem What else is in the folder and under which licence, read from the
rem files themselves (Qt's libraries, the VC runtime, fonts).
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0third-party-notices.ps1" -Stage "%STAGE%" || exit /b 1

rem Checked before it is zipped, as a machine without Qt sees it (no zip is
rem written for a stage that would not start). USHELLNT_SKIP_STAGE_CHECK=1
rem skips it, for a quick repack.
if not "%USHELLNT_SKIP_STAGE_CHECK%"=="1" (
    call "%~dp0check-staged.cmd" "%STAGE%" || (echo The stage did not pass tools\check-staged.cmd: no zip written. & exit /b 1)
)

rem The GitHub Releases zip: one folder uShellNT-<version>-<arch>\ holding
rem the stage (bin\ and the rest). The version is CMakeLists.txt's
rem project(), the one source tools\msix-windows.ps1 reads too.
rem tools\zip-deterministic.ps1 writes it the same way every time: sorted
rem entries, "/" in the names, one fixed date (SOURCE_DATE_EPOCH or the last
rem commit), so the same stage gives the same zip and the same SHA-256.
set "VERSION="
for /f "usebackq delims=" %%v in (`powershell -NoProfile -Command "if ((Get-Content -Raw '%SRC%\CMakeLists.txt') -match 'project\(\s*ushellnt\s+VERSION\s+([0-9]+\.[0-9]+\.[0-9]+)') { $Matches[1] }"`) do set "VERSION=%%v"
if "%VERSION%"=="" (
    echo No project^(ushellnt VERSION x.y.z^) in %SRC%\CMakeLists.txt
    exit /b 1
)
set "NAME=uShellNT-%VERSION%-%ARCH%"
set "ZIP=%OUT%\uShellNT-%VERSION%-github-%ARCH%.zip"
if exist "%ZIP%" del "%ZIP%"
if exist "%ZIP%.sha256" del "%ZIP%.sha256"
if exist "%OUT%\%NAME%" rmdir /s /q "%OUT%\%NAME%"
ren "%STAGE%" "%NAME%" || exit /b 1
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0zip-deterministic.ps1" -Folder "%OUT%\%NAME%" -Zip "%ZIP%" -Source "%~dp0.."
set "ZIPPED=%errorlevel%"
ren "%OUT%\%NAME%" stage || exit /b 1
if not "%ZIPPED%"=="0" exit /b 1
rem The checksum beside it, in the "<hash>  <file name>" form sha256sum and
rem Get-FileHash users can compare: the zip is not signed (never outside the
rem Store), so this is how a user knows it is the published one.
powershell -NoProfile -Command "$ErrorActionPreference='Stop'; $h = (Get-FileHash -Algorithm SHA256 '%ZIP%').Hash.ToLower(); [IO.File]::WriteAllText('%ZIP%.sha256', $h + '  ' + [IO.Path]::GetFileName('%ZIP%') + [char]10)" || exit /b 1
echo ZIPPED %ZIP% ^(unsigned: SmartScreen warns at its first start^)
type "%ZIP%.sha256"
