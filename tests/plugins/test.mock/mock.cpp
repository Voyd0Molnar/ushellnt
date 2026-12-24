// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Mock provider for tests: windows/1.7, apps/1, audio/1, power/1 and tray/1.1 in memory, with the same
// observable behaviour as the Windows providers. Commands a user cannot give
// go through launch(): "mock:title:<id>:<text>", "mock:attention:<id>",
// "mock:progress:<id>:<state>:<percent>" (state "none" takes it away),
// "mock:badge:<id>:<description>" (a red dot; empty takes it away),
// "mock:thumbs:<id>:media" (a media player's three thumbnail buttons:
// 1 "Previous", 2 "Play", 3 "Next", each with its own coloured square),
// "mock:thumbs:<id>:none" (takes them away), "mock:thumbs:<id>:hide:<button>",
// "mock:thumbs:<id>:disable:<button>", "mock:thumbs:<id>:icon:<button>:<colour>"
// (a new picture, like ThumbBarUpdateButtons) and
// "mock:thumbs:<id>:tip:<button>:<text>",
// "mock:relist:<id>" (the whole list written anew, without that window; 0: all stay),
// "mock:crash", and for the tray (tray/1.1): "mock:tray:attention:<iconId>", "mock:tray:blink:<iconId>",
// "mock:tray:apps:<iconId>:<appId>"
// (the icon's process also shows windows under appId), "mock:tray:tip:<iconId>:<text>" (a new tooltip,
// as the app wrote it), "mock:tray:showtip:<iconId>:<0|1>" (the showTip key) and
// "mock:tray:add:<iconId>:<name>" (a new icon; its id may hold a comma). place() appends "place <id> <x> <y> <w> <h>" to the file
// USHELLNT_MOCK_LOG names, when it is set; slideIn() the same line with
// " from <x> <y> <ms>" after it, slideAway() "away <id> <x> <y> <ms>" (no
// time passes: the window is where it goes at once), clickThumbButton()
// "thumb <id> <button>" - only for a button that takes clicks, as the
// window would get it; setProgressNextToExplorer() "next-to-explorer on"
// or "off"; launchElevated() "launch-elevated <appId>" (or "launch-elevated
// refused <appId>" with launchElevatedFailed() "packaged" for a packaged
// app's AUMID, "launch-elevated cancelled <appId>" and no signal for the
// appId "app.uacno" - the user's "No" -, "launch-elevated failed <appId>"
// with launchElevatedFailed() "failed" for "app.elevfails"); launchWithFiles()
// "launchWith <appId> <path>|<path>..." (nothing opens), or "launchWith
// refused <reason> <appId>" with launchWithFilesFailed() for a path that
// is not an existing absolute one, has a quote or starts with "-" or an
// empty list ("paths"), over 100 paths ("tooMany"), and for the appId "app.nofiles"
// ("unsupported").
// USHELLNT_MOCK_AUDIO_APPS=<n>: n more app sessions in audio/1.1's mixer.
// USHELLNT_MOCK_START_DELAY_MS=<ms> (at most 10000): the services are offered
// only that long after the process started - a slow provider, for the
// start-up tests (tst_startup: the bars draw without waiting for it).

#include <ushellnt/provider.h>

#include "rep_apps_1_0_source.h"
#include "rep_audio_1_0_source.h"
#include "rep_audio_1_1_source.h"
#include "rep_audio_1_2_source.h"
#include "rep_brightness_1_0_source.h"
#include "rep_media_1_0_source.h"
#include "rep_power_1_0_source.h"
#include "rep_tray_1_0_source.h"
#include "rep_tray_1_1_source.h"
#include "rep_windows_1_0_source.h"
#include "rep_windows_1_1_source.h"
#include "rep_windows_1_2_source.h"
#include "rep_windows_1_3_source.h"
#include "rep_windows_1_4_source.h"
#include "rep_windows_1_5_source.h"
#include "rep_windows_1_6_source.h"
#include "rep_windows_1_7_source.h"

#include <QColor>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QImage>
#include <QRemoteObjectHostBase>
#include <QStandardItemModel>
#include <QTemporaryDir>
#include <QThread>
#include <QUrl>

#include <functional>

