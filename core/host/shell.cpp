// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "shell.h"
#include "providertext.h"
#include "timezones.h"
#include "caller.h"
#include "kiosk.h"
#include "jobs.h"
#include "shellwork.h"
#include "notices.h"
#include "sounds.h"

#include "fonts.h"
#include "hermetic.h"
#include "bugreport.h"
#include "layouteditor.h"
#include "policy.h"
#include "layoutio.h"
#include "yasbimport.h"
#include "host.h"
#include "theme.h"
#include "kdecolors.h"
#include "modes.h"
#include "presets.h"
#include "presetshare.h"
#include "permissions.h"
#include "autostart.h"
#include "storelicence.h"
#include "trial.h"
#include "manifest.h"
#include "stoppedplugins.h"
#include "pluginregistry.h"
#include "panels.h"
#include "edition.h"
#include "shellstate.h"
#include "shortcuts.h"
#include "surface.h"
#include "translations.h"
#include "barfocus.h"
#include "noactivate.h"
#include "noexplorer.h"
#include "websearch.h"

#include <cmath>

#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHash>
#include <QMap>
#include <QProcess>
#include <QJsonArray>
#include <QColor>
#include <QFile>
#include <QJsonDocument>
#include <QLocale>
#include <QQuickItem>
#include <QScreen>
#include <QSettings>
#include <QSysInfo>
#include <QTimeZone>

#include <algorithm>
#include <memory>
#include <functional>

#ifdef Q_OS_WIN
#  include <windows.h>
#  include <shlwapi.h>
#  include <shldisp.h>
#endif

namespace {
bool g_safeMode = false;
QString g_blamed;
const PluginRegistry *g_registry = nullptr;
} // namespace

// One store for the whole process: every surface's engine has its own
// Shell, and they must all see one another's changes.
namespace {
class SharedState : public QObject
{
    Q_OBJECT
public:
    using QObject::QObject;
    static SharedState *instance()
    {
        static SharedState *store = new SharedState(qApp);
        return store;
    }
    QSettings *file(const QString &name)
    {
        // Only a plain file name: no way out of the folder.
        QString base = QFileInfo(name).fileName();
        if (base.endsWith(QLatin1String(".ini")))
            base.chop(4);
        if (base.isEmpty())
            return nullptr;
        const QString path = QDir(ShellState::dir()).absoluteFilePath(base + QLatin1String(".ini"));
        QSettings *&settings = m_files[path];
        if (!settings)
            settings = new QSettings(path, QSettings::IniFormat, this);
        return settings;
    }
    int revision = 0;

    bool editMode = false;
    bool unseen = false;
    bool powerSaving = false;
    int layoutRevision = 0;
    int languageRevision = 0;
    int pluginsRevision = 0;

signals:
    void changed();
    void editChanged();
    void layoutChanged();
    void languageChanged();
    void pluginsChanged();
    void unseenChanged();
    void powerSavingChanged();
    void woke(const QString &reason);
    void widgetStopped(const QString &plugin, const QString &reason);
    void widgetRetried(const QString &plugin);

private:
    QHash<QString, QSettings *> m_files;
};
} // namespace

Shell::Shell(QObject *parent) : QObject(parent)
{
    connect(SharedState::instance(), &SharedState::changed, this, &Shell::stateRevisionChanged);
    connect(SharedState::instance(), &SharedState::editChanged, this, &Shell::editChanged);
    connect(SharedState::instance(), &SharedState::layoutChanged, this, &Shell::layoutChanged);
    connect(SharedState::instance(), &SharedState::languageChanged, this, &Shell::languageChanged);
    connect(SharedState::instance(), &SharedState::pluginsChanged, this, &Shell::pluginsChanged);
    connect(SharedState::instance(), &SharedState::woke, this, &Shell::woke);
    connect(SharedState::instance(), &SharedState::unseenChanged, this, &Shell::unseenChanged);
    connect(SharedState::instance(), &SharedState::powerSavingChanged, this, &Shell::powerSavingChanged);
    connect(SharedState::instance(), &SharedState::widgetStopped, this, &Shell::widgetStopped);
    connect(SharedState::instance(), &SharedState::widgetRetried, this, &Shell::widgetRetried);
    if (LayoutEditor *editor = LayoutEditor::instance()) {
        connect(editor, &LayoutEditor::changed, this, &Shell::editChanged);
        connect(editor, &LayoutEditor::changed, this, &Shell::otherScreensChanged);
    }
    connect(qApp, &QGuiApplication::screenAdded, this, &Shell::otherScreensChanged);
    connect(qApp, &QGuiApplication::screenRemoved, this, &Shell::otherScreensChanged);
    if (Modes *modes = Modes::instance())
        connect(modes, &Modes::changed, this, &Shell::modeChanged);
    if (NoExplorer *without = NoExplorer::instance())
        connect(without, &NoExplorer::activeChanged, this, &Shell::explorerMissingChanged);
    if (Trial *trial = Trial::instance()) {
        connect(trial, &Trial::changed, this, &Shell::trialChanged);
        connect(trial, &Trial::started, this, &Shell::trialStarted);
    }
    if (Kiosk *kiosk = Kiosk::instance()) {
        connect(kiosk, &Kiosk::changed, this, &Shell::kioskChanged);
        connect(kiosk, &Kiosk::changed, this, &Shell::editChanged);
    }
    connect(BarFocus::instance(), &BarFocus::windowChanged, this, &Shell::keyboardBarChanged);
    connect(ShellWork::instance(), &ShellWork::changed, this, &Shell::workChanged);
}

void Shell::setSafeMode(bool safeMode, const QString &blamedPlugin)
{
    g_safeMode = safeMode;
    g_blamed = blamedPlugin;
}

bool Shell::explorerMissing() const
{
    return NoExplorer::instance() && NoExplorer::instance()->active();
}

bool Shell::safeMode() const
{
    return g_safeMode;
}

QString Shell::blamedPlugin() const
{
    return g_blamed;
}

namespace {
QString g_starting;                    // the widget's plugin WidgetSlot is loading
std::function<void()> g_reapplyWidgets; // the host's, while one runs
} // namespace

void Shell::loading(const QString &pluginId) const
{
    ShellState::setActivity(pluginId);
    g_starting = pluginId;
}

void Shell::loaded(const QString &pluginId) const
{
    if (g_starting == pluginId)
        g_starting.clear();
}

QString Shell::starting()
{
    return g_starting;
}

void Shell::openStartMenu() const
{
    USHELLNT_INTERNAL_ONLY();
    // Without Explorer there is no Start menu: the shell's own search.
    if (NoExplorer::instance() && NoExplorer::instance()->active() && !kiosk()) {
        command({QStringLiteral("palette")});
        return;
    }
    // Kiosk, or a hermetic test run (core/common/hermetic.h): no key press
    // reaches Windows.
    if (kiosk() || Hermetic::on())
        return;
#ifdef Q_OS_WIN
    // The Windows key, as if pressed: this process just got the click, so
    // Windows lets the Start menu come to the front.
    INPUT input[2] = {};
    input[0].type = input[1].type = INPUT_KEYBOARD;
    input[0].ki.wVk = input[1].ki.wVk = VK_LWIN;
    input[1].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(2, input, sizeof(INPUT));
#endif
}

void Shell::startPressed() const
{
    USHELLNT_INTERNAL_ONLY();
    if (!kiosk() && state(QStringLiteral("search"), QStringLiteral("startButton"), false).toBool()
        && command({QStringLiteral("palette")}).value(QStringLiteral("ok")).toBool())
        return;
    openStartMenu();
}

bool Shell::searchWeb(const QString &text) const
{
    USHELLNT_INTERNAL_ONLY(false);
    if (kiosk() || WebSearch::tidy(text).isEmpty())
        return false;
#ifdef Q_OS_WIN
    if (!Hermetic::set("USHELLNT_LAUNCH_FAKE")) {
        wchar_t exe[MAX_PATH * 2] = {};
        DWORD size = DWORD(std::size(exe));
        if (SUCCEEDED(AssocQueryStringW(ASSOCF_NOTRUNCATE | ASSOCF_IS_PROTOCOL, ASSOCSTR_EXECUTABLE, L"https", L"open", exe, &size))) {
            const QString browser = QString::fromWCharArray(exe);
            const QStringList arguments = WebSearch::arguments(browser, text);
            if (!arguments.isEmpty() && QProcess::startDetached(browser, arguments))
                return true;
        }
    }
#endif
    // Through the shell's own door for links (Caller): recorded in a test.
    return QDesktopServices::openUrl(WebSearch::address(text));
}

QString Shell::version() const
{
    return QStringLiteral(USHELLNT_VERSION);
}

QString Shell::apiVersion() const
{
    return QStringLiteral("%1.%2.%3").arg(kApiMajor).arg(kApiMinor).arg(kApiPatch);
}

QString Shell::qtVersion() const
{
    return QString::fromLatin1(qVersion());
}

QString Shell::qtSourceUrl() const
{
    const QString version = qtVersion();
    const QString minor = version.section(QLatin1Char('.'), 0, 1);
    return QStringLiteral("https://download.qt.io/archive/qt/%1/%2/").arg(minor, version);
}

QString Shell::platform() const
{
    return currentPlatform();
}

bool Shell::packaged() const
{
    return ShellState::packaged();
}

QString Shell::edition() const
{
    return Edition::name();
}

bool Shell::editionAllows(const QString &feature) const
{
    return Edition::allows(feature);
}

QString Shell::providerText(const QVariantMap &entry, const QString &field, const QString &scope) const
{
    return ProviderText::field(entry, field, scope);
}

QString Shell::providerTextOf(const QString &text, const QString &scope) const
{
    return ProviderText::fromEnglish(text, scope);
}

QVariant Shell::zoneOffset(const QString &tzid, const QString &isoLocal) const
{
    return TimeZones::offset(tzid, isoLocal);
}

QObject *Shell::autostart() const
{
    return Autostart::instance();
}

QObject *Shell::storeLicence() const
{
    return StoreLicence::instance();
}

QVariantList Shell::permissionNeeds() const
{
    QVariantList list;
    if (!g_registry)
        return list;
    for (const Permissions::Need &need : Permissions::needs(*g_registry))
        list.append(QVariantMap{{QStringLiteral("kind"), need.kind},
                                {QStringLiteral("detail"), need.detail},
                                {QStringLiteral("plugins"), need.plugins},
                                {QStringLiteral("names"), need.names},
                                {QStringLiteral("title"), need.title},
                                {QStringLiteral("state"), need.state},
                                {QStringLiteral("settings"), need.settings},
                                {QStringLiteral("open"), need.open},
                                {QStringLiteral("ok"), need.ok}});
    return list;
}

namespace {
QString g_lastSettingsPage;
}

bool Shell::openSettingsPage(const QString &uri) const
{
    USHELLNT_INTERNAL_ONLY(false);
    if (!Permissions::isSettingsPage(uri))
        return false;
    g_lastSettingsPage = uri;
    if (qEnvironmentVariableIsSet("USHELLNT_PERMISSIONS_FAKE") || qEnvironmentVariableIsSet("USHELLNT_AUTOSTART_FAKE")
        || Hermetic::on())
        return true; // tests: never the real Settings
#ifdef Q_OS_WIN
    return QDesktopServices::openUrl(QUrl(uri));
#else
    return false; // ms-settings: is Windows'
#endif
}

QString Shell::lastSettingsPage()
{
    return g_lastSettingsPage;
}

