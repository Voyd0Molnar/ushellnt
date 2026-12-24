// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Provider of notifications/1.1 (and 1.0, for an older shell): what is in
// Windows' notification list now, for the shell's notification centre
// (core/host/notices.h keeps the history, the search and the rules), and
// taking one out of that list when the user dismisses it in the centre
// (remove: UserNotificationListener::RemoveNotification, only while
// "allowed"; a refusal logged with its HRESULT only, the list read again).
//
// Windows: UserNotificationListener (C++/WinRT), which only an app with
// package identity may use - the Store package. Without it the access is
// "store-only" and nothing else happens (no calls, no warnings); the shell
// does not even start this provider then. With it, on a thread of its own
// (a multi-threaded apartment, where waiting on an async call is allowed):
// the access status, and while it is "allowed" the toasts in Windows' list
// (GetNotificationsAsync) - the app's AppUserModelID, name and logo, the
// ToastGeneric binding's text lines (the first is the title). Each field is
// read on its own: an app whose name or logo Windows refuses keeps its
// notification with a fallback (notificationlist.h). Toasts of our own
// package are left out (they would only echo back).
//
// When to look (NotificationList::Poller): 5 s after a change, 10 s while
// nothing changes. Not "allowed": only the access, every minute - Windows'
// list is not asked for. All at the machine's pace (UShellNT::Pace: doubled
// on battery, nothing read while nobody sees the session).
//
// NEVER subscribe to UserNotificationListener's change event. From a desktop
// app the call takes Windows' own notification service down with it
// (WpnUserService, a fault in wpncore.dll in the same second; we get
// 0x800706be, "the call failed", which looks like a plain refusal). Windows
// starts it again a few times and then gives up: no program's notifications
// until the user signs in again. Seen on Windows 11 26100 at every start of
// the packages up to 0.1.0.5 (2026-12-22).
//
// Asking for access: Windows' question needs a single-threaded apartment
// with a window to belong to, so the shell asks itself (Notices, on its GUI
// thread) and then calls requestAccess(), which here only reads the access
// and the list again at once. Every WinRT call is caught; a failing one is
// logged once with its HRESULT (never a notification's text).
//
// The apps' logos are cached in <state>/notifications/icons/. Never sent
// anywhere.
//
// USHELLNT_NOTIFICATIONS_FAKE names a JSON file standing in for Windows
// (tests): { access: "allowed" (the default) | "not-asked" | "denied" | ...,
// notifications: [ { id, appId, appName, iconUrl, title, body, time } ] },
// read every 100 ms on every system (the ids get an "f" in front).
// requestAccess() appends "request access" to <file>.log and, when the
// access is "not-asked", writes "allowed" into the file - the user said yes.
// remove(id) appends "remove <id>" (the id as sent) to <file>.log and, while
// "allowed", takes that notification out of the file - Windows' list lost
// it; with "removeFails": true in the file it appends "remove <id> refused"
// instead and leaves it there, as a Windows that refuses would.

#include <ushellnt/pace.h>
#include <ushellnt/provider.h>

#include "notificationlist.h"
#include "rep_notifications_1_0_source.h"
#include "rep_notifications_1_1_source.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QRemoteObjectHostBase>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QThread>
#include <QTimer>
#include <QUrl>

#include <memory>
#include <vector>

#ifdef Q_OS_WIN
#  include "shellstate.h"
#  include <windows.h>
#  include <appmodel.h>
#  include <winrt/Windows.ApplicationModel.h>
#  include <winrt/Windows.Foundation.h>
#  include <winrt/Windows.Foundation.Collections.h>
#  include <winrt/Windows.Foundation.Metadata.h>
#  include <winrt/Windows.Storage.Streams.h>
#  include <winrt/Windows.UI.Notifications.h>
#  include <winrt/Windows.UI.Notifications.Management.h>
#endif

namespace {

using NotificationList::cut;
using NotificationList::kMaxBody;
using NotificationList::kMaxName;
using NotificationList::kMaxTitle;

QString fakeFile()
{
    return qEnvironmentVariable("USHELLNT_NOTIFICATIONS_FAKE");
}

QJsonObject readJson(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
}

void writeJson(const QString &path, const QJsonObject &o)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile f(path);
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(o).toJson(QJsonDocument::Compact));
        f.commit();
    }
}

