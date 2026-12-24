// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QVariant>

#include <cstring>

#include <qt_windows.h>

// A registry key opened to be read, and never made. QSettings makes the key
// it is given wherever it may: a shell run as administrator left an empty
// Software\Policies\uShellNT behind just by looking for a policy.
//
//   const RegistryKey key(QStringLiteral("HKEY_CURRENT_USER\\Software\\…"));
//   key.value(QStringLiteral("Name"))   // invalid when it is not there
class RegistryKey
{
public:
    explicit RegistryKey(const QString &path)
    {
        const QString hive = path.section(QLatin1Char('\\'), 0, 0), rest = path.section(QLatin1Char('\\'), 1);
        const HKEY root = hive == QLatin1String("HKEY_LOCAL_MACHINE") ? HKEY_LOCAL_MACHINE
                          : hive == QLatin1String("HKEY_CURRENT_USER") ? HKEY_CURRENT_USER : nullptr;
        if (!root
            || RegOpenKeyExW(root, reinterpret_cast<const wchar_t *>(rest.utf16()), 0, KEY_QUERY_VALUE, &m_key) != ERROR_SUCCESS)
            m_key = nullptr;
    }
    ~RegistryKey()
    {
        if (m_key)
            RegCloseKey(m_key);
    }
    Q_DISABLE_COPY_MOVE(RegistryKey)

    bool exists() const { return m_key; }

    // Text (REG_SZ, REG_EXPAND_SZ as written), a list (REG_MULTI_SZ) or a
    // number (REG_DWORD, REG_QWORD); invalid for anything else.
    QVariant value(const QString &name) const
    {
        const auto *n = reinterpret_cast<const wchar_t *>(name.utf16());
        DWORD type = 0, size = 0;
        if (!m_key || RegQueryValueExW(m_key, n, nullptr, &type, nullptr, &size) != ERROR_SUCCESS)
            return {};
        QByteArray data;
        LSTATUS got = ERROR_MORE_DATA;
        // Grown meanwhile: asked again with the new size.
        for (int i = 0; i < 4 && got == ERROR_MORE_DATA; ++i) {
            data.resize(size);
            got = RegQueryValueExW(m_key, n, nullptr, &type, reinterpret_cast<BYTE *>(data.data()), &size);
        }
        if (got != ERROR_SUCCESS)
            return {};
        if (type == REG_DWORD && size >= sizeof(DWORD)) {
            DWORD v = 0;
            std::memcpy(&v, data.constData(), sizeof v);
            return int(v);
        }
        if (type == REG_QWORD && size >= sizeof(quint64)) {
            quint64 v = 0;
            std::memcpy(&v, data.constData(), sizeof v);
            return qlonglong(v);
        }
        QString text(qsizetype(size / sizeof(wchar_t)), Qt::Uninitialized);
        std::memcpy(text.data(), data.constData(), size_t(text.size()) * sizeof(wchar_t));
        if (type == REG_MULTI_SZ)
            return text.split(QChar(u'\0'), Qt::SkipEmptyParts);
        if (type == REG_SZ || type == REG_EXPAND_SZ) {
            // The closing zero counts in the size, and need not be there.
            const qsizetype end = text.indexOf(QChar(u'\0'));
            return end < 0 ? text : text.left(end);
        }
        return {};
    }

private:
    HKEY m_key = nullptr;
};
