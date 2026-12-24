// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// USHELLNT_WORKSPACES_FAKE (tests): a JSON file {"backend", "features",
// "workspaces"} read every 200 ms; every call is appended to <file>.log
// ("switchTo 2", "create", "moveActiveWindow 3", "rename 2 Mail").

#include "backend.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimer>

namespace {

class Fake : public Backend
{
public:
    Fake(const QString &file, QObject *parent) : Backend(parent), m_file(file)
    {
        m_timer.setInterval(200);
        connect(&m_timer, &QTimer::timeout, this, &Fake::read);
        m_timer.start();
        read();
    }
    QString name() const override { return m_backend; }
    QStringList features() const override { return m_features; }
    void switchTo(const QString &id) override { log("switchTo " + id); }
    void create() override { log(QStringLiteral("create")); }
    void moveActiveWindow(const QString &id) override { log("moveActiveWindow " + id); }
    void rename(const QString &id, const QString &name) override { log("rename " + id + ' ' + name); }

private:
    void read()
    {
        QFile f(m_file);
        if (!f.open(QIODevice::ReadOnly))
            return;
        const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
        m_backend = o.value(QStringLiteral("backend")).toString(QStringLiteral("fake"));
        const QStringList features = o.value(QStringLiteral("features")).toVariant().toStringList();
        const QVariantList list = o.value(QStringLiteral("workspaces")).toArray().toVariantList();
        if (features != m_features && list == rows()) {
            m_features = features;
            emit rowsChanged(); // the provider publishes the features with the rows
        }
        m_features = features;
        setRows(list);
    }
    void log(const QString &line)
    {
        QFile f(m_file + QStringLiteral(".log"));
        if (f.open(QIODevice::Append))
            f.write(line.toUtf8() + '\n');
    }

    QString m_file, m_backend;
    QStringList m_features;
    QTimer m_timer;
};

} // namespace

Backend *makeFake(const QString &file, QObject *parent)
{
    return new Fake(file, parent);
}