void logFake(const QString &line)
{
    QFile f(fakeFile() + QStringLiteral(".log"));
    if (f.open(QIODevice::Append))
        f.write(line.toUtf8() + '\n');
}

#ifdef Q_OS_WIN
namespace wf = winrt::Windows::Foundation;
namespace wss = winrt::Windows::Storage::Streams;
namespace wun = winrt::Windows::UI::Notifications;
namespace wunm = winrt::Windows::UI::Notifications::Management;

// An app's logo of at most this many bytes (a logo of megabytes is not a logo).
constexpr uint32_t kMaxLogo = 1024 * 1024;

// The shell's state folder (as ShellState::dir()), then notifications/ (the logos).
QString dataDir()
{
    QString path = qEnvironmentVariable("USHELLNT_STATE_DIR");
    if (path.isEmpty())
        path = QDir(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)).absoluteFilePath(QStringLiteral("uShellNT"));
    path = QDir(path).absoluteFilePath(QStringLiteral("notifications"));
    QDir().mkpath(path);
    return path;
}

QString fromH(const winrt::hstring &s)
{
    return QString::fromWCharArray(s.c_str(), int(s.size()));
}

QString accessName(wunm::UserNotificationListenerAccessStatus s)
{
    switch (s) {
    case wunm::UserNotificationListenerAccessStatus::Allowed:
        return QStringLiteral("allowed");
    case wunm::UserNotificationListenerAccessStatus::Denied:
        return QStringLiteral("denied");
    default:
        return QStringLiteral("not-asked");
    }
}

// Our own package's family name ("" when not packaged): its apps'
// AppUserModelIDs are "<family>!<app>", left out of the list.
QString familyName()
{
    UINT32 length = 0;
    if (GetCurrentPackageFamilyName(&length, nullptr) != ERROR_INSUFFICIENT_BUFFER || length == 0)
        return QString();
    std::wstring name(length, L'\0');
    if (GetCurrentPackageFamilyName(&length, name.data()) != ERROR_SUCCESS)
        return QString();
    return QString::fromWCharArray(name.c_str());
}

// One UserNotification for NotificationList::readItem(): every getter may
// throw an hresult_error (Windows refuses some apps' details). Or it gives
// nothing (null) where the documentation promises an object: a call on that
// is no exception but an access violation, the end of the provider - so
// each step is looked at before the next.
struct WinItem
{
    const wun::UserNotification &n;

    quint32 id() const { return n.Id(); }
    qint64 timeMs() const
    {
        // winrt::clock counts 100 ns from 1601 (as FILETIME): to ms since 1970.
        const qint64 ticks = qint64(n.CreationTime().time_since_epoch().count());
        return (ticks - 116444736000000000LL) / 10000;
    }
    QString appId() const
    {
        const auto info = n.AppInfo();
        return info ? fromH(info.AppUserModelId()) : QString();
    }
    QString appName() const
    {
        const auto info = n.AppInfo();
        const auto shown = info ? info.DisplayInfo() : nullptr;
        return shown ? fromH(shown.DisplayName()) : QString();
    }
    QStringList lines() const
    {
        QStringList out;
        const auto toast = n.Notification();
        const auto visual = toast ? toast.Visual() : nullptr;
        if (!visual)
            return out;
        if (const auto binding = visual.GetBinding(wun::KnownNotificationBindings::ToastGeneric()))
            for (const auto &t : binding.GetTextElements()) {
                out << fromH(t.Text());
                if (out.size() >= NotificationList::kMaxLines)
                    break;
            }
        return out;
    }
};