QVariantList Shell::licences() const
{
    // Installed: bin/ holds them (CMake's install rules). From a build: the
    // source tree, two folders above an official plugin.
    QStringList roots{QCoreApplication::applicationDirPath()};
    if (g_registry) {
        for (const Manifest &m : g_registry->plugins()) {
            if (m.id.startsWith(QLatin1String("ushellnt."))) {
                roots.append(QDir(m.folder).absoluteFilePath(QStringLiteral("../..")));
                break;
            }
        }
    }
    for (const QString &root : std::as_const(roots)) {
        const QDir dir(root);
        if (!dir.exists(QStringLiteral("LICENSE")))
            continue;
        QVariantList list;
        for (const QString &name : {QStringLiteral("LICENSE"), QStringLiteral("LICENSING.md")}) {
            if (dir.exists(name))
                list.append(QVariantMap{{QStringLiteral("name"), name},
                                        {QStringLiteral("path"), QDir::cleanPath(dir.absoluteFilePath(name))}});
        }
        const QDir texts(dir.absoluteFilePath(QStringLiteral("LICENSES")));
        for (const QFileInfo &file : texts.entryInfoList({QStringLiteral("*.txt")}, QDir::Files, QDir::Name))
            list.append(QVariantMap{{QStringLiteral("name"), file.completeBaseName()},
                                    {QStringLiteral("path"), QDir::cleanPath(file.absoluteFilePath())}});
        // The bundled fonts' licences: bin/fonts installed, assets/fonts in the sources.
        for (const QString &sub : {QStringLiteral("fonts"), QStringLiteral("assets/fonts")}) {
            const QDir fonts(dir.absoluteFilePath(sub));
            for (const QFileInfo &file : fonts.entryInfoList({QStringLiteral("*-LICENSE.txt")}, QDir::Files, QDir::Name))
                list.append(QVariantMap{{QStringLiteral("name"), file.completeBaseName()},
                                        {QStringLiteral("path"), QDir::cleanPath(file.absoluteFilePath())}});
        }
        return list;
    }
    return {};
}

QString Shell::licenceText(const QString &path) const
{
    USHELLNT_INTERNAL_ONLY(QString());
    for (const QVariant &entry : licences()) {
        if (entry.toMap().value(QStringLiteral("path")).toString() != path)
            continue;
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
            return {};
        return QString::fromUtf8(file.read(1024 * 1024));
    }
    return {};
}

QVariantList Shell::widgetsFor(QQuickWindow *window, const QString &name) const
{
    const auto *surface = qobject_cast<const Surface *>(window);
    return surface ? surface->widgets(name) : QVariantList();
}

// The window of the item (or the window) a panel is opened from.
static QWindow *windowOf(QObject *from)
{
    if (auto *item = qobject_cast<QQuickItem *>(from))
        return item->window();
    return qobject_cast<QWindow *>(from);
}

// Where on the screen the item a panel is opened from is (none: a window).
static QRect screenRectOf(QObject *from)
{
    auto *item = qobject_cast<QQuickItem *>(from);
    if (!item || !item->window())
        return {};
    const QRectF inScene = item->mapRectToScene(QRectF(0, 0, item->width(), item->height()));
    return QRect(item->window()->mapToGlobal(inScene.topLeft().toPoint()), inScene.size().toSize());
}

bool Shell::openPanel(const QString &pluginId, QObject *from) const
{
    return Panels::instance() && Panels::instance()->open(pluginId, windowOf(from), true, screenRectOf(from));
}

void Shell::closePanel(const QString &pluginId) const
{
    if (Panels::instance())
        Panels::instance()->close(pluginId);
}

void Shell::togglePanel(const QString &pluginId, QObject *from) const
{
    if (Panels::instance())
        Panels::instance()->toggle(pluginId, windowOf(from), true, screenRectOf(from));
}

QVariant Shell::state(const QString &file, const QString &key, const QVariant &fallback) const
{
    QSettings *settings = SharedState::instance()->file(file);
    return settings ? settings->value(key, fallback) : fallback;
}

void Shell::setState(const QString &file, const QString &key, const QVariant &value)
{
    QSettings *settings = SharedState::instance()->file(file);
    if (!settings || settings->value(key) == value)
        return;
    settings->setValue(key, value);
    settings->sync();
    ++SharedState::instance()->revision;
    emit SharedState::instance()->changed();
}

int Shell::stateRevision() const
{
    return SharedState::instance()->revision;
}

void Shell::setRegistry(const PluginRegistry *registry)
{
    g_registry = registry;
}

void Shell::bumpLayout()
{
    ++SharedState::instance()->layoutRevision;
    emit SharedState::instance()->layoutChanged();
}

void Shell::bumpLanguage()
{
    ++SharedState::instance()->languageRevision;
    emit SharedState::instance()->languageChanged();
}

int Shell::languageRevision() const
{
    return SharedState::instance()->languageRevision;
}

int Shell::layoutRevision() const
{
    return SharedState::instance()->layoutRevision;
}

void Shell::bumpPlugins()
{
    ++SharedState::instance()->pluginsRevision;
    emit SharedState::instance()->pluginsChanged();
}

int Shell::pluginsRevision() const
{
    return SharedState::instance()->pluginsRevision;
}

bool Shell::pluginOff(const QString &id) const
{
    // No host (a QML file tried on its own): nothing is turned off.
    return g_registry && !g_registry->find(id) && g_registry->turnedOff(id);
}

void Shell::resetEditMode()
{
    SharedState::instance()->editMode = false;
}

bool Shell::editMode() const
{
    return SharedState::instance()->editMode;
}

void Shell::setEditMode(bool on)
{
    USHELLNT_INTERNAL_ONLY();
    on = on && canEdit();
    if (SharedState::instance()->editMode == on)
        return;
    SharedState::instance()->editMode = on;
    emit SharedState::instance()->editChanged();
    if (on && Sounds::instance())
        Sounds::instance()->play(QStringLiteral("dialog-information"));
}

bool Shell::canEdit() const
{
    LayoutEditor *editor = LayoutEditor::instance();
    return !g_safeMode && editor && !editor->savePath().isEmpty() && !LayoutIO::locked()
           && !(Kiosk::instance() && Kiosk::instance()->active());
}

bool Shell::canUndo() const
{
    return LayoutEditor::instance() && LayoutEditor::instance()->canUndo();
}

bool Shell::canRedo() const
{
    return LayoutEditor::instance() && LayoutEditor::instance()->canRedo();
}

// A place among the widgets a slot shows -> its place in the layout's list:
// the widgets of plugins turned off are in the list but not shown, and so
// are those kept to other screens than the bar's (`screen`, when known).
static int layoutPlace(int surface, const QString &slot, int index, QScreen *screen = nullptr)
{
    if (index < 0 || !g_registry || !LayoutEditor::instance())
        return index;
    const QJsonArray list = LayoutEditor::instance()->json().value(QStringLiteral("surfaces")).toArray().at(surface).toObject()
                                .value(QStringLiteral("slots")).toObject().value(slot).toArray();
    const bool primary = screen && screen == QGuiApplication::primaryScreen();
    const int screenCount = int(QGuiApplication::screens().size());
    int shown = 0;
    bool hidden = false;
    for (qsizetype i = 0; i < list.size(); ++i) {
        const QJsonObject w = list.at(i).toObject();
        const QString plugin = w.value(QStringLiteral("plugin")).toString();
        if ((!g_registry->find(plugin) && g_registry->turnedOff(plugin))
            || (screen && !Surface::widgetWanted(w.value(QStringLiteral("screens")).toString(), primary, screenCount))) {
            hidden = true;
            continue;
        }
        if (shown == index)
            return hidden ? int(i) : index;
        ++shown;
    }
    return hidden ? -1 : index; // past the last one shown: at the end
}

bool Shell::moveWidget(const QString &id, int surface, const QString &slot, int index, QQuickWindow *window)
{
    USHELLNT_INTERNAL_ONLY(false);
    return canEdit()
           && LayoutEditor::instance()->moveWidget(id, surface, slot, layoutPlace(surface, slot, index, window ? window->screen() : nullptr));
}

bool Shell::removeWidget(const QString &id)
{
    USHELLNT_INTERNAL_ONLY(false);
    return canEdit() && LayoutEditor::instance()->removeWidget(id);
}

bool Shell::offerUndo(const QString &text, const QString &label)
{
    USHELLNT_INTERNAL_ONLY(false);
    Notices *notices = Notices::instance();
    LayoutEditor *editor = LayoutEditor::instance();
    if (!notices || !canEdit() || !editor->canUndo())
        return false;
    const auto watch = std::make_shared<QMetaObject::Connection>();
    const QString id = notices->offerBriefly(
        text, {QVariantMap{{QStringLiteral("id"), QStringLiteral("undo")}, {QStringLiteral("label"), label}}},
        [watch, self = QPointer<Shell>(this)](const QString &answer) {
            QObject::disconnect(*watch);
            if (answer == QLatin1String("undo") && self && self->canEdit())
                LayoutEditor::instance()->undo();
        });
    if (id.isEmpty())
        return false;
    *watch = connect(editor, &LayoutEditor::changed, notices, [notices, id] { notices->withdraw(id); });
    return true;
}

QString Shell::addWidget(const QString &plugin, int surface, const QString &slot, int index)
{
    USHELLNT_INTERNAL_ONLY(QString());
    const Manifest *m = g_registry ? g_registry->find(plugin) : nullptr;
    if (!canEdit() || !m || m->kind != QLatin1String("widget"))
        return QString();
    // The user's own choice: it shows even while it has nothing to say.
    return LayoutEditor::instance()->addWidget(plugin, surface, slot, index, {{QStringLiteral("showEmpty"), true}});
}

bool Shell::undo()
{
    USHELLNT_INTERNAL_ONLY(false);
    return canEdit() && LayoutEditor::instance()->undo();
}

bool Shell::redo()
{
    USHELLNT_INTERNAL_ONLY(false);
    return canEdit() && LayoutEditor::instance()->redo();
}

static QString described(const QJsonValue &value)
{
    return Translations::text(value); // in the shell's language
}

QVariantList Shell::widgetCatalog() const
{
    QVariantList list;
    if (!g_registry)
        return list;
    QList<const Manifest *> widgets;
    for (const Manifest &m : g_registry->plugins())
        if (m.kind == QLatin1String("widget") && !m.qmlUrl().isEmpty())
            widgets.append(&m);
    std::sort(widgets.begin(), widgets.end(),
              [](const Manifest *a, const Manifest *b) { return a->name().localeAwareCompare(b->name()) < 0; });
    // Whether the list may build the widget for a moment to see if it has
    // something to show: not when a service it needs reads the user's files
    // or keys or goes online - looking at a list must not start that.
    const auto harmless = [](const Manifest *m) {
        const auto reaches = [](const QJsonObject &json) {
            const QJsonObject may = json.value(QStringLiteral("permissions")).toObject();
            return may.contains(QStringLiteral("network")) || may.contains(QStringLiteral("files"))
                   || may.contains(QStringLiteral("secrets"));
        };
        if (reaches(m->json))
            return false;
        const QJsonObject needs = m->json.value(QStringLiteral("requires")).toObject();
        for (const Manifest &p : g_registry->plugins())
            for (const QJsonValue &service : p.json.value(QStringLiteral("provides")).toArray())
                if (needs.contains(service.toObject().value(QStringLiteral("service")).toString()) && reaches(p.json))
                    return false;
        return true;
    };
    for (const Manifest *m : widgets) {
        const QJsonObject about = m->json.value(QStringLiteral("widget")).toObject();
        list.append(QVariantMap{{QStringLiteral("id"), m->id},
                                {QStringLiteral("name"), m->name()},
                                {QStringLiteral("description"), described(m->json.value(QStringLiteral("description")))},
                                {QStringLiteral("glyph"), about.value(QStringLiteral("glyph")).toString()},
                                {QStringLiteral("waits"), described(about.value(QStringLiteral("waits")))},
                                {QStringLiteral("url"), harmless(m) ? m->qmlUrl() : QUrl()}});
    }
    return list;
}

