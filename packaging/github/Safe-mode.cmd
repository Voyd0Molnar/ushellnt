@rem SPDX-License-Identifier: MPL-2.0
@rem uShellNT in safe mode: its own plugins only, the default dock, no
@rem effects (docs/support.md). A running shell is asked to start again so;
@rem with none running, the guard starts it in safe mode. The next restart
@rem (its menu, or `ushellnt msg restart`) is a normal start again.
@rem The same as the key Ctrl+Alt+Shift+F11 while the shell runs.
@echo off
setlocal
set "BIN=%~dp0bin"
if not exist "%BIN%\ushellnt-guard.exe" (
    echo The program is not in "%BIN%": Restore-taskbar.cmd brings Windows' taskbar back.
    pause
    exit /b 1
)
start "" "%BIN%\ushellnt-guard.exe" --safe-mode