// Windows' list as a NotificationList::Source.
class WinSource : public NotificationList::Source
{
public:
    QString access() override
    {
        if (!present())
            return QStringLiteral("unsupported");
        return accessName(wunm::UserNotificationListener::Current().GetAccessStatus());
    }
    QVariantList list() override
    {
        QVariantList items;
        const auto all = wunm::UserNotificationListener::Current().GetNotificationsAsync(wun::NotificationKinds::Toast).get();
        for (const wun::UserNotification &n : all) {
            const QVariantMap item = NotificationList::readItem(WinItem{n}, [this, &n](const QString &appId) { return logo(appId, n); });
            if (!item.isEmpty())
                items.append(item);
        }
        return items;
    }
    void remove(quint32 id) override
    {
        if (present())
            wunm::UserNotificationListener::Current().RemoveNotification(id);
    }
    QString error() override
    {
        try {
            throw;
        } catch (const winrt::hresult_error &e) {
            return QStringLiteral("0x%1").arg(quint32(e.code()), 8, 16, QLatin1Char('0'));
        } catch (...) {
            return QStringLiteral("an unknown error");
        }
    }

private:
    bool present()
    {
        if (!m_checked) {
            m_checked = true;
            m_present = winrt::Windows::Foundation::Metadata::ApiInformation::IsTypePresent(
                L"Windows.UI.Notifications.Management.UserNotificationListener");
        }
        return m_present;
    }

    // The app's logo as a file in the cache: tried once a session per app.
    QString logo(const QString &appId, const wun::UserNotification &n)
    {
        const QString path = QDir(dataDir()).absoluteFilePath(
            QStringLiteral("icons/") + QString::fromLatin1(QCryptographicHash::hash(appId.toUtf8(), QCryptographicHash::Sha1).toHex().left(16))
            + QStringLiteral(".png"));
        if (QFile::exists(path))
            return QUrl::fromLocalFile(path).toString();
        if (m_noLogo.contains(appId))
            return QString();
        m_noLogo.insert(appId);
        try {
            // Some app's toast has no logo to give, only a null (the packaged
            // provider ended here on every start, VM 2026-12-19 to 21).
            const auto info = n.AppInfo();
            const auto shown = info ? info.DisplayInfo() : nullptr;
            const auto picture = shown ? shown.GetLogo(wf::Size{64, 64}) : nullptr;
            if (!picture)
                return QString();
            const wss::IRandomAccessStreamWithContentType stream = picture.OpenReadAsync().get();
            if (!stream)
                return QString();
            const uint64_t streamSize = stream.Size();
            if (streamSize == 0 || streamSize > kMaxLogo)
                return QString();
            const uint32_t size = uint32_t(streamSize);
            wss::DataReader reader(stream);
            reader.LoadAsync(size).get();
            std::vector<uint8_t> bytes(size);
            reader.ReadBytes(bytes);
            QDir().mkpath(QFileInfo(path).absolutePath());
            QSaveFile f(path);
            if (f.open(QIODevice::WriteOnly)) {
                f.write(reinterpret_cast<const char *>(bytes.data()), qint64(bytes.size()));
                if (f.commit()) {
                    m_noLogo.remove(appId);
                    return QUrl::fromLocalFile(path).toString();
                }
            }
        } catch (const winrt::hresult_error &) {
        }
        return QString();
    }

    bool m_checked = false;
    bool m_present = false;
    QSet<QString> m_noLogo;
};

// Reads Windows' list on its own thread (a multi-threaded apartment) and
// hands it over.
class Listener : public QObject
{
    Q_OBJECT

public:
    // On the thread, once it runs.
    void begin()
    {
        try {
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
        } catch (const winrt::hresult_error &) {
            // Already initialised on this thread: fine.
        }
        m_poller = std::make_unique<NotificationList::Poller>(m_source, familyName());
        m_timer = new QTimer(this);
        m_timer->setSingleShot(true);
        connect(m_timer, &QTimer::timeout, this, &Listener::tick);
        poll();
    }
    // On the thread, before it ends.
    Q_INVOKABLE void stop()
    {
        m_stopped = true;
        if (m_timer)
            m_timer->stop();
    }

