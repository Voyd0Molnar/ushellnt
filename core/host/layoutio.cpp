// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "layoutio.h"

#include "host.h"
#include "kiosk.h"
#include "layouteditor.h"
#include "shellstate.h"
#include "presets.h"
#include "redact.h"
#include "trial.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>

Q_LOGGING_CATEGORY(lcLayoutIO, "ushellnt.layoutio")

namespace LayoutIO {

namespace {

QString configDir(const QString &sub)
{
    return QDir(ShellState::configDir()).absoluteFilePath(sub);
}

bool fail(QString *error, const QString &why)
{
    if (error)
        *error = why;
    return false;
}

QByteArray readFile(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

bool writeFile(const QString &path, const QByteArray &data)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(data) == data.size() && f.commit();
}

// A colour scheme's or preset's name that can be a file's in our folder:
// no separator, never going up, nothing a file system refuses. A bundle's
// names come from somewhere else ("../../plugins/x/plugin" would write
// outside the folder).
bool safeName(const QString &name)
{
    static const QRegularExpression ok(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9 _.-]{0,63}$"));
    return ok.match(name).hasMatch() && !name.contains(QLatin1String("..")) && !name.endsWith(QLatin1Char('.'))
           && !name.endsWith(QLatin1Char(' '));
}

// What a bundle may bring with it: a layout uses a handful.
constexpr int kMaxBundledColors = 8;
constexpr int kMaxBundledPresets = 32;

// `name` in `dir` with `ext`, or "<name>-2" … when a different file has it.
QString freeName(const QString &dir, const QString &name, const QString &ext, const QByteArray &content)
{
    QString candidate = name;
    for (int n = 2;; ++n) {
        const QString path = QDir(dir).absoluteFilePath(candidate + ext);
        if (!QFile::exists(path) || readFile(path) == content)
            return candidate;
        candidate = QStringLiteral("%1-%2").arg(name).arg(n);
    }
}

} // namespace

bool exportTo(const QString &path, QString *error, QStringList *leftOut)
{
    LayoutEditor *editor = LayoutEditor::instance();
    if (!editor)
        return fail(error, QStringLiteral("no layout"));
    const QJsonObject layout = editor->json();
    // What must not leave this computer, as from a shared preset.
    QStringList out;
    auto clean = [&out](const QJsonObject &o, const QString &where) {
        return Redact::cleaned(o, Redact::Everything, Redact::How::Drop, where, &out);
    };
    QJsonObject bundle{{QStringLiteral("uShellNT"), QStringLiteral("layout")},
                       {QStringLiteral("version"), 1},
                       {QStringLiteral("layout"), clean(layout, QStringLiteral("layout"))}};

    // Its colour scheme, when it is the user's own file (built-in ones and
    // the desktop's KDE schemes are on the other computer too - or not: the
    // KDE ones are taken along as well).
    const QString scheme = layout.value(QStringLiteral("colors")).toString();
    const QString schemePath = Host::colorsPath(scheme);
    if (!schemePath.isEmpty() && !schemePath.startsWith(QLatin1Char(':'))) {
        const QByteArray text = readFile(schemePath);
        QJsonObject colors;
        if (schemePath.endsWith(QLatin1String(".colors"), Qt::CaseInsensitive))
            colors.insert(scheme, QJsonObject{{QStringLiteral("kdeColors"), QString::fromUtf8(text)}});
        else
            colors.insert(scheme, clean(QJsonDocument::fromJson(text).object(), QStringLiteral("colours")));
        bundle.insert(QStringLiteral("colors"), colors);
    }
    // Its own presets (the built-in ones travel with the shell).
    QJsonObject presets;
    const QJsonObject from = layout.value(QStringLiteral("presets")).toObject();
    for (auto it = from.begin(); it != from.end(); ++it) {
        const QString id = it.value().toString();
        if (!safeName(id))
            continue; // not a file of ours (a hand-edited layout)
        const QString own = QDir(configDir(QStringLiteral("presets"))).absoluteFilePath(id + QStringLiteral(".json"));
        if (QFile::exists(own))
            presets.insert(id, clean(QJsonDocument::fromJson(readFile(own)).object(), QStringLiteral("preset ") + id)); // its bars hold settings too
    }
    if (!presets.isEmpty())
        bundle.insert(QStringLiteral("presets"), presets);

    if (!writeFile(path, QJsonDocument(bundle).toJson(QJsonDocument::Indented)))
        return fail(error, QStringLiteral("cannot write %1").arg(QDir::toNativeSeparators(path)));
    out.removeDuplicates();
    qCInfo(lcLayoutIO).noquote() << "layout exported to" << path
                                 << (out.isEmpty() ? QString() : QStringLiteral("- left out: ") + out.join(QStringLiteral("; ")));
    if (leftOut)
        *leftOut = out;
    return true;
}

bool importFrom(const QString &path, bool trial, QString *error, QStringList *leftOut)
{
    LayoutEditor *editor = LayoutEditor::instance();
    if (!editor || editor->savePath().isEmpty())
        return fail(error, QStringLiteral("the layout cannot be changed (safe mode?)"));
    // Whoever calls: a locked layout and kiosk mode are not replaced by a
    // file (the whole layout goes, its lock and kiosk mode with it).
    if (Kiosk::instance() && Kiosk::instance()->active())
        return fail(error, QStringLiteral("the layout cannot be changed in kiosk mode"));
    if (locked())
        return fail(error, QStringLiteral("the layout is locked"));
    // A layout is a few kilobytes; a file from somewhere else that is far
    // bigger is not read (it would be parsed on the bars' thread).
    if (QFileInfo(path).size() > 16 * 1024 * 1024)
        return fail(error, QStringLiteral("%1 is too big for a layout").arg(QDir::toNativeSeparators(path)));
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(readFile(path), &parseError);
    if (!doc.isObject())
        return fail(error, QStringLiteral("%1 is not a layout: %2").arg(QDir::toNativeSeparators(path), parseError.errorString()));
    const QJsonObject root = doc.object();
    const bool isBundle = root.value(QStringLiteral("uShellNT")).toString() == QLatin1String("layout");
    // A file that came from somewhere else runs nothing and points at
    // nothing here: the same list an export leaves out (a script widget's
    // command, a scratchpad's, a launcher's path, a calendar's address, a
    // key) is left out on the way in - the bars would run a command at
    // once, on trial or not. Kiosk mode never comes from a file (only from
    // `msg kiosk on` with a code the user chose, or the administrator).
    QStringList out;
    auto clean = [&out](const QJsonObject &o, const QString &where) {
        return Redact::cleaned(o, Redact::Everything, Redact::How::Drop, where, &out);
    };
    QJsonObject layout = clean(isBundle ? root.value(QStringLiteral("layout")).toObject() : root, QStringLiteral("layout"));
    if (layout.contains(QStringLiteral("kiosk"))) {
        layout.remove(QStringLiteral("kiosk"));
        out << QStringLiteral("layout: kiosk (kiosk mode is turned on here, not by a file)");
    }
    if (!layout.value(QStringLiteral("surfaces")).isArray() || layout.value(QStringLiteral("surfaces")).toArray().isEmpty())
        return fail(error, QStringLiteral("%1 has no bars (\"surfaces\")").arg(QDir::toNativeSeparators(path)));

    // What came with it: colour schemes and presets, under free names.
    if (isBundle) {
        const QJsonObject colors = root.value(QStringLiteral("colors")).toObject();
        const QJsonObject presets = root.value(QStringLiteral("presets")).toObject();
        if (colors.size() > kMaxBundledColors || presets.size() > kMaxBundledPresets)
            return fail(error, QStringLiteral("%1 brings more colour schemes or presets than a layout uses")
                                   .arg(QDir::toNativeSeparators(path)));
        for (auto it = colors.begin(); it != colors.end(); ++it) {
            if (!safeName(it.key()) || !it.value().isObject()) {
                out << QStringLiteral("colours: \"%1\" (not a scheme's name)").arg(it.key().left(64));
                continue;
            }
            const QJsonObject o = it.value().toObject();
            const bool kde = o.contains(QStringLiteral("kdeColors"));
            const QByteArray content = kde ? o.value(QStringLiteral("kdeColors")).toString().toUtf8()
                                           : QJsonDocument(clean(o, QStringLiteral("colours"))).toJson(QJsonDocument::Indented);
            const QString ext = kde ? QStringLiteral(".colors") : QStringLiteral(".json");
            const QString name = addColors(it.key(), content, ext);
            if (!name.isEmpty() && layout.value(QStringLiteral("colors")).toString() == it.key())
                layout.insert(QStringLiteral("colors"), name);
        }
        QJsonObject from = layout.value(QStringLiteral("presets")).toObject();
        for (auto it = presets.begin(); it != presets.end(); ++it) {
            if (!safeName(it.key()) || !it.value().isObject()) {
                out << QStringLiteral("presets: \"%1\" (not a preset's name)").arg(it.key().left(64));
                continue;
            }
            // Its bars hold settings too: cleaned as the layout is.
            const QByteArray content = QJsonDocument(clean(it.value().toObject(), QStringLiteral("preset ") + it.key()))
                                           .toJson(QJsonDocument::Indented);
            const QString id = freeName(configDir(QStringLiteral("presets")), it.key(), QStringLiteral(".json"), content);
            writeFile(QDir(configDir(QStringLiteral("presets"))).absoluteFilePath(id + QStringLiteral(".json")), content);
            for (auto f = from.begin(); f != from.end(); ++f)
                if (f.value().toString() == it.key())
                    *f = id;
        }
        if (!from.isEmpty())
            layout.insert(QStringLiteral("presets"), from);
    }

    // The whole layout, as one step: every key it has, and every key the
    // current one has that it does not, removed.
    const QJsonObject current = editor->json();
    QJsonObject values = layout;
    for (auto it = current.begin(); it != current.end(); ++it)
        if (!layout.contains(it.key()) && it.key() != QLatin1String("kiosk")) // never turned off by a file either
            values.insert(it.key(), QJsonValue(QJsonValue::Null));
    if (!apply(values, QCoreApplication::translate("LayoutIO", "Layout from %1").arg(QFileInfo(path).fileName()), trial, error))
        return false;
    out.removeDuplicates();
    qCInfo(lcLayoutIO).noquote() << "layout imported from" << path
                                 << (out.isEmpty() ? QString() : QStringLiteral("- left out: ") + out.join(QStringLiteral("; ")));
    if (leftOut)
        *leftOut = out;
    return true;
}

bool apply(const QJsonObject &values, const QString &description, bool trial, QString *error)
{
    LayoutEditor *editor = LayoutEditor::instance();
    if (!editor || editor->savePath().isEmpty())
        return fail(error, QStringLiteral("the layout cannot be changed (safe mode?)"));
    const QJsonObject before = Presets::currentValues(values, editor->json());
    if (!editor->setValues(values))
        return true; // nothing changed
    if (trial && Trial::instance()) {
        const QJsonObject applied = Presets::currentValues(values, editor->json());
        Trial::instance()->start(description, [before, applied] { Presets::putBack(before, applied); });
    }
    return true;
}

QString addColors(const QString &name, const QByteArray &content, const QString &ext)
{
    const QString dir = configDir(QStringLiteral("colors"));
    const QString free = freeName(dir, name, ext, content);
    return writeFile(QDir(dir).absoluteFilePath(free + ext), content) ? free : QString();
}

bool locked()
{
    LayoutEditor *editor = LayoutEditor::instance();
    return editor && editor->json().value(QStringLiteral("locked")).toBool();
}

bool setLocked(bool on)
{
    LayoutEditor *editor = LayoutEditor::instance();
    if (!editor || editor->savePath().isEmpty())
        return false;
    if (on == locked())
        return true;
    if (!on && Kiosk::instance() && Kiosk::instance()->active())
        return false; // only leaving kiosk mode (with its code) unlocks it
    if (editor->forced().contains(QStringLiteral("locked")))
        return false; // the administrator's
    return editor->setValues(QJsonObject{{QStringLiteral("locked"), on ? QJsonValue(true) : QJsonValue(QJsonValue::Null)}});
}

} // namespace LayoutIO