namespace {

enum WindowRole { WindowId = Qt::UserRole + 1, AppId, AppName, Title, IconUrl, State, Active, Attention, Screen };
enum AppRole { PinAppId = Qt::UserRole + 1, PinName, PinIcon };

class Windows : public WindowsV1_7SimpleSource
{
public:
    Windows()
    {
        m_model.setItemRoleNames({{WindowId, "windowId"}, {AppId, "appId"}, {AppName, "appName"}, {Title, "title"},
                                  {IconUrl, "iconUrl"}, {State, "state"}, {Active, "active"},
                                  {Attention, "attention"}, {Screen, "screen"}});
        setWindows(&m_model);
        open("app.a", "A one", "left");
        open("app.a", "A two", "left");
        open("app.b", "B", "right");
    }

    void activate(quint64 id) override
    {
        for (int i = 0; i < m_model.rowCount(); ++i) {
            QStandardItem *item = m_model.item(i);
            const bool me = item->data(WindowId).toULongLong() == id;
            item->setData(me, Active);
            if (me) {
                item->setData(int(Normal), State);
                item->setData(false, Attention);
            }
        }
        setActiveWindowId(id);
    }
    void minimize(quint64 id) override
    {
        if (QStandardItem *item = find(id)) {
            item->setData(int(Minimized), State);
            item->setData(false, Active);
        }
    }
    void restore(quint64 id) override { activate(id); }
    void maximize(quint64) override {}
    void terminate(quint64 id) override { close(id); }
    void close(quint64 id) override
    {
        if (QStandardItem *item = find(id)) {
            m_model.removeRow(item->row());
            // Gone with its window, as on Windows.
            setProgressOf(QString::number(id), QStringLiteral("none"), 0);
            setBadgeOf(QString::number(id), QString());
            QVariantMap thumbs = thumbButtons();
            if (thumbs.remove(QString::number(id)))
                setThumbButtons(thumbs);
        }
    }
    void setProgressNextToExplorer(bool on) override
    {
        writeLog(QStringLiteral("next-to-explorer %1").arg(on ? QStringLiteral("on") : QStringLiteral("off")));
    }
    // windows/1.6: nothing starts here (no UAC in a test); the log says it
    // was asked, and a packaged app's AUMID is refused as on Windows.
    void launchElevated(QString appId) override
    {
        if (!appId.isEmpty() && !appId.startsWith(QLatin1Char('/')) && appId.contains(QLatin1Char('!'))) {
            writeLog(QStringLiteral("launch-elevated refused %1").arg(appId));
            emit launchElevatedFailed(appId, QStringLiteral("packaged"));
        } else if (appId == QLatin1String("app.uacno")) {
            writeLog(QStringLiteral("launch-elevated cancelled %1").arg(appId)); // the user's "No": no signal
        } else if (appId == QLatin1String("app.elevfails")) {
            writeLog(QStringLiteral("launch-elevated failed %1").arg(appId));
            emit launchElevatedFailed(appId, QStringLiteral("failed"));
        } else {
            writeLog(QStringLiteral("launch-elevated %1").arg(appId));
        }
    }
    // windows/1.7: nothing opens; the log says what would have, and the
    // provider's path rule refuses as on Windows (in its portable form).
    void launchWithFiles(QString appId, QStringList paths) override
    {
        const auto refuse = [&](const QString &reason) {
            writeLog(QStringLiteral("launchWith refused %1 %2").arg(reason, appId));
            emit launchWithFilesFailed(appId, reason);
        };
        if (paths.isEmpty())
            return refuse(QStringLiteral("paths"));
        if (paths.size() > 100)
            return refuse(QStringLiteral("tooMany"));
        for (const QString &p : std::as_const(paths)) {
            if (!QDir::isAbsolutePath(p) || p.contains(QLatin1Char('"')) || p.startsWith(QLatin1Char('-'))
                || !QFileInfo::exists(p))
                return refuse(QStringLiteral("paths"));
        }
        if (appId == QLatin1String("app.nofiles"))
            return refuse(QStringLiteral("unsupported"));
        writeLog(QStringLiteral("launchWith %1 %2").arg(appId, paths.join(QLatin1Char('|'))));
    }
    void clickThumbButton(quint64 id, int buttonId) override
    {
        for (const QVariant &v : thumbButtons().value(QString::number(id)).toList()) {
            const QVariantMap b = v.toMap();
            if (b.value(QStringLiteral("id")).toInt() != buttonId)
                continue;
            if (b.value(QStringLiteral("enabled")).toBool() && !b.value(QStringLiteral("hidden")).toBool()
                && b.value(QStringLiteral("interactive")).toBool())
                writeLog(QStringLiteral("thumb %1 %2").arg(id).arg(buttonId));
            return;
        }
    }
    void launch(QString appId) override
    {
        const QStringList c = appId.split(QLatin1Char(':'));
        if (c.value(0) != QLatin1String("mock"))
            return open(appId, "new", "left");
        if (c.value(1) == QLatin1String("crash"))
            abort();
        if (c.value(1) == QLatin1String("tray")) {
            if (trayCommand)
                trayCommand(c.mid(2));
            return;
        }
        if (c.value(1) == QLatin1String("relist"))
            return relist(c.value(2).toULongLong());
        QStandardItem *item = find(c.value(2).toULongLong());
        if (!item)
            return;
        if (c.value(1) == QLatin1String("title"))
            item->setData(c.value(3), Title);
        else if (c.value(1) == QLatin1String("attention")) {
            item->setData(true, Attention);
            emit attentionRequested(c.value(2).toULongLong()); // like FlashWindowEx: auto-hidden bars peek
        }
        else if (c.value(1) == QLatin1String("progress"))
            setProgressOf(c.value(2), c.value(3), c.value(4).toDouble() / 100);
        else if (c.value(1) == QLatin1String("badge"))
            setBadgeOf(c.value(2), c.mid(3).join(QLatin1Char(':')));
        else if (c.value(1) == QLatin1String("thumbs"))
            setThumbsOf(c.value(2), c.mid(3));
    }
    // Like the Windows provider: hidden windows leave the model (no button)
    // and wait in hiddenWindows.
    void place(quint64 id, int x, int y, int width, int height) override
    {
        writeLog(QStringLiteral("place %1 %2 %3 %4 %5").arg(id).arg(x).arg(y).arg(width).arg(height));
        setHidden(id, false);
        if (find(id))
            activate(id);
    }
    void slideIn(quint64 id, int fromX, int fromY, int x, int y, int width, int height, int durationMs) override
    {
        writeLog(QStringLiteral("place %1 %2 %3 %4 %5 from %6 %7 %8")
                     .arg(id).arg(x).arg(y).arg(width).arg(height).arg(fromX).arg(fromY).arg(durationMs));
        setHidden(id, false);
        if (find(id))
            activate(id);
    }
    void slideAway(quint64 id, int x, int y, int durationMs) override
    {
        writeLog(QStringLiteral("away %1 %2 %3 %4").arg(id).arg(x).arg(y).arg(durationMs));
        setHidden(id, true);
    }
    // The tray's own commands ("mock:tray:..."), set by the plugin.
    std::function<void(const QStringList &)> trayCommand;