    // A read now: the timer, or the shell (asked for access, the centre opened).
    Q_INVOKABLE void poll()
    {
        if (m_stopped || !m_poller)
            return;
        NotificationList::Poller::Result r;
        try {
            r = m_poller->poll();
        } catch (...) {
            // Nothing may leave a slot: Qt would end the provider.
            r.access = m_poller->access();
            r.failed = true;
            r.error = QStringLiteral("an unknown error");
        }
        if (r.failed)
            warnOnce(r.error);
        m_timer->start(UShellNT::Pace::interval(r.nextMs, UShellNT::Pace::saving()));
        emit gathered(r.access, r.items);
    }

    // The user dismissed it in the shell's centre: out of Windows' list as
    // well, then the list read again (what is left). The shell has already
    // taken it out of its own centre, whatever Windows says.
    Q_INVOKABLE void remove(const QString &id)
    {
        if (m_stopped || !m_poller)
            return;
        QString error;
        bool asked = false;
        try {
            asked = m_poller->remove(id, &error);
        } catch (...) {
            error = QStringLiteral("an unknown error"); // nothing may leave a slot
        }
        if (!asked && !error.isEmpty() && !m_warnedRemove) {
            // Once: a "Clear all" of old ones Windows no longer has must not
            // fill the log. The code only, never the notification.
            m_warnedRemove = true;
            qWarning("notifications: Windows refused taking one out of its list: %s", qPrintable(error));
        }
        poll();
    }

signals:
    void gathered(const QString &access, const QVariantList &items);

private:
    // The timer: nothing read while nobody sees the session, a look again soon.
    void tick()
    {
        if (UShellNT::Pace::away()) {
            m_timer->start(UShellNT::Pace::interval(NotificationList::Poller::kFirstMs, false, true));
            return;
        }
        poll();
    }

    // Once: a broken call every few seconds must not fill the log. Only the
    // call's error code, never what a notification says.
    void warnOnce(const QString &error)
    {
        if (m_warned)
            return;
        m_warned = true;
        qWarning("notifications: Windows refused reading its list: %s", qPrintable(error));
    }

    WinSource m_source;
    std::unique_ptr<NotificationList::Poller> m_poller;
    QTimer *m_timer = nullptr;
    bool m_warned = false;
    bool m_warnedRemove = false;
    bool m_stopped = false;
};
#endif

// One object, published as 1.0 and 1.1 (sdk/interfaces/README.md, rule 2).
class Notifications : public NotificationsV1_1SimpleSource
{
public:
    Notifications()
    {
        setAccess(QStringLiteral("unsupported"));
        if (!fakeFile().isEmpty()) {
            m_fakePoll.setInterval(100);
            QObject::connect(&m_fakePoll, &QTimer::timeout, this, [this] { pollFake(); });
            m_fakePoll.start();
            pollFake();
        } else {
#ifdef Q_OS_WIN
            if (ShellState::packaged())
                startListener();
            else
                setAccess(QStringLiteral("store-only"));
#endif
        }
    }
    ~Notifications() override
    {
#ifdef Q_OS_WIN
        if (m_thread) {
            // Queued, not blocking: a read hanging in GetNotificationsAsync
            // must not hang the provider's exit. stop() runs before the
            // quit (posted first). A thread still busy after 5 s is left
            // as it is - deleting its objects under it would crash; the
            // process is ending anyway.
            QMetaObject::invokeMethod(m_listener, "stop", Qt::QueuedConnection);
            m_thread->quit();
            if (m_thread->wait(5000)) {
                delete m_listener;
                delete m_thread;
            }
        }
#endif
    }

    void requestAccess() override
    {
        if (!fakeFile().isEmpty()) {
            logFake(QStringLiteral("request access"));
            QJsonObject o = readJson(fakeFile());
            if (o.value(QStringLiteral("access")).toString() == QLatin1String("not-asked")) {
                o.insert(QStringLiteral("access"), QStringLiteral("allowed"));
                writeJson(fakeFile(), o);
            }
            return;
        }
#ifdef Q_OS_WIN
        // The shell has asked Windows (its GUI thread is the single-threaded
        // apartment with a window the question needs): read the answer now.
        if (m_listener)
            QMetaObject::invokeMethod(m_listener, "poll", Qt::QueuedConnection);
#endif
    }

