// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "presetshare.h"

#include "host.h"
#include "presets.h"
#include "redact.h"
#include "shellstate.h"
#include "surface.h"
#include "translations.h"

#include <QBuffer>
#include <QDateTime>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLoggingCategory>
#include <QPainter>
#include <QRegularExpression>
#include <QSaveFile>
#include <QScreen>

#include <algorithm>

Q_LOGGING_CATEGORY(lcPresetShare, "ushellnt.presetshare")

namespace PresetShare {

namespace {

const QString kPicturePrefix = QStringLiteral("share-picture-");

QString configDir(const QString &sub)
{
    return QDir(ShellState::configDir()).absoluteFilePath(sub);
}

QByteArray readFile(const QString &path, qint64 max = kMaxFile)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.read(max + 1) : QByteArray();
}

bool writeFile(const QString &path, const QByteArray &data)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(data) == data.size() && f.commit();
}

Result failed(const QString &why)
{
    Result r;
    r.error = why;
    return r;
}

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

// "Night glass" -> "night-glass".
QString idFrom(const QString &name)
{
    QString base = name.trimmed().toLower();
    base.replace(QRegularExpression(QStringLiteral("[^a-z0-9]+")), QStringLiteral("-"));
    base.remove(QRegularExpression(QStringLiteral("^-+|-+$")));
    return base.isEmpty() ? QStringLiteral("shared-preset") : base.left(60);
}

void collectPlugins(const QJsonValue &value, QStringList *out)
{
    if (value.isArray()) {
        for (const QJsonValue &v : value.toArray())
            collectPlugins(v, out);
    } else if (value.isObject()) {
        const QJsonObject o = value.toObject();
        const QString plugin = o.value(QStringLiteral("plugin")).toString();
        if (!plugin.isEmpty() && !out->contains(plugin))
            out->append(plugin);
        for (auto it = o.begin(); it != o.end(); ++it)
            if (it.value().isObject() || it.value().isArray())
                collectPlugins(it.value(), out);
    }
}

// The shape of a preset's parts: only its own parts and keys, each of the
// right type. Empty when it is fine, else why not.
QString checkParts(const QJsonValue &partsValue)
{
    if (!partsValue.isObject() || partsValue.toObject().isEmpty())
        return QStringLiteral("it has no parts");
    const QJsonObject parts = partsValue.toObject();
    for (auto part = parts.begin(); part != parts.end(); ++part) {
        if (!Presets::parts().contains(part.key()))
            return QStringLiteral("it has an unknown part \"%1\"").arg(part.key());
        if (!part.value().isObject())
            return QStringLiteral("its part \"%1\" is not an object").arg(part.key());
        const QJsonObject values = part.value().toObject();
        const QStringList keys = Presets::keysOf(part.key());
        for (auto it = values.begin(); it != values.end(); ++it) {
            const QString &k = it.key();
            const QJsonValue &v = it.value();
            if (!keys.contains(k))
                return QStringLiteral("its part \"%1\" has an unknown key \"%2\"").arg(part.key(), k);
            bool ok = true;
            if (k == QLatin1String("surfaces")) {
                ok = v.isArray();
                for (const QJsonValue &s : v.toArray())
                    ok = ok && s.isObject();
            } else if (k == QLatin1String("replaceTaskbar")) {
                ok = v.isBool();
            } else if (k == QLatin1String("glassTint")) {
                ok = v.isDouble() && v.toDouble() >= 0 && v.toDouble() <= 1;
            } else if (k == QLatin1String("glassColour")) {
                ok = v.isString()
                     && QStringList{QStringLiteral("theme"), QStringLiteral("wallpaper"), QStringLiteral("accent")}
                            .contains(v.toString());
            } else if (k == QLatin1String("shortcuts")) {
                // { "<id>": "<keys>" }: what each one is is checked when it
                // is applied (Presets::checkShortcuts leaves out a bad one).
                ok = v.isObject() && v.toObject().size() <= 100;
                const QJsonObject keys = v.toObject();
                for (auto key = keys.begin(); key != keys.end(); ++key)
                    ok = ok && key.key().size() <= 64 && key.value().isString() && key.value().toString().size() <= 64;
            } else if (k == QLatin1String("fonts")) {
                ok = v.isObject();
                const QJsonObject fonts = v.toObject();
                for (auto f = fonts.begin(); f != fonts.end(); ++f)
                    ok = ok && f.value().isString() && f.value().toString().size() <= 200;
            } else {
                ok = v.isString() && v.toString().size() <= 200;
            }
            if (!ok)
                return QStringLiteral("its \"%1\" is not what a preset holds there").arg(k);
        }
    }
    return QString();
}