QVariantList Shell::surfaceList() const
{
    QVariantList list;
    LayoutEditor *editor = LayoutEditor::instance();
    if (!editor)
        return list;
    const QJsonArray surfaces = editor->json().value(QStringLiteral("surfaces")).toArray();
    for (qsizetype i = 0; i < surfaces.size(); ++i) {
        const QJsonObject so = surfaces.at(i).toObject();
        const QString plugin = so.value(QStringLiteral("plugin")).toString();
        const Manifest *m = g_registry ? g_registry->find(plugin) : nullptr;
        list.append(QVariantMap{{QStringLiteral("index"), int(i)},
                                {QStringLiteral("plugin"), plugin},
                                {QStringLiteral("name"), m ? m->name() : plugin},
                                {QStringLiteral("edge"), so.value(QStringLiteral("edge")).toString(QStringLiteral("bottom"))},
                                {QStringLiteral("monitor"), [&so] {
                                     // A bar kept on one monitor: which (for "Move to").
                                     const ScreenSpec spec = ScreenSpec::fromJson(so.value(QStringLiteral("screens")));
                                     return spec.kind == ScreenSpec::Monitor ? spec.monitor.label() : QString();
                                 }()}});
    }
    return list;
}

int Shell::surfaceIndex(QQuickWindow *window) const
{
    const auto *surface = qobject_cast<const Surface *>(window);
    return surface ? surface->layoutIndex() : -1;
}

QVariantMap Shell::surfaceScreens(QQuickWindow *window) const
{
    QVariantMap map;
    const auto *surface = qobject_cast<const Surface *>(window);
    LayoutEditor *editor = LayoutEditor::instance();
    if (!surface || !editor || !surface->home())
        return map;
    const QJsonArray surfaces = editor->json().value(QStringLiteral("surfaces")).toArray();
    const int index = surface->layoutIndex();
    if (index < 0 || index >= surfaces.size())
        return map;
    const ScreenSpec spec = ScreenSpec::fromJson(surfaces.at(index).toObject().value(QStringLiteral("screens")));
    static const char *const kinds[] = {"all", "primary", "others", "one", "index", "monitor"};
    const ScreenInfo here = Surface::screenInfo(surface->home());
    map.insert(QStringLiteral("kind"), QString::fromLatin1(kinds[spec.kind]));
    map.insert(QStringLiteral("here"), here.label());
    if (spec.kind == ScreenSpec::Monitor) {
        map.insert(QStringLiteral("monitor"), spec.monitor.label());
        map.insert(QStringLiteral("pinnedHere"),
                   spec.match(Surface::screenInfos()).contains(QGuiApplication::screens().indexOf(surface->home())));
    } else {
        map.insert(QStringLiteral("pinnedHere"), false);
    }
    return map;
}

bool Shell::setSurfaceScreens(QQuickWindow *window, const QString &where)
{
    USHELLNT_INTERNAL_ONLY(false);
    const auto *surface = qobject_cast<const Surface *>(window);
    if (!surface || !surface->home())
        return false;
    // "here": this window's own monitor (the layout keeps the monitor, not
    // Qt's order of screens).
    if (where == QLatin1String("here"))
        return setBarScreens(surface->layoutIndex(), QStringLiteral("monitor"), surface->home());
    return setBarScreens(surface->layoutIndex(), where);
}

// The value "screens" takes for `where`: all, primary, others; screen:<n>
// (the n-th screen, from 1, as `ushellnt msg screens` lists them - stored
// as that monitor, by its serial, model and place, never by its number);
// "monitor" with `screen`. Undefined when `where` is none of these.
static QJsonValue screensValue(const QString &where, QScreen *screen)
{
    if (where == QLatin1String("all") || where == QLatin1String("primary") || where == QLatin1String("others"))
        return where;
    if (where == QLatin1String("monitor") && screen)
        return ScreenSpec::of(Surface::screenInfo(screen)).toJson();
    if (where.startsWith(QLatin1String("screen:"))) {
        bool ok = false;
        const int n = where.mid(7).toInt(&ok);
        const QList<QScreen *> screens = QGuiApplication::screens();
        if (ok && n >= 1 && n <= screens.size())
            return ScreenSpec::of(Surface::screenInfo(screens.at(n - 1))).toJson();
    }
    return QJsonValue(QJsonValue::Undefined);
}

bool Shell::setBarScreens(int index, const QString &where, QScreen *screen)
{
    LayoutEditor *editor = LayoutEditor::instance();
    if (!canEdit() || !editor)
        return false;
    const QJsonValue value = screensValue(where, screen);
    if (value.isUndefined())
        return false;
    QJsonArray surfaces = editor->json().value(QStringLiteral("surfaces")).toArray();
    if (index < 0 || index >= surfaces.size())
        return false;
    QJsonObject so = surfaces.at(index).toObject();
    const QJsonValue before = so.value(QStringLiteral("screens")); // undefined: the default
    if (before == value)
        return false; // already so
    so.insert(QStringLiteral("screens"), value);
    surfaces.replace(index, so);
    if (!editor->setValues(QJsonObject{{QStringLiteral("surfaces"), surfaces}}))
        return false;
    screensOnTrial(index, so.value(QStringLiteral("plugin")).toString(), before, value,
                   value.isString() ? value.toString() : QStringLiteral("monitor"));
    return true;
}

// Safe apply for "Show this bar on": the bar may now be on a screen the
// user does not look at, or on none. Back puts this bar's "screens" back -
// only while it is still what was chosen here, and only on the same bar;
// the rest of the layout, changed meanwhile or not, stays. Choosing again
// for the same bar is the same trial: Back goes to where it was first.
// The trial is about the monitor it came from and the one it went to: its
// Keep / Back shows on the new one (where the user now looks), and if
// either is unplugged while it counts it goes back (Trial::checkScreens).
// Back never strands the bar on a monitor that is gone: it is then shown on
// the main screen meanwhile ("otherwise": "primary" - the layout keeps the
// monitor, and the bar goes home when it returns).
void Shell::screensOnTrial(int index, const QString &pluginId, const QJsonValue &before, const QJsonValue &chosen,
                           const QString &where)
{
    Trial *trial = Trial::instance();
    if (!trial)
        return;
    const QString key = QStringLiteral("screens:%1:%2").arg(index).arg(pluginId);
    // What Back compares with: the latest choice of this trial.
    static std::shared_ptr<QJsonValue> latest;
    if (!(trial->active() && trial->key() == key))
        latest = std::make_shared<QJsonValue>(chosen);
    else
        *latest = chosen;
    const std::shared_ptr<QJsonValue> now = latest;
    QString what;
    if (where == QLatin1String("all"))
        what = tr("Bar on every screen");
    else if (where == QLatin1String("primary"))
        what = tr("Bar on the main screen");
    else if (where == QLatin1String("others"))
        what = tr("Bar on the screens without one");
    else
        what = tr("Bar only on %1").arg(ScreenSpec::fromJson(chosen).monitor.label());
    // Where it went first (its Keep / Back shows there), then where it was.
    const QList<ScreenSpec> screens{ScreenSpec::fromJson(chosen),
                                    before.isUndefined() || before.isNull() ? ScreenSpec() : ScreenSpec::fromJson(before)};
    trial->start(what, [index, pluginId, before, now] {
        LayoutEditor *editor = LayoutEditor::instance();
        if (!editor)
            return;
        QJsonArray surfaces = editor->json().value(QStringLiteral("surfaces")).toArray();
        if (index < 0 || index >= surfaces.size())
            return; // the bar is gone: nothing to put back
        QJsonObject so = surfaces.at(index).toObject();
        if (so.value(QStringLiteral("plugin")).toString() != pluginId || so.value(QStringLiteral("screens")) != *now)
            return; // another bar there now, or the user chose again meanwhile
        if (before.isUndefined() || before.isNull())
            so.remove(QStringLiteral("screens"));
        else
            so.insert(QStringLiteral("screens"), before);
        // Back to a monitor that is not connected (unplugged during the
        // trial, or away all along): shown on the main screen meanwhile.
        const ScreenSpec home = ScreenSpec::fromJson(before);
        const bool namesOne = home.kind == ScreenSpec::Monitor || home.kind == ScreenSpec::One
                              || home.kind == ScreenSpec::Index;
        const QList<ScreenInfo> connected = Trial::instance() ? Trial::instance()->connectedScreens()
                                                              : Surface::screenInfos();
        if (!before.isUndefined() && namesOne && home.match(connected).isEmpty()
            && so.value(QStringLiteral("otherwise")).toString() != QLatin1String("primary"))
            so.insert(QStringLiteral("otherwise"), QStringLiteral("primary"));
        surfaces.replace(index, so);
        editor->setValues(QJsonObject{{QStringLiteral("surfaces"), surfaces}});
    }, 15, key, screens);
}

