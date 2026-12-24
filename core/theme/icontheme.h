// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QObject>
#include <QUrl>
#include <QtQml/qqmlregistration.h>

class QQmlEngine;
class QJSEngine;

// QML singleton `IconTheme` of UShellNT.Theme - kept for compatibility.
//
// It was a stable plugin API (docs/plugin-api.md) for freedesktop icon
// themes; the themes were cut for 1.0 (docs/research/2026-12-cut-candidates.md),
// the API stays so a plugin written against it still loads and shows the
// apps' own icons:
//
//   Image { source: IconTheme.revision >= 0 ? IconTheme.forApp(appId, iconUrl, 48) : iconUrl }
//
// forApp() returns `fallback` (the app's own icon), lookup() an empty url,
// name is "" and revision 0. Nothing is read from disk.
class IconTheme : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    Q_PROPERTY(QString name READ name NOTIFY changed)
    Q_PROPERTY(int revision READ revision NOTIFY changed)

public:
    static IconTheme *instance();
    static IconTheme *create(QQmlEngine *, QJSEngine *);

    QString name() const { return {}; }
    int revision() const { return 0; }

    // No theme: always empty.
    Q_INVOKABLE QUrl lookup(const QString &iconName, int size = 48) const;
    // No theme: always `fallback`, the app's own icon.
    Q_INVOKABLE QUrl forApp(const QString &appId, const QUrl &fallback, int size = 48) const;

signals:
    // Never emitted; there for bindings that name it.
    void changed();

private:
    explicit IconTheme(QObject *parent = nullptr);
};