    static void writeLog(const QString &line)
    {
        const QString log = qEnvironmentVariable("USHELLNT_MOCK_LOG");
        if (log.isEmpty())
            return;
        QFile f(log);
        if (f.open(QIODevice::Append))
            f.write((line + QLatin1Char('\n')).toUtf8());
    }
    // The list written anew without window `id`, the last one first ("mock:
    // relist:<id>"): what Windows' list does as windows change places. The
    // rows are in the shell before what is in them.
    void relist(quint64 id)
    {
        QList<QStandardItem *> rows;
        for (int i = m_model.rowCount() - 1; i >= 0; --i)
            if (m_model.item(i)->data(WindowId).toULongLong() != id)
                rows.append(m_model.item(i)->clone());
        m_model.setRowCount(int(rows.size()));
        for (int i = 0; i < rows.size(); ++i)
            m_model.setItem(i, rows.at(i));
    }
    void setHidden(quint64 id, bool hidden) override
    {
        QVariantList list = hiddenWindows();
        if (hidden) {
            QStandardItem *item = find(id);
            if (!item)
                return;
            list.append(QVariantMap{{QStringLiteral("windowId"), id},
                                    {QStringLiteral("appId"), item->data(AppId)},
                                    {QStringLiteral("title"), item->data(Title)},
                                    {QStringLiteral("screen"), item->data(Screen)}});
            m_model.removeRow(item->row());
            if (activeWindowId() == id)
                setActiveWindowId(0);
        } else {
            for (qsizetype i = 0; i < list.size(); ++i) {
                const QVariantMap w = list.at(i).toMap();
                if (w.value(QStringLiteral("windowId")).toULongLong() != id)
                    continue;
                addRow(id, w.value(QStringLiteral("appId")).toString(), w.value(QStringLiteral("title")).toString(),
                       w.value(QStringLiteral("screen")).toString());
                list.removeAt(i);
                break;
            }
        }
        setHiddenWindows(list);
    }
    void cycle(QString appId) override
    {
        QList<quint64> mine;
        for (int i = 0; i < m_model.rowCount(); ++i)
            if (m_model.item(i)->data(AppId).toString() == appId)
                mine.append(m_model.item(i)->data(WindowId).toULongLong());
        if (!mine.isEmpty())
            activate(mine[(mine.indexOf(activeWindowId()) + 1) % mine.size()]);
    }

private:
    void setProgressOf(const QString &id, const QString &state, double value)
    {
        QVariantMap map = progress();
        if (state == QLatin1String("none"))
            map.remove(id);
        else
            map.insert(id, QVariantMap{{QStringLiteral("state"), state}, {QStringLiteral("value"), value}});
        setProgress(map);
    }
    void setBadgeOf(const QString &id, const QString &description)
    {
        QVariantMap map = badges();
        if (description.isEmpty()) {
            map.remove(id);
        } else {
            if (!m_badgeDir.isValid())
                return;
            const QString file = m_badgeDir.filePath(QStringLiteral("badge.png"));
            if (!QFile::exists(file)) {
                QImage dot(16, 16, QImage::Format_ARGB32);
                dot.fill(Qt::red);
                dot.save(file);
            }
            map.insert(id, QVariantMap{{QStringLiteral("iconUrl"), QUrl::fromLocalFile(file)},
                                       {QStringLiteral("description"), description}});
        }
        setBadges(map);
    }
    // A coloured square as a button's picture, one file per colour.
    QUrl square(const QString &colour)
    {
        if (!m_badgeDir.isValid())
            return {};
        const QString file = m_badgeDir.filePath(QStringLiteral("thumb-%1.png").arg(QString(colour).remove(QLatin1Char('#'))));
        if (!QFile::exists(file)) {
            QImage image(16, 16, QImage::Format_ARGB32);
            image.fill(QColor(colour));
            image.save(file);
        }
        return QUrl::fromLocalFile(file);
    }
    static QVariantMap thumb(int id, const QUrl &icon, const QString &tooltip)
    {
        return {{QStringLiteral("id"), id},           {QStringLiteral("iconUrl"), icon},
                {QStringLiteral("tooltip"), tooltip}, {QStringLiteral("enabled"), true},
                {QStringLiteral("hidden"), false},    {QStringLiteral("dismiss"), false},
                {QStringLiteral("background"), true}, {QStringLiteral("interactive"), true}};
    }
    // "media", "none", or a change to one button (the commands at the top).
    void setThumbsOf(const QString &id, const QStringList &how)
    {
        QVariantMap map = thumbButtons();
        const QString what = how.value(0);
        if (what == QLatin1String("media")) {
            map.insert(id, QVariantList{thumb(1, square(QStringLiteral("blue")), QStringLiteral("Previous")),
                                        thumb(2, square(QStringLiteral("green")), QStringLiteral("Play")),
                                        thumb(3, square(QStringLiteral("blue")), QStringLiteral("Next"))});
        } else if (what == QLatin1String("none")) {
            map.remove(id);
        } else {
            QVariantList list = map.value(id).toList();
            const int button = how.value(1).toInt();
            for (QVariant &v : list) {
                QVariantMap b = v.toMap();
                if (b.value(QStringLiteral("id")).toInt() != button)
                    continue;
                if (what == QLatin1String("hide"))
                    b.insert(QStringLiteral("hidden"), true);
                else if (what == QLatin1String("disable"))
                    b.insert(QStringLiteral("enabled"), false);
                else if (what == QLatin1String("icon"))
                    b.insert(QStringLiteral("iconUrl"), square(how.value(2)));
                else if (what == QLatin1String("tip"))
                    b.insert(QStringLiteral("tooltip"), how.mid(2).join(QLatin1Char(':')));
                v = b;
            }
            map.insert(id, list);
        }
        setThumbButtons(map);
    }
    void open(const QString &appId, const QString &title, const QString &screen)
    {
        addRow(++m_lastId, appId, title, screen);
    }
    void addRow(quint64 id, const QString &appId, const QString &title, const QString &screen)
    {
        auto *item = new QStandardItem;
        item->setData(id, WindowId);
        item->setData(appId, AppId);
        item->setData(QString(appId).toUpper(), AppName);
        item->setData(title, Title);
        item->setData(QUrl(), IconUrl);
        item->setData(int(Normal), State);
        item->setData(false, Active);
        item->setData(false, Attention);
        item->setData(screen, Screen);
        m_model.appendRow(item);
    }
    void open(const char *a, const char *t, const char *s)
    {
        open(QString::fromLatin1(a), QString::fromLatin1(t), QString::fromLatin1(s));
    }
    void open(const QString &a, const char *t, const char *s)
    {
        open(a, QString::fromLatin1(t), QString::fromLatin1(s));
    }
    QStandardItem *find(quint64 id)
    {
        for (int i = 0; i < m_model.rowCount(); ++i)
            if (m_model.item(i)->data(WindowId).toULongLong() == id)
                return m_model.item(i);
        return nullptr;
    }