namespace {
// A manifest's localized text: a plain string, or { "en": …, "pl": … }.
QString localized(const QJsonValue &v)
{
    return Translations::text(v); // in the shell's language
}

// The settings page of a plugin, with the values in effect.
QVariantList settingFields(const Manifest &plugin, const QVariantMap &values)
{
    QVariantList fields;
    const QJsonObject schema = plugin.json.value(QStringLiteral("settings")).toObject();
    // In the manifest's order (a JSON object forgets it): where each key
    // first appears after "settings" in the file.
    QFile file(QDir(plugin.folder).filePath(QStringLiteral("plugin.json")));
    const QString text = file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
    const qsizetype from = qMax<qsizetype>(0, text.indexOf(QLatin1String("\"settings\"")));
    QStringList keys = schema.keys();
    std::stable_sort(keys.begin(), keys.end(), [&](const QString &a, const QString &b) {
        auto at = [&](const QString &k) {
            const qsizetype i = text.indexOf(QLatin1Char('"') + k + QLatin1Char('"'), from);
            return i < 0 ? text.size() : i;
        };
        return at(a) < at(b);
    });
    for (const QString &key : std::as_const(keys)) {
        const QJsonObject s = schema.value(key).toObject();
        const QString type = s.value(QStringLiteral("type")).toString();
        if (type == QLatin1String("secret"))
            continue;
        QVariantList options;
        for (const QJsonValue &o : s.value(QStringLiteral("options")).toArray())
            options.append(QVariantMap{{QStringLiteral("value"), o.toObject().value(QStringLiteral("value")).toVariant()},
                                       {QStringLiteral("title"), localized(o.toObject().value(QStringLiteral("title")))}});
        const QVariant fallback = s.value(QStringLiteral("default")).toVariant();
        QVariantMap field{{QStringLiteral("key"), key},
                          {QStringLiteral("type"), type},
                          {QStringLiteral("title"), localized(s.value(QStringLiteral("title")))},
                          {QStringLiteral("description"), localized(s.value(QStringLiteral("description")))},
                          {QStringLiteral("default"), fallback},
                          {QStringLiteral("value"), values.value(key, fallback)},
                          {QStringLiteral("options"), options}};
        if (s.contains(QStringLiteral("minimum")))
            field.insert(QStringLiteral("minimum"), s.value(QStringLiteral("minimum")).toDouble());
        if (s.contains(QStringLiteral("maximum")))
            field.insert(QStringLiteral("maximum"), s.value(QStringLiteral("maximum")).toDouble());
        // A number whose 0 means "as usual": how much that is, and the least
        // the plugin makes of any other (SettingsForm steps over the rest).
        for (const QString &extra : {QStringLiteral("usual"), QStringLiteral("smallest")})
            if (s.contains(extra))
                field.insert(extra, s.value(extra).toDouble());
        // Also under "Tweaks" in the bar's card (official plugins only).
        field.insert(QStringLiteral("tweak"), s.value(QStringLiteral("tweak")).toBool() && Caller::official(plugin.id));
        fields.append(field);
    }
    return fields;
}

// `value` for setting `key` of `plugin`, as the layout keeps it: checked
// against the manifest, numbers kept within their bounds. Null: the
// default again. False when it cannot be that setting's value.
bool settingValue(const Manifest &plugin, const QString &key, const QVariant &value, QJsonValue *out)
{
    const QJsonObject s = plugin.json.value(QStringLiteral("settings")).toObject().value(key).toObject();
    const QString type = s.value(QStringLiteral("type")).toString();
    if (s.isEmpty() || type == QLatin1String("secret"))
        return false;
    if (!value.isValid() || value.isNull()) {
        *out = QJsonValue(QJsonValue::Null);
        return true;
    }
    auto bounded = [&s](double x) {
        if (s.contains(QStringLiteral("minimum")))
            x = qMax(x, s.value(QStringLiteral("minimum")).toDouble());
        if (s.contains(QStringLiteral("maximum")))
            x = qMin(x, s.value(QStringLiteral("maximum")).toDouble());
        return x;
    };
    bool ok = false;
    if (type == QLatin1String("boolean")) {
        if (value.typeId() != QMetaType::Bool)
            return false;
        *out = value.toBool();
    } else if (type == QLatin1String("integer")) {
        const double x = value.toDouble(&ok);
        if (!ok)
            return false;
        *out = qRound64(bounded(x));
    } else if (type == QLatin1String("number")) {
        const double x = value.toDouble(&ok);
        if (!ok)
            return false;
        *out = bounded(x);
    } else if (type == QLatin1String("enum")) {
        for (const QJsonValue &o : s.value(QStringLiteral("options")).toArray()) {
            const QJsonValue v = o.toObject().value(QStringLiteral("value"));
            if (v.toVariant().toString() == value.toString()) {
                *out = v;
                return true;
            }
        }
        return false;
    } else if (type == QLatin1String("color")) {
        if (!QColor::isValidColorName(value.toString()))
            return false;
        *out = value.toString();
    } else {
        *out = value.toString();
    }
    return true;
}

// `settings` with `key` set to `value` (null removes it: the default).
QJsonObject withSetting(QJsonObject settings, const QString &key, const QJsonValue &value)
{
    if (value.isNull())
        settings.remove(key);
    else
        settings.insert(key, value);
    return settings;
}
} // namespace

QVariantList Shell::surfaceSettings(QQuickWindow *window) const
{
    const auto *surface = qobject_cast<const Surface *>(window);
    LayoutEditor *editor = LayoutEditor::instance();
    const Manifest *plugin = surface && g_registry ? g_registry->find(surface->pluginId()) : nullptr;
    if (!plugin || !editor)
        return {};
    const QJsonArray surfaces = editor->json().value(QStringLiteral("surfaces")).toArray();
    const int index = surface->layoutIndex();
    const QJsonObject so = index >= 0 && index < surfaces.size() ? surfaces.at(index).toObject() : QJsonObject();
    return settingFields(*plugin, so.value(QStringLiteral("settings")).toObject().toVariantMap());
}

bool Shell::setSurfaceSetting(QQuickWindow *window, const QString &key, const QVariant &value)
{
    USHELLNT_INTERNAL_ONLY(false);
    const auto *surface = qobject_cast<const Surface *>(window);
    LayoutEditor *editor = LayoutEditor::instance();
    const Manifest *plugin = surface && g_registry ? g_registry->find(surface->pluginId()) : nullptr;
    QJsonValue v;
    if (!canEdit() || !plugin || !editor || !settingValue(*plugin, key, value, &v))
        return false;
    QJsonArray surfaces = editor->json().value(QStringLiteral("surfaces")).toArray();
    const int index = surface->layoutIndex();
    if (index < 0 || index >= surfaces.size())
        return false;
    QJsonObject so = surfaces.at(index).toObject();
    const QJsonObject settings = withSetting(so.value(QStringLiteral("settings")).toObject(), key, v);
    if (settings.isEmpty())
        so.remove(QStringLiteral("settings"));
    else
        so.insert(QStringLiteral("settings"), settings);
    surfaces.replace(index, so);
    // A spin box's arrow held down: one undo step, few writes.
    return editor->setValues(QJsonObject{{QStringLiteral("surfaces"), surfaces}},
                             QStringLiteral("surface:%1/%2").arg(index).arg(key));
}

// The bar's "mode": "autohide", or back to "reserve" (an overlay bar
// turned off again reserves its edge - the usual bar). One undo step.
bool Shell::setSurfaceAutoHide(QQuickWindow *window, bool on)
{
    const auto *surface = qobject_cast<const Surface *>(window);
    LayoutEditor *editor = LayoutEditor::instance();
    if (!canEdit() || !surface || !editor || surface->mode() == QLatin1String("window"))
        return false;
    QJsonArray surfaces = editor->json().value(QStringLiteral("surfaces")).toArray();
    const int index = surface->layoutIndex();
    if (index < 0 || index >= surfaces.size())
        return false;
    QJsonObject so = surfaces.at(index).toObject();
    const QString now = so.value(QStringLiteral("mode")).toString(QStringLiteral("reserve"));
    const QString next = on ? QStringLiteral("autohide") : now == QLatin1String("autohide") ? QStringLiteral("reserve") : now;
    if (next == now)
        return true; // already so: no step
    so.insert(QStringLiteral("mode"), next);
    surfaces.replace(index, so);
    return editor->setValues(QJsonObject{{QStringLiteral("surfaces"), surfaces}});
}

QVariantList Shell::tweakSettings(QQuickWindow *window) const
{
    const auto *surface = qobject_cast<const Surface *>(window);
    LayoutEditor *editor = LayoutEditor::instance();
    if (!surface || !editor || !g_registry)
        return {};
    const QJsonArray surfaces = editor->json().value(QStringLiteral("surfaces")).toArray();
    const int index = surface->layoutIndex();
    if (index < 0 || index >= surfaces.size())
        return {};
    const QJsonObject so = surfaces.at(index).toObject();
    QVariantList out;
    // The core's own first: the bar slides away ("surface/autoHide" - the
    // layout's "mode", not a plugin setting, so every bar has it).
    if (surface->mode() != QLatin1String("window")) {
        const bool on = so.value(QStringLiteral("mode")).toString() == QLatin1String("autohide");
        out.append(QVariantMap{{QStringLiteral("key"), QStringLiteral("surface/autoHide")},
                               {QStringLiteral("type"), QStringLiteral("boolean")},
                               {QStringLiteral("title"), tr("Hide automatically")},
                               {QStringLiteral("description"),
                                tr("The bar slides away and comes back when the pointer rests on the screen edge.")},
                               {QStringLiteral("default"), false},
                               {QStringLiteral("value"), on},
                               {QStringLiteral("options"), QVariantList()},
                               {QStringLiteral("tweak"), true}});
    }
    // Windows' text size (the layout's "followTextScale", for the whole
    // shell - the same row in every bar's card).
    out.append(QVariantMap{{QStringLiteral("key"), QStringLiteral("look/followTextScale")},
                           {QStringLiteral("type"), QStringLiteral("boolean")},
                           {QStringLiteral("title"), tr("Follow Windows text size")},
                           {QStringLiteral("description"),
                            tr("Text grows with Accessibility > Text size in Windows' settings; on the bars up to one and a half times.")},
                           {QStringLiteral("default"), true},
                           {QStringLiteral("value"), editor->json().value(QStringLiteral("followTextScale")).toBool(true)},
                           {QStringLiteral("options"), QVariantList()},
                           {QStringLiteral("tweak"), true},
                           // The administrator's (SettingsForm: shown, not changed).
                           {QStringLiteral("fixed"), editor->forced().contains(QStringLiteral("followTextScale"))}});
    // The bar's own next ("bar/<key>"), then its widgets' in slot order
    // ("widget/<id>/<key>"): the card sends each back to where it lives.
    if (const Manifest *plugin = g_registry->find(surface->pluginId())) {
        for (const QVariant &f : settingFields(*plugin, so.value(QStringLiteral("settings")).toObject().toVariantMap())) {
            QVariantMap field = f.toMap();
            if (!field.value(QStringLiteral("tweak")).toBool())
                continue;
            field.insert(QStringLiteral("key"), QStringLiteral("bar/") + field.value(QStringLiteral("key")).toString());
            out.append(field);
        }
    }
    const QJsonObject slotsJson = so.value(QStringLiteral("slots")).toObject();
    QHash<QString, int> seen; // a second clock on the bar: its rows say which
    for (const QString &slot : {QStringLiteral("start"), QStringLiteral("center"), QStringLiteral("end")}) {
        const QJsonArray widgets = slotsJson.value(slot).toArray();
        for (const QJsonValue &wv : widgets) {
            const QJsonObject w = wv.toObject();
            const QString id = w.value(QStringLiteral("id")).toString();
            const Manifest *plugin = g_registry->find(w.value(QStringLiteral("plugin")).toString());
            if (id.isEmpty() || !plugin)
                continue;
            const int nth = ++seen[plugin->id];
            for (const QVariant &f : settingFields(*plugin, w.value(QStringLiteral("settings")).toObject().toVariantMap())) {
                QVariantMap field = f.toMap();
                if (!field.value(QStringLiteral("tweak")).toBool())
                    continue;
                field.insert(QStringLiteral("key"), QStringLiteral("widget/%1/%2").arg(id, field.value(QStringLiteral("key")).toString()));
                if (nth > 1)
                    field.insert(QStringLiteral("title"), tr("%1 (%2)").arg(field.value(QStringLiteral("title")).toString()).arg(nth));
                out.append(field);
            }
        }
    }
    return out;
}

bool Shell::setTweak(QQuickWindow *window, const QString &key, const QVariant &value)
{
    USHELLNT_INTERNAL_ONLY(false);
    if (key == QLatin1String("surface/autoHide"))
        return value.typeId() == QMetaType::Bool && setSurfaceAutoHide(window, value.toBool());
    if (key == QLatin1String("look/followTextScale")) {
        LayoutEditor *editor = LayoutEditor::instance();
        if (value.typeId() != QMetaType::Bool || !editor || !canEdit()
            || editor->forced().contains(QStringLiteral("followTextScale")))
            return false;
        // The default (on) leaves the key out of the file.
        const QJsonValue v = value.toBool() ? QJsonValue() : QJsonValue(false);
        return editor->setValues(QJsonObject{{QStringLiteral("followTextScale"), v}});
    }
    if (key == QLatin1String("look/blurBehind")) {
        // The layout's "backdrop": Windows' blur behind the popovers (the
        // Glass page's switch). The default (on) leaves the key out.
        LayoutEditor *editor = LayoutEditor::instance();
        if (value.typeId() != QMetaType::Bool || !editor || !canEdit()
            || editor->forced().contains(QStringLiteral("backdrop")))
            return false;
        const QJsonValue v = value.toBool() ? QJsonValue() : QJsonValue(QStringLiteral("drawn"));
        return editor->setValues(QJsonObject{{QStringLiteral("backdrop"), v}});
    }
    if (key.startsWith(QLatin1String("bar/")))
        return setSurfaceSetting(window, key.mid(4), value);
    if (key.startsWith(QLatin1String("widget/"))) {
        const qsizetype last = key.lastIndexOf(QLatin1Char('/'));
        if (last > 7)
            return setWidgetSetting(key.mid(7, last - 7), key.mid(last + 1), value);
    }
    return false;
}

