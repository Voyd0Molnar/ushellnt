// SPDX-License-Identifier: MPL-2.0
// Throw-away prototype: a fake media provider publishing media/1 over QtRO.
#include <QCoreApplication>
#include <QRemoteObjectHost>
#include <QAbstractListModel>
#include <QTimer>
#include "rep_media_source.h"
#ifdef SPIKE_V11
#  include "rep_mediav10_source.h"   // the 1.0 API, class renamed MediaV10
#endif

class Sessions : public QAbstractListModel {
public:
    int rowCount(const QModelIndex &p = {}) const override { return p.isValid() ? 0 : 1; }
    QVariant data(const QModelIndex &i, int role) const override {
        switch (role) {
        case Qt::UserRole + 1: return QStringLiteral("spike.player");
        case Qt::UserRole + 2: return QStringLiteral("Spike Player");
        case Qt::UserRole + 3: return QStringLiteral("Track");
        case Qt::UserRole + 4: return QStringLiteral("Artist");
        case Qt::UserRole + 5: return 1;
        case Qt::UserRole + 6: return true;
        }
        Q_UNUSED(i) return {};
    }
    QHash<int, QByteArray> roleNames() const override {
        return {{Qt::UserRole + 1, "sourceAppId"}, {Qt::UserRole + 2, "sourceAppName"},
                {Qt::UserRole + 3, "title"}, {Qt::UserRole + 4, "artist"},
                {Qt::UserRole + 5, "status"}, {Qt::UserRole + 6, "current"}};
    }
};

class FakeMedia : public MediaSimpleSource {
public:
    using MediaSimpleSource::MediaSimpleSource;
    // READONLY properties have protected setters in the generated source.
    using MediaSimpleSource::setSessions;
    using MediaSimpleSource::setHasSession;
    using MediaSimpleSource::setSourceAppName;
    using MediaSimpleSource::setTitle;
#ifdef SPIKE_V11
    using MediaSimpleSource::setGenre;
#endif
    void play() override { setStatus(Playing); qInfo("provider: play()"); }
    void pause() override { setStatus(Paused); qInfo("provider: pause()"); }
    void playPause() override { setStatus(status() == Playing ? Paused : Playing); qInfo("provider: playPause() -> status %d", status()); }
    void next() override {}
    void previous() override {}
    void seek(qint64) override {}
    void selectSession(QString) override {}
};

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    Sessions sessions;
    FakeMedia media;
    media.setSessions(&sessions);
    media.setHasSession(true);
    media.setSourceAppName(QStringLiteral("Spike Player"));
#ifdef SPIKE_V11
    media.setGenre(QStringLiteral("synthwave"));
    const char *version = "1.1";
#else
    const char *version = "1.0";
#endif
    QRemoteObjectHost host(QUrl(QStringLiteral("local:ushellnt-spike-media")));
    host.enableRemoting(&media);   // published as "Media"
#ifdef SPIKE_V11
    // The same 1.1 object, published a second time through the 1.0 API
    // definition, for consumers built against 1.0.
    const bool ok10 = host.enableRemoting<MediaV10SourceAPI>(&media);
    qInfo("provider 1.1: also published as MediaV10: %s", ok10 ? "yes" : "no");
#endif
    int n = 0;
    QTimer t;
    QObject::connect(&t, &QTimer::timeout, [&] {
        media.setTitle(QStringLiteral("Track %1 (provider %2)").arg(++n).arg(QLatin1String(version)));
    });
    t.start(700);
    qInfo("provider %s: up", version);
    return app.exec();
}
