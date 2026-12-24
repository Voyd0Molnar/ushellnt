// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QDateTime>
#include <QElapsedTimer>
#include <QHash>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QStringList>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>

#include <functional>

class QQmlEngine;
class QRemoteObjectReplica;
class QQuickView;
class QScreen;
namespace ScreenPlace {
class Follower;
}

// The shell's own notifications ("Notify" in ARCHITECTURE.md): a small
// themed card in the top right corner of the screen under the pointer,
// for a few seconds - a background job that finished, a script's
// `ushellnt msg notify`. Drawn by the shell itself, so it needs no package
// identity and nothing of Windows' toasts; it never takes the focus, and a
// click puts it away.
//
// The last ones are kept in memory (history(), Shell.notices()) for the
// Control Center. In a mode that wants quiet (cinema, game, presentation)
// a notice is only kept, not shown. A new one replaces the one showing.
//
// It is also the notification centre of the Control Center (centre()):
// these notices together with Windows' own notifications, which
// notifications/1 (ushellnt.notifications) reads from Windows' list - only
// in the Store package, where Windows allows it, and only after the user
// said yes. Those are never shown again here (Windows already did), only
// kept:
//   <state>/notifications/history.json  { items: [...] newest first,
//                                         taken: [ids], apps: { appId:
//                                         { appName, iconUrl } }, unseen }
//   <config>/notifications.json         { rules: { appId: "silent"|"hide" } }
// at most windowsCap() of them (USHELLNT_NOTIFICATIONS_CAP, 300 by default);
// the oldest go. "taken" remembers the last 2000 ids already seen in
// Windows' list, so one forgotten here does not come back while it is
// still there. A rule per app: "show" (the default), "silent" (kept, never
// counted as unseen) or "hide" (not kept at all). Nothing is sent anywhere.
//
// Dismissing one of Windows' here - forget(), or clear() for all of them -
// takes it out of Windows' own list (its Action Center) as well, through
// notifications/1.1's remove(), when it is still there. The centre lets it
// go first, whatever Windows then says (no error shown; a provider of 1.0
// only, or a Windows that refuses, leaves it in Windows' list); the shell's
// own notices never go to Windows, and "taken" still keeps its id.
//
// Writing the history file: Windows' list changes in bursts (an app
// sending ten, a chat waking up), and the whole file is up to ~1 MB at the
// cap - so a change is written at most once per kSaveDelayMs, whatever
// comes in meanwhile (flush() writes what is held back at once: on quit,
// at sign-out, when the Notices go). What the user takes away - forget(),
// clear(), a rule - is written at once: gone from the disk when they say.
// The "apps" map keeps only apps something still refers to - a kept
// notification or a rule - and at most kAppsCap of them.
//
// Order: newest first by when it reached the shell, not by the time on
// it - a clock moved back (a time zone, a dead CMOS battery, a VM resumed)
// must not sink a new one below old ones. The time shown is still its own.
//
// Outside the Store package the provider is not even started (the access
// is "store-only"); USHELLNT_NOTIFICATIONS_FAKE (the provider's stand-in for
// tests) starts it anywhere.
//
// postFor(): a notice on an app's behalf, with the app's name and picture
// on the card and in the centre (source "tray").
class Notices : public QObject
{
    Q_OBJECT

public:
    struct Notice
    {
        QString title, body;
        QString kind;   // "info", "done", "failed" or "warning"
        QDateTime when;
        QString id;     // "s<n>", for the centre
        // On an app's behalf (postFor); empty: the shell's own.
        QString appId, appName;
        QUrl iconUrl;
        qint64 seq = 0; // arrival order in the centre (see "Order")
    };

    Notices(QQmlEngine *engine, QObject *parent = nullptr);
    ~Notices() override;
    static Notices *instance();

    // Shows a notice (unless it is quiet) and keeps it in the history.
    void post(const QString &title, const QString &body, const QString &kind = QStringLiteral("info"));
    // The same on behalf of an app (its name and picture on the card).
    // `hold`: keep it, do not show it (Windows holds notifications back
    // and the app asked to respect that). `noSound`: show it silently.
    void postFor(const QString &appId, const QString &appName, const QUrl &iconUrl, const QString &title,
                 const QString &body, const QString &kind, bool hold, bool noSound);