namespace {
// The glass tint the layout says, the administrator's over the user's.
double savedGlassTint()
{
    LayoutEditor *editor = LayoutEditor::instance();
    return editor ? qBound(0.0, editor->json().value(QStringLiteral("glassTint")).toDouble(0.5), 1.0) : 0.5;
}
} // namespace

QVariantMap Shell::glassTintSetting() const
{
    LayoutEditor *editor = LayoutEditor::instance();
    const bool forced = editor && editor->forced().contains(QStringLiteral("glassTint"));
    // The blur switch beside it ("look/blurBehind"): its own lock.
    const bool blurForced = editor && editor->forced().contains(QStringLiteral("backdrop"));
    return {{QStringLiteral("value"), savedGlassTint()}, {QStringLiteral("editable"), canEdit() && !forced},
            {QStringLiteral("blurEditable"), canEdit() && !blurForced}, {QStringLiteral("blurFixed"), blurForced}};
}

void Shell::previewGlassTint(double tint)
{
    USHELLNT_INTERNAL_ONLY();
    // Only what may be saved is shown: a locked layout keeps its tint.
    const bool editable = glassTintSetting().value(QStringLiteral("editable")).toBool();
    Theme::instance()->setTint(tint >= 0 && editable ? qBound(0.0, tint, 1.0) : savedGlassTint());
}

bool Shell::setGlassTint(double tint)
{
    USHELLNT_INTERNAL_ONLY(false);
    LayoutEditor *editor = LayoutEditor::instance();
    // Kept to whole percent: the layout file stays readable.
    const double value = std::round(qBound(0.0, tint, 1.0) * 100) / 100;
    const bool saved = glassTintSetting().value(QStringLiteral("editable")).toBool()
                       && editor->setValues(QJsonObject{{QStringLiteral("glassTint"), value}}, QStringLiteral("glassTint"));
    // Saved or not, the bars show what the layout now says (the host sets
    // it too when the layout changes; this covers "nothing changed").
    Theme::instance()->setTint(savedGlassTint());
    return saved;
}

namespace {
// Where widget `id` is in the layout's JSON; false if nowhere.
bool findWidget(const QJsonObject &layout, const QString &id, int *surface, QString *slot, int *index)
{
    const QJsonArray surfaces = layout.value(QStringLiteral("surfaces")).toArray();
    for (qsizetype si = 0; si < surfaces.size(); ++si) {
        const QJsonObject slotsJson = surfaces.at(si).toObject().value(QStringLiteral("slots")).toObject();
        for (auto it = slotsJson.begin(); it != slotsJson.end(); ++it) {
            const QJsonArray widgets = it->toArray();
            for (qsizetype wi = 0; wi < widgets.size(); ++wi) {
                if (widgets.at(wi).toObject().value(QStringLiteral("id")).toString() == id) {
                    *surface = int(si);
                    *slot = it.key();
                    *index = int(wi);
                    return true;
                }
            }
        }
    }
    return false;
}
} // namespace

QVariantList Shell::widgetSettings(const QString &id) const
{
    LayoutEditor *editor = LayoutEditor::instance();
    int si = -1, wi = -1;
    QString slot;
    if (!editor || !g_registry || !findWidget(editor->json(), id, &si, &slot, &wi))
        return {};
    const QJsonObject w = editor->json().value(QStringLiteral("surfaces")).toArray().at(si).toObject()
                              .value(QStringLiteral("slots")).toObject().value(slot).toArray().at(wi).toObject();
    const Manifest *plugin = g_registry->find(w.value(QStringLiteral("plugin")).toString());
    return plugin ? settingFields(*plugin, w.value(QStringLiteral("settings")).toObject().toVariantMap()) : QVariantList();
}

bool Shell::setWidgetSetting(const QString &id, const QString &key, const QVariant &value)
{
    USHELLNT_INTERNAL_ONLY(false);
    LayoutEditor *editor = LayoutEditor::instance();
    int si = -1, wi = -1;
    QString slot;
    if (!canEdit() || !editor || !g_registry || !findWidget(editor->json(), id, &si, &slot, &wi))
        return false;
    QJsonArray surfaces = editor->json().value(QStringLiteral("surfaces")).toArray();
    QJsonObject so = surfaces.at(si).toObject();
    QJsonObject slotsJson = so.value(QStringLiteral("slots")).toObject();
    QJsonArray widgets = slotsJson.value(slot).toArray();
    QJsonObject w = widgets.at(wi).toObject();
    const Manifest *plugin = g_registry->find(w.value(QStringLiteral("plugin")).toString());
    QJsonValue v;
    if (!plugin || !settingValue(*plugin, key, value, &v))
        return false;
    const QJsonObject settings = withSetting(w.value(QStringLiteral("settings")).toObject(), key, v);
    if (settings.isEmpty())
        w.remove(QStringLiteral("settings"));
    else
        w.insert(QStringLiteral("settings"), settings);
    widgets.replace(wi, w);
    slotsJson.insert(slot, widgets);
    so.insert(QStringLiteral("slots"), slotsJson);
    surfaces.replace(si, so);
    return editor->setValues(QJsonObject{{QStringLiteral("surfaces"), surfaces}},
                             QStringLiteral("widget:%1/%2").arg(id, key));
}

QString Shell::widgetScreens(const QString &id) const
{
    LayoutEditor *editor = LayoutEditor::instance();
    int si = -1, wi = -1;
    QString slot;
    if (!editor || !findWidget(editor->json(), id, &si, &slot, &wi))
        return QString();
    const QJsonObject w = editor->json().value(QStringLiteral("surfaces")).toArray().at(si).toObject()
                              .value(QStringLiteral("slots")).toObject().value(slot).toArray().at(wi).toObject();
    const QString where = w.value(QStringLiteral("screens")).toString();
    return where == QLatin1String("primary") || where == QLatin1String("others") ? where : QStringLiteral("all");
}

// Changes a widget's own entry in the layout (one undo step).
static bool changeWidget(const QString &id, const std::function<void(QJsonObject &)> &change)
{
    LayoutEditor *editor = LayoutEditor::instance();
    int si = -1, wi = -1;
    QString slot;
    if (!editor || !findWidget(editor->json(), id, &si, &slot, &wi))
        return false;
    QJsonArray surfaces = editor->json().value(QStringLiteral("surfaces")).toArray();
    QJsonObject so = surfaces.at(si).toObject();
    QJsonObject slotsJson = so.value(QStringLiteral("slots")).toObject();
    QJsonArray widgets = slotsJson.value(slot).toArray();
    QJsonObject w = widgets.at(wi).toObject();
    change(w);
    widgets.replace(wi, w);
    slotsJson.insert(slot, widgets);
    so.insert(QStringLiteral("slots"), slotsJson);
    surfaces.replace(si, so);
    return editor->setValues(QJsonObject{{QStringLiteral("surfaces"), surfaces}});
}

bool Shell::setWidgetScreens(const QString &id, const QString &where)
{
    USHELLNT_INTERNAL_ONLY(false);
    if (where != QLatin1String("all") && where != QLatin1String("primary") && where != QLatin1String("others"))
        return false;
    return canEdit() && changeWidget(id, [&where](QJsonObject &w) {
        if (where == QLatin1String("all"))
            w.remove(QStringLiteral("screens")); // the default
        else
            w.insert(QStringLiteral("screens"), where);
    });
}

bool Shell::setWidgetShowEmpty(const QString &id, bool on)
{
    USHELLNT_INTERNAL_ONLY(false);
    return canEdit() && changeWidget(id, [on](QJsonObject &w) {
        if (on)
            w.insert(QStringLiteral("showEmpty"), true);
        else
            w.remove(QStringLiteral("showEmpty")); // the default
    });
}

QStringList Shell::fontFamilies(bool monoOnly) const
{
    return Fonts::families(monoOnly);
}

bool Shell::setFont(const QString &role, const QString &family)
{
    USHELLNT_INTERNAL_ONLY(false);
    if (!canEdit() || (role != QLatin1String("ui") && role != QLatin1String("mono")))
        return false;
    QJsonObject fonts = LayoutEditor::instance()->json().value(QStringLiteral("fonts")).toObject();
    if (family.isEmpty())
        fonts.remove(role);
    else
        fonts.insert(role, family);
    return LayoutEditor::instance()->setValue(QStringLiteral("fonts"), fonts.isEmpty() ? QJsonValue() : QJsonValue(fonts));
}

QStringList Shell::bundledFonts() const
{
    return Fonts::bundled();
}

bool Shell::bundledFontsInstalled() const
{
    return Fonts::bundledInstalled();
}

QString Shell::installBundledFonts()
{
    USHELLNT_INTERNAL_ONLY(QStringLiteral("not for plugins"));
    if (kiosk())
        return QStringLiteral("not in kiosk mode");
    QString why;
    const bool ok = !Fonts::installBundled(&why).isEmpty();
    emit fontsInstalledChanged();
    return ok ? QString() : why;
}

QString Shell::uninstallBundledFonts()
{
    USHELLNT_INTERNAL_ONLY(QStringLiteral("not for plugins"));
    if (kiosk())
        return QStringLiteral("not in kiosk mode");
    QString why;
    const bool ok = Fonts::uninstallBundled(&why);
    emit fontsInstalledChanged();
    return ok ? QString() : why;
}

bool Shell::isPanelOpen(const QString &pluginId) const
{
    return Panels::instance() && Panels::instance()->isOpen(pluginId);
}

QString Shell::reportProblem() const
{
    const QString folder = BugReport::create();
    // Show it - unless a test or a script chose where reports go.
    if (!folder.isEmpty() && qEnvironmentVariableIsEmpty("USHELLNT_REPORT_DIR"))
        QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
    return folder;
}

namespace {
Shell::CommandHandler g_commands;
}

void Shell::setCommandHandler(CommandHandler handler)
{
    g_commands = std::move(handler);
}

namespace {

// What any plugin may run through Shell.command(): commands that only read,
// or open what the user could open anyway (docs/plugin-api.md). The rest -
// layouts, presets, kiosk, modes, themes, quitting ... - is for the core's
// own QML and the official plugins.
bool commandForEveryone(const QStringList &args)
{
    static const QStringList reading = {
        QStringLiteral("schemes"), QStringLiteral("themes"), QStringLiteral("panels"),  QStringLiteral("widgets"),
        QStringLiteral("keys"),    QStringLiteral("missing"), QStringLiteral("plugins"), QStringLiteral("jobs"),
        QStringLiteral("mode"),    QStringLiteral("policy"),  QStringLiteral("store"),
        QStringLiteral("shortcuts"),
    };
    if (args.size() == 1)
        return reading.contains(args.first());
    if (args.size() == 2 && (args.first() == QLatin1String("keys") || args.first() == QLatin1String("shortcuts")))
        return args.at(1) == QLatin1String("tsv");
    if (args.size() == 2 && args.first() == QLatin1String("palette"))
        return args.at(1) == QLatin1String("open") || args.at(1) == QLatin1String("close");
    return false;
}

} // namespace

