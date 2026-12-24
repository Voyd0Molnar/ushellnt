// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "redact.h"

#include <QDir>
#include <QJsonArray>
#include <QRegularExpression>
#include <QSet>

namespace Redact {

namespace {

bool isSecretKey(const QString &key)
{
    static const QRegularExpression secret(QStringLiteral("key|token|secret|password|passwd|apikey|auth"),
                                           QRegularExpression::CaseInsensitiveOption);
    return secret.match(key).hasMatch();
}

bool isCommandKey(const QString &key)
{
    static const QSet<QString> keys{QStringLiteral("command"), QStringLiteral("commands"), QStringLiteral("exec"),
                                    QStringLiteral("program"), QStringLiteral("script"), QStringLiteral("args"),
                                    QStringLiteral("arguments"), QStringLiteral("run")};
    return keys.contains(key.toLower());
}

bool isAddress(const QString &s)
{
    static const QRegularExpression address(QStringLiteral("[a-z][a-z0-9+.-]*://|^(webcal|file|mailto|smb):"),
                                            QRegularExpression::CaseInsensitiveOption);
    // An account: someone's e-mail address, anywhere in the text.
    static const QRegularExpression mail(QStringLiteral("[A-Za-z0-9._%+-]+@[A-Za-z0-9-]+(\\.[A-Za-z0-9-]+)*\\.[A-Za-z]{2,}"));
    return address.match(s).hasMatch() || mail.match(s).hasMatch();
}

// The home folder anywhere in the text ("Reports in C:\Users\<name>"): it
// names the user. Not a home that is a drive or the root (a service
// account's), which every path would contain.
bool hasHome(const QString &s)
{
    static const QString home = QDir::cleanPath(QDir::homePath());
    if (home.size() < 4)
        return false;
    return s.contains(home, Qt::CaseInsensitive) || s.contains(QDir::toNativeSeparators(home), Qt::CaseInsensitive);
}

// What names this computer's own things (Identifiers).
QString identifier(const QString &key)
{
    if (key.compare(QLatin1String("serial"), Qt::CaseInsensitive) == 0)
        return QStringLiteral("a serial number");
    if (key.compare(QLatin1String("network"), Qt::CaseInsensitive) == 0)
        return QStringLiteral("a network's name");
    return QString();
}

// A path on this computer: absolute, under a home or variable, or going up.
// A drive alone ("C:\") is a drive, and "\\.\DISPLAY2" a display device
// (a bar kept to its monitor names it): neither is a path.
bool isPath(const QString &s)
{
    static const QRegularExpression device(QStringLiteral(R"(^\\\\\.\\DISPLAY\d+$)"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression path(QStringLiteral(R"(^(/|\\\\|~[/\\]|[A-Za-z]:[/\\].)|\.\.[/\\]|%[A-Za-z_][A-Za-z0-9_]*%|\$\{?HOME)"));
    return !device.match(s).hasMatch() && (path.match(s).hasMatch() || hasHome(s));
}

QJsonValue cleanValue(const QString &key, const QJsonValue &value, int what, How how, const QString &where,
                      QStringList *leftOut);

QJsonObject cleanObject(const QJsonObject &object, int what, How how, QString where, QStringList *leftOut)
{
    if (object.value(QStringLiteral("plugin")).isString())
        where = object.value(QStringLiteral("plugin")).toString();
    QJsonObject out;
    for (auto it = object.begin(); it != object.end(); ++it) {
        const QString why = whyNot(it.key(), it.value(), what);
        if (!why.isEmpty()) {
            if (leftOut)
                leftOut->append(QStringLiteral("%1: %2 (%3)").arg(where, it.key(), why));
            if (how == How::Mark)
                out.insert(it.key(), QStringLiteral("<removed>"));
            // A profile's network condition stays, with no name in it: a
            // rule without it would hold on every network.
            else if ((what & Identifiers) && it.key().compare(QLatin1String("network"), Qt::CaseInsensitive) == 0)
                out.insert(it.key(), QJsonArray());
            continue;
        }
        out.insert(it.key(), cleanValue(it.key(), it.value(), what, how, where, leftOut));
    }
    return out;
}

QJsonValue cleanValue(const QString &key, const QJsonValue &value, int what, How how, const QString &where,
                      QStringList *leftOut)
{
    if (value.isObject())
        return cleanObject(value.toObject(), what, how, where, leftOut);
    if (value.isArray()) {
        QJsonArray out;
        for (const QJsonValue &v : value.toArray()) {
            const QString why = whyNot(QString(), v, what);
            if (!why.isEmpty()) {
                if (leftOut)
                    leftOut->append(QStringLiteral("%1: one of %2 (%3)").arg(where, key, why));
                if (how == How::Mark)
                    out.append(QStringLiteral("<removed>"));
                continue;
            }
            out.append(cleanValue(key, v, what, how, where, leftOut));
        }
        return out;
    }
    return value;
}

} // namespace

QString whyNot(const QString &key, const QJsonValue &value, int what)
{
    if ((what & Secrets) && !key.isEmpty() && isSecretKey(key) && !value.isBool() && !value.isNull())
        return QStringLiteral("a secret");
    // A code's hash (kiosk mode's "code": a salted PBKDF2 now, a bare
    // SHA-256 hex in older layouts - a short code is found from the old one
    // by trying them all, and even the slow one is not for sharing).
    if ((what & Secrets) && key.compare(QLatin1String("code"), Qt::CaseInsensitive) == 0 && value.isString()) {
        static const QRegularExpression hex(QStringLiteral("^[0-9a-fA-F]{32,}$"));
        const QString s = value.toString();
        if (hex.match(s).hasMatch() || s.startsWith(QLatin1String("pbkdf2-")))
            return QStringLiteral("a secret");
    }
    if ((what & Commands) && !key.isEmpty() && isCommandKey(key))
        return QStringLiteral("a command");
    if ((what & Identifiers) && !key.isEmpty()) {
        const QString why = identifier(key);
        // Nothing to hide in an empty one (a network condition already
        // cleaned, a cheap monitor's missing serial).
        const bool empty = value.isNull() || value.isBool() || (value.isString() && value.toString().trimmed().isEmpty())
                           || (value.isArray() && value.toArray().isEmpty());
        if (!why.isEmpty() && !empty)
            return why;
    }
    if (value.isString()) {
        const QString s = value.toString();
        if ((what & Addresses) && isAddress(s))
            return QStringLiteral("an address");
        if ((what & Paths) && isPath(s))
            return QStringLiteral("a path on this computer");
    }
    return QString();
}

QJsonObject cleaned(const QJsonObject &object, int what, How how, const QString &where, QStringList *leftOut)
{
    return cleanObject(object, what, how, where, leftOut);
}

} // namespace Redact
