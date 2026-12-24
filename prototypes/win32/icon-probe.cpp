// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.
//
// Prototype: crisp icons at every DPI.
//
// For the apps with open windows, takes each app's icon at the exact pixel
// sizes the primary monitor's DPI needs, four ways, and writes them as PNG
// files plus an index.html to compare side by side (also on Linux):
//
//   shell     IShellItemImageFactory on the app (AppUserModelID when it has
//             one, so Store apps work), asked for the exact size
//   extract   PrivateExtractIconsW from the .exe at the exact size
//   window    the window's own icon (WM_GETICON), scaled - what a naive
//             taskbar shows
//   fileinfo  SHGetFileInfo's 32 px icon, scaled
//
// Output: icon-probe-out\ next to the .exe.

#include "common.h"
#include <ole2.h>
#include <shobjidl.h>
#include <propsys.h>
#include <wincodec.h>

using namespace proto;

namespace {

// GUIDs defined here so the build needs no extra GUID libraries.
const GUID kIidShellItemImageFactory = {0xbcc18b79, 0xba16, 0x442f, {0x80, 0xc4, 0x8a, 0x59, 0xc3, 0x0c, 0x46, 0x3b}};
const GUID kIidPropertyStore = {0x886d8eeb, 0x8cf2, 0x4446, {0x8d, 0x02, 0xcd, 0xba, 0x1d, 0xbd, 0xcf, 0x99}};
const PROPERTYKEY kAppUserModelId = {{0x9f4c2855, 0x9f79, 0x4b39, {0xa8, 0xd0, 0xe1, 0xd4, 0x2d, 0xe1, 0xd5, 0xf3}}, 5};
const GUID kClsidWicFactory = {0xcacaf262, 0x9370, 0x4615, {0xa1, 0x3b, 0x9f, 0x55, 0x39, 0xda, 0x4c, 0x0a}};
const GUID kIidWicFactory = {0xec5ec8a9, 0xc395, 0x4314, {0x9c, 0x77, 0x54, 0xd7, 0xa9, 0x35, 0xff, 0x70}};
const GUID kContainerPng = {0x1b7cfaf4, 0x713f, 0x473c, {0xbb, 0xcd, 0x61, 0x37, 0x42, 0x5f, 0xae, 0xaf}};
const GUID kFormatBgra = {0x6fddc324, 0x4e03, 0x4bfe, {0xb1, 0x85, 0x3d, 0x77, 0x76, 0x8d, 0xc9, 0x0f}};

IWICImagingFactory *g_wic = nullptr;
HANDLE g_html = INVALID_HANDLE_VALUE;
wchar_t g_outDir[MAX_PATH];

void html(const wchar_t *fmt, ...)
{
    wchar_t text[2048];
    va_list ap;
    va_start(ap, fmt);
    _vsnwprintf(text, 2047, fmt, ap);
    va_end(ap);
    text[2047] = 0;
    char utf8[6200];
    const int n = WideCharToMultiByte(CP_UTF8, 0, text, -1, utf8, sizeof utf8, nullptr, nullptr);
    DWORD written = 0;
    if (n > 1)
        WriteFile(g_html, utf8, (DWORD)(n - 1), &written, nullptr);
}

bool savePng(IWICBitmapSource *source, const wchar_t *file)
{
    wchar_t path[MAX_PATH];
    _snwprintf(path, MAX_PATH - 1, L"%ls%ls", g_outDir, file);
    path[MAX_PATH - 1] = 0;
    IWICStream *stream = nullptr;
    IWICBitmapEncoder *encoder = nullptr;
    IWICBitmapFrameEncode *frame = nullptr;
    IPropertyBag2 *options = nullptr;
    bool ok = SUCCEEDED(g_wic->CreateStream(&stream)) &&
              SUCCEEDED(stream->InitializeFromFilename(path, GENERIC_WRITE)) &&
              SUCCEEDED(g_wic->CreateEncoder(kContainerPng, nullptr, &encoder)) &&
              SUCCEEDED(encoder->Initialize(stream, WICBitmapEncoderNoCache)) &&
              SUCCEEDED(encoder->CreateNewFrame(&frame, &options)) &&
              SUCCEEDED(frame->Initialize(options));
    if (ok) {
        UINT w = 0, h = 0;
        source->GetSize(&w, &h);
        WICPixelFormatGUID format = kFormatBgra;
        ok = SUCCEEDED(frame->SetSize(w, h)) && SUCCEEDED(frame->SetPixelFormat(&format)) &&
             SUCCEEDED(frame->WriteSource(source, nullptr)) && SUCCEEDED(frame->Commit()) &&
             SUCCEEDED(encoder->Commit());
    }
    if (options) options->Release();
    if (frame) frame->Release();
    if (encoder) encoder->Release();
    if (stream) stream->Release();
    return ok;
}

bool saveIcon(HICON icon, const wchar_t *file)
{
    IWICBitmap *bitmap = nullptr;
    if (!icon || FAILED(g_wic->CreateBitmapFromHICON(icon, &bitmap)))
        return false;
    const bool ok = savePng(bitmap, file);
    bitmap->Release();
    return ok;
}

bool saveBitmap(HBITMAP bmp, const wchar_t *file)
{
    IWICBitmap *bitmap = nullptr;
    if (!bmp || FAILED(g_wic->CreateBitmapFromHBITMAP(bmp, nullptr, WICBitmapUsePremultipliedAlpha, &bitmap)))
        return false;
    const bool ok = savePng(bitmap, file);
    bitmap->Release();
    return ok;
}

bool appUserModelId(HWND h, wchar_t *out, int cap)
{
    out[0] = 0;
    IPropertyStore *store = nullptr;
    if (FAILED(SHGetPropertyStoreForWindow(h, kIidPropertyStore, reinterpret_cast<void **>(&store))) || !store)
        return false;
    PROPVARIANT v;
    PropVariantInit(&v);
    if (SUCCEEDED(store->GetValue(kAppUserModelId, &v)) && v.vt == VT_LPWSTR && v.pwszVal)
        lstrcpynW(out, v.pwszVal, cap);
    PropVariantClear(&v);
    store->Release();
    return out[0] != 0;
}

// One cell of the table: writes the PNG and the <td>.
void cell(bool ok, const wchar_t *file)
{
    if (ok)
        html(L"<td><img src=\"%ls\"></td>", file);
    else
        html(L"<td class=none>-</td>");
}

} // namespace

