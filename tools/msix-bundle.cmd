@rem SPDX-License-Identifier: MPL-2.0
@rem Bundles the x64 and arm64 MSIX (tools\msix-windows.cmd -Arch x64, then
@rem -Arch arm64, of one version) into one .msixbundle, and the .msixupload
@rem that Partner Center takes: the bundle and each architecture's .appxsym
@rem (ROADMAP 1.0). tools\msix-bundle.ps1 does the work; its parameters go
@rem through:
@rem
@rem   tools\msix-bundle.cmd [-Arch x64,arm64] [-Version a.b.c.0] [-Out <folder>]
@rem       [-X64Out <folder>] [-Arm64Out <folder>] [-Pfx <test.pfx>]
@rem   defaults: both architectures, the newest version found, the
@rem   package-windows.cmd output folders, %LOCALAPPDATA%\ushellnt-package\bundle
@rem
@rem Unsigned unless -Pfx is given (password from USHELLNT_PFX_PASSWORD); the
@rem Store signs what it publishes.
@echo off
setlocal
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0msix-bundle.ps1" %*