    QStandardItemModel m_model;
    quint64 m_lastId = 0;
    QTemporaryDir m_badgeDir;
};

class Apps : public AppsV1_0SimpleSource
{
public:
    Apps()
    {
        for (QStandardItemModel *m : {&m_pinned, &m_installed})
            m->setItemRoleNames({{PinAppId, "appId"}, {PinName, "name"}, {PinIcon, "iconUrl"}});
        setPinned(&m_pinned);
        setInstalled(&m_installed);
        pin(QStringLiteral("app.b"), -1);
        pin(QStringLiteral("app.p"), -1);
        // Installed apps (the Start menu's): for the command palette.
        for (const auto &[id, name] : {std::pair{"app.calc", "Calculator"}, std::pair{"app.notepad", "Notepad"}}) {
            auto *item = new QStandardItem;
            item->setData(QString::fromLatin1(id), PinAppId);
            item->setData(QString::fromLatin1(name), PinName);
            item->setData(QUrl(), PinIcon);
            m_installed.appendRow(item);
        }
    }
    void pin(QString appId, int index) override
    {
        unpin(appId);
        auto *item = new QStandardItem;
        item->setData(appId, PinAppId);
        item->setData(QStringLiteral("pin ") + appId, PinName);
        item->setData(QUrl(), PinIcon);
        m_pinned.insertRow(index < 0 || index > m_pinned.rowCount() ? m_pinned.rowCount() : index, item);
    }
    void unpin(QString appId) override
    {
        for (int i = m_pinned.rowCount() - 1; i >= 0; --i)
            if (m_pinned.item(i)->data(PinAppId).toString() == appId)
                m_pinned.removeRow(i);
    }
    void setInterest(QString, QStringList) override {}

private:
    QStandardItemModel m_pinned;
    QStandardItemModel m_installed;
};

// Never the real device: tests must not change the user's volume. Two
// devices (speakers, the default, and headphones) and two apps.
class Audio : public AudioV1_2SimpleSource
{
public:
    Audio()
    {
        setHasDevice(true);
        setVolume(0.5);
        setHasMicrophone(true);
        setMicrophoneName(QStringLiteral("Mock microphone"));
        m_devices = {QVariantMap{{"id", "mock.speakers"}, {"name", "Mock speakers"}, {"isDefault", true}},
                     QVariantMap{{"id", "mock.headphones"}, {"name", "Mock headphones"}, {"isDefault", false}}};
        m_apps = {QVariantMap{{"sessionId", "s1"}, {"appId", "app.music"}, {"name", "Music"}, {"iconUrl", QUrl()},
                              {"volume", 0.8}, {"muted", false}, {"active", true}},
                  QVariantMap{{"sessionId", "s2"}, {"appId", "app.chat"}, {"name", "Chat"}, {"iconUrl", QUrl()},
                              {"volume", 0.5}, {"muted", false}, {"active", false}}};
        // USHELLNT_MOCK_AUDIO_APPS=<n> (at most 200): n more sessions, "x1"
        // ... "xn", for a mixer longer than its card (tst_widgets).
        const int more = qBound(0, qEnvironmentVariableIntValue("USHELLNT_MOCK_AUDIO_APPS"), 200);
        for (int i = 1; i <= more; ++i)
            m_apps << QVariantMap{{"sessionId", QStringLiteral("x%1").arg(i)}, {"appId", QStringLiteral("app.extra%1").arg(i)},
                                  {"name", QStringLiteral("Extra %1").arg(i)}, {"iconUrl", QUrl()},
                                  {"volume", 0.5}, {"muted", false}, {"active", false}};
        publish();
    }
    void requestVolume(double volume) override { setVolume(qBound(0.0, volume, 1.0)); }
    void stepVolume(double delta) override { requestVolume(volume() + delta); }
    void requestMuted(bool muted) override { setMuted(muted); }
    void requestMicrophoneMuted(bool muted) override { setMicrophoneMuted(muted); }
    void setDefaultDevice(QString id) override
    {
        for (QVariant &v : m_devices) {
            QVariantMap d = v.toMap();
            d.insert("isDefault", d.value("id").toString() == id);
            v = d;
        }
        publish();
    }
    void requestAppVolume(QString sessionId, double volume) override { change(sessionId, "volume", qBound(0.0, volume, 1.0)); }
    void requestAppMuted(QString sessionId, bool muted) override { change(sessionId, "muted", muted); }

private:
    void change(const QString &sessionId, const char *key, const QVariant &value)
    {
        for (QVariant &v : m_apps) {
            QVariantMap a = v.toMap();
            if (a.value("sessionId").toString() == sessionId) {
                a.insert(QString::fromLatin1(key), value);
                v = a;
            }
        }
        publish();
    }
    void publish()
    {
        for (const QVariant &v : std::as_const(m_devices))
            if (v.toMap().value("isDefault").toBool())
                setDeviceName(v.toMap().value("name").toString());
        setDevices(m_devices);
        setApps(m_apps);
    }

