// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
//
// Prototype: reading Explorer's tray through UI Automation.
//
// The other way to get the tray: leave Explorer as the tray host and read its
// buttons with UI Automation - names (tooltips), positions, and Invoke() as a
// click. UI Automation gives no icon pictures and no right click, so compare
// what it sees with tray-host.
//
//   tray-uia [--invoke "<part of a button name>"]
//
// Open the tray overflow (^) before running to see the hidden icons too.

#include "common.h"
#include <ole2.h>
#include <uiautomation.h>

using namespace proto;

namespace {

// Defined here so the build needs no extra GUID libraries.
const GUID kClsidCUIAutomation = {0xff48dba4, 0x60ef, 0x4201, {0xaa, 0x87, 0x54, 0x10, 0x3e, 0xef, 0x59, 0x4e}};
const GUID kIidIUIAutomation = {0x30cbe57d, 0xd9d0, 0x452a, {0xab, 0x13, 0x7a, 0xc5, 0xac, 0x48, 0x25, 0xee}};
const GUID kIidInvokePattern = {0xfb377fbe, 0x8ea6, 0x46d5, {0x9c, 0x73, 0x64, 0x99, 0x64, 0x2d, 0x30, 0x59}};

const wchar_t *g_invoke = nullptr;

void dump(IUIAutomation *uia, HWND root, const wchar_t *what)
{
    if (!root)
        return;
    IUIAutomationElement *element = nullptr;
    if (FAILED(uia->ElementFromHandle(root, &element)) || !element) {
        log(L"%ls: no UI Automation element", what);
        return;
    }
    IUIAutomationCondition *all = nullptr;
    uia->CreateTrueCondition(&all);
    IUIAutomationElementArray *found = nullptr;
    element->FindAll(TreeScope_Descendants, all, &found);
    int count = 0;
    if (found)
        found->get_Length(&count);
    log(L"%ls (%p): %d elements", what, root, count);

    for (int i = 0; i < count; ++i) {
        IUIAutomationElement *e = nullptr;
        if (FAILED(found->GetElement(i, &e)) || !e)
            continue;
        CONTROLTYPEID type = 0;
        e->get_CurrentControlType(&type);
        if (type == UIA_ButtonControlTypeId || type == UIA_MenuItemControlTypeId) {
            BSTR name = nullptr, id = nullptr, cls = nullptr;
            e->get_CurrentName(&name);
            e->get_CurrentAutomationId(&id);
            e->get_CurrentClassName(&cls);
            RECT r{};
            e->get_CurrentBoundingRectangle(&r);
            log(L"  %ls \"%ls\"  id \"%ls\"  class \"%ls\"  (%ld,%ld)-(%ld,%ld)",
                type == UIA_ButtonControlTypeId ? L"button" : L"menu item", name ? name : L"",
                id ? id : L"", cls ? cls : L"", r.left, r.top, r.right, r.bottom);
            if (g_invoke && name && wcsstr(name, g_invoke)) {
                IUIAutomationInvokePattern *invoke = nullptr;
                if (SUCCEEDED(e->GetCurrentPatternAs(UIA_InvokePatternId, kIidInvokePattern,
                                                     reinterpret_cast<void **>(&invoke))) &&
                    invoke) {
                    const HRESULT hr = invoke->Invoke();
                    log(L"  -> Invoke() on \"%ls\": 0x%08lX", name, (unsigned long)hr);
                    invoke->Release();
                } else {
                    log(L"  -> \"%ls\" has no Invoke pattern", name);
                }
                g_invoke = nullptr; // only the first match
            }
            SysFreeString(name);
            SysFreeString(id);
            SysFreeString(cls);
        }
        e->Release();
    }
    if (found)
        found->Release();
    if (all)
        all->Release();
    element->Release();
}

} // namespace

extern "C" int wmain(int, wchar_t **)
{
    dpiAware();
    logOpen(L"tray-uia");
    Args args;
    g_invoke = args.value(L"--invoke");

    // MTA, as Microsoft recommends for UI Automation clients: in an STA without
    // a message loop, Release()/CoUninitialize() hung after Invoke() on the
    // Windows 11 tray (2026-11-27).
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IUIAutomation *uia = nullptr;
    const HRESULT hr = CoCreateInstance(kClsidCUIAutomation, nullptr, CLSCTX_INPROC_SERVER,
                                        kIidIUIAutomation, reinterpret_cast<void **>(&uia));
    if (FAILED(hr) || !uia) {
        log(L"cannot create CUIAutomation: 0x%08lX", (unsigned long)hr);
        return 1;
    }

    dump(uia, FindWindowW(L"Shell_TrayWnd", nullptr), L"main taskbar");
    HWND s = nullptr;
    while ((s = FindWindowExW(nullptr, s, L"Shell_SecondaryTrayWnd", nullptr)))
        dump(uia, s, L"secondary taskbar");
    // Windows 10 overflow and Windows 11 overflow (exists while it is open)
    dump(uia, FindWindowW(L"NotifyIconOverflowWindow", nullptr), L"overflow (Windows 10)");
    dump(uia, FindWindowW(L"TopLevelWindowForOverflowXamlIsland", nullptr), L"overflow (Windows 11)");

    log(L"note: UI Automation gives names and positions only - no icon images, no right click");
    uia->Release();
    CoUninitialize();
    return 0;
}
