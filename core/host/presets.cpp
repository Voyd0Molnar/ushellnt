// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "presets.h"

#include "layouteditor.h"
#include "shellstate.h"
#include "shortcuts.h"
#include "trial.h"
#include "statefile.h"
#include "translations.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QDate>
#include <QDebug>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QUrl>

#include <algorithm>
#include <utility>

namespace Presets {

namespace {

const QString kBuiltIn = QStringLiteral(":/qt/qml/UShellNT/presets");

QString userDir()
{
    return QDir(ShellState::configDir()).absoluteFilePath(QStringLiteral("presets"));
}

// No preset is bigger than this (the biggest built-in one is a few KiB):
// a bigger file in the folder is no preset and is not read whole.
constexpr qint64 kPresetMax = 1024 * 1024;
// The user's presets listed at most: a folder of thousands (a script gone
// wrong, a synced folder) does not stall the panel at every opening.
constexpr int kUserPresetsMax = 500;

QJsonObject readFile(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly) || f.size() > kPresetMax)
        return QJsonObject();
    return QJsonDocument::fromJson(f.readAll()).object();
}

// Widget ids are the layout's own bookkeeping (filled in on load): left out
// when a preset's bars are compared with the layout's.
QJsonValue withoutIds(const QJsonValue &value)
{
    if (value.isArray()) {
        QJsonArray out;
        for (const QJsonValue &v : value.toArray())
            out.append(withoutIds(v));
        return out;
    }
    if (value.isObject()) {
        QJsonObject out;
        const QJsonObject o = value.toObject();
        for (auto it = o.begin(); it != o.end(); ++it)
            if (it.key() != QLatin1String("id"))
                out.insert(it.key(), withoutIds(it.value()));
        return out;
    }
    return value;
}

// A shared preset's picture next to it (PresetShare), as a URL; or "".
QString picture(const QString &dir, const QString &id)
{
    const QString file = QDir(dir).absoluteFilePath(id + QStringLiteral(".png"));
    return !dir.startsWith(QLatin1Char(':')) && QFile::exists(file) ? QUrl::fromLocalFile(file).toString() : QString();
}

} // namespace

QString nameOf(const QJsonObject &preset, const QString &id)
{
    const QString name = Translations::text(preset.value(QStringLiteral("name")));
    return name.isEmpty() ? id : name;
}

QStringList parts()
{
    return {QStringLiteral("bars"), QStringLiteral("look"), QStringLiteral("shortcuts")};
}

namespace {

// The older top-level keys of the rebindable shortcuts ("paletteKey" ...).
QStringList legacyShortcutKeys()
{
    QStringList out;
    for (const Shortcuts::Entry &e : Shortcuts::table())
        if (e.rebindable && e.legacyKey)
            out << QLatin1String(e.legacyKey);
    return out;
}

// The administrator's policy sets the keys: a preset leaves them alone.
bool shortcutsForced()
{
    const LayoutEditor *editor = LayoutEditor::instance();
    if (!editor)
        return false;
    const QJsonObject forced = editor->forced();
    for (const QString &key : keysOf(QStringLiteral("shortcuts")))
        if (forced.contains(key))
            return true;
    return false;
}

} // namespace

QJsonObject ownShortcuts(const QJsonObject &layout)
{
    QJsonObject out = layout.value(QStringLiteral("shortcuts")).toObject();
    for (const Shortcuts::Entry &e : Shortcuts::table()) {
        const QString id = QLatin1String(e.id);
        if (!e.rebindable || !e.legacyKey || out.contains(id))
            continue;
        const QJsonValue legacy = layout.value(QLatin1String(e.legacyKey));
        if (legacy.isString())
            out.insert(id, legacy.toString().trimmed().isEmpty() ? QString() : Shortcuts::normalise(legacy.toString()));
    }
    return out;
}

