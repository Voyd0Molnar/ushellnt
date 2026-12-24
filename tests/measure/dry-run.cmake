# SPDX-License-Identifier: MPL-2.0
# tools/measure-windows.ps1 checked without measuring anything: its dry run
# reads the made-up process list (fake-processes.json), writes the results as
# a real run would, then checks every field docs/lightness.md and
# tools/compare-measurements.py read and the numbers worked out by hand. No
# process is read, started or stopped.
#
# A manual test (label "manual"): skipped unless USHELLNT_MEASURE=1, so the
# usual run never starts PowerShell for it. Paths come from the environment
# (tests/CMakeLists.txt sets them), never through a command line:
#   USHELLNT_MEASURE_POWERSHELL  powershell.exe (Windows PowerShell 5.1) or pwsh
#   USHELLNT_MEASURE_SCRIPT      tools/measure-windows.ps1
#   USHELLNT_MEASURE_FAKE        the made-up process list
#   USHELLNT_MEASURE_OUT         where the results go
if(NOT "$ENV{USHELLNT_MEASURE}" STREQUAL "1")
    message("SKIPPED: the measurement's dry run runs only with USHELLNT_MEASURE=1")
    return()
endif()
foreach(var USHELLNT_MEASURE_POWERSHELL USHELLNT_MEASURE_SCRIPT USHELLNT_MEASURE_FAKE USHELLNT_MEASURE_OUT)
    if("$ENV{${var}}" STREQUAL "")
        message(FATAL_ERROR "${var} is not set")
    endif()
endforeach()
file(REMOVE_RECURSE "$ENV{USHELLNT_MEASURE_OUT}")
execute_process(
    COMMAND "$ENV{USHELLNT_MEASURE_POWERSHELL}" -NoProfile -NonInteractive -ExecutionPolicy Bypass
            -File "$ENV{USHELLNT_MEASURE_SCRIPT}" -DryRun
    RESULT_VARIABLE rc)
if(NOT rc EQUAL 0)
    message(FATAL_ERROR "the dry run of tools/measure-windows.ps1 failed (${rc})")
endif()
