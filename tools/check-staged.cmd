@rem SPDX-License-Identifier: MPL-2.0
@rem Checks a folder staged by tools\package-windows.cmd with no Qt on PATH:
@rem missing DLLs, missing QML modules, and a start of ushellnt --list-plugins
@rem (tools\check-staged.ps1 does the work).
@rem
@rem   tools\check-staged.cmd [stage folder]
@rem   default: %LOCALAPPDATA%\ushellnt-package\stage
@rem   (arm64: %LOCALAPPDATA%\ushellnt-package\arm64\stage; read on x64, started
@rem   only on Windows on ARM)
@echo off
setlocal
set "STAGE=%~1"
if "%STAGE%"=="" set "STAGE=%LOCALAPPDATA%\ushellnt-package\stage"
rem Only Windows' own folders: what a user's machine without Qt has.
set "PATH=%SystemRoot%\System32;%SystemRoot%;%SystemRoot%\System32\Wbem;%SystemRoot%\System32\WindowsPowerShell\v1.0"
set "QT_PLUGIN_PATH="
set "QML_IMPORT_PATH="
set "QML2_IMPORT_PATH="
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0check-staged.ps1" -Stage "%STAGE%" -Source "%~dp0.."