bool safeSchemeName(const QString &name)
{
    static const QRegularExpression ok(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9 _.-]{0,63}$"));
    return ok.match(name).hasMatch() && !name.contains(QLatin1String(".."));
}

} // namespace

QJsonObject cleaned(const QJsonObject &parts, QStringList *leftOut)
{
    // What must not travel: Redact's list, the same as a layout's export.
    return Redact::cleaned(parts, Redact::Everything, Redact::How::Drop, QStringLiteral("preset"), leftOut);
}

QStringList pluginsOf(const QJsonObject &parts)
{
    QStringList out;
    collectPlugins(parts.value(QStringLiteral("bars")).toObject().value(QStringLiteral("surfaces")), &out);
    const QString theme = parts.value(QStringLiteral("look")).toObject().value(QStringLiteral("theme")).toString();
    if (!theme.isEmpty() && !out.contains(theme))
        out.append(theme);
    return out;
}

QString pictureOf(const QString &id)
{
    if (id.isEmpty() || id.contains(QLatin1Char('/')) || id.contains(QLatin1Char('\\')))
        return QString();
    const QString file = QDir(configDir(QStringLiteral("presets"))).absoluteFilePath(id + QStringLiteral(".png"));
    return QFile::exists(file) ? file : QString();
}

QImage grabBars()
{
    QScreen *primary = QGuiApplication::primaryScreen();
    QList<Surface *> bars;
    for (QWindow *w : QGuiApplication::topLevelWindows())
        if (auto *s = qobject_cast<Surface *>(w); s && s->isVisible())
            bars.append(s);
    QList<Surface *> onMain;
    for (Surface *s : std::as_const(bars))
        if (s->screen() == primary)
            onMain.append(s);
    if (!onMain.isEmpty())
        bars = onMain;
    std::sort(bars.begin(), bars.end(), [](Surface *a, Surface *b) { return a->y() < b->y(); });

    QList<QImage> images;
    int width = 0;
    for (Surface *s : std::as_const(bars)) {
        const QImage image = s->grabWindow();
        if (image.isNull())
            continue;
        images.append(image);
        width = std::max(width, image.width());
    }
    if (images.isEmpty())
        return QImage();
    const qreal scale = std::min<qreal>(1.0, 1600.0 / width);
    const int gap = 12;
    int height = 0;
    for (const QImage &image : std::as_const(images))
        height += qRound(image.height() * scale);
    height += gap * (images.size() - 1);
    QImage out(qRound(width * scale), height, QImage::Format_ARGB32_Premultiplied);
    out.fill(Qt::transparent);
    QPainter p(&out);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    int y = 0;
    for (const QImage &image : std::as_const(images)) {
        const QSize size(qRound(image.width() * scale), qRound(image.height() * scale));
        p.drawImage(QRect(QPoint((out.width() - size.width()) / 2, y), size), image);
        y += size.height() + gap;
    }
    p.end();
    return out;
}

