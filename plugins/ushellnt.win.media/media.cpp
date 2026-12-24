// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// media/1 from Windows' media sessions (GlobalSystemMediaTransportControls:
// what the volume flyout's media card shows). Every WinRT call runs on a
// worker thread of its own in the multithreaded apartment - waiting on an
// async operation is not allowed on Qt's (single-threaded) one. Session
// events ask the worker to read again; the worker hands a plain snapshot
// to the main thread, which publishes it. The current session is the one
// the user picked, else Windows' current one.

#include <ushellnt/provider.h>
#include <ushellnt/lrucache.h>
#include <ushellnt/workerthread.h>

#include "hermetic.h"
#include "rep_media_1_0_source.h"
#include "winshell.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QImage>
#include <QLoggingCategory>
#include <QMutex>
#include <QRemoteObjectHostBase>
#include <QStandardItemModel>
#include <QStandardPaths>
#include <QThread>
#include <QTimeZone>
#include <QUrl>

#include <atomic>
#include <chrono>
#include <vector>

#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Media.Control.h>
#include <winrt/Windows.Storage.Streams.h>

Q_LOGGING_CATEGORY(lcMedia, "ushellnt.media")

namespace {

using namespace winrt::Windows::Media::Control;
using winrt::Windows::Storage::Streams::DataReader;

using Manager = GlobalSystemMediaTransportControlsSessionManager;
using Session = GlobalSystemMediaTransportControlsSession;
using Status = GlobalSystemMediaTransportControlsSessionPlaybackStatus;

// media/1's PlaybackStatus.
int statusOf(Status s)
{
    switch (s) {
    case Status::Playing: return 1;
    case Status::Paused: return 2;
    case Status::Changing: return 3;
    default: return 0;
    }
}

qint64 msOf(winrt::Windows::Foundation::TimeSpan t)
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(t).count();
}

// Lives on its own thread, in the multithreaded apartment.
class Worker : public QObject
{
    Q_OBJECT

public:
    QString picked; // AUMID the user chose; guarded by m_lock
    QMutex lock;

    void start()
    {
        try {
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
        } catch (const winrt::hresult_error &) {
            // Already initialised on this thread: fine.
        }
        try {
            m_manager = Manager::RequestAsync().get();
        } catch (const winrt::hresult_error &e) {
            qCWarning(lcMedia).noquote() << "no media sessions:" << QString::fromWCharArray(e.message().c_str());
            emit snapshot(QVariantMap());
            return;
        }
        m_sessionsChanged = m_manager.SessionsChanged(winrt::auto_revoke, [this](auto &&, auto &&) { later(true); });
        m_currentChanged = m_manager.CurrentSessionChanged(winrt::auto_revoke, [this](auto &&, auto &&) { later(true); });
        subscribe();
        refresh();
    }

