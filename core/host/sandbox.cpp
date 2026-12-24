// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// ushellnt-sandbox: one widget in a window, for writing widgets (on Linux
// too). The real host runs underneath - real providers, or the mock ones
// with --plugins tests/plugins - with a layout of one dock in "window" mode
// holding the widget. Saving a .qml or .js file reloads the surfaces;
// saving plugin.json restarts the host.
//
//   ushellnt-sandbox plugins/ushellnt.widget.clock --settings '{"showSeconds": true}'
//   ushellnt-sandbox my.widget --edge left --colors nord --tint 0
//   ushellnt-sandbox my.widget --grab clock.png     (render once, quit)

#include "crashlog.h"
#include "graphicsrecovery.h"
#include "host.h"
#include "manifest.h"
#include "serviceregistry.h"
#include "surface.h"

#include <QCommandLineParser>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFileSystemWatcher>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlEngineExtensionPlugin>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTextStream>
#include <QTimer>

Q_IMPORT_QML_PLUGIN(UShellNTPlugin)
Q_IMPORT_QML_PLUGIN(UShellNT_ThemePlugin)

namespace {

QTextStream &out()
{
    static QTextStream s(stdout);
    return s;
}

// The official plugins and themes: next to the program when installed,
// else the source tree's (a build folder inside it).
QStringList officialRoots()
{
    QStringList roots;
    for (QDir d(QCoreApplication::applicationDirPath()); ; ) {
        if (d.exists(QStringLiteral("plugins/ushellnt.dock/plugin.json"))) {
            roots << d.absoluteFilePath(QStringLiteral("plugins")) << d.absoluteFilePath(QStringLiteral("themes"));
            break;
        }
        if (!d.cdUp())
            break;
    }
    return roots;
}

} // namespace

