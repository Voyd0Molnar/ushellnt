// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "secrets.h"

#include "shellstate.h"
#include "statefile.h"

#include <QDir>
#include <QDebug>
#include <QFile>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>

#include <functional>

#ifdef Q_OS_WIN
#include <windows.h>
#include <wincred.h>
#endif

namespace Secrets {

namespace {

QString target(const QString &pluginId, const QString &name)
{
    return QStringLiteral("uShellNT/%1/%2").arg(pluginId, name);
}

bool valid(const QString &pluginId, const QString &name)
{
    return validName(pluginId) && validName(name);
}

// The file store: the fake of the tests, or the store off Windows.
QString filePath()
{
    const QString fake = qEnvironmentVariable("USHELLNT_SECRETS_FAKE");
    if (!fake.isEmpty())
        return fake;
#ifdef Q_OS_WIN
    return QString();
#else
    return QDir(ShellState::dir()).absoluteFilePath(QStringLiteral("secrets.json"));
#endif
}

// The file's secrets; `ok` false when the file is there but no store
// (broken, cut short): then nothing may be written over it - one new
// secret would replace every other one kept in it.
QJsonObject readFile(const QString &path, bool *ok = nullptr)
{
    if (ok)
        *ok = true;
    QFile f(path);
    if (!f.exists())
        return QJsonObject();
    if (!f.open(QIODevice::ReadOnly) || f.size() > StateFile::kMaxBytes) {
        if (ok)
            *ok = false;
        return QJsonObject();
    }
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    if (!doc.isObject() && ok)
        *ok = false;
    return doc.object();
}

bool writeFile(const QString &path, const QJsonObject &all)
{
    // Whole or not at all, and no moment in which others could read it.
    return StateFile::saveJson(path, all, false, QJsonDocument::Indented, true);
}

// Read, changed and written by the shell and its providers alike: under
// the file's lock, and never over a file that could not be read.
bool changeFile(const QString &path, const std::function<bool(QJsonObject &)> &change)
{
    StateFile::Lock lock(path);
    if (!lock.locked())
        return false;
    bool ok = true;
    QJsonObject all = readFile(path, &ok);
    if (!ok) {
        qWarning().noquote() << "secrets:" << QDir::toNativeSeparators(path)
                             << "cannot be read - nothing written over it (kept as it is)";
        return false;
    }
    if (!change(all))
        return true; // nothing to change
    return writeFile(path, all);
}

QString fileKey(const QString &pluginId, const QString &name)
{
    return pluginId + QLatin1Char('/') + name;
}

#ifdef Q_OS_WIN
std::wstring wide(const QString &s)
{
    return s.toStdWString();
}
#endif

} // namespace

bool validName(const QString &name)
{
    static const QRegularExpression ok(QStringLiteral("^[A-Za-z0-9._-]{1,100}$"));
    return ok.match(name).hasMatch() && name != QLatin1String(".") && name != QLatin1String("..");
}

QString read(const QString &pluginId, const QString &name)
{
    if (!valid(pluginId, name))
        return QString();
    const QString path = filePath();
    if (!path.isEmpty())
        return readFile(path).value(fileKey(pluginId, name)).toString();
#ifdef Q_OS_WIN
    PCREDENTIALW cred = nullptr;
    if (!CredReadW(wide(target(pluginId, name)).c_str(), CRED_TYPE_GENERIC, 0, &cred))
        return QString();
    const QString value = QString::fromUtf8(reinterpret_cast<const char *>(cred->CredentialBlob),
                                            qsizetype(cred->CredentialBlobSize));
    SecureZeroMemory(cred->CredentialBlob, cred->CredentialBlobSize);
    CredFree(cred);
    return value;
#else
    return QString();
#endif
}

bool write(const QString &pluginId, const QString &name, const QString &value)
{
    if (!valid(pluginId, name) || value.isEmpty() || value.size() > kMaxLength)
        return false;
    const QString path = filePath();
    if (!path.isEmpty()) {
        return changeFile(path, [&](QJsonObject &all) {
            all.insert(fileKey(pluginId, name), value);
            return true;
        });
    }
#ifdef Q_OS_WIN
    QByteArray blob = value.toUtf8();
    const std::wstring targetName = wide(target(pluginId, name));
    std::wstring user = L"uShellNT";
    std::wstring comment = wide(QStringLiteral("Kept by uShellNT for the plugin %1").arg(pluginId));
    CREDENTIALW cred{};
    cred.Type = CRED_TYPE_GENERIC;
    cred.TargetName = const_cast<LPWSTR>(targetName.c_str());
    cred.Comment = comment.data();
    cred.CredentialBlobSize = DWORD(blob.size());
    cred.CredentialBlob = reinterpret_cast<LPBYTE>(blob.data());
    cred.Persist = CRED_PERSIST_LOCAL_MACHINE; // this user, this computer: not roaming
    cred.UserName = user.data();
    const bool ok = CredWriteW(&cred, 0);
    SecureZeroMemory(blob.data(), size_t(blob.size()));
    return ok;
#else
    return false;
#endif
}

bool remove(const QString &pluginId, const QString &name)
{
    if (!valid(pluginId, name))
        return false;
    const QString path = filePath();
    if (!path.isEmpty()) {
        return changeFile(path, [&](QJsonObject &all) {
            // QJsonObject::remove returns nothing: ask first.
            const QString key = fileKey(pluginId, name);
            const bool had = all.contains(key);
            all.remove(key);
            return had;
        });
    }
#ifdef Q_OS_WIN
    return CredDeleteW(wide(target(pluginId, name)).c_str(), CRED_TYPE_GENERIC, 0) || GetLastError() == ERROR_NOT_FOUND;
#else
    return true;
#endif
}

QStringList names(const QString &pluginId)
{
    QStringList out;
    if (!validName(pluginId))
        return out;
    const QString path = filePath();
    if (!path.isEmpty()) {
        const QString prefix = pluginId + QLatin1Char('/');
        for (const QString &key : readFile(path).keys())
            if (key.startsWith(prefix))
                out << key.mid(prefix.size());
        return out;
    }
#ifdef Q_OS_WIN
    const QString prefix = target(pluginId, QString());
    DWORD count = 0;
    PCREDENTIALW *creds = nullptr;
    if (CredEnumerateW(wide(prefix + QLatin1Char('*')).c_str(), 0, &count, &creds)) {
        for (DWORD i = 0; i < count; ++i) {
            if (creds[i]->Type != CRED_TYPE_GENERIC)
                continue;
            const QString t = QString::fromWCharArray(creds[i]->TargetName);
            // The filter is a prefix: "uShellNT/a.b/" also matches nothing
            // else, as an id cannot hold '/'.
            if (t.startsWith(prefix) && validName(t.mid(prefix.size())))
                out << t.mid(prefix.size());
        }
        CredFree(creds);
    }
#endif
    out.sort();
    return out;
}

int forget(const QString &pluginId)
{
    int n = 0;
    for (const QString &name : names(pluginId))
        if (remove(pluginId, name))
            ++n;
    return n;
}

QString hint(const QString &value)
{
    if (value.isEmpty())
        return QString();
    const QString dots(4, QChar(0x2022));
    return value.size() < 12 ? dots : dots + value.right(4);
}

QString where()
{
    if (!qEnvironmentVariableIsEmpty("USHELLNT_SECRETS_FAKE"))
        return QStringLiteral("a test file");
#ifdef Q_OS_WIN
    return QStringLiteral("Windows Credential Manager");
#else
    return QStringLiteral("a file only you can read (not encrypted)");
#endif
}

Store::Store(const QJsonObject &manifest)
    : m_id(manifest.value(QStringLiteral("id")).toString())
{
    m_allowed = validName(m_id)
                && manifest.value(QStringLiteral("permissions")).toObject().value(QStringLiteral("secrets")).toBool();
}

QString Store::read(const QString &name) const
{
    return m_allowed ? Secrets::read(m_id, name) : QString();
}

bool Store::write(const QString &name, const QString &value) const
{
    return m_allowed && Secrets::write(m_id, name, value);
}

bool Store::remove(const QString &name) const
{
    return m_allowed && Secrets::remove(m_id, name);
}

} // namespace Secrets