    // Commands: 0 play, 1 pause, 2 play/pause, 3 next, 4 previous.
    void command(int which)
    {
        const Session s = current();
        if (!s)
            return;
        try {
            switch (which) {
            case 0: s.TryPlayAsync(); break;
            case 1: s.TryPauseAsync(); break;
            case 2: s.TryTogglePlayPauseAsync(); break;
            case 3: s.TrySkipNextAsync(); break;
            case 4: s.TrySkipPreviousAsync(); break;
            }
        } catch (const winrt::hresult_error &) {
        }
    }
    void seek(qint64 ms)
    {
        if (const Session s = current()) {
            try {
                s.TryChangePlaybackPositionAsync(ms * 10000); // 100 ns ticks
            } catch (const winrt::hresult_error &) {
            }
        }
    }
    // Reads everything again (queued from events; coalesced).
    void refresh()
    {
        m_pending = false;
        if (m_resubscribe.exchange(false))
            subscribe();
        QVariantMap snap;
        const Session s = current();
        QVariantList sessions;
        try {
            for (const Session &each : m_manager.GetSessions()) {
                QVariantMap row;
                row.insert(QStringLiteral("aumid"), QString::fromWCharArray(each.SourceAppUserModelId().c_str()));
                row.insert(QStringLiteral("status"), statusOf(each.GetPlaybackInfo().PlaybackStatus()));
                try {
                    const auto props = each.TryGetMediaPropertiesAsync().get();
                    row.insert(QStringLiteral("title"), QString::fromWCharArray(props.Title().c_str()));
                    row.insert(QStringLiteral("artist"), QString::fromWCharArray(props.Artist().c_str()));
                } catch (const winrt::hresult_error &) {
                }
                row.insert(QStringLiteral("current"), s && each.SourceAppUserModelId() == s.SourceAppUserModelId());
                sessions.append(row);
            }
        } catch (const winrt::hresult_error &) {
        }
        snap.insert(QStringLiteral("sessions"), sessions);
        if (s) {
            try {
                snap.insert(QStringLiteral("aumid"), QString::fromWCharArray(s.SourceAppUserModelId().c_str()));
                const auto props = s.TryGetMediaPropertiesAsync().get();
                snap.insert(QStringLiteral("title"), QString::fromWCharArray(props.Title().c_str()));
                snap.insert(QStringLiteral("artist"), QString::fromWCharArray(props.Artist().c_str()));
                snap.insert(QStringLiteral("album"), QString::fromWCharArray(props.AlbumTitle().c_str()));
                if (const auto thumb = props.Thumbnail()) {
                    const auto stream = thumb.OpenReadAsync().get();
                    const auto size = static_cast<uint32_t>(stream.Size());
                    if (size > 0 && size < 16 * 1024 * 1024) {
                        DataReader reader(stream);
                        reader.LoadAsync(size).get();
                        QByteArray bytes(int(size), Qt::Uninitialized);
                        reader.ReadBytes(winrt::array_view<uint8_t>(reinterpret_cast<uint8_t *>(bytes.data()),
                                                                    reinterpret_cast<uint8_t *>(bytes.data()) + size));
                        snap.insert(QStringLiteral("art"), bytes);
                    }
                }
                const auto info = s.GetPlaybackInfo();
                snap.insert(QStringLiteral("status"), statusOf(info.PlaybackStatus()));
                const auto controls = info.Controls();
                snap.insert(QStringLiteral("canPlay"), controls.IsPlayEnabled());
                snap.insert(QStringLiteral("canPause"), controls.IsPauseEnabled());
                snap.insert(QStringLiteral("canNext"), controls.IsNextEnabled());
                snap.insert(QStringLiteral("canPrevious"), controls.IsPreviousEnabled());
                snap.insert(QStringLiteral("canSeek"), controls.IsPlaybackPositionEnabled());
                if (const auto rate = info.PlaybackRate())
                    snap.insert(QStringLiteral("rate"), rate.Value());
                const auto timeline = s.GetTimelineProperties();
                const qint64 duration = msOf(timeline.EndTime() - timeline.StartTime());
                snap.insert(QStringLiteral("duration"), duration > 0 ? duration : -1);
                snap.insert(QStringLiteral("position"), duration > 0 ? msOf(timeline.Position() - timeline.StartTime()) : -1);
                const auto updated = winrt::clock::to_sys(timeline.LastUpdatedTime());
                snap.insert(QStringLiteral("positionTime"),
                            QDateTime::fromMSecsSinceEpoch(std::chrono::duration_cast<std::chrono::milliseconds>(
                                                               updated.time_since_epoch()).count(), QTimeZone::UTC));
            } catch (const winrt::hresult_error &e) {
                qCInfo(lcMedia).noquote() << "session went away:" << QString::fromWCharArray(e.message().c_str());
            }
        }
        emit snapshot(snap);
    }

signals:
    void snapshot(const QVariantMap &snap);

private:
    Session current()
    {
        if (!m_manager)
            return nullptr;
        QString want;
        {
            QMutexLocker locker(&lock);
            want = picked;
        }
        try {
            if (!want.isEmpty())
                for (const Session &each : m_manager.GetSessions())
                    if (QString::fromWCharArray(each.SourceAppUserModelId().c_str()) == want)
                        return each;
            return m_manager.GetCurrentSession();
        } catch (const winrt::hresult_error &) {
            return nullptr;
        }
    }
    // Every session's changes ask for a new read.
    void subscribe()
    {
        m_propsRevokers.clear();
        m_playbackRevokers.clear();
        m_timelineRevokers.clear();
        try {
            for (const Session &each : m_manager.GetSessions()) {
                m_propsRevokers.push_back(each.MediaPropertiesChanged(winrt::auto_revoke, [this](auto &&, auto &&) { later(false); }));
                m_playbackRevokers.push_back(each.PlaybackInfoChanged(winrt::auto_revoke, [this](auto &&, auto &&) { later(false); }));
                m_timelineRevokers.push_back(each.TimelinePropertiesChanged(winrt::auto_revoke, [this](auto &&, auto &&) { later(false); }));
            }
        } catch (const winrt::hresult_error &) {
        }
    }
    // From WinRT's own threads: one refresh on the worker, however many events.
    void later(bool sessionsChanged)
    {
        if (sessionsChanged)
            m_resubscribe = true;
        if (!m_pending.exchange(true))
            QMetaObject::invokeMethod(this, &Worker::refresh, Qt::QueuedConnection);
    }

