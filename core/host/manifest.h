// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVariantMap>

// The core API version plugins state in "api" (e.g. "^0.1").
inline constexpr int kApiMajor = 0;
inline constexpr int kApiMinor = 1;
inline constexpr int kApiPatch = 0;

// One plugin.json, read and checked. The full JSON Schema check is done by
// tools/check-manifests.py; the host checks what it relies on, so a broken
// manifest is listed with a reason instead of crashing the shell.
struct Manifest
{
    QString folder;       // absolute path of the plugin folder
    QJsonObject json;     // the whole manifest

    QString id;
    QString kind;         // provider, widget, surface, panel, theme, command, language
    QString version;
    QString api;
    QJsonObject entry;

    // Display name in the UI language, falling back to English.
    QString name(const QString &language = QString()) const;
    // The UI language name() uses ("pl"); Translations::apply sets it. Here
    // rather than a call into Translations, which the console client
    // (ushellnt-msg, Qt Core only) does not have. Empty: the system's.
    static void setLanguage(const QString &code);
    // Absolute file URL of entry.qml, empty if there is none.
    QUrl qmlUrl() const;
    // Absolute path of entry.tokens, empty if there is none.
    QString tokensPath() const;
    // The default value of every setting, by key.
    QVariantMap settingDefaults() const;
    bool runsOn(const QString &platform) const;

    // Reads <folder>/plugin.json. On failure returns false and says why.
    static bool read(const QString &folder, Manifest *out, QString *error);
};

// Does the version range ("^0.1", "^1", "1.2.3", ">=0.1") include version
// major.minor.patch? Caret ranges follow npm: ^0.1 = >=0.1.0 <0.2.0.
bool rangeIncludes(const QString &range, int major, int minor, int patch);

QString currentPlatform();