QJsonObject checkShortcuts(const QJsonObject &wanted, const QJsonObject &layout, QStringList *refused)
{
    // The layout as it would be: these keys, no older top-level ones.
    QJsonObject after = layout;
    after.insert(QStringLiteral("shortcuts"), wanted);
    for (const QString &key : legacyShortcutKeys())
        after.remove(key);
    // Every system-wide key in use but the one asked about, by what it is
    // (as Host::keysInUse has them).
    auto inUse = [&after](const QString &except) {
        QHash<QString, QString> out;
        for (const Shortcuts::Entry &e : Shortcuts::table()) {
            if (e.scope != Shortcuts::Scope::Global || except == QLatin1String(e.id))
                continue;
            const QString keys = e.rebindable ? Shortcuts::effective(after, QLatin1String(e.id))
                                              : Shortcuts::normalise(QString::fromUtf8(e.keys));
            if (!keys.isEmpty())
                out.insert(keys, QString::fromUtf8(e.what));
        }
        for (const QJsonValue &v : after.value(QStringLiteral("scratchpads")).toArray()) {
            const QJsonObject o = v.toObject();
            const QString keys = Shortcuts::normalise(o.value(QStringLiteral("key")).toString());
            if (!keys.isEmpty())
                out.insert(keys, QStringLiteral("scratchpad %1").arg(o.value(QStringLiteral("name")).toString()));
        }
        return out;
    };
    QJsonObject out;
    for (auto it = wanted.begin(); it != wanted.end(); ++it) {
        const QString keys = it.value().isString() ? it.value().toString() : QStringLiteral("?");
        QString detail;
        const QString why = it.value().isString() ? Shortcuts::refuse(it.key(), keys, inUse(it.key()), &detail)
                                                  : QStringLiteral("notAKey");
        if (why.isEmpty()) {
            out.insert(it.key(), keys.trimmed().isEmpty() ? QString() : Shortcuts::normalise(keys));
        } else if (refused) {
            *refused << QStringLiteral("%1 %2: %3%4").arg(it.key(), keys.isEmpty() ? QStringLiteral("\"\"") : keys, why,
                                                         detail.isEmpty() ? QString() : QStringLiteral(" (%1)").arg(detail));
        }
    }
    return out;
}

QStringList keysOf(const QString &part)
{
    if (part == QLatin1String("bars"))
        return {QStringLiteral("surfaces"), QStringLiteral("replaceTaskbar")};
    if (part == QLatin1String("look"))
        return {QStringLiteral("theme"), QStringLiteral("colors"), QStringLiteral("accent"), QStringLiteral("glassColour"),
                QStringLiteral("glassTint"), QStringLiteral("fonts")};
    if (part == QLatin1String("shortcuts"))
        return QStringList{QStringLiteral("shortcuts")} + legacyShortcutKeys();
    return {};
}

QString partOf(const QString &key)
{
    for (const QString &part : parts())
        if (keysOf(part).contains(key))
            return part;
    return QString();
}

QJsonObject find(const QString &id)
{
    if (id.isEmpty() || id.contains(QLatin1Char('/')) || id.contains(QLatin1Char('\\')))
        return QJsonObject();
    const QString user = QDir(userDir()).absoluteFilePath(id + QStringLiteral(".json"));
    if (QFile::exists(user))
        return readFile(user);
    return readFile(kBuiltIn + QLatin1Char('/') + id + QStringLiteral(".json"));
}

QVariantList list()
{
    QHash<QString, QVariantMap> byId;
    auto add = [&](const QString &dir, bool builtIn) {
        QFileInfoList files = QDir(dir).entryInfoList({QStringLiteral("*.json")}, QDir::Files, QDir::Name);
        if (!builtIn && files.size() > kUserPresetsMax) {
            static bool told = false;
            if (!std::exchange(told, true))
                qWarning().noquote() << "presets:" << files.size() << "files in" << QDir::toNativeSeparators(dir)
                                     << "- only the first" << kUserPresetsMax << "are listed";
            files = files.mid(0, kUserPresetsMax);
        }
        for (const QFileInfo &fi : std::as_const(files)) {
            const QJsonObject p = readFile(fi.absoluteFilePath());
            const QJsonObject partsJson = p.value(QStringLiteral("parts")).toObject();
            if (partsJson.isEmpty())
                continue;
            QStringList has;
            for (const QString &part : Presets::parts())
                if (partsJson.contains(part))
                    has << part;
            byId.insert(fi.completeBaseName(), QVariantMap{
                {QStringLiteral("id"), fi.completeBaseName()},
                {QStringLiteral("name"), Presets::nameOf(p, fi.completeBaseName())},
                {QStringLiteral("description"), Translations::text(p.value(QStringLiteral("description")))},
                {QStringLiteral("parts"), has},
                // How many keys its shortcuts part sets ("3 shortcuts changed").
                {QStringLiteral("shortcutCount"),
                 partsJson.value(QStringLiteral("shortcuts")).toObject().value(QStringLiteral("shortcuts")).toObject().size()},
                {QStringLiteral("builtIn"), builtIn},
                {QStringLiteral("author"), p.value(QStringLiteral("author")).toString()},
                {QStringLiteral("picture"), picture(dir, fi.completeBaseName())}});
        }
    };
    add(kBuiltIn, true);
    add(userDir(), false); // the user's own win
    QVariantList out;
    for (const QVariantMap &m : std::as_const(byId))
        out.append(m);
    std::sort(out.begin(), out.end(), [](const QVariant &a, const QVariant &b) {
        return a.toMap().value(QStringLiteral("name")).toString().localeAwareCompare(b.toMap().value(QStringLiteral("name")).toString()) < 0;
    });
    return out;
}

