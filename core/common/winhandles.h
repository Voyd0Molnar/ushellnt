// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

// Windows handles that free themselves: a shell runs for weeks, and one
// early return that skips a DestroyIcon or a CloseHandle is a handle lost
// for each window, each poll, each icon. Each owner frees its handle the one
// way Windows asks for it, when it goes out of scope:
//
//   Win::Icon icon(ImageList_GetIcon(list, i, ILD_TRANSPARENT)); // DestroyIcon
//   Win::GdiObject bitmap(made);                                // DeleteObject
//   Win::ScreenDc dc;                                           // GetDC(nullptr) / ReleaseDC
//   Win::Handle process(OpenProcess(...));                      // CloseHandle
//   Win::CoString text; item->GetDisplayName(..., text.out());  // CoTaskMemFree
//   Win::Com<IShellItem> item; SHCreateItem...(IID_PPV_ARGS(item.out())); // Release
//   Win::PropVariant pv; store->GetValue(key, pv.out());        // PropVariantClear
//
// Only for what this process owns: an HICON an app sent (a tray icon, a
// taskbar overlay, WM_GETICON) is the app's and is never destroyed here.
// Header-only; Windows only.

#include <QtGlobal>

#ifdef Q_OS_WIN

#include <utility>

#include <windows.h>

#include <objbase.h>
#include <propidl.h>

namespace Win {

// One owner of one handle of kind T (a pointer type), freed by Free (a functor).
template<typename T, typename Free>
class Unique
{
public:
    Unique() = default;
    explicit Unique(T handle) : m_handle(handle) {}
    ~Unique() { reset(); }
    Unique(const Unique &) = delete;
    Unique &operator=(const Unique &) = delete;
    Unique(Unique &&other) noexcept : m_handle(std::exchange(other.m_handle, nullptr)) {}
    Unique &operator=(Unique &&other) noexcept
    {
        if (this != &other)
            reset(std::exchange(other.m_handle, nullptr));
        return *this;
    }

    T get() const { return m_handle; }
    explicit operator bool() const { return m_handle != nullptr; }
    // For an out-parameter: whatever was held is freed first.
    T *out()
    {
        reset();
        return &m_handle;
    }
    T release() { return std::exchange(m_handle, nullptr); }
    void reset(T handle = nullptr)
    {
        if (m_handle != nullptr)
            Free()(m_handle);
        m_handle = handle;
    }

private:
    T m_handle = nullptr;
};

struct CloseHandleFree { void operator()(HANDLE h) const { CloseHandle(h); } };
struct DestroyIconFree { void operator()(HICON h) const { DestroyIcon(h); } };
struct DeleteObjectFree { void operator()(HGDIOBJ h) const { DeleteObject(h); } };
struct RegCloseKeyFree { void operator()(HKEY h) const { RegCloseKey(h); } };
struct CoTaskMemFreeFree { void operator()(wchar_t *p) const { CoTaskMemFree(p); } };

using Handle = Unique<HANDLE, CloseHandleFree>; // not for INVALID_HANDLE_VALUE (CreateFile, snapshots)
using Icon = Unique<HICON, DestroyIconFree>;
using GdiObject = Unique<HGDIOBJ, DeleteObjectFree>;
using Key = Unique<HKEY, RegCloseKeyFree>;
using CoString = Unique<wchar_t *, CoTaskMemFreeFree>; // GetDisplayName, GetString, SHGetKnownFolderPath

// A handle CreateFile or CreateToolhelp32Snapshot gave: INVALID_HANDLE_VALUE
// when it failed, never null.
class FileHandle
{
public:
    explicit FileHandle(HANDLE h) : m_handle(h) {}
    ~FileHandle()
    {
        if (m_handle != INVALID_HANDLE_VALUE && m_handle)
            CloseHandle(m_handle);
    }
    FileHandle(const FileHandle &) = delete;
    FileHandle &operator=(const FileHandle &) = delete;
    HANDLE get() const { return m_handle; }
    explicit operator bool() const { return m_handle != INVALID_HANDLE_VALUE && m_handle; }

private:
    HANDLE m_handle;
};

// The screen's device context, for as long as this lives.
class ScreenDc
{
public:
    ScreenDc() : m_dc(GetDC(nullptr)) {}
    ~ScreenDc()
    {
        if (m_dc)
            ReleaseDC(nullptr, m_dc);
    }
    ScreenDc(const ScreenDc &) = delete;
    ScreenDc &operator=(const ScreenDc &) = delete;
    HDC get() const { return m_dc; }
    explicit operator bool() const { return m_dc != nullptr; }

private:
    HDC m_dc;
};

// A COM interface pointer, released once.
template<typename T>
class Com
{
public:
    Com() = default;
    explicit Com(T *p) : m_p(p) {} // takes a reference already counted
    ~Com() { reset(); }
    Com(const Com &) = delete;
    Com &operator=(const Com &) = delete;
    Com(Com &&other) noexcept : m_p(std::exchange(other.m_p, nullptr)) {}
    Com &operator=(Com &&other) noexcept
    {
        if (this != &other) {
            reset();
            m_p = std::exchange(other.m_p, nullptr);
        }
        return *this;
    }

    T *get() const { return m_p; }
    T *operator->() const { return m_p; }
    explicit operator bool() const { return m_p != nullptr; }
    // For IID_PPV_ARGS(x.out()) and the like.
    T **out()
    {
        reset();
        return &m_p;
    }
    void reset()
    {
        if (m_p)
            std::exchange(m_p, nullptr)->Release();
    }

private:
    T *m_p = nullptr;
};

// A PROPVARIANT, cleared (its string, its array) when it goes.
class PropVariant
{
public:
    PropVariant() { PropVariantInit(&m_value); }
    ~PropVariant() { PropVariantClear(&m_value); }
    PropVariant(const PropVariant &) = delete;
    PropVariant &operator=(const PropVariant &) = delete;
    const PROPVARIANT &get() const { return m_value; }
    PROPVARIANT *out()
    {
        PropVariantClear(&m_value);
        return &m_value;
    }

private:
    PROPVARIANT m_value;
};

} // namespace Win

#endif // Q_OS_WIN
