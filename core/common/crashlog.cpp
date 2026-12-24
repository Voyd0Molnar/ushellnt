// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "crashlog.h"

#include <QtGlobal>

#include <atomic>
#include <csignal>

namespace {

std::atomic<void (*)()> g_crashHook{nullptr};
std::atomic_flag g_crashHookRan = ATOMIC_FLAG_INIT;
bool g_logInstalled = false; // installCrashLog(): abort() reported too

void reportAbort(); // below: the report, on Windows

// abort() (qFatal, std::terminate, a C runtime function given a bad
// argument): the report and the hook, then abort goes on ending the
// process - returning from a SIGABRT handler does not stop it. A release
// build's abort() ends with a fail-fast (exit code 0xC0000409): no
// exception, so the crash filter below never sees it - only this does.
void onAbortSignal(int)
{
    reportAbort();
    runCrashHook();
}

} // namespace

void setCrashHook(void (*hook)())
{
    g_crashHook.store(hook);
    std::signal(SIGABRT, hook || g_logInstalled ? onAbortSignal : SIG_DFL);
}

void runCrashHook()
{
    void (*hook)() = g_crashHook.load();
    if (hook && !g_crashHookRan.test_and_set())
        hook();
}

#ifdef Q_OS_WIN

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <exception>
#include <typeinfo>
#include <windows.h>
#include <dbghelp.h>

