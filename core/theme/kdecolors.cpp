// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "kdecolors.h"

#include "theme.h"

#include <QColor>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QStandardPaths>

namespace KdeColors {

namespace {

// "[Group]" / "Key=value" lines; KDE's own escapes do not occur in colours.
QHash<QString, QHash<QString, QString>> parseIni(const QByteArray &text)
{
    QHash<QString, QHash<QString, QString>> groups;
    QString group;
    for (QByteArray line : text.split('\n')) {
        line = line.trimmed();
        if (line.isEmpty() || line.startsWith('#') || line.startsWith(';'))
            continue;
        if (line.startsWith('[') && line.endsWith(']')) {
            group = QString::fromUtf8(line.mid(1, line.size() - 2));
            continue;
        }
        const qsizetype eq = line.indexOf('=');
        if (eq <= 0)
            continue;
        groups[group].insert(QString::fromUtf8(line.left(eq)).trimmed(), QString::fromUtf8(line.mid(eq + 1)).trimmed());
    }
    return groups;
}

// "r,g,b" or "r,g,b,a" (0..255), or "#rrggbb".
QColor parseColor(const QString &value)
{
    const QStringList parts = value.split(QLatin1Char(','));
    if (parts.size() == 3 || parts.size() == 4) {
        int c[4] = {0, 0, 0, 255};
        for (int i = 0; i < parts.size(); ++i) {
            bool ok = false;
            c[i] = parts.at(i).trimmed().toInt(&ok);
            if (!ok)
                return QColor();
        }
        return QColor(qBound(0, c[0], 255), qBound(0, c[1], 255), qBound(0, c[2], 255), qBound(0, c[3], 255));
    }
    return QColor::fromString(value);
}

QString hex(const QColor &c)
{
    return c.name(QColor::HexRgb);
}

} // namespace

QJsonObject toScheme(const QByteArray &colorsFile, const QString &fallbackName, QString *error)
{
    const auto groups = parseIni(colorsFile);
    auto color = [&](const char *group, const char *key) {
        return parseColor(groups.value(QString::fromLatin1(group)).value(QString::fromLatin1(key)));
    };
    const QColor windowBg = color("Colors:Window", "BackgroundNormal");
    const QColor windowFg = color("Colors:Window", "ForegroundNormal");
    if (!windowBg.isValid() || !windowFg.isValid()) {
        if (error)
            *error = QStringLiteral("no [Colors:Window] BackgroundNormal / ForegroundNormal: not a Plasma colour scheme");
        return QJsonObject();
    }
    // Missing groups fall back to the window's colours, as Plasma does.
    auto or_ = [](const QColor &c, const QColor &fallback) { return c.isValid() ? c : fallback; };
    const QColor viewBg = or_(color("Colors:View", "BackgroundNormal"), windowBg);
    QColor inactive = or_(color("Colors:Window", "ForegroundInactive"), windowFg);
    const QColor selection = or_(color("Colors:Selection", "BackgroundNormal"),
                                 or_(color("Colors:Window", "DecorationFocus"), QColor(0x3d, 0xae, 0xe9)));
    const QColor negative = or_(color("Colors:Window", "ForegroundNegative"), QColor(0xda, 0x44, 0x53));
    const QColor positive = or_(color("Colors:Window", "ForegroundPositive"), QColor(0x27, 0xae, 0x60));
    const QColor neutral = or_(color("Colors:Window", "ForegroundNeutral"), QColor(0xf6, 0x74, 0x00));
    const bool dark = windowBg.lightnessF() < 0.5;
    // Many schemes dim inactive text below what reads (3:1 on the window):
    // move it towards the normal text until it does, keeping its hue.
    for (int step = 1; step <= 10 && Theme::contrast(inactive, windowBg) < 3.0; ++step) {
        const float k = step / 10.0f;
        inactive = QColor::fromRgbF(inactive.redF() * (1 - k) + windowFg.redF() * k,
                                    inactive.greenF() * (1 - k) + windowFg.greenF() * k,
                                    inactive.blueF() * (1 - k) + windowFg.blueF() * k);
    }

    const QString name = groups.value(QStringLiteral("General")).value(QStringLiteral("Name"),
                         groups.value(QStringLiteral("General")).value(QStringLiteral("ColorScheme"), fallbackName));
    const QJsonObject palette{
        {QStringLiteral("window"), hex(windowBg)},
        {QStringLiteral("view"), hex(viewBg)},
        {QStringLiteral("text"), hex(windowFg)},
        {QStringLiteral("inactive"), hex(inactive)},
        {QStringLiteral("selection"), hex(selection)},
        {QStringLiteral("negative"), hex(negative)},
        {QStringLiteral("positive"), hex(positive)},
        {QStringLiteral("neutral"), hex(neutral)},
    };
    const QJsonObject set{
        {QStringLiteral("surface"), QStringLiteral("$window/85")},
        {QStringLiteral("surfaceBorder"), QStringLiteral("$text/20")},
        {QStringLiteral("highlight"), dark ? QStringLiteral("$text/18") : QStringLiteral("#b3ffffff")},
        {QStringLiteral("text"), QStringLiteral("$text")},
        {QStringLiteral("textSecondary"), QStringLiteral("$inactive")},
        {QStringLiteral("accent"), QStringLiteral("$selection")},
        {QStringLiteral("shadow"), dark ? QStringLiteral("#99000000") : QStringLiteral("#4d000000")},
        {QStringLiteral("error"), QStringLiteral("$negative")},
        {QStringLiteral("success"), QStringLiteral("$positive")},
        {QStringLiteral("warning"), QStringLiteral("$neutral")},
        {QStringLiteral("background"), QStringLiteral("$window")},
        {QStringLiteral("card"), QStringLiteral("$view")},
    };
    return QJsonObject{
        {QStringLiteral("name"), name},
        {QStringLiteral("source"), QStringLiteral("KDE Plasma colour scheme")},
        {QStringLiteral("palette"), palette},
        {dark ? QStringLiteral("dark") : QStringLiteral("light"), set},
    };
}

QJsonObject fromFile(const QString &path, QString *error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error)
            *error = QStringLiteral("cannot read %1").arg(path);
        return QJsonObject();
    }
    return toScheme(file.readAll(), QFileInfo(path).completeBaseName(), error);
}

QStringList searchDirs()
{
    QStringList dirs;
#ifndef Q_OS_WIN
    for (const QString &base : QStandardPaths::standardLocations(QStandardPaths::GenericDataLocation))
        dirs.append(QDir(base).absoluteFilePath(QStringLiteral("color-schemes")));
#endif
    return dirs;
}

} // namespace KdeColors
