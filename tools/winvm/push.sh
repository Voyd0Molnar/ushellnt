#!/bin/sh
# Copies the repo (or one commit of it) into a fresh folder on the VM share (Windows' SMB client
# caches changed files), with go.cmd next to it; prints the folder's name.
# SPDX-License-Identifier: MPL-2.0
set -e
n=r$(date +%H%M%S)
cd "$(dirname "$0")/../.."
podman exec WinBoat mkdir -p /tmp/smb/$n 2>/dev/null
# A git ref (sh push.sh wip/integration) sends that commit's tree; without
# one, what git would see in the working tree (tracked and new files, without
# what .gitignore drops).
if [ -n "$1" ]; then
  git rev-parse --verify -q "$1^{commit}" >/dev/null || { echo "no commit $1" >&2; exit 1; }
  git archive --format=tar "$1" | podman exec -i WinBoat tar -xf - -C /tmp/smb/$n 2>/dev/null
else
  git ls-files -co --exclude-standard -z | tar --null -T - -cf - |
    podman exec -i WinBoat tar -xf - -C /tmp/smb/$n 2>/dev/null
fi
python3 -I - "$n" <<'PY' | podman exec -i WinBoat sh -c "cat > /tmp/smb/$n/go.cmd" 2>/dev/null
import sys
n = sys.argv[1]
t = r'''@echo off
taskkill /im ushellnt.exe >nul 2>&1
timeout /t 3 >nul
taskkill /f /im ushellnt-guard.exe >nul 2>&1
taskkill /f /im ushellnt.exe >nul 2>&1
taskkill /f /im ushellnt-provider.exe >nul 2>&1
rem The tests' mock provider is ended before it can clean up after itself: its
rem empty folders of the last run (35 000 of them had gathered in the VM).
for /d %%d in ("%TEMP%\*ShellNT provider-*") do rd /s /q "%%d" 2>nul
call "%~dp0tools\build-windows.cmd" > %TEMP%\core.log 2>&1
findstr /i /c:": error" /c:"not found" /c:"No Visual Studio" /c:"ninja: " /c:"warning C" /c:"LNK" /c:"tests passed" /c:"Failed" %TEMP%\core.log
set "PATH=C:\Qt\6.8.3\msvc2022_64\bin;%PATH%"
set "B=%LOCALAPPDATA%\ushellnt-build-src"
rem set SMOKE=1 first: the built shell clicked through (tools\smoke-windows.ps1),
rem before the shell of this run starts, so the two never share the screen.
del %LOCALAPPDATA%\ushellnt-build\smoke-summary.txt 2>nul
if "%SMOKE%"=="1" (
  call "%B%\tools\smoke-windows.cmd" > %TEMP%\smoke.log 2>&1
  type "%LOCALAPPDATA%\ushellnt-build\smoke-summary.txt"
)
del %LOCALAPPDATA%\uShellNT\guard.log 2>nul
start "" %LOCALAPPDATA%\ushellnt-build\bin\ushellnt-guard.exe --plugins %B%\plugins --plugins %B%\themes %*
echo STARTED
'''.replace("NAME", n)
sys.stdout.write(t.replace("\n", "\r\n"))
PY
# Run it as \\20.20.20.1\Data\<name>\go.cmd: Windows can keep a stale listing
# of \\host.lan\Data for minutes, the address is a fresh connection; go.cmd
# finds the sources next to itself.
# Keep the three newest copies (an older one may still be building), by their
# time: the name holds only the hour, so after midnight a new copy sorts first.
podman exec WinBoat sh -c 'cd /tmp/smb && ls -dt r[0-9]* 2>/dev/null | tail -n +4 | xargs -r rm -rf' 2>/dev/null || true
podman exec WinBoat test -s /tmp/smb/$n/go.cmd 2>/dev/null || { echo "go.cmd did not arrive in $n" >&2; exit 1; }
echo $n
