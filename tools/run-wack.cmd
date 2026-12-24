@rem SPDX-License-Identifier: MPL-2.0
@rem Runs the Windows App Certification Kit on the Store package, as Partner
@rem Center's certification does before a person looks at it, and writes a
@rem short summary. tools\run-wack.ps1 does the work; its parameters go
@rem through:
@rem
@rem   tools\run-wack.cmd [-Package <file.msix|.msixbundle>] [-Out <folder>]
@rem   defaults: the newest ushellnt-*-x64.msix from tools\msix-windows.cmd,
@rem   %LOCALAPPDATA%\ushellnt-build\wack
@rem
@rem From an administrator's command prompt (the kit installs the package for
@rem its tests and removes it afterwards). The package must be signed with a
@rem certificate this machine trusts (tools\msix-windows.cmd -TestSign prints
@rem the step) and Microsoft.VCLibs.140.00.UWPDesktop installed. Needs the
@rem kit from the Windows SDK ("Windows App Certification Kit" component).
@rem Writes wack-summary.txt and the kit's own report.xml in the output
@rem folder; exit code 1 when a required test failed, 2 when it did not
@rem start: then it prints what is missing and the exact commands (it never
@rem trusts a certificate itself - that is the user's choice). With
@rem USHELLNT_WACK_CERT=<test.pfx> (password in USHELLNT_PFX_PASSWORD) an
@rem unsigned package is signed with it for this run.
@echo off
setlocal
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0run-wack.ps1" %*
