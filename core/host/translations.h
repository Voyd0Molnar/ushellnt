// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

class PluginRegistry;
class QJsonValue;
class QTranslator;

// The shell's language (ROADMAP 1.0: en, pl, de, da, ru).
//
// The layout's "language" picks it: a code from languages(), or nothing (or
// "system") for Windows' display language - the first of the user's
// preferred UI languages (QLocale::system().uiLanguages()) the shell has,
// else English. English is the source language and needs no file.
//
// What is loaded for a language, each when it is there:
//   Qt's own   qtbase_<lang>.qm, qtdeclarative_<lang>.qm (Qt's
//              translations folder: bin\translations in the package)
//   the shell  :/i18n/ushellnt_<lang>.qm - the core and the official
//              plugins, from i18n/ushellnt_<lang>.ts, compiled in
//   a plugin   <plugin folder>/i18n/*_<lang>.qm - any plugin, our own or
//              not, can carry its translations with it
//
// A manifest's texts ({"en": …, "pl": …}) follow the same language
// (text()). A change applies at once: the host calls apply() again and the
// QML engine retranslates its qsTr() bindings.
//
// For QML the singleton `Language`:
//   Language.current     "pl" - the language in effect
//   Language.setting     "" (Windows' language) or the code chosen
//   Language.languages() [{ code, name (in that language), english }]
//   Language.windowsLanguage()  the code "as Windows" means
//   Language.set(code)   one undo step in the layout; "" or "system" for
//                        Windows' language. Returns "" or why not:
//                        "readonly", "locked", "unknown"
class Translations : public QObject
{
    Q_OBJECT
    QML_NAMED_ELEMENT(Language)
    QML_SINGLETON
    Q_PROPERTY(QString current READ current NOTIFY changed)
    Q_PROPERTY(QString setting READ setting NOTIFY changed)

public:
    explicit Translations(QObject *parent = nullptr);
    ~Translations() override;

    // The codes the shell is translated to, English first.
    static QStringList available();
    // The language a setting means: the code itself when the shell has it,
    // else Windows' display language (or `uiLanguages` given, for tests).
    static QString resolve(const QString &setting, const QStringList &uiLanguages = {});
    // Installs the translators for `setting` (see above), with the
    // registry's plugins' own files; replaces what an earlier call
    // installed. Returns the language now in effect.
    static QString apply(const QString &setting, const PluginRegistry *registry = nullptr);
    // The language in effect: the last apply()'s, or before any, the
    // default locale's language.
    static QString language();
    // A manifest's text: a string, or {"en": …, "pl": …} - the language in
    // effect, else English, else the first there is.
    static QString text(const QJsonValue &value);

    QString current() const { return language(); }
    QString setting() const;
    Q_INVOKABLE QVariantList languages() const;
    // What "as Windows" means here: resolve("").
    Q_INVOKABLE QString windowsLanguage() const { return resolve(QString()); }
    Q_INVOKABLE QString set(const QString &code);

signals:
    void changed();

private:
    static void notifyAll();
};
