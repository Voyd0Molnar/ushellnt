// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "layout.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QSet>

#include <algorithm>
#include <tuple>
#include <utility>

Q_LOGGING_CATEGORY(lcLayoutModes, "ushellnt.layout.modes")

namespace {
// A bar's "mode" the core knows. Anything else (a typo, a mode of a newer
// version) is read as "reserve" - the bar keeps its own room, the safe
// choice - and said once per value, not at every reload.
QString knownMode(const QString &mode)
{
    if (mode == QLatin1String("reserve") || mode == QLatin1String("overlay") || mode == QLatin1String("autohide")
        || mode == QLatin1String("window"))
        return mode;
    static QSet<QString> told;
    if (!told.contains(mode)) {
        told.insert(mode);
        qCWarning(lcLayoutModes).noquote() << "unknown bar mode" << mode << "- read as reserve";
    }
    return QStringLiteral("reserve");
}
} // namespace

QString ScreenInfo::label() const
{
    if (!name.isEmpty() && !name.startsWith(QLatin1String("\\\\.\\")))
        return name;
    return !model.isEmpty() ? model : device.isEmpty() ? name : device;
}

namespace {

// EDIDs of cheap monitors carry no serial, or zeros.
bool noSerial(const QString &serial)
{
    const QString t = serial.trimmed();
    return t.isEmpty() || t.count(QLatin1Char('0')) == t.size();
}

QString key(const QJsonObject &o, const char *name)
{
    return o.value(QLatin1String(name)).toString();
}

} // namespace

ScreenSpec ScreenSpec::fromJson(const QJsonValue &value)
{
    ScreenSpec spec;
    if (value.isDouble()) {
        spec.kind = Index;
        spec.index = value.toInt(-1);
    } else if (value.isObject()) {
        const QJsonObject o = value.toObject();
        spec.kind = Monitor;
        spec.monitor.serial = key(o, "serial");
        spec.monitor.manufacturer = key(o, "manufacturer");
        spec.monitor.model = key(o, "model");
        spec.monitor.name = key(o, "name");
        spec.monitor.device = key(o, "device");
        spec.hasPosition = o.contains(QLatin1String("x")) && o.contains(QLatin1String("y"));
        if (spec.hasPosition)
            spec.monitor.at = QPoint(o.value(QLatin1String("x")).toInt(), o.value(QLatin1String("y")).toInt());
    } else if (value.isString()) {
        const QString text = value.toString();
        if (text == QLatin1String("all") || text.isEmpty())
            spec.kind = All;
        else if (text == QLatin1String("primary"))
            spec.kind = Primary;
        else if (text == QLatin1String("others"))
            spec.kind = Others;
        else {
            spec.kind = One;
            spec.text = text;
        }
    }
    return spec;
}

QJsonValue ScreenSpec::toJson() const
{
    switch (kind) {
    case All:
        return QStringLiteral("all");
    case Primary:
        return QStringLiteral("primary");
    case Others:
        return QStringLiteral("others");
    case One:
        return text;
    case Index:
        return index;
    case Monitor:
        break;
    }
    QJsonObject o;
    auto put = [&o](const char *name, const QString &v) {
        if (!v.isEmpty())
            o.insert(QLatin1String(name), v);
    };
    put("serial", noSerial(monitor.serial) ? QString() : monitor.serial);
    put("manufacturer", monitor.manufacturer);
    put("model", monitor.model);
    put("name", monitor.name);
    put("device", monitor.device);
    if (hasPosition) {
        o.insert(QLatin1String("x"), monitor.at.x());
        o.insert(QLatin1String("y"), monitor.at.y());
    }
    return o;
}

ScreenSpec ScreenSpec::of(const ScreenInfo &screen)
{
    ScreenSpec spec;
    spec.kind = Monitor;
    spec.monitor = screen;
    spec.monitor.primary = false;
    spec.hasPosition = true;
    return spec;
}