extern "C" int wmain(int, wchar_t **)
{
    dpiAware();
    logOpen(L"icon-probe");
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(CoCreateInstance(kClsidWicFactory, nullptr, CLSCTX_INPROC_SERVER, kIidWicFactory,
                                reinterpret_cast<void **>(&g_wic)))) {
        log(L"cannot create the WIC factory");
        return 1;
    }

    exeFolder(g_outDir, MAX_PATH);
    lstrcatW(g_outDir, L"icon-probe-out\\");
    CreateDirectoryW(g_outDir, nullptr);
    wchar_t index[MAX_PATH];
    _snwprintf(index, MAX_PATH - 1, L"%lsindex.html", g_outDir);
    index[MAX_PATH - 1] = 0;
    g_html = CreateFileW(index, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
                         FILE_ATTRIBUTE_NORMAL, nullptr);

    const POINT origin{0, 0};
    UINT dpi = 96, dpiY = 96;
    GetDpiForMonitor(MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY), MDT_EFFECTIVE_DPI, &dpi, &dpiY);
    const int logical[] = {16, 24, 32, 48};
    int sizes[5];
    for (int i = 0; i < 4; ++i)
        sizes[i] = MulDiv(logical[i], (int)dpi, 96);
    sizes[4] = 256;
    const wchar_t *methods[] = {L"shell", L"extract", L"window", L"fileinfo"};
    log(L"primary monitor dpi %u (%u%%): sizes %d, %d, %d, %d and 256 px", dpi, dpi * 100 / 96,
        sizes[0], sizes[1], sizes[2], sizes[3]);

    html(L"<!doctype html><meta charset=utf-8><title>icon probe</title><style>"
         L"body{font:14px system-ui;background:#1d1f24;color:#e8e8ec}td,th{padding:4px 8px;"
         L"text-align:center;vertical-align:middle}img{image-rendering:pixelated}"
         L"td.none{color:#666}th.app{text-align:left}</style>"
         L"<h1>icon probe - dpi %u (%u%%)</h1><p>Images are at their real pixel size; on a "
         L"screen with a different scale use the browser's zoom at 100%%.</p><table>",
         dpi, dpi * 100 / 96);

    AppWindow windows[64];
    const int count = listAppWindows(windows, 64);
    int done = 0;
    for (int a = 0; a < count && done < 12; ++a) {
        const AppWindow &w = windows[a];
        bool seen = false; // one row per app
        for (int b = 0; b < a; ++b)
            if (lstrcmpiW(windows[b].exe, w.exe) == 0)
                seen = true;
        if (seen || !w.exe[0])
            continue;
        ++done;

        wchar_t aumid[256];
        wchar_t parsing[300];
        if (appUserModelId(w.hwnd, aumid, 256))
            _snwprintf(parsing, 299, L"shell:AppsFolder\\%ls", aumid);
        else
            lstrcpynW(parsing, w.exe, 300);
        parsing[299] = 0;
        log(L"%ls: %ls", baseName(w.exe), parsing);

        html(L"<tr><th class=app colspan=6>%ls<br><small>%ls</small></th></tr><tr><th></th>",
             baseName(w.exe), parsing);
        for (int s = 0; s < 5; ++s)
            html(L"<th>%d px</th>", sizes[s]);
        html(L"</tr>");

        IShellItemImageFactory *factory = nullptr;
        SHCreateItemFromParsingName(parsing, nullptr, kIidShellItemImageFactory,
                                    reinterpret_cast<void **>(&factory));
        HICON windowIcon = nullptr;
        DWORD_PTR r = 0;
        if (SendMessageTimeoutW(w.hwnd, WM_GETICON, ICON_BIG, 0, SMTO_ABORTIFHUNG, 300, &r) && r)
            windowIcon = (HICON)r;
        else if (SendMessageTimeoutW(w.hwnd, WM_GETICON, ICON_SMALL2, 0, SMTO_ABORTIFHUNG, 300, &r) && r)
            windowIcon = (HICON)r;
        else
            windowIcon = (HICON)GetClassLongPtrW(w.hwnd, GCLP_HICON);
        SHFILEINFOW sfi{};
        SHGetFileInfoW(w.exe, 0, &sfi, sizeof sfi, SHGFI_ICON | SHGFI_LARGEICON);

        for (int m = 0; m < 4; ++m) {
            html(L"<tr><th>%ls</th>", methods[m]);
            for (int s = 0; s < 5; ++s) {
                const int px = sizes[s];
                wchar_t file[64];
                _snwprintf(file, 63, L"%02d-%ls-%d.png", done, methods[m], px);
                file[63] = 0;
                bool ok = false;
                if (m == 0 && factory) {
                    HBITMAP bmp = nullptr;
                    if (SUCCEEDED(factory->GetImage(SIZE{px, px}, SIIGBF_ICONONLY, &bmp)) && bmp) {
                        ok = saveBitmap(bmp, file);
                        DeleteObject(bmp);
                    }
                } else if (m == 1) {
                    HICON icon = nullptr;
                    if (PrivateExtractIconsW(w.exe, 0, px, px, &icon, nullptr, 1, 0) == 1 && icon) {
                        ok = saveIcon(icon, file);
                        DestroyIcon(icon);
                    }
                } else if (m == 2 && windowIcon) {
                    HICON scaled = (HICON)CopyImage(windowIcon, IMAGE_ICON, px, px, 0);
                    ok = saveIcon(scaled, file);
                    if (scaled)
                        DestroyIcon(scaled);
                } else if (m == 3 && sfi.hIcon) {
                    HICON scaled = (HICON)CopyImage(sfi.hIcon, IMAGE_ICON, px, px, 0);
                    ok = saveIcon(scaled, file);
                    if (scaled)
                        DestroyIcon(scaled);
                }
                cell(ok, file);
            }
            html(L"</tr>");
        }
        if (sfi.hIcon)
            DestroyIcon(sfi.hIcon);
        if (factory)
            factory->Release();
    }
    html(L"</table>");
    CloseHandle(g_html);
    log(L"wrote %d apps to %lsindex.html", done, g_outDir);
    g_wic->Release();
    CoUninitialize();
    return 0;
}