    Manager m_manager{nullptr};
    Manager::SessionsChanged_revoker m_sessionsChanged;
    Manager::CurrentSessionChanged_revoker m_currentChanged;
    std::vector<Session::MediaPropertiesChanged_revoker> m_propsRevokers;
    std::vector<Session::PlaybackInfoChanged_revoker> m_playbackRevokers;
    std::vector<Session::TimelinePropertiesChanged_revoker> m_timelineRevokers;
    std::atomic_bool m_pending = false;
    std::atomic_bool m_resubscribe = false;
};

class Media : public MediaV1_0SimpleSource
{
    Q_OBJECT

public:
    Media()
    {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED); // display names
        m_cache = QDir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation)).absoluteFilePath(QStringLiteral("media"));
        QDir().mkpath(m_cache);
        m_sessions.setItemRoleNames({{Qt::UserRole + 1, "sourceAppId"}, {Qt::UserRole + 2, "sourceAppName"},
                                     {Qt::UserRole + 3, "title"}, {Qt::UserRole + 4, "artist"},
                                     {Qt::UserRole + 5, "status"}, {Qt::UserRole + 6, "current"}});
        setSessions(&m_sessions);
        m_worker->moveToThread(m_thread);
        connect(m_worker, &Worker::snapshot, this, &Media::publish, Qt::QueuedConnection);
        m_thread->start();
        QMetaObject::invokeMethod(m_worker, &Worker::start, Qt::QueuedConnection);
    }
    ~Media() override
    {
        // A media session that does not answer can hold the worker: then
        // the thread and its worker are left to the process exit (a running
        // QThread destroyed aborts the process).
        if (UShellNT::stopWorker(m_thread, 3000)) {
            delete m_worker;
            delete m_thread;
        }
    }

    void play() override { send(0); }
    void pause() override { send(1); }
    void playPause() override { send(2); }
    void next() override { send(3); }
    void previous() override { send(4); }
    void seek(qint64 positionMs) override
    {
        if (Hermetic::on())
            return;
        Worker *worker = m_worker; // not `this`: the call runs on the worker's thread
        QMetaObject::invokeMethod(m_worker, [worker, positionMs] { worker->seek(positionMs); }, Qt::QueuedConnection);
    }
    void selectSession(QString sourceAppId) override
    {
        {
            QMutexLocker locker(&m_worker->lock);
            m_worker->picked = sourceAppId;
        }
        QMetaObject::invokeMethod(m_worker, &Worker::refresh, Qt::QueuedConnection);
    }

