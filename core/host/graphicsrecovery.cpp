// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "graphicsrecovery.h"

#include "shellstate.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLoggingCategory>
#include <QPlatformSurfaceEvent>
#include <QPointer>
#include <QQuickWindow>
#include <QSaveFile>
#include <QSGRendererInterface>
#include <QTimer>

Q_LOGGING_CATEGORY(lcGraphics, "ushellnt.graphics")

namespace GraphicsRecovery {

namespace {

constexpr int kKept = 10;
const char kWatched[] = "_ushellnt_graphicsWatched";

QString path()
{
    return QDir(ShellState::dir()).absoluteFilePath(QStringLiteral("graphics-failures.json"));
}

void write(const QList<qint64> &list)
{
    QDir().mkpath(ShellState::dir());
    QSaveFile f(path());
    if (!f.open(QIODevice::WriteOnly))
        return;
    QJsonArray a;
    for (qint64 t : list)
        a.append(double(t));
    f.write(QJsonDocument(a).toJson(QJsonDocument::Compact));
    f.commit();
}

// Lives in the GUI thread: sceneGraphError may come from the render thread,
// and is queued to here.
class Watcher : public QObject
{
public:
    using QObject::QObject;

    bool eventFilter(QObject *object, QEvent *event) override
    {
        if (event->type() == QEvent::PlatformSurface
            && static_cast<QPlatformSurfaceEvent *>(event)->surfaceEventType() == QPlatformSurfaceEvent::SurfaceCreated) {
            if (auto *window = qobject_cast<QQuickWindow *>(object))
                watch(window);
        }
        return false;
    }
};

QPointer<Watcher> g_watcher;
bool g_failing = false; // one failure ends the shell once
bool g_software = false; // setSoftware(true): drawing in software

} // namespace

bool softwareDue(const QList<qint64> &list, qint64 now)
{
    for (qint64 t : list)
        if (t > now || now - t <= kWindowMs)
            return true;
    return false;
}

QList<qint64> failures()
{
    QList<qint64> list;
    QFile f(path());
    if (!f.open(QIODevice::ReadOnly) || f.size() > 64 * 1024)
        return list;
    const QJsonArray a = QJsonDocument::fromJson(f.readAll()).array();
    for (const QJsonValue &v : a)
        if (v.isDouble())
            list.append(qint64(v.toDouble()));
    return list;
}

void recordFailure(qint64 now)
{
    QList<qint64> list = failures();
    list.append(now);
    while (list.size() > kKept)
        list.removeFirst();
    write(list);
}

void forget()
{
    QFile::remove(path());
}

bool inSoftware()
{
    return g_software || QQuickWindow::graphicsApi() == QSGRendererInterface::Software;
}

void setSoftware(bool on)
{
    g_software = on;
    if (on)
        QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
}

bool chooseBackend()
{
    if (inSoftware())
        return false; // chosen already (--grab)
    const bool asked = qEnvironmentVariable("USHELLNT_GRAPHICS").compare(QLatin1String("software"), Qt::CaseInsensitive) == 0;
    const bool due = softwareDue(failures(), QDateTime::currentMSecsSinceEpoch());
    if (!asked && !due)
        return false;
    setSoftware(true);
    qCWarning(lcGraphics).noquote() << (asked ? "drawing in software (USHELLNT_GRAPHICS)"
                                              : "drawing in software: the graphics failed a moment ago");
    return true;
}

void watch(QGuiApplication *app)
{
    if (g_watcher)
        return;
    g_watcher = new Watcher(app);
    app->installEventFilter(g_watcher);
    // The windows that exist already.
    for (QWindow *w : QGuiApplication::allWindows())
        if (auto *quick = qobject_cast<QQuickWindow *>(w))
            watch(quick);
}

void watch(QQuickWindow *window)
{
    if (!window || window->property(kWatched).toBool())
        return;
    window->setProperty(kWatched, true);
    // Connected at all, Qt Quick shows no message box and does not end the
    // program itself. Queued: it may come from the render thread.
    // Not for a window that is no longer shown (a bar retired because its
    // screen left, waiting to be deleted): its graphics failing while the
    // monitor goes away is no reason to end the shell. A window that fails
    // again once shown restarts it as usual.
    QPointer<QQuickWindow> source(window);
    QObject::connect(window, &QQuickWindow::sceneGraphError, g_watcher ? static_cast<QObject *>(g_watcher.data()) : window,
                     [source](QQuickWindow::SceneGraphError, const QString &message) {
                         if (!source || !source->isVisible()) {
                             qCWarning(lcGraphics).noquote() << "the graphics failed in a window no longer shown - ignored:"
                                                             << message.trimmed();
                             return;
                         }
                         failed(message);
                     },
                     Qt::QueuedConnection);
}

int failed(const QString &message, bool exit)
{
    const bool software = inSoftware();
    const int code = software ? 1 : ShellState::kExitRestart;
    if (exit && g_failing)
        return code;
    qCCritical(lcGraphics).noquote() << "the graphics failed:" << message.trimmed()
                                     << (software ? "- even in software; ending (a crash)"
                                                  : "- starting again, drawing in software");
    if (!exit)
        return code;
    g_failing = true;
    recordFailure(QDateTime::currentMSecsSinceEpoch());
    // Out of the window's signal first: the event loop ends the shell the
    // usual way (the taskbar given back on the way out, the guard restarts).
    QTimer::singleShot(0, qApp, [code] { QCoreApplication::exit(code); });
    return code;
}

void firstFrameDrawn()
{
    if (!inSoftware() && QFile::exists(path()))
        forget();
}

} // namespace GraphicsRecovery