QVariantMap Shell::command(const QStringList &args) const
{
    if (!Caller::trusted() && !commandForEveryone(args)) {
        QString why;
        Caller::refuseCurrent(QStringLiteral("shell"),
                              QStringLiteral("\"%1\" is the shell's own").arg(args.join(QLatin1Char(' '))), &why);
        return {{QStringLiteral("ok"), false}, {QStringLiteral("output"), why}};
    }
    if (!g_commands)
        return {{QStringLiteral("ok"), false}, {QStringLiteral("output"), QStringLiteral("no shell")}};
    bool ok = false;
    const QString output = g_commands(args, &ok);
    return {{QStringLiteral("ok"), ok}, {QStringLiteral("output"), output}};
}

QString Shell::mode() const
{
    return Modes::instance() ? Modes::instance()->active() : QString();
}

bool Shell::setMode(const QString &mode)
{
    USHELLNT_INTERNAL_ONLY(false);
    return Modes::instance() && Modes::instance()->set(mode);
}

bool Shell::unseen() const
{
    return SharedState::instance()->unseen;
}

void Shell::setUnseen(bool unseen)
{
    SharedState *state = SharedState::instance();
    if (state->unseen == unseen)
        return;
    state->unseen = unseen;
    emit state->unseenChanged();
}

bool Shell::powerSaving() const
{
    return SharedState::instance()->powerSaving;
}

void Shell::setPowerSaving(bool saving)
{
    SharedState *state = SharedState::instance();
    if (state->powerSaving == saving)
        return;
    state->powerSaving = saving;
    emit state->powerSavingChanged();
}

void Shell::announceWake(const QString &reason)
{
    emit SharedState::instance()->woke(reason);
}

void Shell::announceWidgetStopped(const QString &pluginId, const QString &reason)
{
    emit SharedState::instance()->widgetStopped(pluginId, reason);
}

bool Shell::retryWidget(const QString &pluginId)
{
    USHELLNT_INTERNAL_ONLY(false);
    if (pluginId.isEmpty())
        return false;
    const bool recorded = StoppedPlugins::clear(pluginId);
    if (g_reapplyWidgets)
        g_reapplyWidgets(); // tiles made as error tiles at start; a session's stop forgotten
    emit SharedState::instance()->widgetRetried(pluginId); // tiles stopped since: load again
    qInfo().noquote() << "widget" << pluginId << (recorded ? "was stopped for good - back" : "back");
    return true;
}

void Shell::setReapplyWidgets(const std::function<void()> &reapply)
{
    g_reapplyWidgets = reapply;
}

QStringList Shell::modeChanges() const
{
    return Modes::instance() ? Modes::instance()->changes() : QStringList();
}

QDateTime Shell::modeSince() const
{
    return Modes::instance() ? Modes::instance()->since() : QDateTime();
}

QDateTime Shell::modeUntil() const
{
    return Modes::instance() ? Modes::instance()->until() : QDateTime();
}

bool Shell::setModeUntil(const QString &mode, const QDateTime &until)
{
    USHELLNT_INTERNAL_ONLY(false);
    return Modes::instance() && Modes::instance()->set(mode, until);
}

QVariantMap Shell::timeZone(const QString &zone, const QDateTime &at) const
{
    const QByteArray id = zone.trimmed().toUtf8();
    QTimeZone tz;
    if (!id.isEmpty()) {
        if (QTimeZone::isTimeZoneIdAvailable(id))
            tz = QTimeZone(id);
        else if (const QByteArray iana = QTimeZone::windowsIdToDefaultIanaId(id); !iana.isEmpty())
            tz = QTimeZone(iana); // "Tokyo Standard Time"
        else
            tz = QTimeZone(id); // "UTC+05:30" and the like
    }
    if (!tz.isValid())
        return {{QStringLiteral("valid"), false}};
    const QString iana = QString::fromUtf8(tz.id());
    // "America/Argentina/Buenos_Aires" -> "Buenos Aires"; an offset id stays.
    QString city = iana.section(QLatin1Char('/'), -1);
    city.replace(QLatin1Char('_'), QLatin1Char(' '));
    return {{QStringLiteral("valid"), true},
            {QStringLiteral("id"), iana},
            {QStringLiteral("city"), city},
            {QStringLiteral("offset"), tz.offsetFromUtc(at.isValid() ? at : QDateTime::currentDateTime())}};
}

void Shell::restartModeTimer()
{
    USHELLNT_INTERNAL_ONLY();
    if (Modes::instance())
        Modes::instance()->restartTimer();
}

bool Shell::quiet() const
{
    return Modes::instance() && Modes::instance()->quiet();
}

QVariantMap Shell::windowsFocus() const
{
    return Modes::windowsFocus();
}

bool Shell::openSystemSettings(const QString &which) const
{
    USHELLNT_INTERNAL_ONLY(false);
    return Modes::openSettings(which);
}

QVariantList Shell::presets() const
{
    return Presets::list();
}

QVariantList Shell::bars() const
{
    USHELLNT_INTERNAL_ONLY({});
    QMap<int, Surface *> byIndex;
    QScreen *primary = QGuiApplication::primaryScreen();
    for (QWindow *w : QGuiApplication::topLevelWindows()) {
        auto *s = qobject_cast<Surface *>(w);
        if (!s || s->retired() || s->layoutIndex() < 0)
            continue;
        Surface *&kept = byIndex[s->layoutIndex()];
        if (!kept || (s->screen() == primary && kept->screen() != primary))
            kept = s;
    }
    QVariantList out;
    for (auto it = byIndex.cbegin(); it != byIndex.cend(); ++it) {
        Surface *s = it.value();
        const Manifest *m = g_registry ? g_registry->find(s->pluginId()) : nullptr;
        out.append(QVariantMap{{QStringLiteral("index"), it.key()},
                               {QStringLiteral("plugin"), s->pluginId()},
                               {QStringLiteral("name"), m ? m->name() : s->pluginId()},
                               {QStringLiteral("edge"), s->config().edge},
                               {QStringLiteral("screen"), s->screen() ? s->screen()->name() : QString()},
                               {QStringLiteral("window"), QVariant::fromValue<QObject *>(s)}});
    }
    return out;
}

QString Shell::lookValue(const QString &key) const
{
    LayoutEditor *editor = LayoutEditor::instance();
    return editor ? editor->json().value(key).toString() : QString();
}

bool Shell::setLook(const QString &key, const QString &value)
{
    USHELLNT_INTERNAL_ONLY(false);
    LayoutEditor *editor = LayoutEditor::instance();
    if (!editor || !canEdit() || editor->forced().contains(key))
        return false;
    bool valid = false;
    if (key == QLatin1String("theme")) {
        const Manifest *m = g_registry ? g_registry->find(value) : nullptr;
        valid = m && m->kind == QLatin1String("theme");
    } else if (key == QLatin1String("colors")) {
        valid = value == QLatin1String("theme") || !Host::colorsPath(value).isEmpty();
    } else if (key == QLatin1String("accent")) {
        valid = value == QLatin1String("theme") || value == QLatin1String("system") || value == QLatin1String("wallpaper")
                || (value.startsWith(QLatin1Char('#')) && QColor::fromString(value).isValid());
    } else if (key == QLatin1String("backdrop")) {
        valid = value == QLatin1String("system") || value == QLatin1String("drawn");
    }
    if (!valid)
        return false;
    // The defaults leave the key out of the file.
    const bool isDefault = (key == QLatin1String("colors") || key == QLatin1String("accent")) ? value == QLatin1String("theme")
                           : key == QLatin1String("backdrop") ? value == QLatin1String("system") : false;
    const QJsonValue v = isDefault ? QJsonValue() : QJsonValue(value);
    if (editor->json().value(key) != v)
        return editor->setValues(QJsonObject{{key, v}}); // the host applies it, dropping a session's choice
    // The layout says so already, but a theme or colours picked for the
    // session only (`msg theme`, the palette) may be showing instead.
    if (key == QLatin1String("theme") || key == QLatin1String("colors"))
        command({key, value});
    return true;
}

QVariantList Shell::themeSwatches() const
{
    QVariantList out;
    if (!g_registry)
        return out;
    const QString current = Theme::instance()->id();
    const auto colours = [](const QJsonObject &c) {
        QVariantMap m;
        for (const char *k : {"surface", "text", "accent", "background"})
            m.insert(QString::fromLatin1(k), c.value(QLatin1String(k)).toString());
        return m;
    };
    for (const Manifest &m : g_registry->plugins()) {
        if (m.kind != QLatin1String("theme"))
            continue;
        QFile f(m.tokensPath());
        const QJsonObject tokens = f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
        const QJsonObject c = tokens.value(QStringLiteral("colors")).toObject();
        out.append(QVariantMap{{QStringLiteral("id"), m.id},
                               {QStringLiteral("name"), m.name()},
                               {QStringLiteral("current"), m.id == current},
                               {QStringLiteral("light"), colours(c.value(QStringLiteral("light")).toObject())},
                               {QStringLiteral("dark"), colours(c.value(QStringLiteral("dark")).toObject())}});
    }
    std::sort(out.begin(), out.end(), [](const QVariant &a, const QVariant &b) {
        return a.toMap().value(QStringLiteral("name")).toString().compare(b.toMap().value(QStringLiteral("name")).toString(),
                                                                          Qt::CaseInsensitive) < 0;
    });
    return out;
}

namespace {
// What the last applyPreset left out, for the presets panel's message.
QString g_presetNote;
} // namespace

bool Shell::applyPreset(const QString &id, const QStringList &parts)
{
    USHELLNT_INTERNAL_ONLY(false);
    g_presetNote.clear();
    QString why;
    const bool done = canEdit() && Presets::apply(id, parts, true, &why, &g_presetNote);
    if (!done && g_presetNote.isEmpty() && why.startsWith(QLatin1String("policy:")))
        g_presetNote = why;
    return done;
}

QString Shell::presetNote() const
{
    return g_presetNote;
}

int Shell::ownShortcutCount() const
{
    const LayoutEditor *editor = LayoutEditor::instance();
    return editor ? Presets::ownShortcuts(editor->json()).size() : 0;
}

QVariantList Shell::presetSources() const
{
    return LayoutEditor::instance() ? Presets::provenance(LayoutEditor::instance()->json()) : QVariantList();
}

bool Shell::resetSetting(const QString &key)
{
    USHELLNT_INTERNAL_ONLY(false);
    return canEdit() && Presets::reset(key);
}

void Shell::keepTrial()
{
    USHELLNT_INTERNAL_ONLY();
    if (Trial::instance())
        Trial::instance()->keep();
}

void Shell::revertTrial()
{
    USHELLNT_INTERNAL_ONLY();
    if (Trial::instance())
        Trial::instance()->revert();
}

bool Shell::trialActive() const
{
    return Trial::instance() && Trial::instance()->active();
}

int Shell::trialSeconds() const
{
    return Trial::instance() ? Trial::instance()->secondsLeft() : 0;
}

QString Shell::trialText() const
{
    return Trial::instance() ? Trial::instance()->description() : QString();
}

bool Shell::layoutLocked() const
{
    return LayoutIO::locked();
}

QVariantMap Shell::policy() const
{
    const Policy::Rules rules = Policy::current();
    LayoutEditor *editor = LayoutEditor::instance();
    QStringList fixed = editor ? editor->forced().keys() : QStringList();
    fixed.sort();
    return {{QStringLiteral("any"), rules.any()},
            {QStringLiteral("fixed"), fixed},
            {QStringLiteral("pluginInstallOff"), rules.pluginInstallOff},
            {QStringLiteral("layoutGiven"), !rules.forceLayout.isEmpty()}};
}

