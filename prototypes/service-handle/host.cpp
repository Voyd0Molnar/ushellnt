// SPDX-License-Identifier: MPL-2.0
// Throw-away prototype: a QML consumer of media/1 from another process.
//   spike-host static|dynamic <seconds>
#include <QCoreApplication>
#include <QQmlEngine>
#include <QQmlComponent>
#include <QQmlContext>
#include <QRemoteObjectNode>
#include <QRemoteObjectDynamicReplica>
#include <QTimer>
#include <QElapsedTimer>
#include "rep_media_replica.h"
#include "rep_mediav10_replica.h"

static QElapsedTimer clock_;
static void log(const QString &s) { qInfo("%6.1fs host: %s", clock_.elapsed() / 1000.0, qPrintable(s)); }

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    clock_.start();
    const QByteArray mode = argc > 1 ? QByteArray(argv[1]) : QByteArray("static");
    const bool dynamic = mode == "dynamic";
    const int seconds = argc > 2 ? atoi(argv[2]) : 8;

    QRemoteObjectNode node;
    node.setHeartbeatInterval(300);
    node.connectToNode(QUrl(QStringLiteral("local:ushellnt-spike-media")));

    QRemoteObjectReplica *replica =
        dynamic ? static_cast<QRemoteObjectReplica *>(node.acquireDynamic(QStringLiteral("Media")))
        : mode == "static10" ? static_cast<QRemoteObjectReplica *>(node.acquire<MediaV10Replica>())
        : static_cast<QRemoteObjectReplica *>(node.acquire<MediaReplica>());
    QObject::connect(replica, &QRemoteObjectReplica::stateChanged,
                     [&](QRemoteObjectReplica::State s, QRemoteObjectReplica::State old) {
        static const char *names[] = {"Uninitialized", "Default", "Valid", "Suspect", "SignatureMismatch"};
        log(QStringLiteral("C++ state %1 -> %2").arg(QLatin1String(names[old]), QLatin1String(names[s])));
    });

    QQmlEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("media"), replica);
    QQmlComponent c(&engine);
    c.setData(R"QML(
        import QtQml
        QtObject {
            readonly property string title: media.title === undefined ? "<undefined>" : media.title
            readonly property string genre: media.genre === undefined ? "<undefined>" : media.genre
            readonly property int status: media.status === undefined ? -1 : media.status
            onTitleChanged: console.log("QML title:", title)
            onGenreChanged: console.log("QML genre:", genre)
            onStatusChanged: console.log("QML status:", status)
            property Timer t: Timer {
                interval: 1500; running: true
                onTriggered: {
                    if (typeof media.playPause === "function") { media.playPause(); console.log("QML called playPause()") }
                    else console.log("QML: playPause is", typeof media.playPause)
                }
            }
            Component.onCompleted: console.log("QML start: title =", title, "| status =", status)
        }
    )QML", QUrl(QStringLiteral("spike.qml")));
    std::unique_ptr<QObject> root(c.create());
    if (!root) { qCritical() << c.errors(); return 1; }

    QTimer::singleShot(seconds * 1000, &app, [&] {
        log(QStringLiteral("end: QML title = %1 | genre = %2").arg(root->property("title").toString(), root->property("genre").toString()));
        app.quit();
    });
    log(QStringLiteral("mode %1").arg(QString::fromLatin1(mode)));
    return app.exec();
}
