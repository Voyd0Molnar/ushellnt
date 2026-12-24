@rem SPDX-License-Identifier: MPL-2.0
@rem Packs what tools\package-windows.cmd staged into an MSIX for the Store
@rem (ROADMAP 1.0): the pictures from one square SVG or PNG, the manifest
@rem (packaging\windows\AppxManifest.xml.in), MakePri and MakeAppx from the
@rem Windows SDK (Visual Studio's C++ workload brings it). tools\msix-windows.ps1
@rem does the work; its parameters go through:
@rem
@rem   tools\msix-windows.cmd [-Out <package-windows output>] [-Icon <square.svg|png>]
@rem       [-Name <identity> -Publisher "CN=..." -PublisherDisplay <name>]
@rem       [-DisplayName <the name reserved in Partner Center>]
@rem       [-Arch x64|arm64] [-Version a.b.c.0] [-NoNotifications] [-Pfx <test.pfx> | -TestSign]
@rem   defaults: x64, %LOCALAPPDATA%\ushellnt-package (arm64: ...\ushellnt-package\arm64),
@rem   assets\brand\ushellnt-logo.svg, a test identity (uShellNT.Test,
@rem   CN=uShellNT Test), the display name (uShellNT with a micro sign), CMake's version;
@rem   packaging\store\README.md lists the Store's real values
@rem
@rem Leaves ushellnt-<version>-<arch>.msix and its PDBs as .appxsym in the
@rem output folder; tools\msix-bundle.cmd makes the Store's upload of both
@rem architectures from them.
@rem
@rem Unsigned unless -Pfx or -TestSign is given (the Store signs the real
@rem package); a .pfx's password comes from USHELLNT_PFX_PASSWORD. -TestSign
@rem makes (once) a certificate for the -Publisher in Cert:\CurrentUser\My,
@rem signs with it, leaves its .cer beside the .msix and prints the two
@rem commands that install the package: trusting the .cer (elevated, the
@rem machine's Trusted People - the user runs it) and Add-AppxPackage with the
@rem VC runtime framework as -DependencyPath.
@rem Needs the Windows SDK's makeappx and makepri (a Windows 11 SDK component
@rem in the Visual Studio Installer); it says so when they are missing.
@echo off
setlocal
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0msix-windows.ps1" -Source "%~dp0.." %*