    QVariantList m_devices;
    QVariantList m_apps;
};

// A music player: "First song" by "Mock Artist", playing, 30 s into 3:20,
// with a red cover. Next / previous walk through three songs; pause and
// play keep the position honest.
class Media : public MediaV1_0SimpleSource
{
public:
    Media()
    {
        QImage cover(64, 64, QImage::Format_RGB32);
        cover.fill(QColor("#c0392b"));
        m_cover = QDir(m_dir.path()).absoluteFilePath(QStringLiteral("cover.png"));
        cover.save(m_cover);
        m_sessions.setItemRoleNames({{Qt::UserRole + 1, "sourceAppId"}, {Qt::UserRole + 2, "sourceAppName"},
                                     {Qt::UserRole + 3, "title"}, {Qt::UserRole + 4, "artist"},
                                     {Qt::UserRole + 5, "status"}, {Qt::UserRole + 6, "current"}});
        setSessions(&m_sessions);
        setHasSession(true);
        setSourceAppId(QStringLiteral("mock.player"));
        setSourceAppName(QStringLiteral("Mock Player"));
        setArtist(QStringLiteral("Mock Artist"));
        setAlbum(QStringLiteral("Mock Album"));
        setArtworkUrl(QUrl::fromLocalFile(m_cover));
        setDurationMs(200000);
        setCanPlay(true);
        setCanPause(true);
        setCanNext(true);
        setCanPrevious(true);
        setCanSeek(true);
        show(0, 30000, Playing);
    }
    // play() and selectSession() also write "media play" and "media select
    // <id>" to USHELLNT_MOCK_LOG.
    void play() override
    {
        Windows::writeLog(QStringLiteral("media play"));
        show(m_track, position(), Playing);
    }
    void pause() override { show(m_track, position(), Paused); }
    void playPause() override { status() == Playing ? pause() : play(); }
    void next() override { show((m_track + 1) % 3, 0, Playing); }
    void previous() override { show((m_track + 2) % 3, 0, Playing); }
    void seek(qint64 ms) override { show(m_track, qBound<qint64>(0, ms, durationMs()), PlaybackStatus(status())); }
    void selectSession(QString id) override { Windows::writeLog(QStringLiteral("media select ") + id); }

private:
    qint64 position() const
    {
        if (status() != Playing)
            return positionMs();
        return positionMs() + positionTime().msecsTo(QDateTime::currentDateTimeUtc());
    }
    void show(int track, qint64 ms, PlaybackStatus status)
    {
        static const char *titles[] = {"First song", "Second song", "Third song"};
        m_track = track;
        setTitle(QString::fromLatin1(titles[track]));
        setPositionMs(ms);
        setPositionTime(QDateTime::currentDateTimeUtc());
        setStatus(status);
        m_sessions.clear();
        auto *item = new QStandardItem;
        item->setData(sourceAppId(), Qt::UserRole + 1);
        item->setData(sourceAppName(), Qt::UserRole + 2);
        item->setData(title(), Qt::UserRole + 3);
        item->setData(artist(), Qt::UserRole + 4);
        item->setData(int(status), Qt::UserRole + 5);
        item->setData(true, Qt::UserRole + 6);
        m_sessions.appendRow(item);
    }