QList<int> ScreenSpec::match(const QList<ScreenInfo> &screens) const
{
    QList<int> found;
    switch (kind) {
    case All:
        for (int i = 0; i < screens.size(); ++i)
            found.append(i);
        return found;
    case Primary:
        for (int i = 0; i < screens.size(); ++i)
            if (screens.at(i).primary)
                found.append(i);
        return found;
    case Others:
        return found;
    case Index:
        if (index >= 0 && index < screens.size())
            found.append(index);
        return found;
    case One: {
        // As older layouts meant it: every screen the text names, the most
        // certain kind of name first.
        using Field = QString ScreenInfo::*;
        for (Field f : {&ScreenInfo::serial, &ScreenInfo::model, &ScreenInfo::name, &ScreenInfo::device}) {
            for (int i = 0; i < screens.size(); ++i)
                if (!(screens.at(i).*f).isEmpty() && screens.at(i).*f == text)
                    found.append(i);
            if (!found.isEmpty())
                return found;
        }
        return found;
    }
    case Monitor:
        break;
    }

    // One monitor. A screen with a serial of its own that is not ours is
    // another unit of the same model, never this one.
    const bool serial = !noSerial(monitor.serial);
    QList<int> c;
    for (int i = 0; i < screens.size(); ++i)
        if (!serial || noSerial(screens.at(i).serial) || screens.at(i).serial == monitor.serial)
            c.append(i);
    auto narrow = [&](auto fits) {
        QList<int> n;
        for (int i : std::as_const(c))
            if (fits(screens.at(i)))
                n.append(i);
        return n;
    };
    bool sure = false;
    if (serial) {
        const QList<int> n = narrow([&](const ScreenInfo &s) { return s.serial == monitor.serial; });
        if (!n.isEmpty()) {
            c = n;
            sure = true;
        }
    }
    if (!monitor.model.isEmpty()) {
        const QList<int> n = narrow([&](const ScreenInfo &s) {
            return s.model == monitor.model
                   && (monitor.manufacturer.isEmpty() || s.manufacturer.isEmpty() || s.manufacturer == monitor.manufacturer);
        });
        if (!n.isEmpty()) {
            c = n;
            sure = true;
        } else if (!sure) {
            return found; // not connected: the surface waits
        }
    }
    if (!sure && !monitor.name.isEmpty()) {
        const QList<int> n = narrow([&](const ScreenInfo &s) { return s.name == monitor.name; });
        if (!n.isEmpty()) {
            c = n;
            sure = true;
        }
    }
    if (!sure && !monitor.device.isEmpty()) {
        const QList<int> n = narrow([&](const ScreenInfo &s) { return s.device == monitor.device; });
        if (!n.isEmpty()) {
            c = n;
            sure = true;
        }
    }
    if (!sure || c.isEmpty())
        return found;
    // Several alike (the same model, no serials): the one where it was, then
    // the one with its name, then its device name.
    auto rank = [&](int i) {
        const ScreenInfo &s = screens.at(i);
        const qint64 d = hasPosition ? qint64(s.at.x() - monitor.at.x()) * (s.at.x() - monitor.at.x())
                                           + qint64(s.at.y() - monitor.at.y()) * (s.at.y() - monitor.at.y())
                                     : 0;
        return std::make_tuple(d, s.name != monitor.name, s.device != monitor.device, i);
    };
    found.append(*std::min_element(c.begin(), c.end(), [&](int a, int b) { return rank(a) < rank(b); }));
    return found;
}

bool Layout::read(const QString &path, Layout *out, QString *error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        *error = QStringLiteral("cannot read %1").arg(path);
        return false;
    }
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &parseError);
    if (!doc.isObject()) {
        *error = QStringLiteral("%1 is not valid JSON: %2").arg(path, parseError.errorString());
        return false;
    }

    *out = fromJson(doc.object());
    return true;
}

QJsonObject Layout::migrate(QJsonObject root, int *from)
{
    const QJsonValue v = root.value(QStringLiteral("format"));
    const int format = v.isDouble() ? v.toInt(1) : 1;
    if (from)
        *from = format;
    // One case per format that changed the file's shape, each taking it a
    // step on (tst_layoutio::migrationsChain); none so far - format 1 is
    // where numbering began, and every 0.x file is one.
    for (int f = format; f < kFormat; ++f) {
        switch (f) {
        default:
            break;
        }
    }
    if (format < kFormat)
        root.insert(QStringLiteral("format"), kFormat);
    return root;
}