QString saveBarsPicture()
{
    QDir state(ShellState::dir());
    for (const QString &old : state.entryList({kPicturePrefix + QStringLiteral("*.png")}, QDir::Files))
        state.remove(old);
    const QImage image = grabBars();
    if (image.isNull())
        return QString();
    QDir().mkpath(state.absolutePath());
    const QString file = state.absoluteFilePath(kPicturePrefix + QString::number(QDateTime::currentMSecsSinceEpoch()) + QStringLiteral(".png"));
    return image.save(file, "PNG") ? file : QString();
}

bool isOwnPicture(const QString &path)
{
    const QFileInfo fi(path);
    return fi.exists() && fi.fileName().startsWith(kPicturePrefix) && fi.suffix() == QLatin1String("png")
           && QDir(fi.absolutePath()).canonicalPath() == QDir(ShellState::dir()).canonicalPath();
}

Result exportTo(const QString &id, const QString &path, const QString &picture, const QString &author)
{
    const QJsonObject preset = Presets::find(id);
    if (preset.isEmpty())
        return failed(QStringLiteral("no preset called \"%1\"").arg(id));
    if (!picture.isEmpty() && !isOwnPicture(picture))
        return failed(QStringLiteral("the picture is not one the shell made"));

    Result r;
    QJsonObject parts = preset.value(QStringLiteral("parts")).toObject();
    QJsonObject bundle{{QStringLiteral("uShellNT"), QStringLiteral("preset")},
                       {QStringLiteral("version"), 1},
                       {QStringLiteral("name"), Presets::nameOf(preset, id)}};
    if (!author.trimmed().isEmpty())
        bundle.insert(QStringLiteral("author"), author.trimmed().left(80));
    if (preset.contains(QStringLiteral("description")))
        bundle.insert(QStringLiteral("description"), Translations::text(preset.value(QStringLiteral("description"))).left(500));

    // Its colour scheme, when it is the user's own file (a built-in one is
    // on the other computer too): it travels under its name.
    QJsonObject look = parts.value(QStringLiteral("look")).toObject();
    const QString scheme = look.value(QStringLiteral("colors")).toString();
    const QString schemePath = Host::colorsPath(scheme);
    if (!schemePath.isEmpty() && !schemePath.startsWith(QLatin1Char(':'))) {
        const QString name = QFileInfo(schemePath).completeBaseName();
        const QByteArray text = readFile(schemePath, 256 * 1024);
        if (safeSchemeName(name) && !text.isEmpty() && text.size() <= 256 * 1024) {
            QJsonObject colors;
            if (schemePath.endsWith(QLatin1String(".colors"), Qt::CaseInsensitive))
                colors.insert(name, QJsonObject{{QStringLiteral("kdeColors"), QString::fromUtf8(text)}});
            else
                colors.insert(name, QJsonDocument::fromJson(text).object());
            bundle.insert(QStringLiteral("colors"), colors);
            look.insert(QStringLiteral("colors"), name); // a name, not this computer's path
            parts.insert(QStringLiteral("look"), look);
        }
    }

    parts = cleaned(parts, &r.leftOut);
    bundle.insert(QStringLiteral("preset"), QJsonObject{{QStringLiteral("name"), bundle.value(QStringLiteral("name"))},
                                                        {QStringLiteral("description"), bundle.value(QStringLiteral("description"))},
                                                        {QStringLiteral("parts"), parts}});
    bundle.insert(QStringLiteral("needs"), QJsonArray::fromStringList(pluginsOf(parts)));

    if (!picture.isEmpty()) {
        const QByteArray png = readFile(picture);
        if (png.isEmpty() || png.size() > kMaxFile / 2)
            return failed(QStringLiteral("the picture cannot be read or is too big"));
        bundle.insert(QStringLiteral("picture"), QString::fromLatin1(png.toBase64()));
    }

    const QByteArray data = QJsonDocument(bundle).toJson(QJsonDocument::Indented);
    if (data.size() > kMaxFile)
        return failed(QStringLiteral("the preset is too big to share (over %1 MB)").arg(kMaxFile / 1024 / 1024));
    if (!writeFile(path, data))
        return failed(QStringLiteral("cannot write %1").arg(QDir::toNativeSeparators(path)));
    r.leftOut.removeDuplicates();
    qCInfo(lcPresetShare).noquote() << "preset" << id << "shared as" << path
                                     << (r.leftOut.isEmpty() ? QString() : QStringLiteral("- left out: ") + r.leftOut.join(QStringLiteral("; ")));
    return r;
}

