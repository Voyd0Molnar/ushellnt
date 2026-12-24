@rem SPDX-License-Identifier: MPL-2.0
@rem Windows' own taskbar back, whatever state uShellNT is in: from the
@rem running shell if it answers (until it restarts), else directly - with
@rem what a crashed shell left behind. The same as Win+R: ushellnt restore-taskbar
@rem
@rem Also when the program itself cannot run (bin\ deleted, a DLL missing,
@rem a broken unpack): then this script does it with Windows' own tools -
@rem the taskbar's auto-hide setting as it was before uShellNT (from its
@rem record, taskbar.txt) and Explorer restarted, which shows the taskbar.
@rem Paths reach PowerShell through the environment, never inside its
@rem command text (a user name with an apostrophe would end the string).
@echo off
setlocal
set "BIN=%~dp0bin"
if not exist "%BIN%\ushellnt.com" goto :fallback
"%BIN%\ushellnt.com" restore-taskbar
rem 0: the taskbar is back. 1: refused (kiosk mode: its code is the way
rem out, not this). Anything else (a crash, a DLL missing): do it here.
if "%errorlevel%"=="0" goto :end
if "%errorlevel%"=="1" goto :end
echo The program did not answer (exit code %errorlevel%): Windows' own tools take over.

:fallback
if exist "%BIN%\portable" (set "USHELLNT_RESCUE_STATE=%BIN%\data\state") else (set "USHELLNT_RESCUE_STATE=%LOCALAPPDATA%\uShellNT")
rem StuckRects3's ninth byte holds the taskbar's auto-hide: 3 on, 2 off.
rem Only with uShellNT's record: without one the setting was not ours.
powershell -NoProfile -Command "$f = Join-Path $env:USHELLNT_RESCUE_STATE 'taskbar.txt'; $k = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Explorer\StuckRects3'; if (Test-Path -LiteralPath $f) { $s = 0; [void][int]::TryParse((Get-Content -Raw -LiteralPath $f).Trim(), [ref]$s); $v = (Get-ItemProperty -Path $k -ErrorAction SilentlyContinue).Settings; if ($v -and $v.Length -gt 8) { if ($s -band 1) { $v[8] = 3 } else { $v[8] = 2 }; Set-ItemProperty -Path $k -Name Settings -Value $v }; Remove-Item -LiteralPath $f; 'The taskbar setting from before uShellNT is back.' } else { 'No record of uShellNT hiding the taskbar: only Explorer is restarted.' }"
rem A taskbar hidden by a shell that is gone comes back with a new Explorer.
taskkill /f /im explorer.exe >nul 2>&1
start "" explorer.exe
echo Windows' taskbar is back.

:end
pause