int main(int argc, char *argv[])
{
    installCrashLog();
#ifdef Q_OS_WIN
    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE"))
        qputenv("QT_QUICK_CONTROLS_STYLE", "FluentWinUI3");
#endif
    QGuiApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("uShellNT"));
    app.setOrganizationName(QStringLiteral("uShellNT"));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral(
        "µShellNT widget sandbox: one widget in a window, reloaded when its files change."));
    parser.addHelpOption();
    parser.addPositionalArgument(QStringLiteral("widget"), QStringLiteral("The widget's folder, or its plugin id."));
    const QCommandLineOption pluginsOpt(QStringLiteral("plugins"),
        QStringLiteral("More plugin folders, e.g. tests/plugins for mock services."), QStringLiteral("folder"));
    const QCommandLineOption settingsOpt(QStringLiteral("settings"),
        QStringLiteral("The widget's settings as JSON, or a .json file (watched)."), QStringLiteral("json"));
    const QCommandLineOption edgeOpt(QStringLiteral("edge"),
        QStringLiteral("bottom (default), top, left or right."), QStringLiteral("edge"), QStringLiteral("bottom"));
    const QCommandLineOption themeOpt(QStringLiteral("theme"), QStringLiteral("Theme plugin id."), QStringLiteral("id"));
    const QCommandLineOption colorsOpt(QStringLiteral("colors"), QStringLiteral("Colour scheme."), QStringLiteral("scheme"));
    const QCommandLineOption tintOpt(QStringLiteral("tint"),
        QStringLiteral("Glass tint, 0 (clear) .. 1 (tinted)."), QStringLiteral("0..1"), QStringLiteral("0.5"));
    const QCommandLineOption grabOpt(QStringLiteral("grab"),
        QStringLiteral("Render the window once into this PNG file, then quit."), QStringLiteral("file"));
    parser.addOptions({pluginsOpt, settingsOpt, edgeOpt, themeOpt, colorsOpt, tintOpt, grabOpt});
    parser.process(app);
    if (parser.positionalArguments().size() != 1)
        parser.showHelp(2);

    // The widget: a folder (its parent becomes a plugin root, first, so it
    // wins over an installed copy) or an id.
    QStringList roots = parser.values(pluginsOpt);
    QString widgetId = parser.positionalArguments().first();
    QString watchDir;
    const QFileInfo given(widgetId);
    if (given.isDir()) {
        QFile f(QDir(given.absoluteFilePath()).filePath(QStringLiteral("plugin.json")));
        if (!f.open(QIODevice::ReadOnly)) {
            qCritical().noquote() << "no plugin.json in" << given.absoluteFilePath();
            return 2;
        }
        widgetId = QJsonDocument::fromJson(f.readAll()).object().value(QStringLiteral("id")).toString();
        watchDir = given.absoluteFilePath();
        roots.prepend(given.absoluteDir().absolutePath());
    }
    roots += officialRoots();

    // The settings: inline JSON or a file.
    const QString settingsArg = parser.value(settingsOpt);
    const bool settingsIsFile = !settingsArg.isEmpty() && QFileInfo(settingsArg).isFile();
    auto readSettings = [&]() -> QJsonObject {
        QByteArray json = settingsArg.toUtf8();
        if (settingsIsFile) {
            QFile f(settingsArg);
            json = f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
        }
        return json.isEmpty() ? QJsonObject() : QJsonDocument::fromJson(json).object();
    };

    QTemporaryDir temp;
    const QString layoutPath = temp.filePath(QStringLiteral("layout.json"));
    auto writeLayout = [&] {
        const QJsonObject widget{{QStringLiteral("plugin"), widgetId}, {QStringLiteral("settings"), readSettings()}};
        QJsonObject slotMap;
        slotMap.insert(QStringLiteral("center"), QJsonArray{widget});
        QJsonObject layout{{QStringLiteral("glassTint"), parser.value(tintOpt).toDouble()},
                           {QStringLiteral("surfaces"),
                            QJsonArray{QJsonObject{{QStringLiteral("plugin"), QStringLiteral("ushellnt.dock")},
                                                   {QStringLiteral("edge"), parser.value(edgeOpt)},
                                                   {QStringLiteral("screens"), QStringLiteral("primary")},
                                                   {QStringLiteral("mode"), QStringLiteral("window")},
                                                   {QStringLiteral("sl" "ots"), slotMap}}}}};
        if (parser.isSet(themeOpt))
            layout.insert(QStringLiteral("theme"), parser.value(themeOpt));
        QFile f(layoutPath);
        if (f.open(QIODevice::WriteOnly))
            f.write(QJsonDocument(layout).toJson());
    };
    writeLayout();

    Host::Options options;
    options.pluginRoots = roots;
    options.layoutPath = layoutPath;
    options.colors = parser.value(colorsOpt);

    const QString grab = parser.value(grabOpt);
    if (!grab.isEmpty())
        GraphicsRecovery::setSoftware(true);

    std::unique_ptr<Host> host;
    auto start = [&]() -> bool {
        host.reset(); // providers stop, windows close
        host = std::make_unique<Host>(options);
        QString error;
        if (!host->start(&error)) {
            qCritical().noquote() << "the sandbox cannot start:" << error;
            return false;
        }
        if (!host->registry().find(widgetId))
            qCritical().noquote() << "no widget" << widgetId << "- see the log above for why it was not loaded";
        return true;
    };
    if (!start())
        return 2;
    // Closing the window ends the host (Surface's closing → quit).

    if (!grab.isEmpty()) {
        // Like the host's --grab: once the services are there and have had
        // a moment to send values.
        auto *wait = new QTimer(&app);
        QElapsedTimer clock;
        clock.start();
        qint64 since = -1;
        QObject::connect(wait, &QTimer::timeout, &app, [&, wait] {
            if (!host->services()->allAvailable())
                since = -1;
            else if (since < 0)
                since = clock.elapsed();
            if (clock.elapsed() < 800 || (clock.elapsed() < 20000 && !(since >= 0 && clock.elapsed() - since >= 600)))
                return;
            wait->stop();
            const QList<Surface *> surfaces = host->surfaces();
            const bool ok = !surfaces.isEmpty() && surfaces.first()->grabWindow().save(grab);
            out() << (ok ? "grabbed " : "could not grab ") << grab << Qt::endl;
            app.exit(ok ? 0 : 1);
        });
        wait->start(100);
        return app.exec();
    }

    // Watch the widget's files (and a settings file). Editors often save by
    // writing a new file and renaming it, which ends the watch on the old
    // one: the paths are added again after every change.
    QFileSystemWatcher watcher;
    auto watchAll = [&] {
        QStringList files;
        if (!watchDir.isEmpty()) {
            watcher.addPath(watchDir);
            QDirIterator it(watchDir, {QStringLiteral("*.qml"), QStringLiteral("*.js"), QStringLiteral("*.json")},
                            QDir::Files, QDirIterator::Subdirectories);
            while (it.hasNext())
                files << it.next();
        }
        if (settingsIsFile)
            files << QFileInfo(settingsArg).absoluteFilePath();
        for (const QString &f : std::as_const(files))
            if (!watcher.files().contains(f))
                watcher.addPath(f);
    };
    watchAll();
    bool restart = false;
    QTimer settle;
    settle.setSingleShot(true);
    settle.setInterval(300);
    QObject::connect(&settle, &QTimer::timeout, &app, [&] {
        writeLayout();
        if (restart) {
            out() << "sandbox: plugin.json or settings changed - restarting" << Qt::endl;
            if (!start())
                out() << "sandbox: fix the error and save again" << Qt::endl;
        } else {
            out() << "sandbox: reloading the widget" << Qt::endl;
            host->reloadSurfaces();
        }
        restart = false;
        watchAll();
    });
    auto changed = [&](const QString &path) {
        if (path.endsWith(QLatin1String(".json")) || QFileInfo(path).isDir())
            restart = restart || path.endsWith(QLatin1String(".json"));
        settle.start();
    };
    QObject::connect(&watcher, &QFileSystemWatcher::fileChanged, &app, changed);
    QObject::connect(&watcher, &QFileSystemWatcher::directoryChanged, &app, changed);

    out() << "sandbox: " << widgetId << (watchDir.isEmpty() ? QString() : " - watching " + watchDir) << Qt::endl;
    return app.exec();
}
