// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "sounds.h"

#include "hermetic.h"

#include <QFile>
#include <QLoggingCategory>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <mmsystem.h>
#endif

Q_LOGGING_CATEGORY(lcSounds, "ushellnt.sounds")

namespace {

Sounds *g_instance = nullptr;

struct Event
{
    const char *name;
    const char *alias;
};

// Windows' own event names (HKCU\AppEvents\Schemes\Apps\.Default).
constexpr Event kEvents[] = {
    {"message-new-instant", "Notification.Default"},
    {"complete", "Notification.Default"},
    {"dialog-warning", "SystemExclamation"},
    {"dialog-error", "SystemHand"},
    {"dialog-information", "SystemAsterisk"},
    {"window-question", "SystemExclamation"},
    {"screen-capture", "SystemAsterisk"},
    {"audio-volume-change", ".Default"},
    {"bell", "Notification.Reminder"},
};

} // namespace

Sounds::Sounds(QObject *parent)
    : QObject(parent)
{
    if (!g_instance)
        g_instance = this;
}

Sounds::~Sounds()
{
    if (g_instance == this)
        g_instance = nullptr;
}

Sounds *Sounds::instance()
{
    return g_instance;
}

QString Sounds::aliasFor(const QString &name)
{
    for (const Event &e : kEvents) {
        if (name == QLatin1String(e.name))
            return QString::fromLatin1(e.alias);
    }
    return {};
}

QStringList Sounds::names()
{
    QStringList list;
    for (const Event &e : kEvents)
        list << QString::fromLatin1(e.name);
    return list;
}

bool Sounds::play(const QString &name)
{
    const QString alias = aliasFor(name);
    if (!m_enabled || alias.isEmpty())
        return false;
    // Tests: written down, never heard.
    if (const QString log = Hermetic::file("USHELLNT_SOUND_LOG", QStringLiteral("sounds.log")); !log.isEmpty()) {
        QFile f(log);
        if (!f.open(QIODevice::WriteOnly | QIODevice::Append))
            return false;
        f.write((name + QLatin1Char(' ') + alias + QLatin1Char('\n')).toUtf8());
        return true;
    }
#ifdef Q_OS_WIN
    const bool ok = PlaySoundW(reinterpret_cast<LPCWSTR>(alias.utf16()), nullptr,
                               SND_ALIAS | SND_ASYNC | SND_NODEFAULT | SND_SYSTEM);
    if (!ok)
        qCDebug(lcSounds).noquote() << name << "-" << alias << "has no sound in the scheme";
    return ok;
#else
    return false;
#endif
}