QJsonObject Layout::withIds(QJsonObject root)
{
    int counter = 0;
    QJsonArray surfaces = root.value(QStringLiteral("surfaces")).toArray();
    for (qsizetype si = 0; si < surfaces.size(); ++si) {
        QJsonObject so = surfaces[si].toObject();
        QJsonObject slotsJson = so.value(QStringLiteral("slots")).toObject();
        for (auto it = slotsJson.begin(); it != slotsJson.end(); ++it) {
            QJsonArray widgets = it->toArray();
            for (qsizetype wi = 0; wi < widgets.size(); ++wi) {
                QJsonObject wo = widgets[wi].toObject();
                const QString plugin = wo.value(QStringLiteral("plugin")).toString();
                if (plugin.isEmpty())
                    continue;
                ++counter;
                if (!wo.contains(QStringLiteral("id"))) {
                    wo.insert(QStringLiteral("id"), QStringLiteral("%1-%2").arg(plugin).arg(counter));
                    widgets[wi] = wo;
                }
            }
            *it = widgets;
        }
        so.insert(QStringLiteral("slots"), slotsJson);
        surfaces[si] = so;
    }
    root.insert(QStringLiteral("surfaces"), surfaces);
    return root;
}

Layout Layout::fromJson(const QJsonObject &root)
{
    Layout layout;
    layout.theme = root.value(QStringLiteral("theme")).toString();
    layout.colors = root.value(QStringLiteral("colors")).toString();
    layout.glassTint = qBound(0.0, root.value(QStringLiteral("glassTint")).toDouble(0.5), 1.0);
    layout.followTextScale = root.value(QStringLiteral("followTextScale")).toBool(true);
    layout.backdrop = root.value(QStringLiteral("backdrop")).toString() == QLatin1String("drawn")
                          ? QStringLiteral("drawn") : QStringLiteral("system");
    layout.effects = root.value(QStringLiteral("effects")).toString() == QLatin1String("always")
                         ? QStringLiteral("always") : QStringLiteral("auto");
    layout.replaceTaskbar = root.value(QStringLiteral("replaceTaskbar")).toBool();
    layout.accent = root.value(QStringLiteral("accent")).toString(QStringLiteral("theme"));
    layout.glassColour = root.value(QStringLiteral("glassColour")).toString(QStringLiteral("theme"));
    layout.fonts = root.value(QStringLiteral("fonts")).toObject().toVariantMap();
    int counter = 0;
    int surfaceIndex = 0;
    for (const QJsonValue &sv : root.value(QStringLiteral("surfaces")).toArray()) {
        const QJsonObject so = sv.toObject();
        SurfaceConfig s;
        s.index = surfaceIndex++;
        s.plugin = so.value(QStringLiteral("plugin")).toString();
        if (s.plugin.isEmpty())
            continue;
        s.edge = so.value(QStringLiteral("edge")).toString(s.edge);
        s.screens = ScreenSpec::fromJson(so.value(QStringLiteral("screens")));
        s.otherwise = so.value(QStringLiteral("otherwise")).toString();
        s.mode = knownMode(so.value(QStringLiteral("mode")).toString(s.mode));
        s.settings = so.value(QStringLiteral("settings")).toObject().toVariantMap();
        const QJsonObject slotsJson = so.value(QStringLiteral("slots")).toObject();
        for (auto it = slotsJson.begin(); it != slotsJson.end(); ++it) {
            QList<WidgetInstance> widgets;
            for (const QJsonValue &wv : it->toArray()) {
                const QJsonObject wo = wv.toObject();
                WidgetInstance w;
                w.plugin = wo.value(QStringLiteral("plugin")).toString();
                if (w.plugin.isEmpty())
                    continue;
                w.instanceId = wo.value(QStringLiteral("id")).toString(
                    QStringLiteral("%1-%2").arg(w.plugin).arg(++counter));
                w.size = wo.value(QStringLiteral("size")).toString(QStringLiteral("1x1"));
                w.settings = wo.value(QStringLiteral("settings")).toObject().toVariantMap();
                const QString where = wo.value(QStringLiteral("screens")).toString();
                if (where == QLatin1String("primary") || where == QLatin1String("others"))
                    w.screens = where;
                w.showEmpty = wo.value(QStringLiteral("showEmpty")).toBool();
                widgets.append(w);
            }
            s.widgetSlots.insert(it.key(), widgets);
        }
        layout.surfaces.append(s);
    }
    return layout;
}
