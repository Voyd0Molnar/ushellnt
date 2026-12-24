// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QObject>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

// The notification centre for QML (the Control Center's Notifications
// card): the shell's own notices and Windows' notifications, kept by
// Notices (notices.h) - a history with a cap, search, a rule per app.
// Everything is empty and the access "unsupported" while no host runs.
class NotificationCenter : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    // Reading Windows' notifications: "allowed", "not-asked", "denied",
    // "store-only" or "unsupported" (notifications/1).
    Q_PROPERTY(QString access READ access NOTIFY changed)
    // Shown ones since the last seen().
    Q_PROPERTY(int unseen READ unseen NOTIFY changed)
    // Notices::centre(), newest first.
    Q_PROPERTY(QVariantList history READ history NOTIFY changed)
    // The apps Windows' notifications came from: { appId, appName, iconUrl, rule }.
    Q_PROPERTY(QVariantList apps READ apps NOTIFY changed)

public:
    explicit NotificationCenter(QObject *parent = nullptr);
    ~NotificationCenter() override;

    // Notices says so once it is made: a bar's widget (the clock's badge)
    // reads this singleton while the bars load, before there are any.
    static void noticesMade();

    QString access() const;
    int unseen() const;
    QVariantList history() const;
    QVariantList apps() const;

    // Those with every word of `text` in their app's name, title or text.
    Q_INVOKABLE QVariantList search(const QString &text) const;
    // Asks Windows (it shows its own question); only when "not-asked".
    Q_INVOKABLE void requestAccess() const;
    // "show", "silent" or "hide"; false for anything else.
    Q_INVOKABLE bool setRule(const QString &appId, const QString &rule) const;
    Q_INVOKABLE void seen() const;
    // Windows' list read now: for whoever shows the centre, as it opens.
    Q_INVOKABLE void refresh() const;
    Q_INVOKABLE bool forget(const QString &id) const;
    Q_INVOKABLE void clear() const;
    // Brings up the app a notification came from (its window, else starts
    // it); false for the shell's own or when it cannot.
    Q_INVOKABLE bool openApp(const QString &appId) const;

signals:
    void changed();

private:
    void follow();
};
