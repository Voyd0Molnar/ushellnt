@rem SPDX-License-Identifier: MPL-2.0
@rem Takes the GitHub edition off this PC before its folder is deleted - the
@rem zip installed nothing, so this undoes only what uShellNT set up while it
@rem ran (docs/system-changes.md):
@rem   1. the running shell undoes its own changes (`ushellnt msg cleanup now`:
@rem      installed fonts, kiosk policies, start at sign-in) and quits - its guard ends with it;
@rem   2. what still runs from this folder is stopped;
@rem   3. Windows' taskbar comes back (Restore-taskbar.cmd: through the
@rem      program, or with Windows' own tools when it cannot run);
@rem   4. the HKCU Run value goes when it starts this copy, or a program
@rem      that is gone - another unpacked copy's stays;
@rem   5. the settings folder is deleted only if you say so.
@rem The folder itself is yours to delete afterwards (a script cannot
@rem remove the folder it runs from). Paths reach PowerShell through the
@rem environment, never inside its command text.
@echo off
setlocal
set "HERE=%~dp0"
set "BIN=%~dp0bin"
echo This stops uShellNT, gives Windows' taskbar back and undoes what it set up
echo in Windows (start at sign-in, fonts, kiosk policies).
choice /c YN /m "Go on"
if errorlevel 2 exit /b 0

echo.
echo 1. The shell undoes its changes and quits
set "SHELLRAN=0"
if exist "%BIN%\ushellnt.com" (
    "%BIN%\ushellnt.com" msg cleanup now
    if not errorlevel 2 set "SHELLRAN=1"
)
if "%SHELLRAN%"=="1" (
    rem Start at sign-in is turned off a moment later: give it that moment.
    timeout /t 2 /nobreak >nul
    "%BIN%\ushellnt.com" msg quit >nul 2>&1
    timeout /t 3 /nobreak >nul
) else (
    echo    uShellNT is not running, or cannot run. What only the running shell can
    echo    undo - fonts installed for your account, kiosk policies - stays if it was
    echo    ever turned on: start bin\ushellnt-guard.exe and run this again to undo
    echo    those too.
)

echo 2. What still runs from this folder is stopped
set "USHELLNT_UNINSTALL_BIN=%BIN%"
powershell -NoProfile -Command "$bin = [IO.Path]::GetFullPath($env:USHELLNT_UNINSTALL_BIN).TrimEnd('\') + '\'; Get-Process -ErrorAction SilentlyContinue | Where-Object { $_.Path -and $_.Path.StartsWith($bin, [StringComparison]::OrdinalIgnoreCase) } | Sort-Object { $_.ProcessName -ne 'ushellnt-guard' } | ForEach-Object { '   ' + $_.ProcessName; Stop-Process -Id $_.Id -Force -ErrorAction SilentlyContinue }"

echo 3. Windows' taskbar
call "%HERE%Restore-taskbar.cmd" <nul

echo 4. Start at sign-in
powershell -NoProfile -Command "$k = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run'; $v = (Get-ItemProperty -Path $k -Name uShellNT -ErrorAction SilentlyContinue).uShellNT; if (-not $v) { '   not set'; exit 0 }; $p = if ($v.StartsWith('\"')) { $v.Substring(1).Split('\"')[0] } else { $v.Split(' ')[0] }; $bin = [IO.Path]::GetFullPath($env:USHELLNT_UNINSTALL_BIN).TrimEnd('\') + '\'; if ($p.StartsWith($bin, [StringComparison]::OrdinalIgnoreCase) -or -not (Test-Path -LiteralPath $p)) { Remove-ItemProperty -Path $k -Name uShellNT; Remove-ItemProperty -Path 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Explorer\StartupApproved\Run' -Name uShellNT -ErrorAction SilentlyContinue; '   removed' } else { '   left alone: it starts another copy, ' + $p }"

echo 5. Your settings
if exist "%BIN%\portable" (set "DATA=%BIN%\data") else (set "DATA=%LOCALAPPDATA%\uShellNT")
if not exist "%DATA%" (
    echo    none found
    goto :done
)
echo    %DATA%
choice /c YN /m "   Delete your uShellNT settings and layouts too"
if errorlevel 2 (
    echo    kept
    goto :done
)
rmdir /s /q "%DATA%" && echo    deleted

:done
echo.
echo Done. Delete this folder to finish: %HERE%
pause