    QTemporaryDir m_dir;
    QString m_cover;
    QStandardItemModel m_sessions;
    int m_track = 0;
};

// Two monitors, one on each test screen; never the real displays.
class Brightness : public BrightnessV1_0SimpleSource
{
public:
    Brightness()
    {
        m_list = {QVariantMap{{"id", "d1"}, {"name", "Mock left"}, {"brightness", 0.6}, {"screen", "left"}, {"internal", false}},
                  QVariantMap{{"id", "d2"}, {"name", "Mock right"}, {"brightness", 0.3}, {"screen", "right"}, {"internal", false}}};
        setDisplays(m_list);
    }
    void setBrightness(QString id, double value) override
    {
        for (QVariant &v : m_list) {
            QVariantMap d = v.toMap();
            if (d.value("id").toString() == id) {
                d.insert("brightness", qBound(0.0, value, 1.0));
                v = d;
            }
        }
        setDisplays(m_list);
    }
    void stepBrightness(QString id, double delta) override
    {
        for (const QVariant &v : std::as_const(m_list))
            if (v.toMap().value("id").toString() == id)
                setBrightness(id, v.toMap().value("brightness").toDouble() + delta);
    }

private:
    QVariantList m_list;
};

// A laptop running low: 15 %, on battery, 1.5 h left.
class Power : public PowerV1_0SimpleSource
{
public:
    Power()
    {
        setHasBattery(true);
        setBatteryPercent(15);
        setSecondsLeft(5400);
    }
};

// Three icons: a coloured one, a white-only one (made for a dark taskbar)
// and a hidden one. Every action writes itself into the icon's tooltip
// ("contextMenu -1,-1"), so a test can see what reached the app.
class Tray : public TrayV1_1SimpleSource
{
public:
    Tray()
    {
        add(QStringLiteral("mock.chat#1"), QStringLiteral("Chat"), QStringLiteral("Chat\n2 unread"), Qt::red, false);
        add(QStringLiteral("mock.cloud#1"), QStringLiteral("Cloud"), QStringLiteral("Cloud"), Qt::white, false);
        add(QStringLiteral("mock.hidden#1"), QStringLiteral("Hidden"), QStringLiteral("Hidden"), Qt::blue, true);
        setIcons(m_list);
    }
    void activate(QString id, int x, int y) override { record(id, "activate", x, y); }
    void doubleClick(QString id, int x, int y) override { record(id, "doubleClick", x, y); }
    void middleClick(QString id, int x, int y) override { record(id, "middleClick", x, y); }
    void contextMenu(QString id, int x, int y) override { record(id, "contextMenu", x, y); }
    void wheel(QString id, int delta) override { record(id, "wheel", delta, 0); }
    void hover(QString, bool, int, int) override {}
    void command(const QStringList &c)
    {
        const QString id = c.value(1);
        if (c.value(0) == QLatin1String("attention")) {
            change(id, "attention", true);
        } else if (c.value(0) == QLatin1String("blink")) {
            change(id, "blinking", true);
        } else if (c.value(0) == QLatin1String("tip")) {
            change(id, "tooltip", c.mid(2).join(QLatin1Char(':')));
        } else if (c.value(0) == QLatin1String("showtip")) {
            change(id, "showTip", c.value(2) == QLatin1String("1"));
        } else if (c.value(0) == QLatin1String("add")) {
            add(id, c.value(2), c.value(2), Qt::green, false);
            setIcons(m_list);
        } else if (c.value(0) == QLatin1String("apps")) {
            QStringList ids;
            for (const QVariant &v : std::as_const(m_list))
                if (v.toMap().value("iconId").toString() == id)
                    ids = v.toMap().value("appIds").toStringList();
            if (!ids.contains(c.value(2)))
                ids << c.value(2);
            change(id, "appIds", ids);
        }
    }

private:
    void change(const QString &id, const char *key, const QVariant &value)
    {
        for (QVariant &v : m_list) {
            QVariantMap m = v.toMap();
            if (m.value("iconId").toString() == id) {
                m.insert(QLatin1String(key), value);
                v = m;
            }
        }
        setIcons(m_list);
    }
    void add(const QString &id, const QString &name, const QString &tip, const QColor &colour, bool hidden)
    {
        QImage image(16, 16, QImage::Format_ARGB32);
        image.fill(Qt::transparent);
        for (int y = 3; y < 13; ++y)
            for (int x = 3; x < 13; ++x)
                image.setPixelColor(x, y, colour);
        const QString file = QDir(m_dir.path()).absoluteFilePath(QString(id).replace('#', '-') + ".png");
        image.save(file);
        m_list.append(QVariantMap{{"iconId", id}, {"appId", id.section('#', 0, 0)}, {"appName", name},
                                  {"tooltip", tip}, {"iconUrl", QUrl::fromLocalFile(file)},
                                  {"monochrome", colour == Qt::white}, {"blinking", false}, {"hidden", hidden},
                                  {"appIds", QStringList{id.section('#', 0, 0)}}, {"attention", false}});
    }
    void record(const QString &id, const char *what, int x, int y)
    {
        for (QVariant &v : m_list) {
            QVariantMap m = v.toMap();
            if (m.value("iconId").toString() == id) {
                m.insert("tooltip", QStringLiteral("%1 %2,%3").arg(QLatin1String(what)).arg(x).arg(y));
                v = m;
            }
        }
        setIcons(m_list);
    }