QJsonObject valuesFor(const QString &id, const QStringList &partsWanted, const QJsonObject &layout, QStringList *notes)
{
    const QJsonObject preset = find(id);
    const QJsonObject presetParts = preset.value(QStringLiteral("parts")).toObject();
    if (presetParts.isEmpty())
        return QJsonObject();
    QStringList wanted = partsWanted;
    if (wanted.isEmpty())
        for (const QString &part : parts())
            if (presetParts.contains(part))
                wanted << part;
    QJsonObject values;
    QJsonObject from = layout.value(QStringLiteral("presets")).toObject();
    for (const QString &part : std::as_const(wanted)) {
        if (!presetParts.contains(part))
            return QJsonObject(); // asked for a part this preset does not have
        const QJsonObject partJson = presetParts.value(part).toObject();
        if (part == QLatin1String("shortcuts")) {
            if (shortcutsForced()) {
                if (notes)
                    *notes << QStringLiteral("policy: the keys are set by the administrator's policy - the preset's keys were left out");
                continue; // and the keys do not say they come from it
            }
            QStringList refused;
            const QJsonObject keys = checkShortcuts(partJson.value(QStringLiteral("shortcuts")).toObject(), layout, &refused);
            if (notes)
                for (const QString &r : std::as_const(refused))
                    *notes << QStringLiteral("key left out: %1").arg(r);
            values.insert(QStringLiteral("shortcuts"), keys.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(keys));
            for (const QString &key : legacyShortcutKeys())
                values.insert(key, QJsonValue(QJsonValue::Null)); // "shortcuts" says them from now on
            from.insert(part, id);
            continue;
        }
        for (const QString &key : keysOf(part))
            values.insert(key, partJson.contains(key) ? partJson.value(key) : QJsonValue(QJsonValue::Null));
        from.insert(part, id);
    }
    values.insert(QStringLiteral("presets"), from);
    return values;
}

QJsonObject currentValues(const QJsonObject &values, const QJsonObject &layout)
{
    QJsonObject before;
    for (auto it = values.begin(); it != values.end(); ++it)
        before.insert(it.key(), layout.contains(it.key()) ? layout.value(it.key()) : QJsonValue(QJsonValue::Null));
    return before;
}

bool putBack(const QJsonObject &before, const QJsonObject &applied)
{
    LayoutEditor *editor = LayoutEditor::instance();
    if (!editor)
        return false;
    const QJsonObject now = currentValues(applied, editor->json());
    QJsonObject back;
    for (auto it = before.begin(); it != before.end(); ++it)
        if (now.value(it.key()) == applied.value(it.key()))
            back.insert(it.key(), it.value());
    return !back.isEmpty() && editor->setValues(back);
}

QJsonValue presetValue(const QJsonObject &layout, const QString &key)
{
    const QString part = partOf(key);
    const QString id = layout.value(QStringLiteral("presets")).toObject().value(part).toString();
    if (part.isEmpty() || id.isEmpty())
        return QJsonValue(QJsonValue::Null);
    return find(id).value(QStringLiteral("parts")).toObject().value(part).toObject().value(key);
}

QVariantList provenance(const QJsonObject &layout)
{
    QVariantList out;
    const QJsonObject from = layout.value(QStringLiteral("presets")).toObject();
    for (const QString &part : parts()) {
        const QString id = from.value(part).toString();
        if (id.isEmpty())
            continue;
        const QJsonObject preset = find(id);
        const QJsonObject partJson = preset.value(QStringLiteral("parts")).toObject().value(part).toObject();
        for (const QString &key : keysOf(part)) {
            const QJsonValue wanted = partJson.value(key);
            const QJsonValue now = layout.value(key);
            // The older top-level keys only while a layout still has one.
            if (part == QLatin1String("shortcuts") && key != QLatin1String("shortcuts") && now.isUndefined())
                continue;
            // Absent on both sides is the same; widget ids do not count.
            const bool changed = withoutIds(wanted.isUndefined() ? QJsonValue() : wanted)
                                 != withoutIds(now.isUndefined() ? QJsonValue() : now);
            out.append(QVariantMap{{QStringLiteral("part"), part},
                                   {QStringLiteral("key"), key},
                                   {QStringLiteral("preset"), id},
                                   {QStringLiteral("presetName"), nameOf(preset, id)},
                                   {QStringLiteral("changed"), changed}});
        }
    }
    return out;
}

