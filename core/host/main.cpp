// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "bugreport.h"
#include "crashlog.h"
#include "graphicsrecovery.h"
#include "control.h"
#include "guardwatch.h"
#include "host.h"
#include "logredact.h"
#include "plugininstall.h"
#include "qmlprewarm.h"
#include "serviceregistry.h"
#include "shellstate.h"
#include "singleinstance.h"
#include "startuptimeline.h"
#include "surface.h"
#include "taskbar.h"
#include "leakwatch.h"
#include "wakeups.h"

#include <QCommandLineParser>
#include <QDir>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QQmlEngineExtensionPlugin>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QTextStream>
#include <QTimer>
#include <QLoggingCategory>
#include <QWindow>

#include <memory>

Q_IMPORT_QML_PLUGIN(UShellNTPlugin)
Q_IMPORT_QML_PLUGIN(UShellNT_ThemePlugin)

Q_LOGGING_CATEGORY(lcMain, "ushellnt.main")

namespace {

QStringList defaultPluginRoots()
{
    // Development first, then the user's plugins, then the official ones
    // next to the program: an earlier root wins on equal ids.
    QStringList roots;
    const QString env = qEnvironmentVariable("USHELLNT_PLUGIN_PATH");
    if (!env.isEmpty())
        roots += env.split(QDir::listSeparator(), Qt::SkipEmptyParts);
    roots += PluginInstall::userPluginDir(); // ushellnt.* ids not taken from it (PluginRegistry)
    const QDir app(QCoreApplication::applicationDirPath());
    roots += app.absoluteFilePath(QStringLiteral("plugins"));
    roots += app.absoluteFilePath(QStringLiteral("themes"));
    return roots;
}

int listPlugins(const PluginRegistry &registry)
{
    QTextStream out(stdout);
    for (const Manifest &m : registry.plugins())
        out << "ok        " << m.id << ' ' << m.version << " (" << m.kind << ")  " << m.folder << '\n';
    for (const PluginRegistry::Rejected &r : registry.rejected())
        out << "rejected  " << r.folder << ": " << r.reason << '\n';
    return 0;
}

// Every window still there once the host is gone (a window a script made
// and nobody deleted, a bar that waited for the event loop to delete it)
// loses its native window now, while Qt's Windows integration is whole.
// Taking the integration apart (in ~QGuiApplication) ends COM, whose modal
// loop still hands messages to the windows that exist then - and a message
// for a window half gone there is a call into freed memory (a Control Flow
// Guard stop, 0xc0000409, seen when a monitor left and the shell ended).
// destroy(), not delete: the QWindow objects stay for whoever still holds
// them, only their native side goes.
void endNativeWindows()
{
    const QWindowList left = QGuiApplication::allWindows();
    for (QWindow *w : left) {
        if (w && w->handle())
            w->destroy();
    }
    if (!left.isEmpty())
        qCInfo(lcMain).noquote() << left.size() << "window(s) left after the host ended - their native windows taken down";
}

} // namespace