    QTemporaryDir m_dir;
    QVariantList m_list;
};

} // namespace

class MockPlugin : public QObject, public UShellNT::ProviderPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID UShellNT_ProviderPlugin_iid)
    Q_INTERFACES(UShellNT::ProviderPlugin)

public:
    bool start(QRemoteObjectHostBase *host, const QJsonObject &) override
    {
        const int delay = qBound(0, qEnvironmentVariableIntValue("USHELLNT_MOCK_START_DELAY_MS"), 10000);
        if (delay > 0)
            QThread::msleep(delay);
        m_windows.trayCommand = [this](const QStringList &c) { m_tray.command(c); };
        return host->enableRemoting<WindowsV1_0SourceAPI>(&m_windows) &&
               host->enableRemoting<WindowsV1_1SourceAPI>(&m_windows) &&
               host->enableRemoting<WindowsV1_2SourceAPI>(&m_windows) &&
               host->enableRemoting<WindowsV1_3SourceAPI>(&m_windows) &&
               host->enableRemoting<WindowsV1_4SourceAPI>(&m_windows) &&
               host->enableRemoting<WindowsV1_5SourceAPI>(&m_windows) &&
               host->enableRemoting<WindowsV1_6SourceAPI>(&m_windows) &&
               host->enableRemoting<WindowsV1_7SourceAPI>(&m_windows) &&
               host->enableRemoting<AppsV1_0SourceAPI>(&m_apps) &&
               host->enableRemoting<AudioV1_0SourceAPI>(&m_audio) &&
               host->enableRemoting<AudioV1_1SourceAPI>(&m_audio) &&
               host->enableRemoting<AudioV1_2SourceAPI>(&m_audio) &&
               host->enableRemoting<MediaV1_0SourceAPI>(&m_media) &&
               host->enableRemoting<BrightnessV1_0SourceAPI>(&m_brightness) &&
               host->enableRemoting<PowerV1_0SourceAPI>(&m_power) &&
               host->enableRemoting<TrayV1_0SourceAPI>(&m_tray) &&
               host->enableRemoting<TrayV1_1SourceAPI>(&m_tray);
    }

private:
    Windows m_windows;
    Apps m_apps;
    Audio m_audio;
    Media m_media;
    Brightness m_brightness;
    Power m_power;
    Tray m_tray;
};

#include "mock.moc"