namespace {

FILE *g_file = nullptr;
// One report for the end of the process: std::terminate reports, then
// calls abort(), whose signal would report again (and overwrite it).
std::atomic_flag g_reported = ATOMIC_FLAG_INIT;

void out(const char *format, ...)
{
    char line[1024];
    va_list args;
    va_start(args, format);
    vsnprintf(line, sizeof line, format, args);
    va_end(args);
    fputs(line, stderr);
    if (g_file)
        fputs(line, g_file);
}

// <temp>/ushellnt-crash.txt for the shell itself; the guard and the
// providers (a crash there is not the shell's) write their own file, so the
// shell's last crash is not overwritten by a provider's:
// ushellnt-provider-crash.txt, ushellnt-guard-crash.txt.
// Wide: the temporary folder is under the user's profile, whose name the
// ANSI code page may not spell.
void openReport(wchar_t (&path)[MAX_PATH])
{
    GetTempPathW(MAX_PATH, path);
    wchar_t exe[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    const wchar_t *base = wcsrchr(exe, L'\\');
    base = base ? base + 1 : exe;
    wchar_t name[MAX_PATH] = {};
    wcsncpy_s(name, base, _TRUNCATE);
    if (wchar_t *dot = wcsrchr(name, L'.'))
        *dot = 0;
    if (!name[0] || _wcsicmp(name, L"ushellnt") == 0) {
        wcscat_s(path, L"ushellnt-crash.txt");
    } else {
        wcscat_s(path, name);
        wcscat_s(path, L"-crash.txt");
    }
    _wfopen_s(&g_file, path, L"w");
}

// The call stack of `thread`, from `context` (its registers).
void walk(HANDLE thread, CONTEXT context)
{
    HANDLE process = GetCurrentProcess();
    SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
    SymInitialize(process, nullptr, TRUE);

    // The walk starts from the thread's registers, which differ by
    // processor: the package is built for x64 and ARM64.
    STACKFRAME64 frame{};
#if defined(_M_ARM64)
    constexpr DWORD machine = IMAGE_FILE_MACHINE_ARM64;
    frame.AddrPC.Offset = context.Pc;
    frame.AddrFrame.Offset = context.Fp;
    frame.AddrStack.Offset = context.Sp;
#elif defined(_M_X64)
    constexpr DWORD machine = IMAGE_FILE_MACHINE_AMD64;
    frame.AddrPC.Offset = context.Rip;
    frame.AddrFrame.Offset = context.Rbp;
    frame.AddrStack.Offset = context.Rsp;
#elif defined(_M_IX86)
    constexpr DWORD machine = IMAGE_FILE_MACHINE_I386;
    frame.AddrPC.Offset = context.Eip;
    frame.AddrFrame.Offset = context.Ebp;
    frame.AddrStack.Offset = context.Esp;
#else
#error "crashlog.cpp: no stack walk for this processor"
#endif
    frame.AddrPC.Mode = frame.AddrFrame.Mode = frame.AddrStack.Mode = AddrModeFlat;

    alignas(SYMBOL_INFO) char buffer[sizeof(SYMBOL_INFO) + 256];
    auto *symbol = reinterpret_cast<SYMBOL_INFO *>(buffer);
    for (int i = 0; i < 40; ++i) {
        if (!StackWalk64(machine, process, thread, &frame, &context, nullptr,
                         SymFunctionTableAccess64, SymGetModuleBase64, nullptr) ||
            frame.AddrPC.Offset == 0)
            break;
        const DWORD64 pc = frame.AddrPC.Offset;
        memset(buffer, 0, sizeof buffer);
        symbol->SizeOfStruct = sizeof(SYMBOL_INFO);
        symbol->MaxNameLen = 255;
        DWORD64 offset = 0;
        IMAGEHLP_LINE64 line{};
        line.SizeOfStruct = sizeof line;
        DWORD lineOffset = 0;
        IMAGEHLP_MODULE64 module{};
        module.SizeOfStruct = sizeof module;
        SymGetModuleInfo64(process, pc, &module);
        if (SymFromAddr(process, pc, &offset, symbol)) {
            if (SymGetLineFromAddr64(process, pc, &lineOffset, &line))
                out("  #%-2d %s!%s  %s:%lu\n", i, module.ModuleName, symbol->Name, line.FileName,
                    line.LineNumber);
            else
                out("  #%-2d %s!%s+0x%llx\n", i, module.ModuleName, symbol->Name, offset);
        } else {
            out("  #%-2d %s+0x%llx\n", i, module.ModuleName, pc - module.BaseOfImage);
        }
    }
}

void closeReport(const wchar_t *path)
{
    out("(also written to %ls)\n", path);
    if (g_file)
        fclose(g_file);
    g_file = nullptr;
}

LONG WINAPI onCrash(EXCEPTION_POINTERS *info)
{
    g_reported.test_and_set();
    wchar_t path[MAX_PATH];
    openReport(path);

    const EXCEPTION_RECORD *er = info->ExceptionRecord;
    out("uShellNT crashed: exception 0x%08lX at %p\n", er->ExceptionCode, er->ExceptionAddress);
    if (er->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && er->NumberParameters >= 2)
        out("  %s address %p\n", er->ExceptionInformation[0] ? "writing" : "reading",
            reinterpret_cast<void *>(er->ExceptionInformation[1]));
    walk(GetCurrentThread(), *info->ContextRecord);
    closeReport(path);
    runCrashHook(); // after the report: it matters more, and the hook may fail
    return EXCEPTION_CONTINUE_SEARCH;
}

// A report from where the program is now: abort(), std::terminate, a bad
// argument to the C runtime, a pure virtual call. Each ends the process
// with a fail-fast (0xC0000409) and no exception - before, the guard saw
// only the exit code (the shell ending as a monitor was unplugged, screens
// tour 2026-12-16) and nothing said where.
void reportHere(const char *what, const char *detail)
{
    if (g_reported.test_and_set())
        return;
    wchar_t path[MAX_PATH];
    openReport(path);
    out("uShellNT ended: %s\n", what);
    if (detail && *detail)
        out("  %s\n", detail);
    CONTEXT context{};
    RtlCaptureContext(&context);
    walk(GetCurrentThread(), context);
    closeReport(path);
}

// An exception no one caught (a Qt slot, a render thread): the CRT calls
// this while the stack is still where it was thrown, before unwinding.
[[noreturn]] void onTerminate()
{
    char detail[512] = "no exception: std::terminate called";
    if (std::exception_ptr e = std::current_exception()) {
        try {
            std::rethrow_exception(e);
        } catch (const std::exception &x) {
            snprintf(detail, sizeof detail, "an exception no one caught: %s: %s", typeid(x).name(), x.what());
        } catch (...) {
            snprintf(detail, sizeof detail, "an exception no one caught, of a type not from std::exception");
        }
    }
    reportHere("std::terminate", detail);
    std::abort();
}

// Release builds pass no expression, function or file: the stack says.
void onInvalidParameter(const wchar_t *, const wchar_t *, const wchar_t *, unsigned, uintptr_t)
{
    reportHere("a C runtime function was given a bad argument", nullptr);
    std::abort();
}

void onPurecall()
{
    reportHere("a pure virtual function was called", "an object used while it is being destroyed");
    std::abort();
}

} // namespace

void installCrashLog()
{
    g_logInstalled = true;
    SetUnhandledExceptionFilter(onCrash);
    std::set_terminate(onTerminate);
    _set_invalid_parameter_handler(onInvalidParameter);
    _set_purecall_handler(onPurecall);
    std::signal(SIGABRT, onAbortSignal);
}

namespace {
void reportAbort()
{
    if (g_logInstalled)
        reportHere("abort() (qFatal, or std::terminate after the line above)", nullptr);
}
} // namespace

void writeHangReport(void *thread, const char *activity)
{
    HANDLE h = static_cast<HANDLE>(thread);
    wchar_t path[MAX_PATH];
    openReport(path);
    out("uShellNT stopped answering (no event handled for a minute); loading: %s\n",
        activity && *activity ? activity : "(nothing)");
    // Only the registers while it is held: held, it may own the heap's lock,
    // which the symbol functions need. A hung thread stays where it hangs,
    // so the walk after it runs again still shows the place.
    CONTEXT context{};
    context.ContextFlags = CONTEXT_FULL;
    bool got = false;
    if (h && SuspendThread(h) != DWORD(-1)) {
        got = GetThreadContext(h, &context) != 0;
        ResumeThread(h);
    }
    if (got)
        walk(h, context);
    closeReport(path);
}

#else

namespace {
void reportAbort() {}
} // namespace

void installCrashLog() {}
void writeHangReport(void *, const char *) {}

#endif
