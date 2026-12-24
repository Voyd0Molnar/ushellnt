// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QList>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QStringList>
#include <QTimer>
#include <QUrl>

class PluginRegistry;
class QQmlComponent;
class QQmlEngine;

// The official plugins' QML compiled ahead of its first use, in the
// background, once the bars are on screen (docs/lightness.md, "Cold
// start"). The plugins stay what they are - folders on disk, loaded by
// their file URL - so nothing changes in how a plugin is told apart from
// another (core/host/caller.h, the URL gate): only compiled, never made.
//
// What it buys: the first start after an install or an update compiles
// every panel and widget the first time it is opened - the Control
// Center's, the task manager's, a widget added in edit mode - a visible
// stutter. Compiled here, the engine keeps the result for this session
// and Qt's disk cache (the shell's cache folder, writable in the Store's
// package as well; the install folder is read-only) keeps it for the next
// starts. One file at a time, with a pause between, after the first frame
// and a settling delay, so it never competes with the start itself.
//
// Third-party plugins are not compiled ahead: what a plugin from the user's
// folder costs, it costs when it is used, as before.
class QmlPrewarm : public QObject
{
    Q_OBJECT

public:
    // What is compiled, in order: every official plugin (an id in
    // ushellnt.* that came with the shell - PluginRegistry::source
    // "official") that runs on `platform`, is not turned off, is not in
    // `inUse` (the layout's bars and widgets, already compiled to be on
    // screen) and has a QML file on disk. Panels first (opened with a click,
    // a stutter there shows), then widgets (edit mode, the overflow), then
    // bars; by id within each.
    static QList<QUrl> plan(const PluginRegistry &registry, const QSet<QString> &inUse, const QString &platform);

    // Off unless the executable was built with USHELLNT_PRECOMPILE_PLUGINS
    // (CMake, on for Release builds and packages); USHELLNT_QML_PREWARM=0
    // turns it off, =1 on (tests ask for it themselves: Host::Options).
    static bool wantedByDefault();

    QmlPrewarm(QQmlEngine *engine, const QList<QUrl> &urls, QObject *parent = nullptr);
    ~QmlPrewarm() override;

    // Begins after `delayMs`; then one file, `gapMs`, the next.
    void start(int delayMs = 3000, int gapMs = 100);
    // Stops at once (the engine's component cache is about to be cleared:
    // Host::reloadSurfaces); a file being compiled is let go.
    void stop();

    const QList<QUrl> &urls() const { return m_urls; }
    // The files compiled (ready), those that would not compile, and whether
    // the list is through (or stopped).
    const QList<QUrl> &compiled() const { return m_compiled; }
    const QList<QUrl> &failed() const { return m_failed; }
    bool isDone() const { return m_done; }

signals:
    void done();

private:
    void next();
    void settle(QQmlComponent *component);

    QPointer<QQmlEngine> m_engine;
    QList<QUrl> m_urls;
    QList<QUrl> m_compiled;
    QList<QUrl> m_failed;
    qsizetype m_index = 0;
    QPointer<QQmlComponent> m_current;
    QTimer m_timer;
    int m_gapMs = 100;
    bool m_done = false;
    bool m_stopped = false;
};
