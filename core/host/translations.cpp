// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "translations.h"

#include "caller.h"

#include "layouteditor.h"
#include "layoutio.h"
#include "pluginregistry.h"

#include <QCoreApplication>
#include <QDir>
#include <QJsonObject>
#include <QJsonValue>
#include <QLibraryInfo>
#include <QLocale>
#include <QLoggingCategory>
#include <QTranslator>

Q_LOGGING_CATEGORY(lcLanguage, "ushellnt.language")

namespace {

const QString kKey = QStringLiteral("language");

// What apply() installed, removed again by the next call.
QList<QTranslator *> g_installed;
QString g_language; // empty until apply()
QList<QPointer<Translations>> g_instances;

// "pl-PL", "pl_PL", "pl" -> "pl".
QString languageOf(const QString &name)
{
    return name.section(QLatin1Char('-'), 0, 0).section(QLatin1Char('_'), 0, 0).toLower();
}

bool load(const QString &file, const QString &dir, const char *what)
{
    auto *t = new QTranslator;
    if (!t->load(file, dir)) {
        delete t;
        return false;
    }
    QCoreApplication::installTranslator(t);
    g_installed << t;
    qCDebug(lcLanguage).noquote() << what << QDir(dir).filePath(file);
    return true;
}

} // namespace

Translations::Translations(QObject *parent)
    : QObject(parent)
{
    g_instances << this;
    // The layout's "language" may change without a new language (the same
    // code chosen again): `setting` follows the layout itself.
    if (LayoutEditor *editor = LayoutEditor::instance())
        connect(editor, &LayoutEditor::changed, this, &Translations::changed);
}

Translations::~Translations()
{
    g_instances.removeAll(this);
}

QStringList Translations::available()
{
    return {QStringLiteral("en"), QStringLiteral("pl"), QStringLiteral("de"), QStringLiteral("da"), QStringLiteral("ru")};
}

QString Translations::resolve(const QString &setting, const QStringList &uiLanguages)
{
    const QStringList codes = available();
    const QString chosen = languageOf(setting);
    if (codes.contains(chosen))
        return chosen;
    // Windows' display language: the user's preferred UI languages in
    // order (not the formats' locale, which may be another). The tests put
    // USHELLNT_LANGUAGE in its place (English on a machine in any language).
    QStringList preferred = uiLanguages;
    if (preferred.isEmpty()) {
        const QString forced = qEnvironmentVariable("USHELLNT_LANGUAGE");
        preferred = forced.isEmpty() ? QLocale::system().uiLanguages() : QStringList{forced};
    }
    for (const QString &name : preferred) {
        const QString code = languageOf(name);
        if (codes.contains(code))
            return code;
    }
    return QStringLiteral("en");
}

QString Translations::apply(const QString &setting, const PluginRegistry *registry)
{
    const QString lang = resolve(setting);
    for (QTranslator *t : std::as_const(g_installed)) {
        QCoreApplication::removeTranslator(t);
        delete t;
    }
    g_installed.clear();

    if (lang != QLatin1String("en")) {
        // Qt's own (dialogs, the controls' texts): Qt's translations folder.
        const QString qtDir = QLibraryInfo::path(QLibraryInfo::TranslationsPath);
        load(QStringLiteral("qtbase_") + lang, qtDir, "Qt:");
        load(QStringLiteral("qtdeclarative_") + lang, qtDir, "Qt Quick:");
    }
    // The shell's own, compiled in; English too (the plural forms of
    // "%n widget(s)").
    if (!load(QStringLiteral("ushellnt_") + lang, QStringLiteral(":/i18n"), "shell:") && lang != QLatin1String("en"))
        qCInfo(lcLanguage).noquote() << "no translation of the shell to" << lang << "- in English";
    // Each plugin's own: <folder>/i18n/*_<lang>.qm.
    if (registry) {
        for (const Manifest &m : registry->plugins()) {
            const QDir dir(QDir(m.folder).filePath(QStringLiteral("i18n")));
            if (!dir.exists())
                continue;
            for (const QString &file : dir.entryList({QStringLiteral("*_") + lang + QStringLiteral(".qm")}, QDir::Files))
                load(file, dir.path(), "plugin:");
        }
    }

    const bool changedLanguage = lang != g_language;
    g_language = lang;
    Manifest::setLanguage(lang);
    if (changedLanguage)
        qCInfo(lcLanguage).noquote() << "language" << lang
                                     << (languageOf(setting) == lang ? "(chosen)" : "(Windows' display language)");
    notifyAll();
    return lang;
}

QString Translations::language()
{
    if (!g_language.isEmpty())
        return g_language;
    return languageOf(QLocale().name());
}

QString Translations::text(const QJsonValue &value)
{
    if (value.isString())
        return value.toString();
    const QJsonObject texts = value.toObject();
    if (texts.isEmpty())
        return QString();
    const QString lang = language();
    if (texts.contains(lang))
        return texts.value(lang).toString();
    return texts.value(QStringLiteral("en")).toString(texts.begin().value().toString());
}

QString Translations::setting() const
{
    const LayoutEditor *editor = LayoutEditor::instance();
    const QString value = editor ? editor->json().value(kKey).toString() : QString();
    return value == QLatin1String("system") ? QString() : value;
}

QVariantList Translations::languages() const
{
    // Each in its own words (QLocale's native names say "American English"
    // and "polski"), as a language list shows them; available()'s order.
    static const char *const names[][3] = {
        {"en", "English", "English"},
        {"pl", "Polski", "Polish"},
        {"de", "Deutsch", "German"},
        {"da", "Dansk", "Danish"},
        {"ru", "Русский", "Russian"},
    };
    QVariantList list;
    for (const auto &n : names)
        list.append(QVariantMap{{QStringLiteral("code"), QString::fromLatin1(n[0])},
                                {QStringLiteral("name"), QString::fromUtf8(n[1])},
                                {QStringLiteral("english"), QString::fromLatin1(n[2])}});
    return list;
}

QString Translations::set(const QString &code)
{
    USHELLNT_INTERNAL_ONLY(QStringLiteral("not for plugins"));
    LayoutEditor *editor = LayoutEditor::instance();
    if (!editor || editor->savePath().isEmpty())
        return QStringLiteral("readonly");
    if (LayoutIO::locked() || editor->forced().contains(kKey))
        return QStringLiteral("locked");
    const QString lang = languageOf(code);
    const bool system = lang.isEmpty() || lang == QLatin1String("system");
    if (!system && !available().contains(lang))
        return QStringLiteral("unknown");
    if (setting() == (system ? QString() : lang))
        return QString(); // so already
    editor->setValue(kKey, system ? QJsonValue() : QJsonValue(lang));
    return QString();
}

void Translations::notifyAll()
{
    for (const QPointer<Translations> &t : std::as_const(g_instances))
        if (t)
            emit t->changed();
}
