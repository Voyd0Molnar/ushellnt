// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QObject>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

// One keeper of workspaces (workspaces_1_0.rep has the rows' fields). A
// backend reads them itself and calls setRows; gone() says it stopped
// answering (the tiling manager quit) so the provider looks again.
class Backend : public QObject
{
    Q_OBJECT
public:
    using QObject::QObject;
    virtual QString name() const = 0;
    virtual QStringList features() const { return {}; }
    virtual void switchTo(const QString &id) = 0;
    virtual void create() {}
    virtual void moveActiveWindow(const QString &) {}
    virtual void rename(const QString &, const QString &) {}

    QVariantList rows() const { return m_rows; }

signals:
    void rowsChanged();
    void gone();

protected:
    void setRows(const QVariantList &rows)
    {
        if (rows != m_rows) {
            m_rows = rows;
            emit rowsChanged();
        }
    }

private:
    QVariantList m_rows;
};

inline QVariantMap workspaceRow(const QString &id, const QString &name, int index, const QString &monitor, bool shown,
                                bool focused, int windows, bool urgent = false)
{
    return {{QStringLiteral("id"), id},           {QStringLiteral("name"), name},
            {QStringLiteral("index"), index},     {QStringLiteral("monitor"), monitor},
            {QStringLiteral("shown"), shown},     {QStringLiteral("focused"), focused},
            {QStringLiteral("windows"), windows}, {QStringLiteral("urgent"), urgent}};
}

// False while the session is locked (or a UAC prompt is up): the input
// desktop is not the user's, nobody sees the workspaces, so the polling
// backends skip their look (as WinShell::inputDesktopIsUsers, which this
// plugin does not link). Always true off Windows.
bool sessionShown();

// The backends; each returns null when it is not here. The fake and the
// tiling managers' are made on every platform (tests run them on Linux).
Backend *makeFake(const QString &file, QObject *parent);
Backend *makeGlazeWm(QObject *parent);   // GlazeWM 3: its WebSocket on 6123
Backend *makeKomorebi(QObject *parent);  // komorebic state / commands
Backend *makeHyprland(QObject *parent);  // $HYPRLAND_INSTANCE_SIGNATURE's sockets
Backend *makeI3(QObject *parent);        // $SWAYSOCK / $I3SOCK
#ifdef Q_OS_WIN
Backend *makeWinDesktops(QObject *parent);
#elif !defined(Q_OS_MACOS)
Backend *makeKde(QObject *parent);       // KWin's VirtualDesktopManager on D-Bus
#endif