bool Shell::fixedByPolicy(const QString &key) const
{
    LayoutEditor *editor = LayoutEditor::instance();
    return editor && editor->forced().contains(key);
}

void Shell::notifyPolicy()
{
    emit SharedState::instance()->editChanged();
}

bool Shell::setLayoutLocked(bool locked)
{
    USHELLNT_INTERNAL_ONLY(false);
    if (g_safeMode || !LayoutIO::setLocked(locked))
        return false;
    if (locked)
        setEditMode(false);
    return true;
}

QVariantMap Shell::exportLayout(const QUrl &file) const
{
    USHELLNT_INTERNAL_ONLY(QVariantMap{{QStringLiteral("error"), QStringLiteral("not for plugins")}});
    QString error;
    QStringList leftOut;
    if (!LayoutIO::exportTo(file.isLocalFile() ? file.toLocalFile() : file.toString(), &error, &leftOut))
        return {{QStringLiteral("error"), error}, {QStringLiteral("leftOut"), QStringList()}};
    return {{QStringLiteral("error"), QString()}, {QStringLiteral("leftOut"), leftOut}};
}

QString Shell::importLayout(const QUrl &file)
{
    USHELLNT_INTERNAL_ONLY(QStringLiteral("not for plugins"));
    if (!canEdit())
        return LayoutIO::locked() ? QStringLiteral("the layout is locked") : QStringLiteral("the layout cannot be changed now");
    QString error;
    return LayoutIO::importFrom(file.isLocalFile() ? file.toLocalFile() : file.toString(), true, &error) ? QString() : error;
}

QVariantMap Shell::importYasb(const QUrl &file)
{
    USHELLNT_INTERNAL_ONLY(QVariantMap{{QStringLiteral("error"), QStringLiteral("not for plugins")}});
    if (!canEdit())
        return {{QStringLiteral("error"), LayoutIO::locked() ? QStringLiteral("the layout is locked") : QStringLiteral("the layout cannot be changed now")}};
    YasbImport::Result r;
    QString error;
    if (!YasbImport::importFile(file.isLocalFile() ? file.toLocalFile() : file.toString(), true, &r, &error))
        return {{QStringLiteral("error"), error}};
    return {{QStringLiteral("error"), QString()},
            {QStringLiteral("widgets"), r.widgets},
            {QStringLiteral("notes"), r.notes},
            {QStringLiteral("mapped"), r.mappedCount()},
            {QStringLiteral("unmapped"), r.unmappedCount()}};
}

QUrl Shell::yasbFolder() const
{
    USHELLNT_INTERNAL_ONLY(QUrl());
    const QString folder = YasbImport::defaultFolder();
    return QUrl::fromLocalFile(QDir(folder).exists() ? folder : QDir::homePath());
}

QString Shell::savePreset(const QString &name, const QStringList &parts)
{
    USHELLNT_INTERNAL_ONLY(QString());
    return canEdit() ? Presets::save(name, parts) : QString();
}

QVariantMap Shell::presetPreview(const QString &id) const
{
    const QJsonObject preset = Presets::find(id);
    const QJsonObject parts = preset.value(QStringLiteral("parts")).toObject();
    const QJsonObject layout = LayoutEditor::instance() ? LayoutEditor::instance()->json() : QJsonObject();

    // The bars: the preset's own, else the ones on screen now.
    const QJsonArray surfaces = parts.contains(QStringLiteral("bars"))
                                    ? parts.value(QStringLiteral("bars")).toObject().value(QStringLiteral("surfaces")).toArray()
                                    : layout.value(QStringLiteral("surfaces")).toArray();
    QVariantList bars;
    for (const QJsonValue &v : surfaces) {
        const QJsonObject s = v.toObject();
        const QString plugin = s.value(QStringLiteral("plugin")).toString();
        const Manifest *m = g_registry ? g_registry->find(plugin) : nullptr;
        const bool menubar = m && m->json.value(QStringLiteral("surface")).toObject().value(QStringLiteral("type")).toString() == QLatin1String("menubar");
        const QString style = s.value(QStringLiteral("settings")).toObject().value(QStringLiteral("style")).toString(QStringLiteral("dock"));
        const QJsonObject slotsJson = s.value(QStringLiteral("slots")).toObject();
        bars.append(QVariantMap{{QStringLiteral("edge"), s.value(QStringLiteral("edge")).toString(menubar ? QStringLiteral("top") : QStringLiteral("bottom"))},
                                {QStringLiteral("shape"), menubar ? QStringLiteral("menubar") : style},
                                {QStringLiteral("start"), int(slotsJson.value(QStringLiteral("start")).toArray().size())},
                                {QStringLiteral("center"), int(slotsJson.value(QStringLiteral("center")).toArray().size())},
                                {QStringLiteral("end"), int(slotsJson.value(QStringLiteral("end")).toArray().size())}});
    }

    // The look: the preset's, else the current one; theme tokens, then the
    // colour scheme over them, then an accent given as a colour.
    const QJsonObject look = parts.contains(QStringLiteral("look")) ? parts.value(QStringLiteral("look")).toObject() : layout;
    const QString themeId = look.value(QStringLiteral("theme")).toString(QStringLiteral("ushellnt.theme.liquid"));
    bool dark = Theme::instance()->dark();
    QJsonObject colorsJson;
    if (const Manifest *theme = g_registry ? g_registry->find(themeId) : nullptr) {
        QFile f(theme->tokensPath());
        if (f.open(QIODevice::ReadOnly))
            colorsJson = QJsonDocument::fromJson(f.readAll()).object().value(QStringLiteral("colors")).toObject();
    }
    QVariantMap scheme;
    const QString schemeName = look.value(QStringLiteral("colors")).toString();
    const QString schemePath = schemeName.isEmpty() ? QString() : Host::colorsPath(schemeName);
    if (!schemePath.isEmpty()) {
        QJsonObject schemeJson;
        if (schemePath.endsWith(QLatin1String(".colors"), Qt::CaseInsensitive)) {
            schemeJson = KdeColors::fromFile(schemePath);
        } else {
            QFile f(schemePath);
            if (f.open(QIODevice::ReadOnly))
                schemeJson = QJsonDocument::fromJson(f.readAll()).object();
        }
        scheme = Theme::schemeColors(schemeJson, &dark);
    }
    QVariantMap colors = colorsJson.value(dark ? QStringLiteral("dark") : QStringLiteral("light")).toObject().toVariantMap();
    colors.insert(scheme);
    const QColor accent = QColor::fromString(look.value(QStringLiteral("accent")).toString());
    if (accent.isValid())
        colors.insert(QStringLiteral("accent"), accent.name(QColor::HexArgb));
    auto pick = [&](const char *key, const char *fallback) {
        const QString v = colors.value(QString::fromLatin1(key)).toString();
        return v.isEmpty() ? QString::fromLatin1(fallback) : v;
    };
    return {{QStringLiteral("bars"), bars},
            {QStringLiteral("surface"), pick("surface", dark ? "#d91c1c1e" : "#d9f5f5f7")},
            {QStringLiteral("surfaceBorder"), pick("surfaceBorder", "#26ffffff")},
            {QStringLiteral("accent"), pick("accent", "#0a84ff")},
            {QStringLiteral("text"), pick("text", dark ? "#f5f5f7" : "#1c1c1e")},
            {QStringLiteral("background"), pick("background", dark ? "#202020" : "#f3f3f3")},
            {QStringLiteral("dark"), dark}};
}

QString Shell::presetPicture() const
{
    const QString file = PresetShare::saveBarsPicture();
    return file.isEmpty() ? QString() : QUrl::fromLocalFile(file).toString();
}

QVariantMap Shell::exportPreset(const QString &id, const QUrl &file, const QUrl &picture, const QString &author) const
{
    USHELLNT_INTERNAL_ONLY(QVariantMap{{QStringLiteral("error"), QStringLiteral("not for plugins")}});
    const QString path = file.isLocalFile() ? file.toLocalFile() : file.toString();
    const QString picturePath = picture.isEmpty() ? QString() : picture.isLocalFile() ? picture.toLocalFile() : picture.toString();
    const PresetShare::Result r = PresetShare::exportTo(id, path, picturePath, author);
    return {{QStringLiteral("error"), r.error}, {QStringLiteral("leftOut"), r.leftOut}};
}

QVariantMap Shell::importPreset(const QUrl &file)
{
    USHELLNT_INTERNAL_ONLY(QVariantMap{{QStringLiteral("error"), QStringLiteral("not for plugins")}});
    if (!canEdit())
        return {{QStringLiteral("error"), LayoutIO::locked() ? QStringLiteral("the layout is locked")
                                                             : QStringLiteral("the layout cannot be changed now")}};
    const PresetShare::Result r = PresetShare::importFrom(file.isLocalFile() ? file.toLocalFile() : file.toString());
    QStringList missing;
    for (const QString &plugin : r.needs)
        if (!g_registry || !g_registry->find(plugin))
            missing << plugin;
    return {{QStringLiteral("error"), r.error},
            {QStringLiteral("id"), r.id},
            {QStringLiteral("name"), r.name},
            {QStringLiteral("leftOut"), r.leftOut},
            {QStringLiteral("needs"), r.needs},
            {QStringLiteral("missing"), missing}};
}

bool Shell::kiosk() const
{
    return Kiosk::instance() && Kiosk::instance()->active();
}

QStringList Shell::kioskApps() const
{
    return kiosk() ? Kiosk::instance()->apps() : QStringList();
}

QString Shell::leaveKiosk(const QString &code)
{
    USHELLNT_INTERNAL_ONLY(QStringLiteral("not for plugins"));
    QString why;
    return Kiosk::turnOff(code, &why) ? QString() : why;
}

void Shell::cancelKioskExit()
{
    USHELLNT_INTERNAL_ONLY();
    if (Kiosk::instance())
        Kiosk::instance()->hidePrompt();
}

QString Shell::turnOnKiosk(const QStringList &apps, const QString &code, const QVariantMap &options)
{
    USHELLNT_INTERNAL_ONLY(QStringLiteral("not for plugins"));
    if (kiosk())
        return QStringLiteral("kiosk mode is on already");
    QString why;
    return Kiosk::turnOn(apps, code, QJsonObject::fromVariantMap(options), &why) ? QString() : why;
}

QStringList Shell::kioskLimits() const
{
    return Kiosk::instance() ? Kiosk::instance()->limits() : QStringList();
}

bool Shell::may(const QString &permission, const QString &detail) const
{
    return Caller::may(permission, detail);
}

bool Shell::playSound(const QString &name) const
{
    return Sounds::instance() && Sounds::instance()->play(name);
}

bool Shell::notify(const QString &title, const QString &body, const QString &kind) const
{
    if (!Notices::instance() || title.trimmed().isEmpty())
        return false;
    Notices::instance()->post(title.trimmed(), body.trimmed(), kind);
    return true;
}

bool Shell::progressNextToExplorer() const
{
    // The GitHub edition's alone (core/common/edition.h): a key left in a
    // layout from that edition means nothing in the Store's.
    return Edition::allows(QLatin1StringView("explorer-taskband")) && LayoutEditor::instance()
           && LayoutEditor::instance()->json().value(QStringLiteral("progressNextToExplorer")).toBool();
}