    void remove(QString id) override
    {
        if (id.isEmpty() || id.size() > 64)
            return; // no id of ours is longer
        if (!fakeFile().isEmpty()) {
            removeFake(id);
            return;
        }
#ifdef Q_OS_WIN
        // On the listener's thread (the multi-threaded apartment the
        // listener lives in), never blocking this one.
        if (m_listener)
            QMetaObject::invokeMethod(m_listener, "remove", Qt::QueuedConnection, Q_ARG(QString, id));
#endif
    }

private:
    // The stand-in's Windows: "remove <id>" logged; while "allowed" the
    // notification taken out of the file, unless the file says Windows refuses.
    void removeFake(const QString &id)
    {
        QJsonObject o = readJson(fakeFile());
        if (o.value(QStringLiteral("access")).toString(QStringLiteral("allowed")) != QLatin1String("allowed"))
            return;
        if (o.value(QStringLiteral("removeFails")).toBool()) {
            logFake(QStringLiteral("remove %1 refused").arg(id));
            return;
        }
        logFake(QStringLiteral("remove %1").arg(id));
        if (!id.startsWith(QLatin1Char('f')))
            return;
        const QString own = id.mid(1); // the file's id ("f" in front when sent)
        QJsonArray kept;
        for (const QJsonValue &v : o.value(QStringLiteral("notifications")).toArray())
            if (v.toObject().value(QStringLiteral("id")).toVariant().toString() != own)
                kept.append(v);
        o.insert(QStringLiteral("notifications"), kept);
        writeJson(fakeFile(), o);
        pollFake();
    }

#ifdef Q_OS_WIN
    void startListener()
    {
        setAccess(QStringLiteral("not-asked"));
        m_thread = new QThread;
        m_listener = new Listener;
        m_listener->moveToThread(m_thread);
        QObject::connect(m_thread, &QThread::started, m_listener, &Listener::begin);
        QObject::connect(m_listener, &Listener::gathered, this, [this](const QString &access, const QVariantList &items) {
            setAccess(access);
            publish(access == QLatin1String("allowed") ? items : QVariantList());
        });
        m_thread->start();
    }
#endif

    void pollFake()
    {
        const QJsonObject o = readJson(fakeFile());
        const QString access = o.value(QStringLiteral("access")).toString(QStringLiteral("allowed"));
        setAccess(access);
        QVariantList items;
        if (access == QLatin1String("allowed"))
            for (const QJsonValue &v : o.value(QStringLiteral("notifications")).toArray()) {
                QVariantMap m = v.toObject().toVariantMap();
                m.insert(QStringLiteral("id"), QStringLiteral("f") + m.value(QStringLiteral("id")).toString());
                m.insert(QStringLiteral("time"), m.value(QStringLiteral("time")).toLongLong());
                m.insert(QStringLiteral("title"), cut(m.value(QStringLiteral("title")).toString(), kMaxTitle));
                m.insert(QStringLiteral("body"), cut(m.value(QStringLiteral("body")).toString(), kMaxBody));
                m.insert(QStringLiteral("appName"), cut(m.value(QStringLiteral("appName")).toString(), kMaxName));
                items.append(m);
            }
        publish(items);
    }

    // Oldest first, one per id; a change only when something did.
    void publish(const QVariantList &items)
    {
        const QVariantList now = NotificationList::ordered(NotificationList::tidy(items));
        if (now != notifications())
            setNotifications(now);
    }

    QTimer m_fakePoll;
#ifdef Q_OS_WIN
    QThread *m_thread = nullptr;
    Listener *m_listener = nullptr;
#endif
};

} // namespace

class NotificationsPlugin : public QObject, public UShellNT::ProviderPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID UShellNT_ProviderPlugin_iid)
    Q_INTERFACES(UShellNT::ProviderPlugin)

public:
    bool start(QRemoteObjectHostBase *host, const QJsonObject &) override
    {
        return host->enableRemoting<NotificationsV1_0SourceAPI>(&m_notifications)
               && host->enableRemoting<NotificationsV1_1SourceAPI>(&m_notifications);
    }

private:
    Notifications m_notifications;
};

#include "notifications.moc"
