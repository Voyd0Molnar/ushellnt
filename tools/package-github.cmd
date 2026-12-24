@rem SPDX-License-Identifier: MPL-2.0
@rem The GitHub Releases zip in one step: tools\package-windows.cmd with the
@rem GitHub edition (docs/store-compliance.md) - a Release build of its own in
@rem %LOCALAPPDATA%\ushellnt-package-github, staged like the MSIX (Qt deployed
@rem once, our five languages), the VC runtime beside the programs,
@rem README-first.txt, checked by tools\check-staged.cmd with no Qt on PATH,
@rem then zipped with its SHA-256 beside it:
@rem
@rem   tools\package-github.cmd [x64|arm64] [Qt folder] [output folder]
@rem
@rem   %LOCALAPPDATA%\ushellnt-package-github\uShellNT-<version>-github-x64.zip
@rem   %LOCALAPPDATA%\ushellnt-package-github\uShellNT-<version>-github-x64.zip.sha256
@rem
@rem The zip is never signed (signing is the Store's, for the Store edition):
@rem SmartScreen warns at its first start, and the .sha256 file is how a user
@rem checks it is the published one. docs/releasing.md has the whole release.
@echo off
setlocal
set "ARCH=x64"
if /i "%~1"=="arm64" (set "ARCH=arm64" & shift)
if /i "%~1"=="x64" shift
call "%~dp0package-windows.cmd" %ARCH% github %1 %2
exit /b %errorlevel%
