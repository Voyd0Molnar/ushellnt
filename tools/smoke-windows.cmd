@rem SPDX-License-Identifier: MPL-2.0
@rem Smoke run in Windows: the built shell started for real and clicked
@rem through (tools\smoke-windows.ps1 says what it does). After
@rem tools\build-windows.cmd; go.cmd runs it when SMOKE=1 is set.
@rem
@rem   tools\smoke-windows.cmd [-Repeat 20] [-NoGuard] [-KeepRunning] [-Skip a,b]
@rem
@rem The summary: %LOCALAPPDATA%\ushellnt-build\smoke-summary.txt; screenshots,
@rem the steps and the log: %LOCALAPPDATA%\ushellnt-build\smoke. Exit code 1 on
@rem a crash or a QML error. It moves the mouse: leave the machine alone.
@echo off
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0smoke-windows.ps1" %*
exit /b %ERRORLEVEL%
