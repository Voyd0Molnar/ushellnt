// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QList>
#include <QMutex>
#include <QObject>
#include <QString>

class QQuickWindow;

// The plain look: solid glass, no blur behind the popovers, no motion
// (Theme::SystemPrefs::plainLook). 1.0 was tested in a virtual machine
// only (docs/known-limits.md), so on hardware nobody saw, in doubt the shell
// keeps to what draws well anywhere:
//   "safeMode"    started in safe mode (after crashes, or asked for)
//   "software"    the scene graph draws in software (GraphicsRecovery, the
//                 software backend) or the graphics device is the CPU
//                 (Windows' WARP, "Microsoft Basic Render Driver";
//                 llvmpipe elsewhere)
//   "slowFrames"  the bars' frames cost too much to draw (FrameWatch)
// The layout's "effects": "always" keeps the effects on a software device
// and with slow frames - never in safe mode, never in the software scene
// graph (it has no shaders: blur and effects do not draw there at all).
//
// USHELLNT_PLAIN_LOOK overrides it: "off" never; "auto" decides as on a
// user's machine; "safeMode", "software" or "slowFrames" that reason. Not
// set, a test run (USHELLNT_HERMETIC, or the offscreen platform) never
// keeps to the plain look: the tests draw in software on purpose and check
// the whole look.
namespace PlainLook {

inline constexpr char kSafeMode[] = "safeMode";
inline constexpr char kSoftware[] = "software";
inline constexpr char kSlowFrames[] = "slowFrames";

struct Inputs
{
    bool safeMode = false;
    bool softwareSceneGraph = false; // no shaders at all
    bool cpuDevice = false;          // a GPU API drawn by the CPU (WARP)
    bool slowFrames = false;
    QString effects = QStringLiteral("auto"); // the layout's "effects": auto, always
};

// The reason for the plain look, or "" for none.
QString decide(const Inputs &in);

// USHELLNT_PLAIN_LOOK applied to what decide() says: "" none, else a reason.
QString withOverride(const QString &decided, const QByteArray &variable, bool testRun);
// The same with the process's environment and platform.
QString withOverride(const QString &decided);

// What draws a window, known once it drew its first frame.
struct Gpu
{
    QString name;     // the adapter ("Microsoft Basic Render Driver"), or "" when not known
    QString api;      // "Direct3D 11", "Direct3D 12", "Vulkan", "OpenGL", "software"
    bool softwareSceneGraph = false;
    bool cpuDevice = false;
};
Gpu gpuOf(QQuickWindow *window);
// "<name> (<api>), software-rendered: yes|no" - for the problem report.
QString describe(const Gpu &gpu);

// How long the bars' frames take to draw (the scene graph's render pass on
// the render thread, before the picture is presented: waiting for the
// screen's refresh is not counted). Slow: the median of the last kSamples
// frames above kSlowMs, with at least kMinSamples of them - an occasional
// long frame (a theme switch, the first frames compiling shaders) is not.
class FrameWatch
{
public:
    static constexpr int kSamples = 120;
    static constexpr int kMinSamples = 60;
    static constexpr double kSlowMs = 14.0; // most of a 60 Hz frame's 16.7 ms
    // The first frames of each window compile shaders and load pictures.
    static constexpr int kSkipFirst = 30;

    void add(double ms);
    bool slow() const;
    int count() const { return int(m_ms.size()); }
    double median() const;

private:
    QList<double> m_ms;
};

// FrameWatch over windows (each bar): becameSlow() once, in the GUI thread.
class FrameMonitor : public QObject
{
    Q_OBJECT

public:
    explicit FrameMonitor(QObject *parent = nullptr);
    void watch(QQuickWindow *window);
    bool slow() const;
    // Tests: a frame that took `ms`, as if drawn.
    void addFrame(double ms);

signals:
    void becameSlow();

private:
    mutable QMutex m_lock; // frames come from the windows' render threads
    FrameWatch m_watch;
    bool m_told = false;
};

} // namespace PlainLook