bool apply(const QString &id, const QStringList &partsWanted, bool trial, QString *error, QString *note)
{
    LayoutEditor *editor = LayoutEditor::instance();
    auto fail = [error](const QString &why) {
        if (error)
            *error = why;
        return false;
    };
    if (!editor || editor->savePath().isEmpty())
        return fail(QStringLiteral("the layout cannot be changed (safe mode?)"));
    if (editor->json().value(QStringLiteral("locked")).toBool())
        return fail(QStringLiteral("the layout is locked"));
    const QJsonObject preset = find(id);
    if (preset.isEmpty())
        return fail(QStringLiteral("no preset called \"%1\"").arg(id));
    QStringList notes;
    const QJsonObject values = valuesFor(id, partsWanted, editor->json(), &notes);
    if (note)
        *note = notes.join(QStringLiteral("; "));
    if (values.isEmpty())
        return fail(QStringLiteral("preset \"%1\" has no part %2").arg(id, partsWanted.join(QStringLiteral(", "))));
    if (values.size() == 1 && values.contains(QStringLiteral("presets"))) // every part it had was left out
        return fail(notes.isEmpty() ? QStringLiteral("nothing to apply") : notes.join(QStringLiteral("; ")));
    const QJsonObject before = currentValues(values, editor->json());
    if (!editor->setValues(values))
        return true; // already so
    if (trial && Trial::instance()) {
        QStringList partNames;
        for (const QString &p : parts())
            if (values.contains(keysOf(p).first()))
                partNames << p;
        // The keys on trial too: the layout's "shortcuts" go back with the
        // rest (putBack), and syncShortcuts takes the old keys again.
        const QString name = nameOf(preset, id);
        // As written (new bars got their widget ids): Back puts back only
        // the keys that are still so - what the user changed meanwhile stays.
        const QJsonObject applied = currentValues(values, editor->json());
        Trial::instance()->start(QStringLiteral("%1 (%2)").arg(name, partNames.join(QStringLiteral(", "))),
                                 [before, applied] { putBack(before, applied); });
    }
    return true;
}

bool reset(const QString &key)
{
    LayoutEditor *editor = LayoutEditor::instance();
    if (!editor || partOf(key).isEmpty())
        return false;
    return editor->setValues(QJsonObject{{key, presetValue(editor->json(), key)}});
}

QString save(const QString &name, const QStringList &partsWanted, QString *error)
{
    LayoutEditor *editor = LayoutEditor::instance();
    auto fail = [error](const QString &why) {
        if (error)
            *error = why;
        return QString();
    };
    if (!editor || editor->savePath().isEmpty())
        return fail(QStringLiteral("the layout cannot be changed (safe mode?)"));
    if (name.trimmed().isEmpty())
        return fail(QStringLiteral("a preset needs a name"));
    const QJsonObject layout = editor->json();
    // By default the bars and the look, and the keys when the user changed
    // any: a preset with no keys of its own would put everyone's back.
    QStringList wanted = partsWanted;
    if (wanted.isEmpty()) {
        wanted = {QStringLiteral("bars"), QStringLiteral("look")};
        if (!ownShortcuts(layout).isEmpty())
            wanted << QStringLiteral("shortcuts");
    }
    QJsonObject partsJson;
    for (const QString &part : wanted) {
        if (!parts().contains(part))
            return fail(QStringLiteral("no part called \"%1\" (%2)").arg(part, parts().join(QStringLiteral(", "))));
        QJsonObject values;
        if (part == QLatin1String("shortcuts")) {
            const QJsonObject own = ownShortcuts(layout);
            if (!own.isEmpty())
                values.insert(QStringLiteral("shortcuts"), own);
        } else {
            for (const QString &key : keysOf(part))
                if (layout.contains(key))
                    values.insert(key, withoutIds(layout.value(key)));
        }
        partsJson.insert(part, values);
    }
    // An id from the name: lowercase letters, digits and dashes, unique.
    QString base = name.trimmed().toLower();
    base.replace(QRegularExpression(QStringLiteral("[^a-z0-9]+")), QStringLiteral("-"));
    base.remove(QRegularExpression(QStringLiteral("^-+|-+$")));
    if (base.isEmpty())
        base = QStringLiteral("my-preset");
    QString id = base;
    for (int n = 2; !find(id).isEmpty(); ++n)
        id = QStringLiteral("%1-%2").arg(base).arg(n);
    const QJsonObject preset{{QStringLiteral("name"), name.trimmed()},
                             {QStringLiteral("description"), QCoreApplication::translate("Presets", "Saved from the desktop on %1.").arg(QDate::currentDate().toString(Qt::ISODate))},
                             {QStringLiteral("parts"), partsJson}};
    // Whole or not at all (StateFile): a preset cut short by a power cut
    // would be a broken file in the user's list.
    const QString file = QDir(userDir()).absoluteFilePath(id + QStringLiteral(".json"));
    if (!StateFile::saveJson(file, preset))
        return fail(QStringLiteral("cannot write %1").arg(QDir::toNativeSeparators(file)));
    // Those parts now come from it (nothing changed by the user yet).
    QJsonObject from = layout.value(QStringLiteral("presets")).toObject();
    for (const QString &part : wanted)
        from.insert(part, id);
    editor->setValues(QJsonObject{{QStringLiteral("presets"), from}});
    return id;
}

} // namespace Presets