bool Shell::setProgressNextToExplorer(bool on)
{
    USHELLNT_INTERNAL_ONLY(false);
    if (!Edition::allows(QLatin1StringView("explorer-taskband")))
        return false;
    if (!canEdit() || on == progressNextToExplorer())
        return false;
    return LayoutEditor::instance()->setValue(QStringLiteral("progressNextToExplorer"),
                                              on ? QJsonValue(true) : QJsonValue());
}

QQuickWindow *Shell::keyboardBar() const
{
    return qobject_cast<QQuickWindow *>(BarFocus::instance()->window());
}

QQuickItem *Shell::keysItem() const
{
    USHELLNT_INTERNAL_ONLY(nullptr);
    return BarFocus::instance()->item();
}

bool Shell::takeKeys(QQuickItem *item)
{
    USHELLNT_INTERNAL_ONLY(false);
    if (!item)
        return false;
    return BarFocus::instance()->take(item);
}

void Shell::giveKeysBack(bool restorePrevious)
{
    // Harmless from anyone: it only ends what takeKeys started.
    BarFocus::instance()->giveBack(restorePrevious);
}

void Shell::neverActivates(QWindow *window)
{
    USHELLNT_INTERNAL_ONLY();
    NoActivate::apply(window);
}

QVariantMap Shell::physicalPoint(QQuickItem *item) const
{
    const QPoint p = BarFocus::physicalCenter(item);
    return {{QStringLiteral("x"), p.x()}, {QStringLiteral("y"), p.y()}};
}

bool Shell::replacesTaskbar() const
{
    return !g_safeMode && LayoutEditor::instance()
           && LayoutEditor::instance()->json().value(QStringLiteral("replaceTaskbar")).toBool();
}

QString Shell::setReplacesTaskbar(bool on)
{
    USHELLNT_INTERNAL_ONLY(QStringLiteral("refused"));
    if (currentPlatform() != QLatin1String("windows"))
        return tr("Only on Windows - elsewhere the desktop keeps its own panel.");
    if (kiosk())
        return tr("Kiosk mode decides this.");
    if (!canEdit())
        return tr("The layout cannot be changed now.");
    LayoutEditor *editor = LayoutEditor::instance();
    const QString key = QStringLiteral("replaceTaskbar");
    if (editor->forced().contains(key))
        return tr("Set by your organisation.");
    const QJsonValue before = editor->json().value(key);
    if (before.toBool() == on)
        return QString();
    // Off: the key goes (false is the default) - the taskbar comes back at once.
    if (!editor->setValues(QJsonObject{{key, on ? QJsonValue(true) : QJsonValue(QJsonValue::Null)}}))
        return QString();
    // The one first-start choice that could leave a user without a way
    // around: on trial, back by itself unless kept.
    if (on && Trial::instance()) {
        const QJsonValue back = before.isBool() ? before : QJsonValue(QJsonValue::Null);
        Trial::instance()->start(tr("Windows' taskbar hidden"), [key, back] {
            LayoutEditor *e = LayoutEditor::instance();
            // Only if still so: what the user changed meanwhile stays.
            if (e && e->json().value(key).toBool())
                e->setValues(QJsonObject{{key, back}});
        });
    }
    return QString();
}

bool Shell::offersOtherScreens(const QJsonObject &layout, int screenCount)
{
    if (screenCount < 2 || !layout.value(QStringLiteral("offerOtherScreens")).toBool())
        return false;
    for (const QJsonValue &v : layout.value(QStringLiteral("surfaces")).toArray())
        if (ScreenSpec::fromJson(v.toObject().value(QStringLiteral("screens"))).kind == ScreenSpec::Primary)
            return true;
    return false;
}

bool Shell::otherScreensAsked() const
{
    LayoutEditor *editor = LayoutEditor::instance();
    // Never when the administrator's policy sets it: the answer could not be kept.
    return !g_safeMode && editor && !editor->forced().contains(QStringLiteral("offerOtherScreens"))
           && offersOtherScreens(editor->json(), int(QGuiApplication::screens().size()));
}

QString Shell::answerOtherScreens(bool everyScreen)
{
    USHELLNT_INTERNAL_ONLY(QStringLiteral("refused"));
    if (kiosk())
        return tr("Kiosk mode decides this.");
    if (!canEdit())
        return tr("The layout cannot be changed now.");
    chooseOtherScreens(everyScreen);
    return QString();
}

void Shell::chooseOtherScreens(bool everyScreen)
{
    LayoutEditor *editor = LayoutEditor::instance();
    if (!editor || LayoutIO::locked())
        return;
    QJsonArray surfaces = editor->json().value(QStringLiteral("surfaces")).toArray();
    QList<int> widened; // the bars this answer put on every screen
    if (everyScreen) {
        for (qsizetype i = 0; i < surfaces.size(); ++i) {
            QJsonObject so = surfaces.at(i).toObject();
            if (ScreenSpec::fromJson(so.value(QStringLiteral("screens"))).kind != ScreenSpec::Primary)
                continue;
            so.insert(QStringLiteral("screens"), QStringLiteral("all"));
            surfaces.replace(i, so);
            widened.append(int(i));
        }
    }
    // The question goes with the answer, in the same undo step.
    QJsonObject values{{QStringLiteral("offerOtherScreens"), QJsonValue(QJsonValue::Null)}};
    if (!widened.isEmpty())
        values.insert(QStringLiteral("surfaces"), surfaces);
    if (!editor->setValues(values) || widened.isEmpty() || !Trial::instance())
        return;
    // Bars on a screen the user may not look at: on trial. Back puts only
    // those bars back on the main screen, and only while still on every
    // screen; the question stays answered.
    Trial::instance()->start(tr("Bars on every screen"), [widened] {
        LayoutEditor *e = LayoutEditor::instance();
        if (!e)
            return;
        QJsonArray list = e->json().value(QStringLiteral("surfaces")).toArray();
        bool any = false;
        for (int i : widened) {
            if (i >= list.size())
                continue;
            QJsonObject so = list.at(i).toObject();
            if (so.value(QStringLiteral("screens")).toString() != QLatin1String("all"))
                continue; // chosen again meanwhile
            so.insert(QStringLiteral("screens"), QStringLiteral("primary"));
            list.replace(i, so);
            any = true;
        }
        if (any)
            e->setValues(QJsonObject{{QStringLiteral("surfaces"), list}});
    }, 15, QStringLiteral("otherScreens"));
}

QString Shell::quitShell()
{
    USHELLNT_INTERNAL_ONLY(QStringLiteral("refused"));
    if (kiosk())
        return tr("Kiosk mode is on: leave it with its code first.");
    Host::leave(false);
    return QString();
}

QString Shell::restartShell()
{
    USHELLNT_INTERNAL_ONLY(QStringLiteral("refused"));
    if (kiosk())
        return tr("Kiosk mode is on: leave it with its code first.");
    Host::leave(true);
    return QString();
}

bool Shell::showDesktop()
{
    USHELLNT_INTERNAL_ONLY(false);
    if (kiosk())
        return false;
    emit desktopToggled();
    if (NoExplorer *without = NoExplorer::instance(); without && without->active()) {
        without->press(QStringLiteral("desktop"));
        return true;
    }
    if (QGuiApplication::platformName() == QLatin1String("offscreen"))
        return true;
#ifdef Q_OS_WIN
    // Explorer's Shell.Application does what Win+D does (Explorer keeps
    // running with its taskbar hidden); Qt has initialised COM here.
    IShellDispatch4 *shell = nullptr;
    if (FAILED(CoCreateInstance(CLSID_Shell, nullptr, CLSCTX_INPROC_SERVER | CLSCTX_LOCAL_SERVER, IID_IShellDispatch4,
                                reinterpret_cast<void **>(&shell)))
        || !shell)
        return false;
    const bool done = SUCCEEDED(shell->ToggleDesktop());
    shell->Release();
    return done;
#else
    return false;
#endif
}

bool Shell::openBarMenu(QQuickItem *from, qreal x, qreal y, bool keyboard)
{
    USHELLNT_INTERNAL_ONLY(false);
    if (kiosk() || !from || !from->window())
        return false;
    QQuickItem *controls = nullptr;
    const auto children = from->window()->contentItem()->childItems();
    for (QQuickItem *child : children)
        if (child->objectName() == QLatin1String("editControls"))
            controls = child;
    if (!controls)
        return false;
    const QPointF at = controls->mapFromItem(from, QPointF(x, y));
    QVariant opened;
    QMetaObject::invokeMethod(controls, "openMenuAt", Q_RETURN_ARG(QVariant, opened), Q_ARG(QVariant, at.x()),
                              Q_ARG(QVariant, at.y()),
                              Q_ARG(QVariant, keyboard ? QVariant::fromValue(from) : QVariant()));
    return opened.toBool();
}

QVariantList Shell::notices() const
{
    return Notices::instance() ? Notices::instance()->history() : QVariantList();
}

QString Shell::versions() const
{
    return QStringLiteral("µShellNT %1 (%2) · Qt %3 · %4 (%5, %6) · %7")
        .arg(version(), edition(), qtVersion(), QSysInfo::prettyProductName(), QSysInfo::kernelVersion(),
             QSysInfo::currentCpuArchitecture(), QLocale().name());
}

QString Shell::keyNames(const QString &keys) const
{
    return Shortcuts::shown(keys);
}

int Shell::startJob(const QString &title, const QVariantMap &job) const
{
    if (!Jobs::instance() || kiosk())
        return 0;
    // The plugin calling (the palette) and the one it runs the job for (a
    // command plugin) both need "processes"; a name that is no plugin is
    // refused too.
    const QString plugin = job.value(QStringLiteral("plugin")).toString();
    if (!plugin.isEmpty() && !(g_registry && g_registry->find(plugin))) {
        qWarning().noquote() << "job" << title << "refused:" << plugin << "is not a plugin";
        return 0;
    }
    // A timer runs nothing: only its seconds go on, whatever else was asked.
    if (job.contains(QStringLiteral("timer")))
        return Jobs::instance()->start(title, {{QStringLiteral("timer"), job.value(QStringLiteral("timer"))}});
    QString why;
    if (!Caller::allow(QStringLiteral("processes"), nullptr, &why, plugin)) {
        qWarning().noquote() << "job" << title << "refused:" << why;
        return 0;
    }
    return Jobs::instance()->start(title, job);
}

QVariantList Shell::jobs() const
{
    return Jobs::instance() ? Jobs::instance()->running() : QVariantList();
}

QVariantMap Shell::work() const
{
    return ShellWork::instance()->work();
}

void Shell::stopJob(int id) const
{
    if (Jobs::instance() && Caller::allow(QStringLiteral("processes")))
        Jobs::instance()->stop(id);
}

QVariantList Shell::commandPlugins() const
{
    QVariantList out;
    if (!g_registry)
        return out;
    for (const Manifest *m : g_registry->ofKind(QStringLiteral("command"))) {
        const QUrl url = m->qmlUrl();
        if (url.isEmpty())
            continue;
        out << QVariantMap{{QStringLiteral("id"), m->id},
                           {QStringLiteral("name"), m->name()},
                           {QStringLiteral("url"), url},
                           {QStringLiteral("processes"),
                            m->json.value(QStringLiteral("permissions")).toObject().value(QStringLiteral("processes")).toBool()}};
    }
    std::sort(out.begin(), out.end(), [](const QVariant &a, const QVariant &b) {
        return a.toMap().value(QStringLiteral("name")).toString().compare(b.toMap().value(QStringLiteral("name")).toString(),
                                                                          Qt::CaseInsensitive) < 0;
    });
    return out;
}

#include "shell.moc"