    // An offer: the same card with buttons, { id, label } in `actions`;
    // `onAnswer` gets the id of the one clicked, or "" when the card went away
    // unanswered (a click beside the buttons, its time up, another notice
    // taking its place). It stays longer than a notice (15 s at least). Not
    // shown in a mode that wants quiet: false then, and `onAnswer` is never
    // called. Kept in the history as a plain notice.
    bool offer(const QString &title, const QString &body, const QVariantList &actions,
               const std::function<void(const QString &)> &onAnswer);
    static constexpr int kOfferMs = 15000;
    // An offer about something the user did a moment ago ("Removed: Disks",
    // Undo): shown for kBriefMs without a sound, and not kept - nothing in
    // the centre, nothing unseen. Its id, or "" when it was not shown.
    QString offerBriefly(const QString &title, const QVariantList &actions,
                         const std::function<void(const QString &)> &onAnswer);
    static constexpr int kBriefMs = 8000;
    // Takes the card `id` away unanswered, if it is the one showing.
    void withdraw(const QString &id);

    // Newest first: { title, body, kind, when }.
    QVariantList history() const;
    static constexpr int kHistory = 30;

    // What one notification may carry; longer text is cut (with an
    // ellipsis), so a runaway app cannot fill the card, the centre or the
    // history file.
    static constexpr int kTitleMax = 256;
    static constexpr int kBodyMax = 2000;
    static constexpr int kNameMax = 128;
    // A flood: more than kBurstCount cards from one app (or the shell's own
    // notices) within kBurstMs. The rest are only kept, not shown, until
    // that app has been quiet for kBurstMs. Sounds: at most one per
    // kSoundGapMs, whoever sends.
    static constexpr int kBurstCount = 8;
    static constexpr int kBurstMs = 2000;
    static constexpr int kSoundGapMs = 1000;
    // Only a picture on this machine: a file path (never a share - a
    // \\server path would make Windows sign in to it), qrc: or image:.
    // Anything else - http(s):, data:, file://host/ - gives an empty URL.
    static QUrl localPicture(const QUrl &url);
    // `s` cut to `max` characters, the last one an ellipsis.
    static QString capped(const QString &s, int max);

    // The notification centre, newest first, the shell's own and Windows':
    //   id       QString  "s<n>" (the shell's) or as notifications/1 gives it
    //   source   QString  "shell" or "windows"
    //   appId, appName, iconUrl  QString  (the shell's: "ushellnt", "µShellNT", "")
    //   title, body, kind        QString
    //   when     QDateTime
    //   silent   bool     the app's rule is "silent"
    //   seq      qint64   arrival order, bigger is newer
    QVariantList centre() const;
    // The same, only those with every word of `text` in their app's name,
    // title or text (case ignored); all for an empty text.
    QVariantList search(const QString &text) const;
    // Every app Windows' notifications came from: { appId, appName, iconUrl,
    // rule }, by name.
    QVariantList apps() const;
    // As notifications/1's "access"; "store-only" or "unsupported" when the
    // provider was not started.
    QString access() const { return m_access; }
    // Shown ones since the last seen().
    int unseen() const { return m_unseen; }
    static int windowsCap();

    // Asks Windows for access (when it is "not-asked").
    void requestAccess();
    // "show", "silent" or "hide" for appId; false for anything else.
    bool setRule(const QString &appId, const QString &rule);
    void seen();
    // Somebody opens the centre: Windows' list read now, not at the
    // provider's next look (most Windows give a desktop app no change event,
    // so it looks every few seconds). Nothing unless "allowed".
    void refresh();
    // Takes one out of the centre; one of Windows' also out of Windows' own
    // list (see the top).
    bool forget(const QString &id);
    // Empties the centre (both kinds); Windows' ones also out of Windows' list.
    void clear();
    // How one of Windows' is taken out of Windows' list: listen() sets it to
    // notifications/1.1's remove() when the provider has it (none for 1.0);
    // tests set their own. Gets the id as notifications/1 gave it; true
    // when it was asked. Called only for ids in Windows' list now.
    void setWindowsRemover(std::function<bool(const QString &)> remover) { m_removeFromWindows = std::move(remover); }
    // Windows' list as notifications/1 has it now: the new ones go into the
    // centre (listen() feeds it from the provider; tests feed it directly).
    void take(const QVariantList &windowsNow);