private:
    void send(int which)
    {
        // A hermetic test run (core/common/hermetic.h): no real player is
        // started, paused or skipped.
        if (Hermetic::on())
            return;
        Worker *worker = m_worker;
        QMetaObject::invokeMethod(m_worker, [worker, which] { worker->command(which); }, Qt::QueuedConnection);
    }
    QString nameOf(const QString &aumid)
    {
        const QString name = m_names.get(aumid, [&] { return WinShell::displayName(aumid); });
        return name.isEmpty() ? aumid : name;
    }
    void publish(const QVariantMap &snap)
    {
        m_sessions.clear();
        for (const QVariant &v : snap.value(QStringLiteral("sessions")).toList()) {
            const QVariantMap row = v.toMap();
            auto *item = new QStandardItem;
            item->setData(row.value(QStringLiteral("aumid")), Qt::UserRole + 1);
            item->setData(nameOf(row.value(QStringLiteral("aumid")).toString()), Qt::UserRole + 2);
            item->setData(row.value(QStringLiteral("title")), Qt::UserRole + 3);
            item->setData(row.value(QStringLiteral("artist")), Qt::UserRole + 4);
            item->setData(row.value(QStringLiteral("status")), Qt::UserRole + 5);
            item->setData(row.value(QStringLiteral("current")), Qt::UserRole + 6);
            m_sessions.appendRow(item);
        }
        const QString aumid = snap.value(QStringLiteral("aumid")).toString();
        setHasSession(!aumid.isEmpty());
        setSourceAppId(aumid);
        setSourceAppName(aumid.isEmpty() ? QString() : nameOf(aumid));
        setTitle(snap.value(QStringLiteral("title")).toString());
        setArtist(snap.value(QStringLiteral("artist")).toString());
        setAlbum(snap.value(QStringLiteral("album")).toString());
        setArtworkUrl(artFile(snap.value(QStringLiteral("art")).toByteArray()));
        setStatus(snap.value(QStringLiteral("status"), 0).toInt());
        setDurationMs(snap.value(QStringLiteral("duration"), -1).toLongLong());
        setPositionMs(snap.value(QStringLiteral("position"), -1).toLongLong());
        const QDateTime at = snap.value(QStringLiteral("positionTime")).toDateTime();
        setPositionTime(at.isValid() ? at : QDateTime::currentDateTimeUtc());
        setPlaybackRate(snap.value(QStringLiteral("rate"), 1.0).toDouble());
        setCanPlay(snap.value(QStringLiteral("canPlay")).toBool());
        setCanPause(snap.value(QStringLiteral("canPause")).toBool());
        setCanNext(snap.value(QStringLiteral("canNext")).toBool());
        setCanPrevious(snap.value(QStringLiteral("canPrevious")).toBool());
        setCanSeek(snap.value(QStringLiteral("canSeek")).toBool() && durationMs() > 0);
    }
    // The cover as a PNG in the cache, named by its content (written once).
    QUrl artFile(const QByteArray &bytes)
    {
        if (bytes.isEmpty())
            return QUrl();
        const QString name = QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha1).toHex()) + QStringLiteral(".png");
        const QString path = QDir(m_cache).absoluteFilePath(name);
        if (!QFile::exists(path)) {
            const QImage image = QImage::fromData(bytes);
            if (image.isNull() || !image.scaled(256, 256, Qt::KeepAspectRatio, Qt::SmoothTransformation).save(path))
                return QUrl();
        }
        return QUrl::fromLocalFile(path);
    }

    QThread *m_thread = new QThread;
    Worker *m_worker = new Worker;
    QString m_cache;
    UShellNT::LruCache<QString, QString> m_names{128}; // by app, capped
    QStandardItemModel m_sessions;
};

} // namespace

class MediaPlugin : public QObject, public UShellNT::ProviderPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID UShellNT_ProviderPlugin_iid)
    Q_INTERFACES(UShellNT::ProviderPlugin)

public:
    bool start(QRemoteObjectHostBase *host, const QJsonObject &) override
    {
        m_media = new Media;
        return host->enableRemoting<MediaV1_0SourceAPI>(m_media);
    }
    ~MediaPlugin() override { delete m_media; }

private:
    Media *m_media = nullptr;
};

#include "media.moc"