Result importFrom(const QString &path)
{
    const QString shown = QDir::toNativeSeparators(path);
    const QFileInfo fi(path);
    if (!fi.isFile())
        return failed(QStringLiteral("%1 is not a file").arg(shown));
    if (fi.size() > kMaxFile)
        return failed(QStringLiteral("%1 is too big for a preset (over %2 MB)").arg(shown).arg(kMaxFile / 1024 / 1024));
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(readFile(path), &parseError);
    if (!doc.isObject())
        return failed(QStringLiteral("%1 is not a preset: %2").arg(shown, parseError.errorString()));
    const QJsonObject root = doc.object();
    if (root.value(QStringLiteral("uShellNT")).toString() != QLatin1String("preset"))
        return failed(QStringLiteral("%1 is not a µShellNT preset").arg(shown));
    const int version = root.value(QStringLiteral("version")).toInt(0);
    if (version < 1)
        return failed(QStringLiteral("%1 has no format version").arg(shown));
    if (version > 1)
        return failed(QStringLiteral("%1 was made by a newer µShellNT (format %2)").arg(shown).arg(version));
    static const QStringList known{QStringLiteral("uShellNT"), QStringLiteral("version"), QStringLiteral("name"),
                                   QStringLiteral("author"), QStringLiteral("description"), QStringLiteral("preset"),
                                   QStringLiteral("colors"), QStringLiteral("needs"), QStringLiteral("picture")};
    for (auto it = root.begin(); it != root.end(); ++it)
        if (!known.contains(it.key()))
            return failed(QStringLiteral("%1 has something a preset does not: \"%2\"").arg(shown, it.key()));

    const QString name = root.value(QStringLiteral("name")).toString().trimmed();
    if (name.isEmpty() || name.size() > 80)
        return failed(QStringLiteral("%1 has no name (or one over 80 letters)").arg(shown));
    const QString author = root.value(QStringLiteral("author")).toString().trimmed().left(80);
    const QJsonObject preset = root.value(QStringLiteral("preset")).toObject();
    if (const QString why = checkParts(preset.value(QStringLiteral("parts"))); !why.isEmpty())
        return failed(QStringLiteral("%1: %2").arg(shown, why));

    // The picture: a PNG, decoded before it is kept.
    QByteArray png;
    if (root.contains(QStringLiteral("picture"))) {
        png = QByteArray::fromBase64(root.value(QStringLiteral("picture")).toString().toLatin1());
        if (!png.startsWith("\x89PNG\r\n\x1a\n"))
            return failed(QStringLiteral("%1: its picture is not a PNG").arg(shown));
        // Its size from the header first: a small file can say it is
        // 60 000 pixels square and would be unpacked to gigabytes.
        QBuffer buffer(&png);
        QImageReader reader(&buffer, "PNG");
        const QSize size = reader.size();
        if (!size.isValid())
            return failed(QStringLiteral("%1: its picture is not a PNG").arg(shown));
        if (size.width() > kMaxPictureSide || size.height() > kMaxPictureSide)
            return failed(QStringLiteral("%1: its picture is over %2 pixels").arg(shown).arg(kMaxPictureSide));
        if (reader.read().isNull())
            return failed(QStringLiteral("%1: its picture is not a PNG").arg(shown));
    }

    // Its colour schemes: names only, small.
    const QJsonObject colors = root.value(QStringLiteral("colors")).toObject();
    if (colors.size() > 4)
        return failed(QStringLiteral("%1 has more colour schemes than a preset uses").arg(shown));
    for (auto it = colors.begin(); it != colors.end(); ++it) {
        if (!safeSchemeName(it.key()) || !it.value().isObject())
            return failed(QStringLiteral("%1: a colour scheme with an odd name").arg(shown));
        const QJsonObject o = it.value().toObject();
        if (o.contains(QStringLiteral("kdeColors")) && (!o.value(QStringLiteral("kdeColors")).isString()
                                                         || o.value(QStringLiteral("kdeColors")).toString().size() > 256 * 1024))
            return failed(QStringLiteral("%1: colour scheme \"%2\" is not a scheme").arg(shown, it.key()));
    }

    // Checked: now cleaned, then written.
    Result r;
    r.name = name;
    QJsonObject parts = cleaned(preset.value(QStringLiteral("parts")).toObject(), &r.leftOut);
    QJsonObject look = parts.value(QStringLiteral("look")).toObject();
    for (auto it = colors.begin(); it != colors.end(); ++it) {
        const QJsonObject o = it.value().toObject();
        const bool kde = o.contains(QStringLiteral("kdeColors"));
        QStringList schemeLeftOut;
        const QByteArray content = kde ? o.value(QStringLiteral("kdeColors")).toString().toUtf8()
                                       : QJsonDocument(cleaned(o, &schemeLeftOut)).toJson(QJsonDocument::Indented);
        const QString ext = kde ? QStringLiteral(".colors") : QStringLiteral(".json");
        const QString schemeName = freeName(configDir(QStringLiteral("colors")), it.key(), ext, content);
        if (!writeFile(QDir(configDir(QStringLiteral("colors"))).absoluteFilePath(schemeName + ext), content))
            return failed(QStringLiteral("cannot write colour scheme %1").arg(schemeName));
        if (look.value(QStringLiteral("colors")).toString() == it.key())
            look.insert(QStringLiteral("colors"), schemeName);
    }
    if (!look.isEmpty())
        parts.insert(QStringLiteral("look"), look);

    QString description = root.value(QStringLiteral("description")).toString().trimmed().left(500);
    if (!author.isEmpty())
        description = description.isEmpty() ? QCoreApplication::translate("PresetShare", "By %1.").arg(author) : QCoreApplication::translate("PresetShare", "%1 By %2.").arg(description, author);
    QJsonObject saved{{QStringLiteral("name"), name}, {QStringLiteral("parts"), parts}};
    if (!description.isEmpty())
        saved.insert(QStringLiteral("description"), description);
    if (!author.isEmpty())
        saved.insert(QStringLiteral("author"), author);
    const QByteArray content = QJsonDocument(saved).toJson(QJsonDocument::Indented);
    // The same file imported twice is the same preset; another one with
    // the same name gets "-2" (a built-in one's id is never taken over).
    QString id = idFrom(name);
    const QString dir = configDir(QStringLiteral("presets"));
    for (int n = 2;; ++n) {
        const QString file = QDir(dir).absoluteFilePath(id + QStringLiteral(".json"));
        const bool builtIn = Presets::find(id).value(QStringLiteral("parts")).isObject() && !QFile::exists(file);
        if (!builtIn && (!QFile::exists(file) || readFile(file) == content))
            break;
        id = QStringLiteral("%1-%2").arg(idFrom(name)).arg(n);
    }
    if (!writeFile(QDir(dir).absoluteFilePath(id + QStringLiteral(".json")), content))
        return failed(QStringLiteral("cannot write the preset in %1").arg(QDir::toNativeSeparators(dir)));
    const QString pictureFile = QDir(dir).absoluteFilePath(id + QStringLiteral(".png"));
    if (!png.isEmpty())
        writeFile(pictureFile, png);
    else
        QFile::remove(pictureFile); // an older picture of another preset by that id
    r.id = id;
    r.needs = pluginsOf(parts);
    r.leftOut.removeDuplicates();
    qCInfo(lcPresetShare).noquote() << "preset" << id << "imported from" << path;
    return r;
}

} // namespace PresetShare