    // Writes the history file now if a change is held back (quit, sign-out).
    void flush();
    static constexpr int kSaveDelayMs = 2000;
    // History file writes since these Notices began (tests).
    int historyWrites() const { return m_writes; }
    // The apps map kept: only apps a kept notification (`windows`) or a
    // rule refers to; past `cap`, the ones with a rule stay and then those
    // with the newest notifications.
    static constexpr int kAppsCap = 200;
    static QVariantMap prunedApps(const QVariantMap &apps, const QList<QVariantMap> &windows, const QVariantMap &rules,
                                  int cap = kAppsCap);

    // Brings up the app a notification came from - its window if one is
    // open, else the app started (the host sets how: the windows service).
    // False without an opener, for an empty id or the shell's own.
    void setAppOpener(std::function<bool(const QString &)> opener) { m_openApp = std::move(opener); }
    bool openApp(const QString &appId) const;

    // How long one stays (tests make it short).
    void setTimeout(int ms)
    {
        m_timeout = ms;
        m_hide.setInterval(ms);
    }
    QQuickView *window() const { return m_view; }
    bool isShowing() const;
    // The card showing placed again in its screen's top-right corner (its
    // screen changed size, free area or scale; the screen left: the main
    // screen's corner). What ScreenPlace::Follower calls; tests too.
    void followScreen();
    ScreenPlace::Follower *follower() const { return m_follower; }

signals:
    void posted(const QString &title, const QString &body, const QString &kind);
    // Anything in the centre: a notice, Windows' list, a rule, the access.
    void changed();

private Q_SLOTS:
    // The card on screen was clicked (Notice.qml's dismissed()).
    void clickedShowing();
    // An offer's button (Notice.qml's chosen(id)).
    void onChosen(const QString &id);
    // The app's name or picture on the card (Notice.qml's openApp()).
    void onOpenApp();

private:
    bool show(const Notice &n, bool noSound, const QVariantList &actions = {}, int ms = -1);
    // True while `source` floods (see kBurstCount); counts a card shown otherwise.
    bool flooding(const QString &source);
    void answer(const QString &id);
    void end(const QString &id);
    void listen();
    // Out of Windows' list too, those of `ids` still in it (forget(), clear()).
    void removeFromWindows(const QStringList &ids);
    void remember(const QString &id);
    QString ruleOf(const QString &appId) const;
    void load();
    // A change to keep: written within kSaveDelayMs (see flush()).
    void save();
    void saveNow();
    void saveRules() const;

    QQmlEngine *m_engine = nullptr;
    QQuickView *m_view = nullptr;
    ScreenPlace::Follower *m_follower = nullptr;
    void placeOn(QScreen *screen);
    QTimer m_hide;
    int m_timeout = 6000;
    std::function<void(const QString &)> m_answer; // the offer showing, if any
    QList<Notice> m_history;
    int m_nextId = 1;
    QString m_showing; // the id on screen
    QString m_showingApp; // its appId, "" for the shell's own
    std::function<bool(const QString &)> m_openApp;

    QPointer<QRemoteObjectReplica> m_replica; // notifications/1.0 or 1.1, as the registry chose
    std::function<bool(const QString &)> m_removeFromWindows;
    QSet<QString> m_inWindows; // ids in Windows' list now (the last take())
    QString m_access;
    bool m_asking = false; // Windows' access question is up (requestAccess)
    QList<QVariantMap> m_windows; // newest first
    QStringList m_taken;          // oldest first
    QSet<QString> m_takenSet;
    QVariantMap m_apps;  // appId -> { appName, iconUrl }
    QVariantMap m_rules; // appId -> "silent" | "hide"
    int m_unseen = 0;
    qint64 m_seq = 1;  // the next arrival's place in the centre's order
    QTimer m_saveTimer; // a held-back write of the history file
    bool m_dirty = false;
    int m_writes = 0;

    QElapsedTimer m_clock;
    QHash<QString, QList<qint64>> m_shownAt; // by source: when its last cards were shown
    QHash<QString, qint64> m_floodSeen;      // flooding sources: their last notice
    qint64 m_lastSound = -1;
};