int main(int argc, char *argv[])
{
    // `ushellnt msg …`: talk to the running shell and leave (Linux; on
    // Windows ushellnt.com - the console client - answers this instead).
    if (argc >= 2 && qstrcmp(argv[1], "msg") == 0) {
        QCoreApplication client(argc, argv);
        return Control::send(client.arguments().mid(2));
    }
    // The start's clock (`ushellnt msg startup`, docs/lightness.md): the
    // time before this line is the process's, read from the system.
    StartupTimeline::begin();
    installCrashLog();
    BugReport::installLogBuffer(); // the last log lines, for a problem report
#ifdef Q_OS_WIN
    // Menus, fields and dialogs that look like Windows 11's own.
    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE"))
        qputenv("QT_QUICK_CONTROLS_STYLE", "FluentWinUI3");
#endif
    QGuiApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("uShellNT"));
    app.setOrganizationName(QStringLiteral("uShellNT"));
    app.setApplicationVersion(QStringLiteral(USHELLNT_VERSION));
    app.setQuitOnLastWindowClosed(false);
    StartupTimeline::mark(StartupTimeline::kApplication);
    ShellState::usePortable(); // a "portable" file next to the program: everything beside it
    LogRedact::hideDebugUnlessAsked();
    // USHELLNT_DEBUG=1: what wakes the shell up, once a minute (docs/power.md).
    Wakeups::install(QStringLiteral("shell"));
    // And what it holds, once an hour: GDI and USER objects, handles, objects.
    LeakWatch::install(QStringLiteral("shell"));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("µShellNT - a shell of plugins on top of Windows"));
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption pluginsOpt(QStringLiteral("plugins"),
        QStringLiteral("Folder with plugins; repeat for more. Comes before the default folders."),
        QStringLiteral("folder"));
    const QCommandLineOption layoutOpt(QStringLiteral("layout"),
        QStringLiteral("Layout file to use instead of the user's."), QStringLiteral("file"));
    const QCommandLineOption themeOpt(QStringLiteral("theme"),
        QStringLiteral("Theme plugin id, overriding the layout's."), QStringLiteral("id"));
    const QCommandLineOption listOpt(QStringLiteral("list-plugins"),
        QStringLiteral("Print every plugin found and why any was rejected, then quit."));
    const QCommandLineOption grabOpt(QStringLiteral("grab"),
        QStringLiteral("Render every surface once into PNG files in this folder, then quit "
                       "(for tests: works with QT_QPA_PLATFORM=offscreen)."),
        QStringLiteral("folder"));
    const QCommandLineOption safeOpt(QStringLiteral("safe-mode"),
        QStringLiteral("Official plugins and the default dock only (the guard uses this after repeated crashes)."));
    const QCommandLineOption blameOpt(QStringLiteral("blame"),
        QStringLiteral("With --safe-mode: the plugin that was loading when the shell crashed."),
        QStringLiteral("id"));
    const QCommandLineOption crashOpt(QStringLiteral("crash-after"),
        QStringLiteral("Tests: crash on purpose after this many ms (ignored in safe mode)."),
        QStringLiteral("ms"));
    const QCommandLineOption colorsOpt(QStringLiteral("colors"),
                                       QStringLiteral("Colour scheme: a built-in name (nord, catppuccin-mocha, ...), "
                                                      "one from <config>/colors, a .json file, or \"theme\"."),
                                       QStringLiteral("scheme"));
    parser.addOptions({pluginsOpt, layoutOpt, themeOpt, colorsOpt, listOpt, grabOpt, safeOpt, blameOpt, crashOpt});
    parser.process(app);

    Host::Options options;
    options.pluginRoots = parser.values(pluginsOpt) + defaultPluginRoots();
    options.userPluginRoot = PluginInstall::userPluginDir();
    options.layoutPath = parser.value(layoutOpt);
    options.theme = parser.value(themeOpt);
    options.colors = parser.value(colorsOpt);
    options.safeMode = parser.isSet(safeOpt);
    options.blamedPlugin = parser.value(blameOpt);
    options.crashAfterMs = parser.value(crashOpt).toInt();
    // The official plugins' QML compiled ahead after the first frame, in a
    // build made with USHELLNT_PRECOMPILE_PLUGINS (core/host/qmlprewarm.h).
    options.prewarmQml = QmlPrewarm::wantedByDefault();

    const QString grabDir = parser.value(grabOpt);
    if (!grabDir.isEmpty())
        GraphicsRecovery::setSoftware(true);
    // The graphics failed a moment ago (core/host/graphicsrecovery.h): in
    // software this time. And every window listened to from now on, so a
    // failure restarts the shell instead of Qt's message box.
    GraphicsRecovery::chooseBackend();
    GraphicsRecovery::watch(&app);

    // One shell per sign-in (core/common/singleinstance.h): a second one -
    // started by hand beside the guard's, or by a guard while a host it
    // lost (the guard was killed) still runs - would be a second dock
    // hiding the taskbar under the first. It ends before it touches
    // anything; the guard leaves that shell be (exit code 73).
    // --grab, --list-plugins, --help and --version end on their own.
    std::unique_ptr<SingleInstance> instance;
    if (SingleInstance::needed(app.arguments().mid(1))) {
        instance = std::make_unique<SingleInstance>(QStringLiteral("host"));
        if (!instance->isFirst()) {
            qWarning().noquote() << QStringLiteral("uShellNT already runs in this session (%1) - use `ushellnt msg` to talk to it")
                                        .arg(instance->name());
            return ShellState::kExitRunning;
        }
    }

    // The last resort when no guard watches this shell (started by hand,
    // or its guard ended and no new one took - core/common/guardwatch.h):
    // dying, it gives Explorer's taskbar back itself.
    setCrashHook([] {
        if (!GuardWatch::guarded() && Taskbar::hiddenByUs())
            Taskbar::restore();
    });

    // The host - its bars, engine and services - ends inside this scope,
    // before the native windows left over are taken down and before the
    // QGuiApplication goes (see the end of main).
    int code = 0;
    {
        Host host(options);
        if (parser.isSet(listOpt)) {
            PluginRegistry registry;
            registry.setUserRoot(options.userPluginRoot);
            registry.discover(options.pluginRoots);
            return listPlugins(registry);
        }

        QString error;
        if (!host.start(&error)) {
            qCritical().noquote() << "uShellNT cannot start:" << error;
            return ShellState::kExitConfig;
        }

        // The guard that started this shell: if it is killed or crashes, a new
        // one takes over (core/common/guardwatch.h). Not for --grab (a picture
        // and gone).
        GuardWatch::HostLink guardLink(app.arguments().mid(1), options.safeMode);
        if (grabDir.isEmpty())
            guardLink.start();

        if (!grabDir.isEmpty()) {
            QDir().mkpath(grabDir);
            // Grab once the services widgets asked for are connected (or after
            // 20 s, so a missing provider shows as such; once, in the Windows VM
            // right after a build, providers took 14 s to start).
            auto *wait = new QTimer(&app);
            QElapsedTimer clock;
            clock.start();
            qint64 availableSince = -1;
            QObject::connect(wait, &QTimer::timeout, &app, [&, wait] {
                // ... and have had 600 ms to send their first values.
                if (!host.services()->allAvailable())
                    availableSince = -1;
                else if (availableSince < 0)
                    availableSince = clock.elapsed();
                const bool settled = availableSince >= 0 && clock.elapsed() - availableSince >= 600;
                if (clock.elapsed() < 800 || (clock.elapsed() < 20000 && !settled))
                    return;
                wait->stop();
                int i = 0;
                for (Surface *s : host.surfaces()) {
                    const QString file = QDir(grabDir).absoluteFilePath(
                        QStringLiteral("%1-%2-%3.png").arg(++i).arg(s->pluginId(), s->screen()->name()));
                    const bool ok = s->grabWindow().save(file);
                    QTextStream(stdout) << (ok ? "grabbed " : "could not grab ") << file << '\n';
                }
                app.quit();
            });
            wait->start(100);
        }
        code = app.exec();
        qCInfo(lcMain).noquote() << "the event loop ended, exit code" << code;
    } // ~Host: bars (retired ones too), panels, engine, services
    endNativeWindows();
    return code;
}
