// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "plainlook.h"

#include "graphicsrecovery.h"
#include "hermetic.h"

#include <QElapsedTimer>
#include <QGuiApplication>
#include <QQuickWindow>
#include <QSGRendererInterface>

#include <rhi/qrhi.h>

#include <algorithm>
#include <memory>

namespace PlainLook {

QString decide(const Inputs &in)
{
    if (in.safeMode)
        return QString::fromLatin1(kSafeMode);
    // No shaders at all: nothing the effects draw would show.
    if (in.softwareSceneGraph)
        return QString::fromLatin1(kSoftware);
    if (in.effects == QLatin1String("always"))
        return QString();
    if (in.cpuDevice)
        return QString::fromLatin1(kSoftware);
    if (in.slowFrames)
        return QString::fromLatin1(kSlowFrames);
    return QString();
}

QString withOverride(const QString &decided, const QByteArray &variable, bool testRun)
{
    const QString v = QString::fromLatin1(variable).trimmed();
    if (v == QLatin1String("off"))
        return QString();
    if (v == QLatin1String("auto"))
        return decided;
    if (v == QLatin1String(kSafeMode) || v == QLatin1String(kSoftware) || v == QLatin1String(kSlowFrames))
        return v;
    // Not set (or not understood): as decided - but never in a test run.
    return testRun ? QString() : decided;
}

QString withOverride(const QString &decided)
{
    const bool testRun = Hermetic::on() || QGuiApplication::platformName() == QLatin1String("offscreen");
    return withOverride(decided, qgetenv("USHELLNT_PLAIN_LOOK"), testRun);
}

Gpu gpuOf(QQuickWindow *window)
{
    Gpu gpu;
    gpu.softwareSceneGraph = GraphicsRecovery::inSoftware()
                             || QQuickWindow::sceneGraphBackend() == QLatin1String("software");
    if (!window) {
        gpu.api = gpu.softwareSceneGraph ? QStringLiteral("software") : QString();
        return gpu;
    }
    QSGRendererInterface *ri = window->rendererInterface();
    const QSGRendererInterface::GraphicsApi api = ri ? ri->graphicsApi() : QSGRendererInterface::Unknown;
    if (api == QSGRendererInterface::Software)
        gpu.softwareSceneGraph = true;
    switch (api) {
    case QSGRendererInterface::Software: gpu.api = QStringLiteral("software"); break;
    case QSGRendererInterface::Direct3D11: gpu.api = QStringLiteral("Direct3D 11"); break;
    case QSGRendererInterface::Direct3D12: gpu.api = QStringLiteral("Direct3D 12"); break;
    case QSGRendererInterface::Vulkan: gpu.api = QStringLiteral("Vulkan"); break;
    case QSGRendererInterface::OpenGL: gpu.api = QStringLiteral("OpenGL"); break;
    case QSGRendererInterface::Metal: gpu.api = QStringLiteral("Metal"); break;
    case QSGRendererInterface::Null: gpu.api = QStringLiteral("null"); break;
    default: gpu.api = gpu.softwareSceneGraph ? QStringLiteral("software") : QStringLiteral("unknown"); break;
    }
    if (QRhi *rhi = window->rhi()) {
        const QRhiDriverInfo info = rhi->driverInfo();
        gpu.name = QString::fromUtf8(info.deviceName);
        gpu.cpuDevice = info.deviceType == QRhiDriverInfo::CpuDevice;
    }
    return gpu;
}

QString describe(const Gpu &gpu)
{
    const bool software = gpu.softwareSceneGraph || gpu.cpuDevice;
    return QStringLiteral("%1 (%2), software-rendered: %3")
        .arg(gpu.name.isEmpty() ? QStringLiteral("unknown adapter") : gpu.name,
             gpu.api.isEmpty() ? QStringLiteral("unknown API") : gpu.api,
             software ? QStringLiteral("yes") : QStringLiteral("no"));
}

void FrameWatch::add(double ms)
{
    if (ms < 0)
        return;
    m_ms.append(ms);
    while (m_ms.size() > kSamples)
        m_ms.removeFirst();
}

double FrameWatch::median() const
{
    if (m_ms.isEmpty())
        return 0;
    QList<double> sorted = m_ms;
    std::sort(sorted.begin(), sorted.end());
    const qsizetype n = sorted.size();
    return n % 2 ? sorted.at(n / 2) : (sorted.at(n / 2 - 1) + sorted.at(n / 2)) / 2;
}

bool FrameWatch::slow() const
{
    return m_ms.size() >= kMinSamples && median() > kSlowMs;
}

FrameMonitor::FrameMonitor(QObject *parent) : QObject(parent) {}

void FrameMonitor::watch(QQuickWindow *window)
{
    if (!window)
        return;
    // One clock per window: each window draws on its own render thread, and
    // only that thread touches its clock.
    struct Probe
    {
        QElapsedTimer clock;
        int seen = 0;
    };
    auto probe = std::make_shared<Probe>();
    connect(window, &QQuickWindow::beforeRendering, this, [probe] { probe->clock.start(); }, Qt::DirectConnection);
    connect(window, &QQuickWindow::afterRendering, this, [this, probe] {
        if (!probe->clock.isValid() || ++probe->seen <= FrameWatch::kSkipFirst)
            return;
        addFrame(probe->clock.nsecsElapsed() / 1e6);
    }, Qt::DirectConnection);
}

void FrameMonitor::addFrame(double ms)
{
    bool tell = false;
    {
        QMutexLocker lock(&m_lock);
        if (m_told)
            return; // once slow, slow until the next start: no flapping look
        m_watch.add(ms);
        if (m_watch.slow())
            tell = m_told = true;
    }
    if (tell)
        QMetaObject::invokeMethod(this, &FrameMonitor::becameSlow, Qt::QueuedConnection);
}

bool FrameMonitor::slow() const
{
    QMutexLocker lock(&m_lock);
    return m_told;
}

} // namespace PlainLook
