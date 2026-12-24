// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "host.h"
#include "windowlook.h"
#include "systemprefs.h"
#include "systemevents.h"

#include "controlcenter.h"
#include "devmode.h"
#include "osd.h"
#include "noactivate.h"
#include "leftovers.h"
#include "noexplorer.h"
#include "wallpaper.h"
#include "screenplace.h"
#include "qmlprewarm.h"
#include "startuptimeline.h"
#include "geometrydump.h"
#include "jobs.h"
#include "shellwork.h"
#include "notices.h"
#include "sounds.h"
#include "panels.h"
#include "pluginindex.h"
#include "secretstore.h"
#include "caller.h"

#include "serviceregistry.h"
#include "shell.h"
#include "edition.h"
#include "shellstate.h"
#include "surface.h"
#include "autohide.h"
#include "accent.h"
#include "kdecolors.h"
#include "leakwatch.h"
#include "bugreport.h"
#include "graphicsrecovery.h"
#include "screenrescue.h"
#include "modes.h"
#include "presets.h"
#include "scratchpads.h"
#include "kiosk.h"
#include "policy.h"
#include "installjob.h"
#include "layoutio.h"
#include "yasbimport.h"
#include "trial.h"
#include "layouteditor.h"
#include "netgate.h"
#include "permissions.h"
#include "autostart.h"
#include "storelicence.h"
#include "packageupdate.h"
#include "control.h"
#include "fonts.h"
#include "hotkey.h"
#include "shortcuts.h"
#include "winnumbers.h"
#include "sessionend.h"
#include "taskbar.h"
#include "theme.h"
#include "translations.h"
#include "watchdog.h"
#include "stoppedplugins.h"
#include "statefile.h"

#include <algorithm>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QFont>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QPalette>
#include <QQmlEngine>
#include <QQmlError>
#include <QUrl>
#include <QScreen>
#include <QSettings>
#include <QStandardPaths>
#include <QStyleHints>
#include <QImage>
#include <QImageReader>
#include <QDateTime>
#include <QQuickItem>
#include <QQuickView>
#include <QTimer>
#include <QAbstractItemModel>
#include <QRemoteObjectReplica>
#include <QAbstractNativeEventFilter>

#include <functional>
#include <memory>
#include <utility>

#ifdef Q_OS_WIN
#  include <windows.h>
#endif

Q_LOGGING_CATEGORY(lcHost, "ushellnt.host")

namespace {

// LeakWatch::countObjects' walk below the QObject tree (core/common/
// leakwatch.h): an item's child items (Qt 6.8's delegates are not QObject
// children), a window's content item, a popup's content item.
void belowInQuick(const QObject *o, QList<QObject *> &out)
{
    if (const auto *item = qobject_cast<const QQuickItem *>(o)) {
        const QList<QQuickItem *> items = item->childItems();
        for (QQuickItem *c : items)
            out.append(c);
    } else if (const auto *window = qobject_cast<const QQuickWindow *>(o)) {
        if (QQuickItem *content = window->contentItem())
            out.append(content);
    } else if (o->metaObject()->indexOfProperty("contentItem") >= 0) {
        // A Popup (a popover, a menu): its content is an item of the popup's
        // own item, not a QObject child of the popup.
        if (auto *content = o->property("contentItem").value<QQuickItem *>())
            out.append(content);
    }
}

// Sign-out, restart, shutdown (core/common/sessionend.h). Windows sends
// these to every top-level window - each of our bars - and ends the
// process soon after WM_ENDSESSION, often before Qt's quit reaches
// aboutToQuit: so everything is given back right here, synchronously.
class SessionEndFilter : public QAbstractNativeEventFilter
{
public:
    explicit SessionEndFilter(SessionEnd::Steps steps) : m_steps(std::move(steps)) {}

    bool nativeEventFilter(const QByteArray &eventType, void *message, qintptr *result) override
    {
#ifdef Q_OS_WIN
        if (eventType != "windows_generic_MSG")
            return false;
        const MSG *msg = static_cast<const MSG *>(message);
        if (msg->message == WM_QUERYENDSESSION) {
            // Yes, at once: the held-back layout write is done right now
            // (saves are synchronous), so nothing is ever in flight.
            SessionEnd::query(m_steps);
            if (result)
                *result = TRUE;
            return true;
        }
        if (msg->message == WM_ENDSESSION) {
            if (!msg->wParam) { // another app said no: the session goes on
                SessionEnd::cancelled();
                return false;
            }
            const QStringList done = SessionEnd::end(m_steps);
            if (!done.isEmpty())
                qCInfo(lcHost).noquote() << "the session ends - given back:" << done.join(QStringLiteral(", "));
            return false; // Qt goes on to quit
        }
#else
        Q_UNUSED(eventType)
        Q_UNUSED(message)
        Q_UNUSED(result)
#endif
        return false;
    }

private:
    SessionEnd::Steps m_steps;
};

const char kDefaultLayout[] = ":/qt/qml/UShellNT/default-layout.json";
const char kSafeLayout[] = ":/qt/qml/UShellNT/safe-layout.json";
const char kDefaultTheme[] = "ushellnt.theme.liquid";

// The wallpaper, small, for its colours (Accent::paletteOf looks at 64 x 64
// pixels anyway): read at most 512 px wide or high. This runs before the
// bars' first frame; a 4K photo decoded whole would hold them back by a
// tenth of a second or more (a JPEG reads small far faster).
QImage wallpaperForColours(const QString &path)
{
    QImageReader reader(path);
    const QSize size = reader.size();
    if (size.isValid() && (size.width() > 512 || size.height() > 512))
        reader.setScaledSize(size.scaled(512, 512, Qt::KeepAspectRatio));
    return reader.read();
}

} // namespace

Host::Host(const Options &options, QObject *parent) : QObject(parent), m_options(options)
{
    // Objects counted by LeakWatch (USHELLNT_DEBUG=1, tests) include the QML
    // item tree, not QObject children alone.
    LeakWatch::setBelow(&belowInQuick);
    // A plugin turned off (applyPluginSwitch): once its widgets, panels and
    // command objects are gone - deleted later, then collected - the engine
    // drops the compiled QML no one uses any more, its files among them.
    // Only what is unused: never QQmlEngine::clearComponentCache() under
    // the bars that are still up.
    m_trimTimer.setSingleShot(true);
    m_trimTimer.setInterval(300);
    connect(&m_trimTimer, &QTimer::timeout, this, [this] {
        if (!m_engine)
            return;
        m_engine->collectGarbage();
        m_engine->trimComponentCache();
    });
    // No bar for a while: the taskbar comes back (checkBarsShown). Set up
    // here: the first bars are built (and counted) early in start().
    m_noBarsTimer.setSingleShot(true);
    m_noBarsTimer.setInterval(kNoBarsMs);
    connect(&m_noBarsTimer, &QTimer::timeout, this, [this] {
        if (m_noBars)
            return;
        // No screen at all (a KVM switch, Remote Desktop minimised): there
        // is nowhere to show a taskbar either - looked at again when one
        // comes (syncSurfaces counts the bars).
        if (QGuiApplication::screens().isEmpty())
            return;
        // The screens changed a moment ago and may still be coming back
        // (a dock station, a resume): wait out the grace first.
        if (m_topologyChanged.isValid() && m_topologyChanged.elapsed() < kTopologyGraceMs) {
            m_noBarsTimer.start(int(kTopologyGraceMs - m_topologyChanged.elapsed()) + 1);
            return;
        }
        m_noBars = true;
        qCWarning(lcHost) << "no bar on screen - Windows' taskbar is given back until one is";
        syncTaskbar();
    });
    m_screenSyncTimer.setSingleShot(true);
    // After a sync, once the bars had a moment to take their places: none
    // may be left on no screen (keepBarsOnScreen).
    m_onScreenTimer.setSingleShot(true);
    m_onScreenTimer.setInterval(kOnScreenCheckMs);
    connect(&m_onScreenTimer, &QTimer::timeout, this, &Host::keepBarsOnScreen);
    {
        bool ok = false;
        const int ms = qEnvironmentVariableIntValue("USHELLNT_SCREEN_SETTLE_MS", &ok);
        m_screenSettleMs = ok && ms >= 0 ? ms : kScreenSettleMs;
    }
    connect(&m_screenSyncTimer, &QTimer::timeout, this, [this] {
        m_screenBurst.invalidate();
        syncSurfaces();
    });
}

// (A no-bars count already running looks at this when it ends.)
void Host::noteTopologyChange()
{
    m_topologyChanged.start();
}

// After the burst's last event; a burst that never settles (a display
// flapping) is synced every kScreenBurstMaxMs all the same.
void Host::queueScreenSync()
{
    noteTopologyChange();
    if (!m_screenBurst.isValid())
        m_screenBurst.start();
    const qint64 left = kScreenBurstMaxMs - m_screenBurst.elapsed();
    if (left <= 0) {
        m_screenSyncTimer.start(0);
        return;
    }
    m_screenSyncTimer.start(int(qMin<qint64>(m_screenSettleMs, left)));
}

bool Host::mirrored(QScreen *screen)
{
    if (!screen)
        return false;
    QList<QScreen *> order = QGuiApplication::screens();
    QScreen *primary = QGuiApplication::primaryScreen();
    if (primary && order.removeOne(primary))
        order.prepend(primary); // the main screen is the one shown, never its mirror
    for (QScreen *other : std::as_const(order)) {
        if (other == screen)
            return false;
        if (other->geometry() == screen->geometry())
            return true;
    }
    return false;
}

Host::~Host()
{
    m_screenSyncTimer.stop();
    // The session-end filter goes with the host: never left in Qt's list
    // for a message after this object is gone.
    if (m_sessionEnd)
        qApp->removeNativeEventFilter(m_sessionEnd.get());
    Shell::setReapplyWidgets({});
    delete m_watchdog; // its thread may touch the engine: gone first
    m_watchdog = nullptr;
    delete m_prewarm; // a component it still compiles needs the engine
    m_prewarm = nullptr;
    delete m_kiosk; // its code prompt needs the engine
    m_kiosk = nullptr;
    delete m_modes; // gives back what a mode changed, while the host still is
    m_modes = nullptr;
    delete m_modePill;
    delete m_osd; // its window needs the engine
    m_osd = nullptr;
    delete m_jobs; // ends what still runs, without notices
    m_jobs = nullptr;
    delete m_installJob; // cancels an unpacking and waits for it, without a notice
    m_installJob = nullptr;
    delete m_notices; // its window needs the engine
    m_notices = nullptr;
    BugReport::setHost(nullptr);
    Shell::setRegistry(nullptr);
    PluginIndex::setRegistry(nullptr);
    PluginIndex::setRescan(nullptr);
    ControlCenter::setRegistry(nullptr);
    SecretStore::setRegistry(nullptr);
    Caller::unwatchLinks();
    Caller::setEngine(nullptr);
    Caller::setRegistry(nullptr);
    for (const QPointer<Surface> &s : std::as_const(m_surfaces))
        delete s.data();
    // And the bars retired when their screen left and still waiting for
    // the event loop to delete them: once the loop has ended it never will
    // (Qt drops the posted deletions), and a bar left over would outlive
    // the engine its items come from and still own a native window when
    // Qt takes its Windows integration apart (main.cpp).
    for (const QPointer<Surface> &s : std::as_const(m_retiredSurfaces))
        delete s.data();
    m_retiredSurfaces.clear();
    delete m_trial; // its bar needs the engine
    m_trial = nullptr;
    delete m_panels;
    delete m_services; // stops the providers; its QML proxies need the engine
    delete m_engine;
    delete m_netGate;
}

bool Host::start(QString *error)
{
    m_startClock.start();
    StartupTimeline::hostStarting();
    StartupTimeline::mark(StartupTimeline::kHost);
    NoActivate::install(); // windows that show themselves never keep the keyboard
    Shell::setSafeMode(m_options.safeMode, m_options.blamedPlugin);
    if (m_options.safeMode)
        qCWarning(lcHost).noquote() << "SAFE MODE - official plugins only; last loading:"
                                    << (m_options.blamedPlugin.isEmpty() ? QStringLiteral("(unknown)")
                                                                         : m_options.blamedPlugin);

    // 1-2. Discover and validate; the administrator's policy may take
    // plugins out (Policy).
    m_policy = Policy::read();
    Policy::setCurrent(m_policy); // what installs and the UI go by (Policy::current)
    m_registry.setUserRoot(m_options.userPluginRoot);
    m_registry.discover(m_options.pluginRoots, m_options.safeMode);
    disableByPolicy(m_registry);
    for (const Manifest &m : m_registry.plugins())
        qCInfo(lcHost).noquote() << "plugin" << m.id << m.version << m.kind;
    for (const PluginRegistry::Rejected &r : m_registry.rejected())
        qCWarning(lcHost).noquote() << "not loaded:" << r.folder << "-" << r.reason;
    StartupTimeline::mark(StartupTimeline::kPlugins);

    // The layout: given, the user's own, the machine's (Policy), or the
    // built-in default.
    QString layoutPath = m_options.safeMode ? QString::fromLatin1(kSafeLayout) : m_options.layoutPath;
    // Edit mode writes to the file it read - the user's own one when the
    // shell started from the built-in layout; never in safe mode.
    QString savePath = m_options.safeMode ? QString() : layoutPath;
    // The administrator's ForceLayout: everyone's layout, read only (no
    // file to save to; Policy::Rules::forced() locks it too). A copy is
    // kept for when the share cannot be reached; with neither, the user's
    // own layout as usual, and a word about it.
    QString givenNote;
    const bool given = layoutPath.isEmpty() && !m_options.safeMode && !m_policy.forceLayout.isEmpty();
    if (given) {
        const QString forced = Policy::forcedLayout(m_policy, ShellState::dir(), &givenNote);
        if (!forced.isEmpty()) {
            layoutPath = forced;
            savePath.clear();
        }
    }
    if (layoutPath.isEmpty()) {
        const QString user = QDir(ShellState::configDir())
                                 .absoluteFilePath(QStringLiteral("layout.json"));
        const QString machine = Policy::machineLayout(m_policy);
        layoutPath = QFile::exists(user) ? user : !machine.isEmpty() ? machine : QString::fromLatin1(kDefaultLayout);
        savePath = user;
    }
    Shell::setRegistry(&m_registry);
    PluginIndex::setRegistry(&m_registry);
    ControlCenter::setRegistry(&m_registry);
    SecretStore::setRegistry(&m_registry);
    Caller::setRegistry(&m_registry);
    BugReport::setHost(this);
    Shell::resetEditMode();
    m_editor = new LayoutEditor(this);
    // A last good copy of the user's own layout only (LayoutEditor::load).
    m_editor->setBackups(m_options.layoutPath.isEmpty() && !m_options.safeMode && !savePath.isEmpty());
    // The administrator's layout that does not load (JSON, but not a
    // layout): the user's own, as when it cannot be read at all.
    bool loaded = false;
    if (given && savePath.isEmpty()) {
        loaded = m_editor->load(layoutPath, savePath, error);
        if (!loaded) {
            qCWarning(lcHost).noquote() << "the administrator's layout" << m_policy.forceLayout << "does not load:" << *error;
            givenNote = *error;
            error->clear();
            savePath = QDir(ShellState::configDir()).absoluteFilePath(QStringLiteral("layout.json"));
            const QString machine = Policy::machineLayout(m_policy);
            layoutPath = QFile::exists(savePath) ? savePath : !machine.isEmpty() ? machine : QString::fromLatin1(kDefaultLayout);
            m_editor->setBackups(true);
        }
    }
    if (!loaded && !m_editor->load(layoutPath, savePath, error)) {
        // The user's own file, broken, and no last good copy: the machine's
        // or the built-in layout rather than no shell at all (the guard does
        // not retry a configuration error). The broken file is moved aside,
        // so the next start is a plain one and the first edit writes a new
        // file. A layout given with --layout still stops here: whoever gave
        // it wants to know.
        // Only a file read and found broken: one that could not be opened
        // (held by a sync tool) is not renamed away.
        const bool usersOwn = m_options.layoutPath.isEmpty() && !m_options.safeMode && layoutPath == savePath
                              && m_editor->fileBroken();
        if (!usersOwn)
            return false;
        const QString broken = *error;
        QFile::remove(LayoutEditor::brokenPath(savePath));
        if (!QFile::rename(savePath, LayoutEditor::brokenPath(savePath)))
            return false; // cannot even move it: as before, the guard says why
        const QString machine = Policy::machineLayout(m_policy);
        layoutPath = !machine.isEmpty() ? machine : QString::fromLatin1(kDefaultLayout);
        if (!m_editor->load(layoutPath, savePath, error))
            return false;
        qCWarning(lcHost).noquote() << broken << "- no last good copy; started from" << layoutPath;
        m_layoutRecovery = tr("Your layout could not be read, and there was no earlier copy: the bars start "
                              "from the default. The broken file was kept as %1.")
                               .arg(QDir::toNativeSeparators(LayoutEditor::brokenPath(savePath)));
    } else if (!m_editor->recovered().isEmpty()) {
        m_layoutRecovery = tr("Your layout could not be read, so the last good copy was used. "
                              "The broken file was kept as %1.")
                               .arg(QDir::toNativeSeparators(LayoutEditor::brokenPath(savePath)));
    }
    if (given && !givenNote.isEmpty())
        m_layoutRecovery = savePath.isEmpty()
                               ? tr("Your organisation's layout could not be reached, so its last copy is used.")
                               : tr("Your organisation's layout could not be reached: your own layout is used until it can be.");
    m_editor->setForced(m_policy.forced()); // the administrator's values win
    // A policy changed while the shell runs (gpupdate, Intune): applied now.
    m_policyWatcher = new Policy::Watcher(this);
    connect(m_policyWatcher, &Policy::Watcher::changed, this, [this] { reapplyPolicy(); });
    // The file edited outside the shell (a text editor, a sync tool): the
    // bars follow it (LayoutEditor::setWatching) - not in kiosk mode, whose
    // settings are in the layout too; never in safe mode (nothing saved).
    m_editor->setOutsideAllowed([this] { return !(m_kiosk && m_kiosk->active()); });
    m_editor->setWatching(!savePath.isEmpty());
    connect(m_editor, &LayoutEditor::reloadedFromFile, this, [this] {
        // What `msg reload` reads from now on: the file that changed (the
        // user's own one, also when the shell started from the built-in).
        m_layoutPath = m_editor->savePath();
        qCInfo(lcHost).noquote() << "layout read again:" << m_layoutPath << "was changed outside";
        // Said once per change, small. Not in the offscreen tests unless one
        // asks (USHELLNT_RELOAD_NOTICE): many of them write their layout.
        const bool quiet = QGuiApplication::platformName() == QLatin1String("offscreen")
                           && qEnvironmentVariableIsEmpty("USHELLNT_RELOAD_NOTICE");
        if (m_notices && !quiet)
            m_notices->post(tr("Layout reloaded from the file"),
                            tr("%1 was changed outside µShellNT; the bars follow it. Undo starts again from here.")
                                .arg(QDir::toNativeSeparators(m_layoutPath)));
    });
    // The plugins the user turned off in the plugin index (the layout's
    // "disabledPlugins"), bars and theme in use left out. A change counts
    // at once, without a restart (applyEdit looks for plugins again and
    // applies it in place: applyPluginSwitch; a provider stops or starts:
    // ServiceRegistry::pluginsChanged).
    m_turnedOff = PluginIndex::userTurnedOff(m_editor->json());
    m_registry.disable(m_turnedOff, QString::fromLatin1(PluginIndex::kTurnedOffByUser));
    // Later, not inside the QML that installed or removed one.
    PluginIndex::setRescan([this] {
        QTimer::singleShot(0, this, [this] { rescanPlugins(); });
        return QString();
    });
    // The language: the layout's "language", else Windows' display language
    // (Translations) - before anything reads a text. A change applies at
    // once: the QML engine retranslates (once it exists, below).
    const auto languageSetting = [this] { return m_editor->json().value(QStringLiteral("language")).toString(); };
    Translations::apply(languageSetting(), &m_registry);
    connect(m_editor, &LayoutEditor::changed, this, [this, languageSetting, last = languageSetting()]() mutable {
        const QString setting = languageSetting();
        if (setting == last)
            return;
        last = setting;
        Translations::apply(setting, &m_registry);
        if (m_engine)
            retranslate();
    });
    // Sounds: Windows' sound scheme, unless the layout's "shellSounds" is false.
    m_sounds = new Sounds(this);
    auto syncSounds = [this] {
        m_sounds->setEnabled(m_editor->json().value(QStringLiteral("shellSounds")).toBool(true));
    };
    syncSounds();
    connect(m_editor, &LayoutEditor::changed, m_sounds, syncSounds);
    m_layoutPath = layoutPath;
    m_layout = Layout::fromJson(m_editor->json());
    // A change rebuilds the bars - later, not inside the QML that asked.
    connect(m_editor, &LayoutEditor::changed, this, [this] {
        QTimer::singleShot(0, this, [this] { applyEdit(); });
    });
    qCInfo(lcHost).noquote() << "layout" << layoutPath << "-" << m_layout.surfaces.size() << "surface(s)";
    StartupTimeline::mark(StartupTimeline::kLayout);

    Fonts::loadBundled(); // Inter and Symbols Nerd Font, before the theme picks fonts
    applyTheme();
    applyColors();
    m_modes = new Modes(this);
    // Glass: the user's tint; the system's transparency, contrast and
    // animation settings, followed live.
    Theme::instance()->setTint(m_layout.glassTint);
    Theme::instance()->setFollowTextScale(m_layout.followTextScale);
    // Windows' own blur behind the popovers: the theme decides when, the
    // window code does it (DWM).
    Theme::setBackdropApplier(&WindowLook::setBackdrop);
    Theme::instance()->setBackdropSetting(m_layout.backdrop);
    auto applyPrefs = [this](const Theme::SystemPrefs &p) {
        if (m_prefsRead && p == m_rawPrefs)
            return; // Windows sends several messages for one change
        m_prefsRead = true;
        m_rawPrefs = p;
        pushPrefs();
        applyAccent();
        if (m_wallpaper && m_wallpaper->shown())
            m_wallpaper->show(p);
        qCInfo(lcHost).noquote() << "system:" << (p.reduceTransparency ? "no transparency," : "transparency,")
                                 << (p.highContrast ? "high contrast," : "normal contrast,")
                                 << (p.reduceMotion ? "no animations," : "animations,")
                                 << (p.energySaver ? "energy saver" : "no energy saver");
        if (!Theme::instance()->legible())
            qCWarning(lcHost) << "the theme's text is not readable on its surface even fully tinted";
    };
    // The plain look as far as it is known before anything is drawn (safe
    // mode, software chosen); the device and the frames add to it later.
    updatePlainLook();
    applyPrefs(SystemPrefs::read());
    m_systemPrefs = new SystemPrefs(this);
    // Before the first Shell of QML's looks for it; wired in watchExplorer().
    m_noExplorer = new NoExplorer(this);
    connect(m_systemPrefs, &SystemPrefs::changed, this, applyPrefs);
    // Controls with no font size of their own (buttons, fields, menus) take
    // the application's font: it follows Windows' text size too. From the
    // system's font each time (Qt stops following it once the application
    // font is set), less what that font already carries: Windows enlarges
    // its own fonts by the text size as well - the message font, 9 pt at
    // 100 %, Qt's default - so scaling it whole would scale twice. Left
    // alone while nothing differs, so it keeps following the system's font.
    {
        auto scaleFont = [] {
            Theme *theme = Theme::instance();
            const QFont base = QFontDatabase::systemFont(QFontDatabase::GeneralFont);
            double carried = 1.0;
#ifdef Q_OS_WIN
            if (base.pointSizeF() > 0)
                carried = qBound(1.0, base.pointSizeF() / 9.0, theme->systemPrefs().systemTextScale);
#endif
            const double scale = theme->textScale() / carried;
            QFont font = base;
            if (!qFuzzyCompare(scale, 1.0)) {
                if (base.pixelSize() > 0)
                    font.setPixelSize(qMax(1, qRound(base.pixelSize() * scale)));
                else if (base.pointSizeF() > 0)
                    font.setPointSizeF(base.pointSizeF() * scale);
            }
            // Compared by description: every Theme change (a tint drag)
            // asks, and setting the font lays out all text again.
            if (font.toString() != QGuiApplication::font().toString())
                QGuiApplication::setFont(font);
        };
        // The text size, the tweak, or the system's font (a settings change).
        connect(Theme::instance(), &Theme::textScaleChanged, this, scaleFont);
        connect(Theme::instance(), &Theme::changed, this, scaleFont);
        scaleFont();
    }
    StartupTimeline::mark(StartupTimeline::kTheme);
    connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this, [this] {
        // Our own override (a scheme's fixed mode) is not the system's wish.
        if (const Qt::ColorScheme scheme = QGuiApplication::styleHints()->colorScheme();
            !m_forcingScheme && scheme != Qt::ColorScheme::Unknown)
            Theme::instance()->setDark(scheme == Qt::ColorScheme::Dark);
    });
    // Menus, fields and dialogs (Qt Quick Controls) follow the theme too.
    connect(Theme::instance(), &Theme::changed, this, &Host::syncControls);
    syncControls();

    // 3. The service registry; providers start when a widget first asks
    // for one of their services - those the bars ask for while they are
    // made, once the first frame is out, one after another
    // (ServiceRegistry::holdStarts): ten provider processes loading Qt at
    // once would compete with the bars' own QML for the processor, and the
    // bars do not wait for them anyway (their widgets draw "not available"
    // and fill in).
    m_services = new ServiceRegistry(m_registry, this);
    if (!m_options.startProvidersAtOnce)
        m_services->holdStarts();
    afterFirstFrame([this] {
        if (m_services)
            m_services->releaseStarts(m_options.providerStartGapMs);
    });
    // Game mode: the providers that poll are told "quiet" (and told again
    // when it ends).
    connect(m_modes, &Modes::changed, m_services, [this] { m_services->setQuiet(m_modes->quiet()); });
    // The layout's "progressNextToExplorer": apps' progress and badges on
    // our buttons while Explorer's taskbar shows too (windows/1.5; an
    // older provider never hears of it). The GitHub edition's alone
    // (core/common/edition.h): the Store's always says no.
    auto syncProgressNextToExplorer = [this] {
        m_services->setProviderSwitch("setProgressNextToExplorer",
                                      Edition::allows(QLatin1StringView("explorer-taskband"))
                                          && m_editor->json().value(QStringLiteral("progressNextToExplorer")).toBool());
    };
    syncProgressNextToExplorer();
    connect(m_editor, &LayoutEditor::changed, m_services, syncProgressNextToExplorer);

    // 4. Surfaces, then the widgets inside them, which the surfaces'
    // WidgetSlots create.
    m_engine = new QQmlEngine(this);
    StartupTimeline::mark(StartupTimeline::kEngine);
    // An endless script in one widget would freeze every bar: the watchdog
    // stops it after a while, and the widgets it names become error tiles.
    m_watchdog = new Watchdog(m_engine);
    connect(m_engine, &QQmlEngine::warnings, m_watchdog, [this](const QList<QQmlError> &errors) {
        for (const QQmlError &e : errors) {
            m_watchdog->noteError(e.url(), e.description());
            noteScriptError(e);
        }
    });
    // The innermost file that is a plugin's: that plugin's script ran (the
    // core's own QML around it did not). Nothing named: the core's own, or
    // stuck outside any script: logged (still stuck after a minute, the
    // watchdog ends the shell and the guard starts it again). Stopped for
    // good (StoppedPlugins): the next start would freeze again a moment
    // after the bars appear; "Try again" on its tile, or an update, brings
    // it back.
    connect(m_watchdog, &Watchdog::stopped, this, [this](const QStringList &urls) {
        for (const QString &url : urls) {
            const Manifest *m = pluginOwning(url);
            if (!m)
                continue;
            qCWarning(lcHost).noquote() << "plugin" << m->id << "ran a script too long - its widgets stop";
            const QString reason = tr("Stopped: its script ran too long");
            if (!Caller::official(m->id))
                StoppedPlugins::stop(m->id, m->version, reason);
            Shell::announceWidgetStopped(m->id, reason);
            return;
        }
    });
    // Qt.quit() and Qt.exit() from any script: nothing (a widget must not
    // end the shell; the core quits through Host::leave()). Said once.
    auto ignoredQuit = [] {
        static bool said = false;
        if (said)
            return;
        said = true;
        const Caller::Who who = Caller::current();
        qCWarning(lcHost).noquote() << "a script asked the shell to quit - ignored:"
                                    << (who.core() ? QStringLiteral("the core") : (who.plugins + who.unknown).join(QStringLiteral(", ")));
    };
    connect(m_engine, &QQmlEngine::quit, this, ignoredQuit);
    connect(m_engine, &QQmlEngine::exit, this, [ignoredQuit](int) { ignoredQuit(); });
    // "Try again" on a stopped widget's tile: the bars' lists built anew.
    Shell::setReapplyWidgets([this] { reapplyWidgets(); });
    // Which plugin calls the core, and what it may do (permissions): links
    // opened from QML need "launch"; QML reads no files through
    // XMLHttpRequest, whatever the environment says.
    Caller::setEngine(m_engine);
    Caller::watchLinks();
    // Code (QML, JavaScript, qmldir) loads only from the core, Qt's modules
    // and the plugins' folders - not from elsewhere on the disk or the net.
    Caller::setImportPaths(m_engine->importPathList());
    m_engine->addUrlInterceptor(Caller::urlGate());
    qunsetenv("QML_XHR_ALLOW_FILE_READ");
    qunsetenv("QML_XHR_ALLOW_FILE_WRITE");
    m_netGate = new NetGate(m_registry);
    m_engine->setNetworkAccessManagerFactory(m_netGate);
    m_panels = new Panels(m_registry, m_engine, this);
    m_trial = new Trial(m_engine, this);
    // Kiosk mode: the layout's "kiosk" (not in safe mode) - before the bars,
    // which show only its apps.
    m_kiosk = new Kiosk(m_engine, [this] { return m_services->get(m_engine, QStringLiteral("windows"), 1); }, this);
    auto syncKiosk = [this] {
        m_kiosk->setConfig(m_options.safeMode ? QJsonObject() : m_editor->json().value(QStringLiteral("kiosk")).toObject());
        if (m_kiosk->active())
            Shell::resetEditMode();
    };
    syncKiosk();
    connect(m_editor, &LayoutEditor::changed, m_kiosk, syncKiosk);
    buildSurfaces();
    // USHELLNT_DEBUG=1: the objects under each bar, in the hourly report
    // (core/common/leakwatch.h) - a number that only goes up is a leak.
    if (LeakWatch *watch = LeakWatch::instance()) {
        watch->addProbe(QStringLiteral("surfaces"), this, [this] {
            QStringList parts;
            for (Surface *s : surfaces()) {
                // The window's content item, and the QML root under it, are
                // in the window's count: once, not twice.
                const int objects = LeakWatch::countObjects(s);
                parts << QStringLiteral("%1@%2 %3 objects")
                             .arg(s->pluginId(), s->home() ? s->home()->name() : QStringLiteral("?"))
                             .arg(objects);
            }
            return parts.join(QStringLiteral("; "));
        });
    }
    // Monitors come and go (and swap their order): every surface follows its
    // own monitor - one that left waits for it, and comes back with it.
    // A dock or a driver change sends a burst (several screens added,
    // removed, the main one switched): one sync after the burst's events.
    // (Host::queueScreenSync: once kScreenSettleMs after the burst's last.)
    auto resync = [this] { queueScreenSync(); };
    connect(qApp, &QGuiApplication::screenAdded, this, resync);
    connect(qApp, &QGuiApplication::screenRemoved, this, [this, resync](QScreen *screen) {
        removeSurfacesOn(screen);
        resync();
    });
    connect(qApp, &QGuiApplication::primaryScreenChanged, this, resync);
    // Sleep, lock, a reconnected session (RDP), the desktop resized, the
    // clock set (docs/test-matrix.md): checked once the system settled.
    m_systemEvents = new SystemEvents(this);
    connect(m_systemEvents, &SystemEvents::resync, this, &Host::resync);
    // Sleep, a session (dis)connected and the displays changing or going
    // dark move the screens about: no bar for a moment is expected then.
    connect(m_systemEvents, &SystemEvents::happened, this, [this](SystemEvents::Event e) {
        if (e == SystemEvents::Resumed && m_jobs)
            m_jobs->afterSleep();
        switch (e) {
        case SystemEvents::Suspending:
        case SystemEvents::Resumed:
        case SystemEvents::Connected:
        case SystemEvents::Disconnected:
        case SystemEvents::DisplayChanged:
        case SystemEvents::DisplayOff:
        case SystemEvents::DisplayOn:
            noteTopologyChange();
            break;
        default:
            break;
        }
    });
    connect(m_systemEvents, &SystemEvents::timeJumped, this, [this](const QString &reason) {
        // The time zone may have changed with the clock: QML's Date keeps
        // the offset it read at the start until told.
        if (reason == SystemEvents::name(SystemEvents::TimeChanged) && m_engine)
            m_engine->evaluate(QStringLiteral("Date.timeZoneUpdated()"));
        // A mode whose end passed while asleep ends now.
        if (m_modes)
            m_modes->timeJumped();
        Shell::announceWake(reason);
    });
    // Locked, disconnected or the displays dark: nobody sees the bars, so
    // the providers that sample for them (CPU, memory, the process list)
    // stop until the user is back, and endless animations stop
    // (Shell.unseen). Resuming from sleep keeps the lock until "unlocked".
    {
        connect(m_systemEvents, &SystemEvents::unseenChanged, m_services, [this](bool unseen) {
            m_services->setAway(unseen);
            Shell::setUnseen(unseen);
            // The taskbar kept hidden once a second: not while nobody sees
            // it; once at once when the user is back (Explorer may have
            // come back meanwhile), then as before (docs/power.md).
            if (unseen) {
                m_taskbarPaused = m_taskbarWatch.isActive();
                m_taskbarWatch.stop();
            } else if (m_taskbarPaused) {
                m_taskbarPaused = false;
                Taskbar::keepHidden();
                m_taskbarWatch.start();
            }
        });
        // On battery or with energy saver on: the providers that sample for
        // the eye look half as often, QML does the same (Shell.powerSaving).
        auto saving = [this](bool on) {
            m_services->setSaving(on);
            Shell::setPowerSaving(on);
        };
        connect(m_systemEvents, &SystemEvents::powerSavingChanged, m_services, saving);
        saving(m_systemEvents->powerSaving());
        connect(m_systemEvents, &SystemEvents::happened, this, [this](SystemEvents::Event e) {
            // Windows removes a low-level keyboard hook that answered late
            // without telling (hookthread.h); these are when it happens most
            // (a sleeping or locked machine, a session gone and back): set
            // the shell's hooks again, if they run.
            if (e == SystemEvents::Resumed || e == SystemEvents::Unlocked || e == SystemEvents::Connected
                || e == SystemEvents::DisplayOn) {
                // Paging back in, the bars placed and drawn again: slow, not
                // stuck - the watchdog lets it be for a while.
                if (m_watchdog)
                    m_watchdog->graceFor(kWakeGraceMs);
            }
            if (e == SystemEvents::Resumed || e == SystemEvents::Unlocked || e == SystemEvents::Connected) {
                WinNumbers::rehookKeys();
                if (Kiosk *kiosk = Kiosk::instance())
                    kiosk->rehook();
            }
        });
    }

    if (m_surfaces.isEmpty()) {
        *error = QStringLiteral("the layout has no surface that could be shown");
        return false;
    }
    // The first frame: the first bar to draw one (frameSwapped comes from
    // the render thread: queued here), or none within kFirstFrameWaitMs.
    qCInfo(lcHost).noquote() << "bars built" << m_startClock.elapsed() << "ms after the start began";
    StartupTimeline::mark(StartupTimeline::kBars);
    for (Surface *s : surfaces())
        connect(s, &QQuickWindow::frameSwapped, this, [this] { firstFrameDone(true); },
                Qt::ConnectionType(Qt::QueuedConnection | Qt::SingleShotConnection));
    QTimer::singleShot(kFirstFrameWaitMs, this, [this] { firstFrameDone(false); });
    // Activities and self-switching profiles are gone (cut for 1.0): a
    // layout that still has them loads, without them.
    for (const char *gone : {"activities", "profiles", "autoPresentation"})
        if (m_editor->json().contains(QLatin1String(gone)))
            qCInfo(lcHost).noquote() << "the layout's" << gone << "- no longer in uShellNT: ignored";
    // Scratchpads: the layout's, with their keys (not in safe mode).
    m_scratchpads = new Scratchpads([this] { return m_services->get(m_engine, QStringLiteral("windows"), 1); },
                                    !m_options.safeMode, this);
    // No scratchpads in kiosk mode.
    auto syncScratchpads = [this] {
        const QJsonArray layoutPads = m_editor->json().value(QStringLiteral("scratchpads")).toArray();
        m_scratchpads->setConfig(m_kiosk->active() ? QJsonArray() : layoutPads);
    };
    syncScratchpads();
    connect(m_kiosk, &Kiosk::changed, m_scratchpads, syncScratchpads);
    connect(m_editor, &LayoutEditor::changed, m_scratchpads, syncScratchpads);
    watchExplorer();

    // Loading is over once the event loop has run the widgets' first frame.
    QTimer::singleShot(1000, this, [] { ShellState::setActivity(QString()); });
    connect(qApp, &QCoreApplication::aboutToQuit, this, [] { ShellState::setActivity(QString()); });

    // Replace the taskbar: hide it while we run, give it back when we quit.
    // If we crash, the guard gives it back (it reads the same saved state).
    m_taskbarWatch.setInterval(1000);
    connect(&m_taskbarWatch, &QTimer::timeout, this, [] { Taskbar::keepHidden(); });
    connect(qApp, &QCoreApplication::aboutToQuit, this, [] {
        if (Taskbar::hiddenByUs())
            Taskbar::restore();
    });
    syncTaskbar();

    // Sign-out and shutdown: the layout's last write, the taskbar, a
    // mode's power plan, scratchpad-hidden windows - all
    // given back before Windows ends the process (core/common/sessionend.h).
    SessionEnd::Steps sessionSteps;
    sessionSteps.flushLayout = [this] {
        if (m_editor)
            m_editor->flush();
        if (m_notices)
            m_notices->flush(); // the notification history's held-back write
    };
    sessionSteps.stopRehiding = [this] {
        m_taskbarWatch.stop();
        m_taskbarPaused = false;
    };
    m_sessionEnd = std::make_unique<SessionEndFilter>(std::move(sessionSteps));
    qApp->installNativeEventFilter(m_sessionEnd.get());

    // `ushellnt msg…` from scripts and hotkey tools.
    m_control = new Control([this](const QStringList &args, bool *ok) { return command(args, ok); }, this);
    Shell::setCommandHandler([this](const QStringList &args, bool *ok) { return command(args, ok); });
    // The shell's system-wide keys (core/host/shortcuts.h: the command
    // palette, the Control Center, the keys sheet - Windows; elsewhere the
    // desktop's shortcuts run `ushellnt msg palette` …), as the layout's
    // "shortcuts" have them, again whenever they change; a key another
    // program holds is said once, in one notice for all.
    m_takenTimer.setSingleShot(true);
    m_takenTimer.setInterval(2000);
    connect(&m_takenTimer, &QTimer::timeout, this, [this] {
        if (m_takenKeys.isEmpty() || !m_notices)
            return;
        const QStringList taken = std::exchange(m_takenKeys, QStringList());
        qCWarning(lcHost).noquote() << "keys another program holds:" << taken.join(QStringLiteral(", "));
        const QString title = tr("Some keys are taken");
        QString body = tr("Another program uses %1 already, so µShellNT does not hear it. "
                          "Choose other keys in Keyboard shortcuts (right-click a bar, or `ushellnt msg shortcuts edit`).")
                           .arg(taken.join(QStringLiteral(", ")));
        // The search's key was one of them: what opens it now.
        if (const QString palette = QStringLiteral("palette"); taken.contains(m_spareFor.value(palette)) && m_globalKeys.value(palette)
            && m_globalKeys.value(palette)->state() != GlobalHotkey::State::Taken)
            body = tr("Until then %1 opens the search.").arg(Shortcuts::shown(m_globalKeys.value(palette)->keys())) + QLatin1Char(' ') + body;
        // Quiet: in a mode that wants quiet (a game, a presentation) only
        // kept in the history; otherwise with the way to other keys.
        if (m_modes && !m_modes->active().isEmpty()) {
            m_notices->post(title, body);
            return;
        }
        m_notices->offer(title, body, {QVariantMap{{QStringLiteral("id"), QStringLiteral("rebind")}, {QStringLiteral("label"), tr("Choose keys")}}},
                         [this](const QString &answer) {
                             if (answer == QLatin1String("rebind") && m_panels)
                                 m_panels->open(QStringLiteral("ushellnt.panel.keys"), nullptr, false);
                         });
    });
    connect(GlobalHotkey::reporter(), &GlobalHotkeyReporter::taken, this, &Host::noteTakenKey);
    m_keysPauseTimer.setSingleShot(true);
    m_keysPauseTimer.setInterval(kKeysPauseMs);
    connect(&m_keysPauseTimer, &QTimer::timeout, this, [this] {
        m_keysPaused = false;
        syncShortcuts();
    });
    if (!m_options.safeMode) {
        syncShortcuts();
        connect(m_editor, &LayoutEditor::changed, this, &Host::syncShortcuts);
    }
    // First start (ROADMAP 0.8): the welcome once - pick a look, what is
    // missing, the keys - for a user with no layout of their own yet; and
    // the keys on one hotkey (syncShortcuts: "keySheet"; elsewhere
    // `ushellnt msg welcome keys`).
    if (!m_options.safeMode) {
        QSettings welcome(QDir(ShellState::dir()).absoluteFilePath(QStringLiteral("welcome.ini")), QSettings::IniFormat);
        const bool firstStart = m_options.layoutPath.isEmpty() && !QFile::exists(m_editor->savePath())
                                && !welcome.value(QStringLiteral("shown")).toBool() && !(m_kiosk && m_kiosk->active())
                                && !LayoutIO::locked() && !m_policy.welcomeOff;
        if (firstStart) {
            welcome.setValue(QStringLiteral("shown"), true); // once, whatever the user does with it
            QTimer::singleShot(1500, this, [this] {
                bool ok = false;
                command({QStringLiteral("welcome")}, &ok);
            });
        }
    }

    // The shell's own notifications and the background jobs that end in
    // one (the command palette's), in safe mode too.
    m_notices = new Notices(m_engine, this);
    // Plugin archives unpack on a thread of their own (InstallJob): the
    // bars keep drawing while a big one takes its time.
    m_installJob = new InstallJob(this);
    // The other screens offered once (maybeOfferOtherScreens): after the
    // start settled, a screen plugged in, or a panel closed (the welcome
    // closed without an answer).
    m_otherScreensTimer.setSingleShot(true);
    m_otherScreensTimer.setInterval(kOtherScreensMs);
    connect(&m_otherScreensTimer, &QTimer::timeout, this, &Host::maybeOfferOtherScreens);
    connect(qApp, &QGuiApplication::screenAdded, &m_otherScreensTimer, qOverload<>(&QTimer::start));
    if (m_panels)
        connect(m_panels, &Panels::changed, &m_otherScreensTimer, qOverload<>(&QTimer::start));
    m_otherScreensTimer.start();
    // A notification's app name clicked: its window to the front, else the
    // app started (windows/1); not in kiosk mode.
    m_notices->setAppOpener([this](const QString &appId) {
        if (m_kiosk && m_kiosk->active())
            return false;
        QObject *proxy = m_services->get(m_engine, QStringLiteral("windows"), 1);
        QObject *r = proxy ? proxy->property("replica").value<QObject *>() : nullptr;
        auto *rep = qobject_cast<QRemoteObjectReplica *>(r);
        if (!rep || !rep->isReplicaValid())
            return false;
        if (auto *model = r->property("windows").value<QAbstractItemModel *>()) {
            const QHash<int, QByteArray> roles = model->roleNames();
            const int idRole = roles.key("windowId", -1);
            const int appRole = roles.key("appId", -1);
            for (int i = 0; idRole >= 0 && appRole >= 0 && i < model->rowCount(); ++i) {
                const QModelIndex at = model->index(i, 0);
                if (model->data(at, appRole).toString().compare(appId, Qt::CaseInsensitive) == 0)
                    return QMetaObject::invokeMethod(r, "activate", Q_ARG(quint64, model->data(at, idRole).toULongLong()));
            }
        }
        return m_noExplorer->holdBack(appId) || QMetaObject::invokeMethod(r, "launch", Q_ARG(QString, appId));
    });
    m_jobs = new Jobs(this);
    // The shell's own long work (jobs, unpacking) on the apps widget's
    // Start button, the way an app's progress is (ShellWork).
    ShellWork::instance()->watch(m_jobs, m_installJob);
    // The layout was broken at start (load above): said once, here, where
    // the user sees it. The next start finds a good file and says nothing.
    if (!m_layoutRecovery.isEmpty())
        m_notices->post(tr("Layout restored"), std::exchange(m_layoutRecovery, QString()), QStringLiteral("warning"));
    // Other files of ours that were broken or of a newer version
    // (StateFile): said once, now and once more for what is read a little
    // later (presets, records read on first use).
    postStateNotes();
    QTimer::singleShot(10000, this, [this] { postStateNotes(); });
    // The Store's package catalogue (WinRT, on this thread): nothing the
    // bars show, and nothing it says comes before five seconds.
    afterFirstFrame([this] { setUpPackageUpdate(); });

    // The shell's own volume and brightness display (the layout's "osd":
    // "top", "bottom" or "off"), not in safe mode. (The Control Center's
    // key: syncShortcuts, "controlCenter".)
    if (!m_options.safeMode) {
        m_osd = new Osd(m_engine, this);
        auto syncOsd = [this] { m_osd->setPlace(m_editor->json().value(QStringLiteral("osd")).toString()); };
        syncOsd();
        connect(m_editor, &LayoutEditor::changed, m_osd, syncOsd);
        // Its window and QML once the bars drew (nothing shows before).
        afterFirstFrame([this] {
            if (m_osd)
                m_osd->prepare();
        });
    }

    // The official plugins' QML compiled ahead (core/host/qmlprewarm.h):
    // once the bars drew, after a settling delay, one file at a time. Not
    // in safe mode (the shell kept small on purpose); not what the layout
    // shows (compiled already to be on screen).
    if (m_options.prewarmQml && !m_options.safeMode) {
        afterFirstFrame([this] {
            if (m_prewarm)
                return;
            QSet<QString> inUse;
            for (const SurfaceConfig &config : std::as_const(m_layout.surfaces)) {
                inUse.insert(config.plugin);
                for (const QList<WidgetInstance> &slot : config.widgetSlots)
                    for (const WidgetInstance &w : slot)
                        inUse.insert(w.plugin);
            }
            m_prewarm = new QmlPrewarm(m_engine, QmlPrewarm::plan(m_registry, inUse, currentPlatform()), this);
            m_prewarm->start(m_options.prewarmDelayMs);
        });
    }

    if (m_options.crashAfterMs > 0 && !m_options.safeMode) {
        QTimer::singleShot(m_options.crashAfterMs, this, [] {
            qCWarning(lcHost) << "--crash-after: crashing on purpose";
            ShellState::setActivity(QStringLiteral("test.crash-after"));
            *static_cast<volatile int *>(nullptr) = 1;
        });
    }
    return true;
}

void Host::maybeOfferOtherScreens()
{
    if (m_options.safeMode || !m_notices || !m_editor || (m_kiosk && m_kiosk->active()) || LayoutIO::locked())
        return;
    if (m_editor->forced().contains(QStringLiteral("offerOtherScreens")))
        return; // the administrator's: the answer could not be kept
    if (!Shell::offersOtherScreens(m_editor->json(), int(QGuiApplication::screens().size())))
        return;
    // The welcome asks on its Start page while it is open.
    if (m_panels && m_panels->isOpen(QStringLiteral("ushellnt.panel.welcome")))
        return;
    QSettings welcome(QDir(ShellState::dir()).absoluteFilePath(QStringLiteral("welcome.ini")), QSettings::IniFormat);
    if (welcome.value(QStringLiteral("otherScreensOffered")).toBool())
        return; // one notice ever; the welcome's Start page still asks
    const QVariantList actions{
        QVariantMap{{QStringLiteral("id"), QStringLiteral("yes")}, {QStringLiteral("label"), tr("Yes")}},
        QVariantMap{{QStringLiteral("id"), QStringLiteral("no")}, {QStringLiteral("label"), tr("No")}}};
    const bool shown = m_notices->offer(
        tr("Show µShellNT's bars on the other screens too?"),
        tr("They are on the main screen now. A bar's menu changes it later: Show this bar on."), actions,
        [](const QString &answer) {
            // Unanswered (the card went away): asked no more by notice.
            if (answer == QLatin1String("yes") || answer == QLatin1String("no"))
                Shell::chooseOtherScreens(answer == QLatin1String("yes"));
        });
    if (!shown)
        return; // a quiet mode: asked again at the next chance
    welcome.setValue(QStringLiteral("otherScreensOffered"), true);
    ++m_otherScreensOffers;
}

void Host::syncShortcuts()
{
    if (m_options.safeMode || !m_editor || m_keysPaused)
        return;
    const QJsonObject layout = m_editor->json();
    // Every changed key let go first, then the new ones taken: a key moved
    // from one shortcut to another is free by then (else it would be
    // "taken" - by the shell itself).
    QHash<QString, QString> wanted;
    for (const Shortcuts::Entry &e : Shortcuts::table()) {
        if (e.scope != Shortcuts::Scope::Global || !e.rebindable)
            continue;
        const QString id = QLatin1String(e.id);
        const QString keys = Shortcuts::effective(layout, id);
        GlobalHotkey *now = m_globalKeys.value(id);
        if (now && m_spareFor.value(id, now->keys()) == Shortcuts::normalise(keys))
            continue; // unchanged: kept registered
        delete now; // unregisters
        m_globalKeys.remove(id);
        m_spareFor.remove(id);
        if (!keys.isEmpty()) // else the user's "none"
            wanted.insert(id, keys);
    }
    for (auto it = wanted.constBegin(); it != wanted.constEnd(); ++it) {
        const QString &id = it.key();
        auto *key = new GlobalHotkey(it.value(), this);
        // Its default is another program's: the spare one, so the search
        // still has a key (said with the notice). Keys the user chose are
        // never swapped for others.
        const QString spare = Shortcuts::spare(id);
        if (key->state() == GlobalHotkey::State::Taken && !spare.isEmpty()
            && key->keys() == Shortcuts::normalise(QString::fromUtf8(Shortcuts::find(id)->keys))
            && !keysInUse(id).contains(spare)) {
            m_spareFor.insert(id, key->keys());
            delete key;
            key = new GlobalHotkey(spare, this);
        }
        m_globalKeys.insert(id, key);
        QStringList args;
        if (id == QLatin1String("palette"))
            args = {QStringLiteral("palette"), QStringLiteral("open")};
        else if (id == QLatin1String("controlCenter"))
            args = {QStringLiteral("control")};
        else if (id == QLatin1String("keySheet"))
            args = {QStringLiteral("welcome"), QStringLiteral("keys")};
        else if (id == QLatin1String("microphoneMute"))
            args = {QStringLiteral("microphone"), QStringLiteral("toggle")};
        else if (id == QLatin1String("bugReport"))
            args = {QStringLiteral("bug"), QStringLiteral("show")};
        connect(key, &GlobalHotkey::pressed, this, [this, args] {
            bool ok = false;
            command(args, &ok);
        });
    }
}

// `microphone [toggle|mute|unmute]` (its key: microphoneMute): the default
// recording device muted for every app through audio/1.2, as the
// next-meeting widget's button does, and the on-screen display says which
// ("Microphone muted" / "Microphone on", Narrator with it). Alone, the
// answer is "muted" or "on". The audio provider may not run yet (nothing
// asked for it): the press waits for it, up to kMicrophoneWaitMs, and
// presses meanwhile are not counted twice.
QString Host::microphone(const QStringList &args, bool *ok)
{
    *ok = true;
    auto fail = [ok](const QString &why) {
        *ok = false;
        return why;
    };
    const QString arg = args.value(1);
    if (!arg.isEmpty() && arg != QLatin1String("toggle") && arg != QLatin1String("mute") && arg != QLatin1String("unmute"))
        return fail(QStringLiteral("usage: microphone [toggle|mute|unmute]"));
    QObject *proxy = m_services ? m_services->get(m_engine, QStringLiteral("audio"), 1) : nullptr;
    QObject *r = proxy ? proxy->property("replica").value<QObject *>() : nullptr;
    if (!r || r->metaObject()->indexOfMethod("requestMicrophoneMuted(bool)") < 0)
        return fail(QStringLiteral("no microphone: the audio provider has no audio/1.2"));
    auto *rep = qobject_cast<QRemoteObjectReplica *>(r);
    if (!rep)
        return fail(QStringLiteral("no microphone"));
    if (!rep->isReplicaValid()) {
        if (arg.isEmpty())
            return fail(QStringLiteral("the audio provider is starting"));
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (m_microphoneWaitSince > 0 && now - m_microphoneWaitSince < kMicrophoneWaitMs)
            return QStringLiteral("starting"); // already waiting: one press, one change
        m_microphoneWaitSince = now;
        connect(rep, &QRemoteObjectReplica::initialized, this, [this, args] {
            const bool inTime = QDateTime::currentMSecsSinceEpoch() - m_microphoneWaitSince < kMicrophoneWaitMs;
            m_microphoneWaitSince = 0;
            if (!inTime)
                return; // too late to be what the key meant
            bool done = false;
            microphone(args, &done);
        }, Qt::SingleShotConnection);
        return QStringLiteral("starting");
    }
    const bool muted = r->property("microphoneMuted").toBool();
    if (arg.isEmpty())
        return muted ? QStringLiteral("muted") : QStringLiteral("on");
    if (!r->property("hasMicrophone").toBool())
        return fail(QStringLiteral("no microphone"));
    const bool want = arg == QLatin1String("toggle") ? !muted : arg == QLatin1String("mute");
    if (!QMetaObject::invokeMethod(r, "requestMicrophoneMuted", Q_ARG(bool, want)))
        return fail(QStringLiteral("the audio provider did not take it"));
    if (m_osd)
        m_osd->showMicrophone(want, r->property("microphoneName").toString());
    return want ? QStringLiteral("muted") : QStringLiteral("on");
}

void Host::noteTakenKey(const QString &keys)
{
    if (keys.isEmpty() || m_toldTaken.contains(keys))
        return;
    m_toldTaken.insert(keys);
    m_takenKeys << keys;
    m_takenTimer.start();
}

QString Host::globalKeyState(const QString &id) const
{
    const GlobalHotkey *key = m_globalKeys.value(id);
    if (!key)
        return m_keysPaused ? QStringLiteral("paused") : QString();
    switch (key->state()) {
    case GlobalHotkey::State::Listening: return QStringLiteral("listening");
    case GlobalHotkey::State::Taken: return QStringLiteral("taken");
    case GlobalHotkey::State::Invalid: return QStringLiteral("invalid");
    case GlobalHotkey::State::Off: break;
    }
    return QStringLiteral("off"); // offscreen, a hermetic test, not Windows
}

QString Host::globalKeyNow(const QString &id) const
{
    const GlobalHotkey *key = m_globalKeys.value(id);
    return key ? key->keys() : QString();
}

bool Host::pressGlobalKey(const QString &id)
{
    GlobalHotkey *key = m_globalKeys.value(id);
    if (!key)
        return false;
    emit key->pressed();
    return true;
}

QHash<QString, QString> Host::keysInUse(const QString &except) const
{
    QHash<QString, QString> out;
    const QJsonObject layout = m_editor ? m_editor->json() : QJsonObject();
    for (const Shortcuts::Entry &e : Shortcuts::table()) {
        if (e.scope != Shortcuts::Scope::Global || except == QLatin1String(e.id))
            continue;
        const QString keys = e.rebindable ? Shortcuts::effective(layout, QLatin1String(e.id)) : Shortcuts::normalise(QString::fromUtf8(e.keys));
        if (!keys.isEmpty())
            out.insert(keys, Shortcuts::what(e));
    }
    // The scratchpads' own keys (set where they are made).
    const QJsonArray pads = layout.value(QStringLiteral("scratchpads")).toArray();
    for (const QJsonValue &v : pads) {
        const QJsonObject o = v.toObject();
        const QString keys = Shortcuts::normalise(o.value(QStringLiteral("key")).toString());
        if (!keys.isEmpty())
            out.insert(keys, QStringLiteral("scratchpad %1").arg(o.value(QStringLiteral("name")).toString()));
    }
    return out;
}

void Host::postStateNotes()
{
    const QList<StateFile::Noted> notes = StateFile::takeNotes();
    if (notes.isEmpty() || !m_notices)
        return;
    QStringList lines;
    for (const StateFile::Noted &n : notes) {
        const QString file = QDir::toNativeSeparators(n.path);
        switch (n.kind) {
        case StateFile::Note::Restored:
            lines << tr("%1 could not be read; its last good copy was used (the broken file is kept as %2).")
                         .arg(file, QDir::toNativeSeparators(StateFile::brokenPath(n.path)));
            break;
        case StateFile::Note::Reset:
            lines << tr("%1 could not be read and had no good copy; it starts afresh (the broken file is kept as %2).")
                         .arg(file, QDir::toNativeSeparators(StateFile::brokenPath(n.path)));
            break;
        case StateFile::Note::Newer:
            lines << tr("%1 was saved by a newer version of µShellNT; a copy is kept as %2 before this version "
                        "saves over it.")
                         .arg(file, QDir::toNativeSeparators(StateFile::newerPath(n.path)));
            break;
        }
    }
    m_notices->post(tr("Settings restored"), lines.join(QLatin1Char('\n')), QStringLiteral("warning"));
}

void Host::afterFirstFrame(std::function<void()> work)
{
    if (m_firstFrameOut)
        QTimer::singleShot(0, this, std::move(work)); // not inside the caller
    else
        m_afterFirstFrame.append(std::move(work));
}

void Host::firstFrameDone(bool drawn)
{
    if (m_firstFrameOut)
        return;
    // Drawn on the GPU: an earlier failure (graphicsrecovery.h) is over.
    if (drawn)
        GraphicsRecovery::firstFrameDrawn();
    m_firstFrameOut = true;
    m_firstFrameMs = m_startClock.elapsed();
    // What draws, now that something did: a CPU device means the plain
    // look; from here on the bars' frame times can bring it too.
    if (!m_surfaces.isEmpty())
        m_gpu = PlainLook::gpuOf(m_surfaces.constFirst().data());
    qCInfo(lcHost).noquote() << "graphics:" << PlainLook::describe(m_gpu);
    if (!m_frames) {
        m_frames = new PlainLook::FrameMonitor(this);
        connect(m_frames, &PlainLook::FrameMonitor::becameSlow, this, [this] {
            qCWarning(lcHost).noquote() << QStringLiteral("the bars' frames take %1 ms or more to draw - keeping to the plain look")
                                               .arg(PlainLook::FrameWatch::kSlowMs);
            updatePlainLook();
        });
        for (Surface *s : surfaces())
            m_frames->watch(s);
    }
    updatePlainLook();
    qCInfo(lcHost).noquote() << (drawn ? "first frame drawn" : "no bar drew a frame (all hidden?): going on")
                             << m_firstFrameMs << "ms after the start began";
    StartupTimeline::mark(StartupTimeline::kFirstFrame);
    qCInfo(lcHost).noquote() << StartupTimeline::line();
    const QList<std::function<void()>> work = std::exchange(m_afterFirstFrame, {});
    for (const std::function<void()> &w : work)
        w(); // more asked for from inside: queued (m_firstFrameOut is set)
}

// What `ushellnt msg` may do while kiosk mode is on: read, the kiosk
// commands themselves, a notification, a problem report.
static bool kioskAllows(const QStringList &args)
{
    static const QStringList anyway{QStringLiteral("ping"), QStringLiteral("version"), QStringLiteral("startup"), QStringLiteral("kiosk"),
                                    QStringLiteral("policy"), QStringLiteral("missing"), QStringLiteral("keys"),
                                    QStringLiteral("bug"), QStringLiteral("resync"), QStringLiteral("widgets"),
                                    QStringLiteral("schemes"), QStringLiteral("themes"), QStringLiteral("panels"),
                                    QStringLiteral("notify")};
    static const QStringList readOnly{QStringLiteral("plugins"), QStringLiteral("store"), QStringLiteral("autostart"),
                                      QStringLiteral("jobs"), QStringLiteral("layout"), QStringLiteral("mode"),
                                      QStringLiteral("scratchpad"), QStringLiteral("shortcuts"),
                                      QStringLiteral("microphone")};
    const QString cmd = args.value(0);
    return anyway.contains(cmd) || (readOnly.contains(cmd) && args.size() == 1);
}

// The layout value an `ushellnt msg` command would change, for the ones
// that do not check the administrator's policy themselves; "" for any
// other (reading, or not a layout value). `taskbar give-back` is never
// one: it is the way back to Windows' taskbar, whatever is set.
static QString policyKeyOf(const QStringList &args)
{
    const QString cmd = args.value(0), arg = args.value(1);
    if (arg.isEmpty())
        return {};
    if (cmd == QLatin1String("language"))
        return QStringLiteral("language");
    if (cmd == QLatin1String("sounds"))
        return QStringLiteral("shellSounds");
    if (cmd == QLatin1String("preset") && arg == QLatin1String("save"))
        return QStringLiteral("presets");
    return {};
}

QString Host::command(const QStringList &args, bool *ok)
{
    *ok = true;
    const QString cmd = args.value(0);
    const QString arg = args.value(1);
    Shell *shell = m_engine ? m_engine->singletonInstance<Shell *>("UShellNT", "Shell") : nullptr;
    auto fail = [ok](const QString &why) {
        *ok = false;
        return why;
    };
    // Kiosk mode: msg only reads, or leaves kiosk mode with the code. Anyone
    // at the kiosk who reaches a command line must not quit the shell,
    // open panels, switch layouts or turn off start at sign-in through it.
    if (m_kiosk && m_kiosk->active() && !kioskAllows(args))
        return fail(QStringLiteral("kiosk mode is on: `ushellnt msg kiosk off <code>` first"));
    // A command that would change a value the administrator's policy sets
    // says so, rather than seem to work (LayoutEditor leaves those values
    // as they are). Theme, colors, font, shortcut, layout unlock and kiosk
    // give their own answer below.
    if (m_editor) {
        const QString key = policyKeyOf(args);
        if (!key.isEmpty() && m_editor->forced().contains(key))
            return fail(QStringLiteral("policy: %1 is set by the administrator's policy").arg(key));
    }
    if (cmd == QLatin1String("ping"))
        return QStringLiteral("pong");
    if (cmd == QLatin1String("version"))
        return QStringLiteral(USHELLNT_VERSION);
    // The start, phase by phase (core/host/startuptimeline.h), as JSON; with
    // "line", the log's one line.
    if (cmd == QLatin1String("startup")) {
        if (arg == QLatin1String("line"))
            return StartupTimeline::line();
        if (!arg.isEmpty())
            return fail(QStringLiteral("usage: startup [line]"));
        return QString::fromUtf8(QJsonDocument(StartupTimeline::json()).toJson(QJsonDocument::Compact));
    }
    // Where the bars, their items and the shell's open windows are, as JSON
    // (core/host/geometrydump.h): read only, for tools/winvm/touch-tour.ps1.
    if (cmd == QLatin1String("geometry")) {
        if (!arg.isEmpty())
            return fail(QStringLiteral("usage: geometry"));
        return QString::fromUtf8(QJsonDocument(GeometryDump::json(surfaces())).toJson(QJsonDocument::Compact));
    }
    if (cmd == QLatin1String("edit")) {
        if (!shell || !shell->canEdit()) {
            if (m_editor && m_editor->forced().contains(QStringLiteral("locked")))
                return fail(QStringLiteral("the layout is locked by the administrator's policy"));
            if (LayoutIO::locked())
                return fail(QStringLiteral("the layout is locked: `ushellnt msg layout unlock` first"));
            return fail(QStringLiteral("editing is off (safe mode, or no layout file to write)"));
        }
        const bool on = arg == QLatin1String("on") ? true : arg == QLatin1String("off") ? false : !shell->editMode();
        shell->setEditMode(on);
        return on ? QStringLiteral("editing") : QStringLiteral("done editing");
    }
    if (cmd == QLatin1String("undo") || cmd == QLatin1String("redo")) {
        if (!shell)
            return fail(QStringLiteral("not ready"));
        const bool done = cmd == QLatin1String("undo") ? shell->undo() : shell->redo();
        return done ? cmd + QStringLiteral(" done") : fail(QStringLiteral("nothing to ") + cmd);
    }
    if (cmd == QLatin1String("control")) // control [open|close|toggle]: the Control Center
        return command({QStringLiteral("panel"), QStringLiteral("ushellnt.panel.control"), arg.isEmpty() ? QStringLiteral("toggle") : arg}, ok);
    if (cmd == QLatin1String("panel")) {
        const Manifest *m = m_registry.find(arg);
        if (!m || m->kind != QLatin1String("panel") || !m_panels)
            return fail(QStringLiteral("no panel called \"%1\"").arg(arg));
        const QString how = args.value(2, QStringLiteral("toggle"));
        // A command (the pipe, a hotkey) opens a panel from no bar.
        if (how == QLatin1String("open"))
            m_panels->open(arg, nullptr, false);
        else if (how == QLatin1String("close"))
            m_panels->close(arg);
        else
            m_panels->toggle(arg, nullptr, false);
        return m_panels->isOpen(arg) ? QStringLiteral("open") : QStringLiteral("closed");
    }
    if (cmd == QLatin1String("colors")) {
        if (arg.isEmpty())
            return Theme::instance()->colorScheme().isEmpty() ? QStringLiteral("theme") : Theme::instance()->colorScheme();
        if (arg != QLatin1String("theme") && colorsPath(arg).isEmpty())
            return fail(QStringLiteral("no colour scheme called \"%1\"").arg(arg));
        // The session's override wins over the layout: never over the
        // administrator's value (the Look page offers none either).
        if (m_editor && m_editor->forced().contains(QStringLiteral("colors")))
            return fail(QStringLiteral("the colours are set by the administrator's policy"));
        m_options.colors = arg;
        applyColors();
        return Theme::instance()->colorScheme().isEmpty() ? QStringLiteral("theme") : Theme::instance()->colorScheme();
    }
    if (cmd == QLatin1String("theme")) {
        if (arg.isEmpty())
            return Theme::instance()->id();
        const Manifest *m = m_registry.find(arg);
        if (!m || m->kind != QLatin1String("theme"))
            return fail(QStringLiteral("no theme called \"%1\"").arg(arg));
        if (m_editor && m_editor->forced().contains(QStringLiteral("theme")))
            return fail(QStringLiteral("the theme is set by the administrator's policy"));
        m_options.theme = arg;
        applyTheme();
        applyColors();
        applyAccent();
        return Theme::instance()->id();
    }
    if (cmd == QLatin1String("resync")) {
        // What waking up does, now: for a bar that went astray.
        resync(QStringLiteral("asked"));
        Shell::announceWake(QStringLiteral("asked"));
        return QStringLiteral("resynced %1 surface(s)").arg(surfaces().size());
    }
    if (cmd == QLatin1String("reload")) {
        // The layout file again, as if the shell had just started.
        QString error;
        if (!m_editor->load(m_layoutPath, m_editor->savePath(), &error))
            return fail(error);
        m_layout = Layout::fromJson(m_editor->json());
        applyAccent();
        syncTaskbar();
        // And the plugin folders: a plugin copied in by hand shows now.
        QString plugins;
        if (rescanRegistry(&plugins))
            applyTheme();
        reloadSurfaces();
        return QStringLiteral("reloaded %1; %2").arg(m_layoutPath, plugins);
    }
    if (cmd == QLatin1String("widgets")) {
        // Every widget instance: surface, slot, id, plugin.
        QStringList lines;
        const QJsonArray surfaces = m_editor->json().value(QStringLiteral("surfaces")).toArray();
        for (qsizetype i = 0; i < surfaces.size(); ++i) {
            const QJsonObject so = surfaces.at(i).toObject();
            const QJsonObject slotsJson = so.value(QStringLiteral("slots")).toObject();
            for (auto it = slotsJson.begin(); it != slotsJson.end(); ++it)
                for (const QJsonValue &w : it->toArray())
                    lines << QStringLiteral("%1 %2 %3 %4").arg(i).arg(it.key(), w.toObject().value(QStringLiteral("id")).toString(),
                                                              w.toObject().value(QStringLiteral("plugin")).toString());
        }
        return lines.join(QLatin1Char('\n'));
    }
    if (cmd == QLatin1String("bar")) {
        // bar <n> screens            -> where bar n (as `widgets` numbers the
        //                               surfaces) shows, and the screens there are
        // bar <n> screens <where>    -> all, primary, others or screen:<m> (the
        //                               m-th screen listed, kept as that monitor);
        //                               on trial, Keep / Back on its new screen
        bool isNumber = false;
        const int index = arg.toInt(&isNumber);
        const QJsonArray surfaces = m_editor ? m_editor->json().value(QStringLiteral("surfaces")).toArray() : QJsonArray();
        if (!isNumber || args.value(2) != QLatin1String("screens") || args.size() > 4)
            return fail(QStringLiteral("bar <n> screens [all|primary|others|screen:<m>]"));
        if (index < 0 || index >= surfaces.size())
            return fail(QStringLiteral("no bar %1 (`ushellnt msg widgets` numbers them)").arg(arg));
        const QString where = args.value(3);
        if (where.isEmpty()) {
            const QJsonValue now = surfaces.at(index).toObject().value(QStringLiteral("screens"));
            const ScreenSpec spec = ScreenSpec::fromJson(now);
            QStringList lines;
            lines << QStringLiteral("shows on: %1")
                         .arg(now.isString() ? now.toString()
                                             : now.isUndefined() ? QStringLiteral("all") : spec.monitor.label());
            const QList<ScreenInfo> infos = Surface::screenInfos();
            for (qsizetype i = 0; i < infos.size(); ++i)
                lines << QStringLiteral("screen:%1 %2%3").arg(i + 1).arg(infos.at(i).label(),
                                                                         infos.at(i).primary ? QStringLiteral(" (main)") : QString());
            return lines.join(QLatin1Char('\n'));
        }
        if (!shell)
            return fail(QStringLiteral("not ready"));
        if (LayoutIO::locked())
            return fail(QStringLiteral("the layout is locked"));
        if (!shell->setBarScreens(index, where))
            return fail(QStringLiteral("not changed: bar %1 shows there already, or \"%2\" is not all, primary, others or "
                                       "screen:<m> of `bar %1 screens`").arg(arg, where));
        return QStringLiteral("on trial: `ushellnt msg preset keep` keeps it, `preset back` or 15 s puts it back");
    }
    if (cmd == QLatin1String("font")) {
        // font                -> the fonts in use
        // font ui|mono <family|theme>
        if (arg.isEmpty())
            return QStringLiteral("ui: %1\nmono: %2").arg(Theme::instance()->fonts().value(QStringLiteral("ui")).toString(),
                                                          Theme::instance()->fonts().value(QStringLiteral("mono")).toString());
        if (arg != QLatin1String("ui") && arg != QLatin1String("mono"))
            return fail(QStringLiteral("font ui|mono <family|theme>"));
        const QString family = args.mid(2).join(QLatin1Char(' '));
        if (family.isEmpty())
            return Theme::instance()->fonts().value(arg).toString();
        if (family != QLatin1String("theme") && !Fonts::families(false).contains(family, Qt::CaseInsensitive))
            return fail(QStringLiteral("no font called \"%1\" is installed").arg(family));
        if (!shell || !shell->setFont(arg, family == QLatin1String("theme") ? QString() : family)) {
            if (family != QLatin1String("theme") && Theme::instance()->fonts().value(arg).toString() == family)
                return family; // already so
            if (LayoutIO::locked())
                return fail(QStringLiteral("the layout is locked"));
            if (m_editor && m_editor->forced().contains(QStringLiteral("fonts")))
                return fail(QStringLiteral("the fonts are set by the administrator's policy"));
            return fail(QStringLiteral("cannot change the layout (safe mode?)"));
        }
        return family == QLatin1String("theme") ? QStringLiteral("theme") : family;
    }
    if (cmd == QLatin1String("focus")) {
        // The keyboard into a bar, as Win+T / Win+B do when the shell replaces
        // the taskbar: for any key a hotkey tool binds to this command.
        const QString letter = arg == QLatin1String("apps") ? QStringLiteral("T")
                             : arg == QLatin1String("tray") ? QStringLiteral("B") : QString();
        if (letter.isEmpty())
            return fail(QStringLiteral("usage: focus apps|tray"));
        if (!WinNumbers::pressLetter(letter))
            return fail(QStringLiteral("no %1 widget on a bar").arg(arg));
        return arg;
    }
    if (cmd == QLatin1String("palette")) {
        // The command palette (a panel): toggled, or open / close.
        const QString id = QStringLiteral("ushellnt.panel.palette");
        if (!m_panels || !m_registry.find(id))
            return fail(QStringLiteral("the command palette is not installed"));
        if (arg == QLatin1String("close"))
            m_panels->close(id);
        else if (arg == QLatin1String("open") || !m_panels->isOpen(id))
            m_panels->open(id, nullptr, false); // its hotkey: from no bar
        else
            m_panels->close(id);
        return m_panels->isOpen(id) ? QStringLiteral("open") : QStringLiteral("closed");
    }
    if (cmd == QLatin1String("schemes")) {
        // Every colour scheme a name can pick: built in, the user's own, KDE's.
        QStringList names;
        for (const QFileInfo &f : QDir(QStringLiteral(":/qt/qml/UShellNT/Theme/colors")).entryInfoList({QStringLiteral("*.json")}))
            names << f.completeBaseName();
        const QDir user(QDir(ShellState::configDir()).absoluteFilePath(QStringLiteral("colors")));
        for (const QFileInfo &f : user.entryInfoList({QStringLiteral("*.json"), QStringLiteral("*.colors")}))
            names << f.completeBaseName();
        for (const QString &dir : KdeColors::searchDirs())
            for (const QFileInfo &f : QDir(dir).entryInfoList({QStringLiteral("*.colors")}))
                names << f.completeBaseName();
        names.removeDuplicates();
        names.sort(Qt::CaseInsensitive);
        return names.join(QLatin1Char('\n'));
    }
    if (cmd == QLatin1String("dev")) {
        // dev <folder> | dev off | dev: a plugin folder of the author's,
        // loaded and loaded again on every save (devmode.h).
        return devCommand(args.mid(1).join(QLatin1Char(' ')), ok);
    }
    if (cmd == QLatin1String("plugins")) {
        // "plugins": "<id>\t<version>\t<kind>\t<source>" each; "plugins
        // rescan": look for them again (`ushellnt install` asks for this).
        if (arg == QLatin1String("rescan"))
            return rescanPlugins();
        if (!arg.isEmpty())
            return fail(QStringLiteral("usage: plugins [rescan]"));
        QStringList lines;
        for (const Manifest &m : m_registry.plugins())
            lines << QStringList{m.id, m.version, m.kind, m_registry.source(m.folder, m.id)}.join(QLatin1Char('\t'));
        lines.sort(Qt::CaseInsensitive);
        return lines.join(QLatin1Char('\n'));
    }
    if (cmd == QLatin1String("themes") || cmd == QLatin1String("panels")) {
        // Installed themes or panels: "<id>\t<name>" each.
        const QString kind = cmd == QLatin1String("themes") ? QStringLiteral("theme") : QStringLiteral("panel");
        QStringList lines;
        for (const Manifest &m : m_registry.plugins())
            if (m.kind == kind)
                lines << m.id + QLatin1Char('\t') + m.name();
        lines.sort(Qt::CaseInsensitive);
        return lines.join(QLatin1Char('\n'));
    }
    if (cmd == QLatin1String("start")) {
        if (shell)
            shell->openStartMenu();
        return QStringLiteral("start");
    }
    if (cmd == QLatin1String("quit") || cmd == QLatin1String("restart")) {
        leave(cmd == QLatin1String("restart"));
        return cmd == QLatin1String("quit") ? QStringLiteral("bye") : QStringLiteral("restarting");
    }
    if (cmd == QLatin1String("safe-mode")) { // start again in safe mode (docs/support.md)
        if (m_options.safeMode)
            return QStringLiteral("already in safe mode");
        leaveForSafeMode();
        return QStringLiteral("restarting in safe mode");
    }
    if (cmd == QLatin1String("bug")) { // bug [show]: a problem report folder; its path is the answer
        // "show" (its key, bugReport): the folder opened too, as the bar's
        // "Report a problem…" does - not in kiosk mode (no Explorer there).
        const bool show = arg == QLatin1String("show") && shell && !(m_kiosk && m_kiosk->active());
        const QString folder = show ? shell->reportProblem() : BugReport::create();
        return folder.isEmpty() ? fail(QStringLiteral("cannot write the report")) : QDir::toNativeSeparators(folder);
    }
    if (cmd == QLatin1String("microphone")) // microphone [toggle|mute|unmute]
        return microphone(args, ok);
    if (cmd == QLatin1String("preset")) { // preset [<id> [bars|look|shortcuts ...]] | preset keep | preset back
        // The parts, as words ("bars look") or "--parts bars,look,shortcuts".
        auto partsFrom = [](const QStringList &words) {
            QStringList out;
            for (int i = 0; i < words.size(); ++i) {
                const QString w = words.at(i);
                if (w == QLatin1String("--parts")) {
                    out << words.value(++i).split(QLatin1Char(','), Qt::SkipEmptyParts);
                } else if (w.startsWith(QLatin1String("--parts="))) {
                    out << w.mid(8).split(QLatin1Char(','), Qt::SkipEmptyParts);
                } else {
                    out << w;
                }
            }
            for (QString &p : out)
                p = p.trimmed();
            return out;
        };
        if (arg.isEmpty()) {
            QStringList lines;
            for (const QVariant &v : Presets::list()) {
                const QVariantMap p = v.toMap();
                lines << QStringLiteral("%1 (%2): %3").arg(p.value(QStringLiteral("id")).toString(),
                                                           p.value(QStringLiteral("parts")).toStringList().join(QStringLiteral(", ")),
                                                           p.value(QStringLiteral("name")).toString());
            }
            return lines.join(QLatin1Char('\n'));
        }
        // Saving one writes the layout's "presets", trying one changes it:
        // neither while it is locked (kiosk mode locks it too).
        if (LayoutIO::locked() && arg != QLatin1String("keep") && arg != QLatin1String("back"))
            return fail(QStringLiteral("the layout is locked"));
        if (arg == QLatin1String("save")) { // preset save <name> [bars|look|shortcuts ...] | --parts a,b
            QString why;
            const QString id = Presets::save(args.value(2), partsFrom(args.mid(3)), &why);
            return id.isEmpty() ? fail(why) : QStringLiteral("saved as preset %1").arg(id);
        }
        if (arg == QLatin1String("keep") || arg == QLatin1String("back")) {
            if (!m_trial || !m_trial->active())
                return fail(QStringLiteral("nothing on trial"));
            arg == QLatin1String("keep") ? m_trial->keep() : m_trial->revert();
            return arg;
        }
        QString why, note;
        if (!Presets::apply(arg, partsFrom(args.mid(2)), true, &why, &note))
            return fail(why);
        const QString trying = QStringLiteral("trying %1 - `ushellnt msg preset keep` to keep it, or it goes back in 15 s").arg(arg);
        return note.isEmpty() ? trying : trying + QLatin1Char('\n') + note;
    }
    if (cmd == QLatin1String("layout")) { // layout lock|unlock|export <file>|import <file>|import-yasb <file>
        const QString file = args.value(2);
        if (arg == QLatin1String("import-yasb") && !file.isEmpty()) {
            if (LayoutIO::locked())
                return fail(QStringLiteral("the layout is locked"));
            YasbImport::Result r;
            QString why;
            if (!YasbImport::importFile(file, true, &r, &why))
                return fail(why);
            return (QStringList{QStringLiteral("trying the bars from %1 - `ushellnt msg preset keep` to keep them, or they go back in 15 s").arg(file)}
                    + r.summary())
                .join(QLatin1Char('\n'));
        }
        if (arg == QLatin1String("lock") || arg == QLatin1String("unlock")) {
            if (!LayoutIO::setLocked(arg == QLatin1String("lock")))
                return fail(m_editor && m_editor->forced().contains(QStringLiteral("locked"))
                                ? QStringLiteral("the layout is locked by the administrator's policy")
                                : QStringLiteral("the layout cannot be changed (safe mode, or kiosk mode?)"));
            if (arg == QLatin1String("lock") && shell)
                shell->setEditMode(false);
            return arg == QLatin1String("lock") ? QStringLiteral("locked") : QStringLiteral("unlocked");
        }
        if ((arg == QLatin1String("export") || arg == QLatin1String("import")) && !file.isEmpty()) {
            QString why;
            if (arg == QLatin1String("export")) {
                QStringList leftOut;
                if (!LayoutIO::exportTo(file, &why, &leftOut))
                    return fail(why);
                return QStringLiteral("exported to ") + file
                       + (leftOut.isEmpty() ? QString() : QStringLiteral(" - left out: ") + leftOut.join(QStringLiteral("; ")));
            }
            if (LayoutIO::locked())
                return fail(QStringLiteral("the layout is locked"));
            QStringList leftOut;
            if (!LayoutIO::importFrom(file, true, &why, &leftOut))
                return fail(why);
            return QStringLiteral("trying the layout from %1 - `ushellnt msg preset keep` to keep it, or it goes back in 15 s").arg(file)
                   + (leftOut.isEmpty() ? QString() : QStringLiteral("\nleft out: ") + leftOut.join(QStringLiteral("; ")));
        }
        return LayoutIO::locked() ? QStringLiteral("locked") : QStringLiteral("unlocked");
    }
    if (cmd == QLatin1String("mode")) { // mode [cinema|game|presentation|dnd|off]: start, end or say which and what it changed
        if (!m_modes)
            return fail(QStringLiteral("no modes"));
        if (!arg.isEmpty() && !m_modes->set(arg == QLatin1String("off") ? QString() : arg))
            return fail(QStringLiteral("unknown mode \"%1\" (%2, off)").arg(arg, Modes::names().join(QStringLiteral(", "))));
        if (m_modes->active().isEmpty())
            return QStringLiteral("off");
        return (QStringList{m_modes->active()} + m_modes->changes()).join(QStringLiteral("\n  "));
    }
    if (cmd == QLatin1String("scratchpad")) { // scratchpad [<name>]: bring it or put it away; alone: the list
        if (!m_scratchpads)
            return fail(QStringLiteral("no scratchpads"));
        if (arg.isEmpty()) {
            const QStringList lines = m_scratchpads->describe();
            return lines.isEmpty() ? QStringLiteral("the layout has no scratchpads") : lines.join(QLatin1Char('\n'));
        }
        QString why;
        if (!m_scratchpads->toggle(arg, &why))
            return fail(why);
        return QStringLiteral("ok");
    }
    if (cmd == QLatin1String("welcome")) { // welcome [look|start|missing|keys|about]: the welcome panel at that page
        const QString page = arg.isEmpty() ? QStringLiteral("look") : arg;
        if (page != QLatin1String("look") && page != QLatin1String("start") && page != QLatin1String("missing")
            && page != QLatin1String("keys") && page != QLatin1String("about"))
            return fail(QStringLiteral("welcome [look|start|missing|keys|about]"));
        QSettings welcome(QDir(ShellState::dir()).absoluteFilePath(QStringLiteral("welcome.ini")), QSettings::IniFormat);
        welcome.setValue(QStringLiteral("page"), page);
        welcome.sync();
        const QString id = QStringLiteral("ushellnt.panel.welcome");
        if (m_panels && m_panels->isOpen(id))
            m_panels->close(id); // opened again at the page asked for
        if (!m_panels || !m_panels->open(id, nullptr, false))
            return fail(QStringLiteral("the welcome panel cannot open (kiosk mode, or the plugin is off?)"));
        return page;
    }
    if (cmd == QLatin1String("settings")) { // settings [page]: the Settings window at that page
        static const QStringList pages{QStringLiteral("home"), QStringLiteral("look"), QStringLiteral("bars"),
                                       QStringLiteral("dock"), QStringLiteral("start"), QStringLiteral("widgets"),
                                       QStringLiteral("keys"), QStringLiteral("windows"), QStringLiteral("plugins"),
                                       QStringLiteral("about")};
        const QString page = arg.isEmpty() ? QStringLiteral("home") : arg;
        if (!pages.contains(page))
            return fail(QStringLiteral("settings [%1]").arg(pages.join(QLatin1Char('|'))));
        QSettings state(QDir(ShellState::dir()).absoluteFilePath(QStringLiteral("settings.ini")), QSettings::IniFormat);
        state.setValue(QStringLiteral("page"), page);
        state.sync();
        const QString id = QStringLiteral("ushellnt.panel.settings");
        if (m_panels && m_panels->isOpen(id))
            m_panels->close(id); // opened again at the page asked for
        if (!m_panels || !m_panels->open(id, nullptr, false))
            return fail(QStringLiteral("the Settings window cannot open (kiosk mode, or the plugin is off?)"));
        return page;
    }
    if (cmd == QLatin1String("keys") || (cmd == QLatin1String("shortcuts") && (arg.isEmpty() || arg == QLatin1String("text")))) {
        // keys [tsv] / shortcuts: every shortcut the shell knows of, for
        // people (or the welcome's Keys page): the table in
        // core/host/shortcuts.h with the user's own keys, the scratchpads'
        // keys, then the mouse and a few of Windows' own. "tsv" is the
        // page's, in the shell's language; a terminal's answers are English.
        const bool page = arg == QLatin1String("tsv");
        auto said = [page](const char *text) {
            return page ? QCoreApplication::translate("Shortcuts", text) : QString::fromUtf8(text);
        };
        auto named = [page](const QString &names) { return page ? Shortcuts::shown(names) : names; };
        struct Key { QString group, keys, what; };
        QList<Key> keys;
        const bool windows = currentPlatform() == QLatin1String("windows");
        const QJsonObject layout = m_editor ? m_editor->json() : QJsonObject();
        const bool kiosk = m_kiosk && m_kiosk->active();
        for (const Shortcuts::Entry &e : Shortcuts::table()) {
            const QString id = QLatin1String(e.id);
            if (e.scope == Shortcuts::Scope::Global) {
                if (id == QLatin1String("kioskExit")) {
                    if (kiosk)
                        keys.append({said(QT_TRANSLATE_NOOP("Shortcuts", "Kiosk mode")), named(QString::fromUtf8(e.keys)), said(e.what)});
                    continue;
                }
                if (!windows) {
                    // The desktop's own shortcut settings run these instead.
                    static const QHash<QString, QString> commands = {
                        {QStringLiteral("palette"), QStringLiteral("ushellnt msg palette")},
                        {QStringLiteral("controlCenter"), QStringLiteral("ushellnt msg control")},
                        {QStringLiteral("keySheet"), QStringLiteral("ushellnt msg welcome keys")},
                        {QStringLiteral("microphoneMute"), QStringLiteral("ushellnt msg microphone toggle")},
                        {QStringLiteral("bugReport"), QStringLiteral("ushellnt msg bug show")},
                    };
                    keys.append({QStringLiteral("µShellNT"), commands.value(id),
                                 said(e.what) + QStringLiteral(" - give it a key in the desktop's settings")});
                    continue;
                }
                const QString k = m_spareFor.contains(id) ? globalKeyNow(id)
                                  : e.rebindable          ? Shortcuts::effective(layout, id)
                                                          : QString::fromUtf8(e.keys);
                if (!k.isEmpty())
                    keys.append({QStringLiteral("µShellNT"), named(k), said(e.what)});
                continue;
            }
            if (e.scope == Shortcuts::Scope::Bar) {
                if (e.replacesWindows && !windows)
                    continue;
                keys.append({said(QT_TRANSLATE_NOOP("Shortcuts", "In a bar")), named(QString::fromUtf8(e.keys)), said(e.what)});
                continue;
            }
            keys.append({e.scope == Shortcuts::Scope::Panel ? said(QT_TRANSLATE_NOOP("Shortcuts", "In panels")) : said(QT_TRANSLATE_NOOP("Shortcuts", "In cards and menus")),
                         named(QString::fromUtf8(e.keys)), said(e.what)});
        }
        // The layout's scratchpads.
        const QJsonArray scratchpads = layout.value(QStringLiteral("scratchpads")).toArray();
        for (const QJsonValue &v : scratchpads) {
            const QJsonObject o = v.toObject();
            if (!o.value(QStringLiteral("key")).toString().isEmpty())
                keys.append({said(QT_TRANSLATE_NOOP("Shortcuts", "Scratchpads")), named(o.value(QStringLiteral("key")).toString()),
                             said(QT_TRANSLATE_NOOP("Shortcuts", "%1 (%2) over the work, or away")).arg(o.value(QStringLiteral("name")).toString(), o.value(QStringLiteral("app")).toString())});
        }
        keys.append({said(QT_TRANSLATE_NOOP("Shortcuts", "Mouse")), said(QT_TRANSLATE_NOOP("Shortcuts", "Right click on a bar")), said(QT_TRANSLATE_NOOP("Shortcuts", "edit the bars, modes, presets, lock"))});
        keys.append({said(QT_TRANSLATE_NOOP("Shortcuts", "Mouse")), said(QT_TRANSLATE_NOOP("Shortcuts", "Drag (in edit mode)")), said(QT_TRANSLATE_NOOP("Shortcuts", "move a widget; drop on another bar to move it there"))});
        keys.append({said(QT_TRANSLATE_NOOP("Shortcuts", "Mouse")), said(QT_TRANSLATE_NOOP("Shortcuts", "Middle click on an app")), said(QT_TRANSLATE_NOOP("Shortcuts", "a new window"))});
        if (windows) {
            keys.append({QStringLiteral("Windows"), named(QStringLiteral("Ctrl+Win+Left / Right")), said(QT_TRANSLATE_NOOP("Shortcuts", "the desktop before / after"))});
            keys.append({QStringLiteral("Windows"), named(QStringLiteral("Ctrl+Win+D")), said(QT_TRANSLATE_NOOP("Shortcuts", "a new desktop"))});
            keys.append({QStringLiteral("Windows"), named(QStringLiteral("Win+Tab")), said(QT_TRANSLATE_NOOP("Shortcuts", "every window and desktop"))});
            keys.append({QStringLiteral("Windows"), named(QStringLiteral("Win+V")), said(QT_TRANSLATE_NOOP("Shortcuts", "the clipboard history"))});
            keys.append({QStringLiteral("Windows"), named(QStringLiteral("Win+Shift+S")), said(QT_TRANSLATE_NOOP("Shortcuts", "a screenshot of part of the screen"))});
        }
        QStringList lines;
        if (arg == QLatin1String("tsv")) {
            for (const Key &k : std::as_const(keys))
                lines << k.group + QLatin1Char('\t') + k.keys + QLatin1Char('\t') + k.what;
            return lines.join(QLatin1Char('\n'));
        }
        int width = 0;
        for (const Key &k : std::as_const(keys))
            width = qMax(width, int(k.keys.size()));
        QString group;
        for (const Key &k : std::as_const(keys)) {
            if (k.group != group)
                lines << (group.isEmpty() ? QString() : QStringLiteral("\n")) + k.group;
            group = k.group;
            lines << QStringLiteral("  ") + k.keys.leftJustified(width + 2) + k.what;
        }
        return lines.join(QLatin1Char('\n'));
    }
    if (cmd == QLatin1String("shortcuts")) {
        // shortcuts tsv: the whole table, one line each - id, scope, owner,
        //   rebindable (1/0), keys now (the spare ones while another
        //   program has the default), default, what, and for a
        //   system-wide one its state: listening, taken (another program
        //   has it), off (offscreen, a test, not Windows), paused, invalid
        //   or "" (no key) - the panel reads it; then "spare" while its
        //   default is another program's;
        // shortcuts edit: the Keyboard shortcuts panel;
        // shortcuts pause|resume: the system-wide keys let go while the
        //   panel waits for new ones (back by themselves after 30 s).
        if (arg == QLatin1String("pause") || arg == QLatin1String("resume")) {
            // The Keyboard shortcuts panel waiting for a key to be pressed.
            m_keysPaused = arg == QLatin1String("pause");
            if (m_keysPaused) {
                qDeleteAll(m_globalKeys);
                m_globalKeys.clear();
                m_spareFor.clear();
                m_keysPauseTimer.start();
            } else {
                m_keysPauseTimer.stop();
                syncShortcuts();
            }
            return m_keysPaused ? QStringLiteral("paused") : QStringLiteral("listening");
        }
        if (arg == QLatin1String("edit")) {
            const QString id = QStringLiteral("ushellnt.panel.keys");
            if (!m_panels || !m_panels->open(id, nullptr, false))
                return fail(QStringLiteral("the Keyboard shortcuts panel cannot open (kiosk mode, or the plugin is off?)"));
            return QStringLiteral("open");
        }
        if (arg != QLatin1String("tsv"))
            return fail(QStringLiteral("shortcuts [tsv|edit|pause|resume]"));
        const QJsonObject layout = m_editor ? m_editor->json() : QJsonObject();
        QStringList lines;
        for (const Shortcuts::Entry &e : Shortcuts::table()) {
            const QString id = QLatin1String(e.id);
            const QString now = m_spareFor.contains(id) ? globalKeyNow(id)
                                : e.rebindable          ? Shortcuts::effective(layout, id)
                                                        : QString::fromUtf8(e.keys);
            QStringList line{id, Shortcuts::scopeName(e.scope), QLatin1String(e.owner), e.rebindable ? QStringLiteral("1") : QStringLiteral("0"),
                                 now, QString::fromUtf8(e.keys), QString::fromUtf8(e.what), globalKeyState(id)};
            if (m_spareFor.contains(id))
                line << QStringLiteral("spare");
            lines << line.join(QLatin1Char('\t'));
        }
        return lines.join(QLatin1Char('\n'));
    }
    if (cmd == QLatin1String("shortcut")) {
        // shortcut <id>                      -> its keys now ("" = none)
        // shortcut <id> <keys>|default|none  -> changed (one undo step)
        // shortcut check <id> <keys>         -> "ok", or "<refusal>: <detail>"
        // Refusals (Shortcuts::refuse): fixed, notAKey, needsCtrlAlt,
        // unsupported, windows, altgr, taken; and locked, policy.
        auto refusal = [](const QString &code, const QString &detail) {
            return detail.isEmpty() ? code : code + QStringLiteral(": ") + detail;
        };
        if (arg == QLatin1String("check")) {
            const QString id = args.value(2);
            const QString keys = args.mid(3).join(QLatin1Char(' '));
            QString detail;
            const QString why = Shortcuts::refuse(id, keys, keysInUse(id), &detail);
            return why.isEmpty() ? QStringLiteral("ok") : fail(refusal(why, detail));
        }
        const Shortcuts::Entry *e = Shortcuts::find(arg);
        if (!e)
            return fail(QStringLiteral("no shortcut called \"%1\" (`ushellnt msg shortcuts tsv` lists them)").arg(arg));
        const QJsonObject layout = m_editor ? m_editor->json() : QJsonObject();
        if (args.size() < 3)
            return e->rebindable ? Shortcuts::effective(layout, arg) : QString::fromUtf8(e->keys);
        if (!m_editor)
            return fail(QStringLiteral("no layout"));
        if (LayoutIO::locked())
            return fail(QStringLiteral("locked: the layout is locked"));
        if (m_editor->forced().contains(QStringLiteral("shortcuts")))
            return fail(QStringLiteral("policy: the keys are set by the administrator's policy"));
        const QString wanted = args.mid(2).join(QLatin1Char(' ')).trimmed();
        QJsonObject own = layout.value(QStringLiteral("shortcuts")).toObject();
        if (wanted == QLatin1String("default")) {
            own.remove(arg);
        } else {
            const QString keys = wanted == QLatin1String("none") ? QString() : wanted;
            QString detail;
            const QString why = Shortcuts::refuse(arg, keys, keysInUse(arg), &detail);
            if (!why.isEmpty())
                return fail(refusal(why, detail));
            own.insert(arg, Shortcuts::normalise(keys));
        }
        QJsonObject values{{QStringLiteral("shortcuts"), own.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(own)}};
        // The older top-level key goes: "shortcuts" says it from now on.
        if (e->legacyKey && layout.contains(QLatin1String(e->legacyKey)))
            values.insert(QLatin1String(e->legacyKey), QJsonValue(QJsonValue::Null));
        m_editor->setValues(values); // false when it was so already: fine
        const QString now = Shortcuts::effective(m_editor->json(), arg);
        return now.isEmpty() ? QStringLiteral("none") : now;
    }
    if (cmd == QLatin1String("missing")) { // what does not work now: services, providers, plugins not loaded
        QStringList lines;
        for (const QString &s : m_services->status())
            if (s.contains(QLatin1String("not available")) || s.contains(QLatin1String("not running")) || s.contains(QLatin1String("DISABLED"))
                || (s.contains(QLatin1String(" crash(es)")) && !s.contains(QLatin1String(" 0 crash(es)"))))
                lines << s;
        const QString platform = QStringLiteral("not for ") + currentPlatform();
        // Turned off by the user: their own choice, not missing; by the
        // administrator's policy: a "policy:" line of Permissions below.
        const QString byUser = QString::fromLatin1(PluginIndex::kTurnedOffByUser);
        const QString byPolicy = QString::fromLatin1(PluginIndex::kTurnedOffByPolicy);
        for (const PluginRegistry::Rejected &r : m_registry.rejected())
            if (r.reason != platform && r.reason != byUser && r.reason != byPolicy)
                lines << QStringLiteral("plugin %1 not loaded: %2").arg(QFileInfo(r.folder).fileName(), r.reason);
        // What plugins asked for that only the user can give (Windows'
        // privacy switches, required keys), addresses the net gate turned
        // away, and the plugins the administrator turned off.
        for (const Permissions::Need &need : Permissions::needs(m_registry))
            if (!need.ok)
                lines << Permissions::describe(need);
        return lines.isEmpty() ? QStringLiteral("nothing - everything asked for is there") : lines.join(QLatin1Char('\n'));
    }

    if (cmd == QLatin1String("autostart")) { // autostart [on|off]: start at sign-in (the user's word, as the welcome's Start page)
        Autostart *a = Autostart::instance();
        if (arg == QLatin1String("on"))
            a->request();
        else if (arg == QLatin1String("off"))
            a->disable();
        else if (!arg.isEmpty())
            return fail(QStringLiteral("autostart [on|off]"));
        else if (a->state().isEmpty())
            return QStringLiteral("not known yet");
        else if (!a->elsewhere().isEmpty())
            // Another unpacked copy of the GitHub edition owns the Run value.
            return QStringLiteral("%1 (%2) - it starts another copy: %3; `ushellnt msg autostart on` makes it start this one")
                .arg(a->state(), a->way(), QDir::toNativeSeparators(a->elsewhere()));
        else
            return a->state() + QStringLiteral(" (") + a->way() + QLatin1Char(')');
        return QStringLiteral("asked - `ushellnt msg autostart` tells what came of it");
    }

    if (cmd == QLatin1String("explorer")) { // explorer [start]: whether Windows' Explorer has the desktop (noexplorer.h)
        if (arg.isEmpty())
            return m_noExplorer && m_noExplorer->active() ? QStringLiteral("not running") : QStringLiteral("running");
        if (arg != QLatin1String("start"))
            return fail(QStringLiteral("explorer [start]"));
        if (!m_noExplorer || !m_noExplorer->active())
            return QStringLiteral("running already");
        return m_noExplorer->startExplorer() ? QStringLiteral("starting") : fail(QStringLiteral("Explorer did not start"));
    }
    if (cmd == QLatin1String("taskbar")) { // taskbar [give-back]: Windows' own taskbar back until the shell restarts (`ushellnt restore-taskbar`)
        // Not in kiosk mode (refused above: not in kioskAllows): the
        // administrator's lock has its own way out, the code.
        if (arg.isEmpty()) {
            if (m_taskbarGivenBack)
                return QStringLiteral("given back (until µShellNT restarts)");
            if (m_noBars)
                return QStringLiteral("given back (no bar on screen)");
            return Taskbar::hiddenByUs() ? QStringLiteral("replaced (hidden by µShellNT)") : QStringLiteral("shown");
        }
        if (arg != QLatin1String("give-back"))
            return fail(QStringLiteral("taskbar [give-back]"));
        m_taskbarGivenBack = true;
        syncTaskbar();
        // Shown even when the record was lost (a reinstall, a state folder
        // deleted by hand): harmless when it is on screen already.
        Taskbar::restore();
        qCInfo(lcHost) << "the taskbar was asked back - shown until the shell restarts";
        return m_layout.replaceTaskbar
                   ? QStringLiteral("Windows' taskbar is back until µShellNT restarts (the layout still replaces it: turn that off in the bar's settings to keep it)")
                   : QStringLiteral("Windows' taskbar is back");
    }

    if (cmd == QLatin1String("cleanup")) { // cleanup [now]: what stays after the shell outside its own folders; now: undone (before deleting the GitHub edition's folder)
        // docs/system-changes.md. The Store's package needs none of this:
        // Windows removes its folders and its startup task with it.
        if (m_kiosk && m_kiosk->active())
            return fail(QStringLiteral("not in kiosk mode: turn it off with its code first (that also puts its policies back)"));
        if (!arg.isEmpty() && arg != QLatin1String("now"))
            return fail(QStringLiteral("cleanup [now]"));
        const bool now = arg == QLatin1String("now");
        QStringList lines;
        auto item = [&](bool there, const QString &what, const std::function<QString()> &undo) {
            if (!there)
                return;
            if (!now) {
                lines << QStringLiteral("- ") + what;
                return;
            }
            const QString why = undo();
            lines << (why.isEmpty() ? QStringLiteral("undone: ") + what : QStringLiteral("NOT undone: %1 (%2)").arg(what, why));
        };
        Autostart *autostart = Autostart::instance();
        const QString start = autostart->state();
        item(start == QLatin1String("enabled") || start == QLatin1String("enabled-by-policy"),
             QStringLiteral("starts at sign-in (%1)").arg(autostart->way()), [autostart] {
                 autostart->disable();
                 return QString(); // asked; `msg autostart` tells what came of it
             });
        item(Fonts::bundledInstalled(), QStringLiteral("the bundled fonts installed for this account"), [] {
            QString why;
            return Fonts::uninstallBundled(&why) ? QString() : why;
        });
        // Kiosk mode's policies need no line: with kiosk mode off they were
        // put back when this run started (Kiosk::setConfig).
        if (lines.isEmpty())
            lines << QStringLiteral("nothing outside the shell's own folders");
        else if (!now)
            lines.prepend(QStringLiteral("these stay after the shell (`ushellnt msg cleanup now` undoes them):"));
        lines << QStringLiteral("the shell's own folders: %1 and %2 (the taskbar comes back when the shell quits)")
                     .arg(QDir::toNativeSeparators(ShellState::dir()), QDir::toNativeSeparators(ShellState::configDir()));
        return lines.join(QLatin1Char('\n'));
    }

    if (cmd == QLatin1String("store")) { // store [refresh]: the app's licence as the Microsoft Store tells it (limits nothing)
        StoreLicence *licence = StoreLicence::instance();
        if (arg == QLatin1String("refresh")) {
            licence->refresh();
            return QStringLiteral("asked - `ushellnt msg store` tells what came of it");
        }
        if (!arg.isEmpty())
            return fail(QStringLiteral("store [refresh]"));
        return licence->describe();
    }

    if (cmd == QLatin1String("language")) { // language [<code>|system]: the languages there are, use one
        if (!m_editor)
            return fail(QStringLiteral("no layout"));
        Translations language;
        if (arg.isEmpty()) {
            QStringList lines;
            const QString setting = language.setting();
            lines << (setting.isEmpty() ? QStringLiteral("* system (%1)") : QStringLiteral("  system (%1)"))
                         .arg(Translations::resolve(QString()));
            for (const QVariant &v : language.languages()) {
                const QVariantMap l = v.toMap();
                const QString code = l.value(QStringLiteral("code")).toString();
                lines << (code == setting ? QStringLiteral("* ") : QStringLiteral("  ")) + code + QStringLiteral(" - ")
                             + l.value(QStringLiteral("name")).toString();
            }
            return lines.join(QLatin1Char('\n'));
        }
        const QString why = language.set(arg);
        if (!why.isEmpty())
            return fail(why == QLatin1String("unknown")
                            ? QStringLiteral("no language \"%1\" (`ushellnt msg language` lists them)").arg(arg)
                            : QStringLiteral("the layout cannot be changed now (%1)").arg(why));
        return Translations::language();
    }
    if (cmd == QLatin1String("sound")) { // sound <name>: one of the shell's sounds, through Windows' scheme
        if (!m_sounds)
            return fail(QStringLiteral("no sounds"));
        if (Sounds::aliasFor(arg).isEmpty())
            return fail(QStringLiteral("sound <name>: one of %1").arg(Sounds::names().join(QStringLiteral(", "))));
        if (!m_sounds->play(arg))
            return fail(m_sounds->enabled() ? QStringLiteral("Windows' sound scheme has no sound for %1").arg(Sounds::aliasFor(arg))
                                            : QStringLiteral("shell sounds are off (`ushellnt msg sounds on`)"));
        return arg;
    }
    if (cmd == QLatin1String("sounds")) { // sounds [on|off]: the shell's sounds through Windows' scheme
        if (!m_sounds || !m_editor)
            return fail(QStringLiteral("no sounds"));
        if (arg.isEmpty())
            return m_sounds->enabled() ? QStringLiteral("on") : QStringLiteral("off");
        if (arg != QLatin1String("on") && arg != QLatin1String("off"))
            return fail(QStringLiteral("sounds [on|off]"));
        // On is the default: the key goes rather than staying true.
        m_editor->setValues(QJsonObject{{QStringLiteral("shellSounds"), arg == QLatin1String("on") ? QJsonValue(QJsonValue::Null) : QJsonValue(false)}});
        m_sounds->setEnabled(arg == QLatin1String("on"));
        return arg;
    }
    if (cmd == QLatin1String("notify")) { // notify <title> [<text>...]: one of the shell's own notifications
        if (!m_notices || arg.isEmpty())
            return fail(QStringLiteral("notify <title> [<text>]"));
        m_notices->post(arg, args.mid(2).join(QLatin1Char(' ')));
        return arg;
    }
    if (cmd == QLatin1String("jobs")) { // jobs [stop <id>]: the background jobs running now
        if (!m_jobs)
            return fail(QStringLiteral("no jobs"));
        if (arg == QLatin1String("stop")) {
            m_jobs->stop(args.value(2).toInt());
            return QStringLiteral("stopping");
        }
        QStringList lines;
        for (const QVariant &v : m_jobs->running()) {
            const QVariantMap j = v.toMap();
            lines << QStringLiteral("%1\t%2\t%3").arg(j.value(QStringLiteral("id")).toString(), j.value(QStringLiteral("title")).toString(),
                                                     j.value(QStringLiteral("since")).toDateTime().toString(Qt::ISODate));
        }
        return lines.join(QLatin1Char('\n'));
    }
    if (cmd == QLatin1String("policy")) { // policy [refresh|json]: the administrator's policy in effect
        if (arg == QLatin1String("refresh")) { // read again now, not waiting for the watcher
            const QString changed = reapplyPolicy();
            return changed.isEmpty() ? QStringLiteral("no change") : changed;
        }
        if (arg == QLatin1String("json"))
            return QString::fromUtf8(QJsonDocument(m_policy.toJson()).toJson(QJsonDocument::Compact));
        if (!arg.isEmpty())
            return fail(QStringLiteral("usage: policy [refresh|json]"));
        return Policy::describe(m_policy).join(QStringLiteral("\n  "));
    }
    if (cmd == QLatin1String("kiosk")) { // kiosk [on <code> <appId>... | off <code> | reset | limits]
        if (!m_kiosk)
            return fail(QStringLiteral("no kiosk mode"));
        QString why;
        if (arg == QLatin1String("on")) {
            if (m_kiosk->active())
                return fail(QStringLiteral("kiosk mode is on already"));
            // --policies: kiosk mode sets the per-user policies itself (the
            // GitHub edition; refused in the Store's).
            QStringList apps = args.mid(3);
            QJsonObject options;
            if (apps.removeAll(QStringLiteral("--policies")) > 0) {
                if (!Edition::allows(QLatin1StringView("kiosk-policies")))
                    return fail(QStringLiteral("--policies is the GitHub edition's: in the Store's build IT sets them with Group Policy or Intune (tools/deploy)"));
                options.insert(QStringLiteral("policies"), true);
            }
            if (!Kiosk::turnOn(apps, args.value(2), options, &why))
                return fail(why);
            return (QStringList{QStringLiteral("kiosk mode on: ") + apps.join(QStringLiteral(", "))} + m_kiosk->limits())
                .join(QStringLiteral("\n  "));
        }
        if (arg == QLatin1String("off"))
            return Kiosk::turnOff(args.value(2), &why) ? QStringLiteral("kiosk mode off") : fail(why);
        if (arg == QLatin1String("reset")) {
            if (!m_kiosk->active())
                return fail(QStringLiteral("kiosk mode is not on"));
            m_kiosk->reset();
            return QStringLiteral("reset");
        }
        if (!arg.isEmpty() && arg != QLatin1String("limits"))
            return fail(QStringLiteral("kiosk [on <code> <appId>... | off <code> | reset | limits]"));
        const QString head = m_kiosk->active() ? QStringLiteral("on: ") + m_kiosk->apps().join(QStringLiteral(", ")) : QStringLiteral("off");
        return (QStringList{head} + m_kiosk->limits()).join(QStringLiteral("\n  "));
    }
    return fail(QStringLiteral(
        "unknown command \"%1\". Commands: ping, version, startup [line], edit [on|off|toggle], undo, redo, "
        "panel <id> [open|close|toggle], control [open|close|toggle], colors [<scheme>|theme], theme [<id>], font [ui|mono <family|theme>], "
        "palette [open|close], focus apps|tray, schemes, themes, panels, plugins [rescan], reload, widgets, bug, mode [cinema|game|presentation|dnd|off], preset [<id> [bars|look|shortcuts]|keep|back|save <name> [--parts bars,look,shortcuts]], layout [lock|unlock|export <file>|import <file>|import-yasb <file>], scratchpad [<name>], "
        "kiosk [on <code> [--policies] <appId>...|off <code>|reset|limits], policy, language [<code>|system], notify <title> [<text>], jobs [stop <id>], welcome [look|start|missing|keys|about], keys, missing, autostart [on|off], cleanup [now], explorer [start], store [refresh], resync, start, quit, restart").arg(cmd));
}

// After an edit: the same bars get their new widgets in place (no window
// is closed - one of them may be the one that was clicked); a change to
// the bars themselves builds them again.
void Host::applyEdit()
{
    // A plugin turned off or on in the plugin index (or by its undo): the
    // registry anew, applied in place below (a theme in use cannot be
    // turned off, nor a bar the layout shows).
    QString replugSummary;
    PluginDelta delta;
    const bool replugged = PluginIndex::userTurnedOff(m_editor->json()) != m_turnedOff
                           && rescanRegistry(&replugSummary, &delta);
    const Layout next = Layout::fromJson(m_editor->json());
    // Only the screens changed: the bars that stay where they are keep
    // their windows (the one whose menu said "Keep on this monitor" too).
    // A bar's own settings (the settings page) change in place too: its
    // QML gets the new `settings`, so a slider shows its effect at once.
    auto sameBars = [](const Layout &a, const Layout &b, bool screensToo) {
        if (a.surfaces.size() != b.surfaces.size())
            return false;
        for (qsizetype i = 0; i < a.surfaces.size(); ++i) {
            const SurfaceConfig &x = a.surfaces.at(i), &y = b.surfaces.at(i);
            // Reserve, overlay and autohide (Hide automatically) change in
            // place; to or from a window the bar is built again.
            const bool window = x.mode == QLatin1String("window") || y.mode == QLatin1String("window");
            if (x.plugin != y.plugin || x.edge != y.edge || (x.mode != y.mode && window))
                return false;
            if (screensToo && (x.screens != y.screens || x.otherwise != y.otherwise))
                return false;
        }
        return true;
    };
    const bool inPlace = sameBars(m_layout, next, false);
    const bool sameScreens = sameBars(m_layout, next, true);
    const Layout old = m_layout;
    m_layout = next;
    // The look, when an edit (a preset) changed it: the layout wins over a
    // theme or colours chosen with `msg` since the start.
    if (old.theme != next.theme) {
        m_options.theme.clear();
        applyTheme();
    }
    if (old.colors != next.colors || old.theme != next.theme) {
        m_options.colors.clear();
        applyColors();
    }
    // Against what the bars show, not only the last layout: two edits in one
    // turn of the event loop (a drag let go, then undone at once) come here
    // once, with the layout as it was before both, while the bars still
    // show the first one's tint (tst_barsettings glassSlider, VM run 23).
    if (old.glassTint != next.glassTint || !qFuzzyCompare(1.0 + Theme::instance()->tint(), 1.0 + next.glassTint))
        Theme::instance()->setTint(next.glassTint);
    if (old.replaceTaskbar != next.replaceTaskbar)
        syncTaskbar();
    if (old.followTextScale != next.followTextScale)
        Theme::instance()->setFollowTextScale(next.followTextScale);
    if (old.backdrop != next.backdrop)
        Theme::instance()->setBackdropSetting(next.backdrop);
    if (old.effects != next.effects)
        updatePlainLook();
    applyAccent();
    // One that came back from another version or folder (installed anew
    // while it was off): its QML read anew everywhere - the bars built again.
    if (!inPlace || (replugged && !delta.changed.isEmpty())) {
        reloadSurfaces();
        return;
    }
    if (replugged)
        applyPluginSwitch(delta);
    for (Surface *s : surfaces()) {
        const int index = s->layoutIndex();
        for (const SurfaceConfig &config : std::as_const(m_layout.surfaces)) {
            if (config.index != index)
                continue;
            s->setWidgets(config, m_registry);
            s->setMode(config.mode);
            if (config.mode == QLatin1String("autohide"))
                watchAttention();
            if (config.settings != s->config().settings)
                if (const Manifest *plugin = m_registry.find(config.plugin))
                    s->setSettings(*plugin, config);
        }
    }
    if (!sameScreens)
        syncSurfaces();
    Shell::bumpLayout();
}

void Host::checkBarsShown()
{
    bool any = false;
    for (Surface *s : surfaces())
        any = any || !s->retired();
    if (any) {
        m_noBarsTimer.stop();
        if (m_noBars) {
            m_noBars = false;
            qCInfo(lcHost) << "a bar is on screen again";
            syncTaskbar();
        }
        return;
    }
    // Not at once: monitors coming and going (a dock station, an RDP
    // session) leave no bar for a moment.
    if (!m_noBars && !m_noBarsTimer.isActive())
        m_noBarsTimer.start(kNoBarsMs); // (a grace may have stretched it before)
}

void Host::watchExplorer()
{
    m_wallpaper = new Wallpaper(this);
    m_topTimer.setInterval(40);
    connect(&m_topTimer, &QTimer::timeout, this, &Host::bringTopBack);
    connect(m_noExplorer, &NoExplorer::activeChanged, this, [this](bool gone) {
        AppBar::placeAll();
        gone ? m_wallpaper->show(m_rawPrefs) : m_wallpaper->hide();
        if (!gone)
            Leftovers::noteWorkArea(false); // Explorer has set its own: nothing of ours is left
        m_putDown.clear();
        m_comingBack.clear();
        m_topTimer.stop();
        // Explorer tells the bars of full-screen apps itself again.
        followFullscreen();
        if (gone || m_afterExplorer.isEmpty())
            return;
        // What was asked for: a moment later, Explorer is not ready to
        // start apps as soon as its taskbar is there.
        QTimer::singleShot(kAfterExplorerMs, this, [this] {
            const QString target = std::exchange(m_afterExplorer, QString());
            QObject *proxy = nullptr;
            QObject *windows = windowsReplica(&proxy);
            if (target.isEmpty() || (m_kiosk && m_kiosk->active()))
                return;
            if (target.startsWith(QLatin1String("ms-settings:"), Qt::CaseInsensitive)) {
                QDesktopServices::openUrl(QUrl(target));
            } else if (windows) {
                if (QObject *gate = proxy->property("gate").value<QObject *>())
                    QMetaObject::invokeMethod(gate, "allow");
                QMetaObject::invokeMethod(windows, "launch", Q_ARG(QString, target));
            }
        });
    });
    connect(m_noExplorer, &NoExplorer::keyPressed, this, &Host::explorersKey);
    connect(m_noExplorer, &NoExplorer::needsExplorer, this, &Host::offerExplorer);
    // A kiosk answers no key that leads out of it.
    const auto keys = [this] { m_noExplorer->setKeys(!m_kiosk->active()); };
    keys();
    connect(m_kiosk, &Kiosk::changed, m_noExplorer, keys);
}

QObject *Host::windowsReplica(QObject **proxy) const
{
    QObject *p = m_services ? m_services->get(m_engine, QStringLiteral("windows"), 1) : nullptr;
    if (proxy)
        *proxy = p;
    QObject *r = p ? p->property("replica").value<QObject *>() : nullptr;
    auto *rep = qobject_cast<QRemoteObjectReplica *>(r);
    return rep && rep->isReplicaValid() ? r : nullptr;
}

// Without Explorer the bars hear of a full-screen app from the windows
// service; with it, from Explorer.
void Host::followFullscreen()
{
    if (!m_noExplorer->active()) {
        AppBar::foregroundFullscreen(false);
        return;
    }
    QObject *proxy = nullptr;
    QObject *windows = windowsReplica(&proxy);
    if (proxy && proxy->metaObject()->indexOfSignal("fullscreenActiveChanged()") >= 0)
        connect(proxy, SIGNAL(fullscreenActiveChanged()), this, SLOT(followFullscreen()), Qt::UniqueConnection);
    AppBar::foregroundFullscreen(windows && windows->property("fullscreenActive").toBool());
}

void Host::explorersKey(const QString &what)
{
    if (m_kiosk && m_kiosk->active())
        return;
    bool ok = false;
    if (what == QLatin1String("start")) {
        command({QStringLiteral("palette")}, &ok);
        return;
    }
    // Windows' Run box is Explorer's; the search finds and starts programs.
    if (what == QLatin1String("search") || what == QLatin1String("run")) {
        command({QStringLiteral("palette"), QStringLiteral("open")}, &ok);
        return;
    }
    if (what == QLatin1String("files")) {
        // A folder's window needs no Explorer that has the desktop.
        QDesktopServices::openUrl(QUrl::fromLocalFile(QDir::homePath()));
        return;
    }
    if (what == QLatin1String("snip")) {
        m_noExplorer->holdBack(QStringLiteral("Microsoft.ScreenSketch_8wekyb3d8bbwe!App"));
        return;
    }
    if (what == QLatin1String("desktop")) {
        showDesktop();
        return;
    }
    QObject *proxy = nullptr;
    QObject *windows = windowsReplica(&proxy);
    auto *model = windows ? windows->property("windows").value<QAbstractItemModel *>() : nullptr;
    if (!model)
        return;
    if (QObject *gate = proxy->property("gate").value<QObject *>())
        QMetaObject::invokeMethod(gate, "allow");
    const QHash<int, QByteArray> roles = model->roleNames();
    const int idRole = roles.key("windowId", -1), stateRole = roles.key("state", -1);
    enum { Maximized = 2 }; // windows/1's WindowState
    const auto call = [windows](const char *slot, quint64 id) {
        QMetaObject::invokeMethod(windows, slot, Q_ARG(quint64, id));
    };
    const quint64 active = windows->property("activeWindowId").toULongLong();
    if (!active)
        return;
    bool maximised = false;
    for (int i = 0; i < model->rowCount(); ++i)
        if (const QModelIndex at = model->index(i, 0); model->data(at, idRole).toULongLong() == active)
            maximised = model->data(at, stateRole).toInt() == Maximized;
    const NoExplorer::Move move = NoExplorer::moveFor(what, maximised, NoExplorer::workAreaOf(active));
    if (move.what == QLatin1String("place"))
        QMetaObject::invokeMethod(windows, "place", Q_ARG(quint64, active), Q_ARG(int, move.rect.x()), Q_ARG(int, move.rect.y()),
                                  Q_ARG(int, move.rect.width()), Q_ARG(int, move.rect.height()));
    else if (!move.what.isEmpty())
        call(move.what.toLatin1().constData(), active);
}

// Every window down; again: they come back, the one that was on top last.
void Host::showDesktop()
{
    QObject *proxy = nullptr;
    QObject *windows = windowsReplica(&proxy);
    auto *model = windows ? windows->property("windows").value<QAbstractItemModel *>() : nullptr;
    if (!model)
        return;
    if (QObject *gate = proxy->property("gate").value<QObject *>())
        QMetaObject::invokeMethod(gate, "allow");
    const auto call = [windows](const char *slot, quint64 id) {
        QMetaObject::invokeMethod(windows, slot, Q_ARG(quint64, id));
    };
    const QHash<int, QByteArray> roles = model->roleNames();
    const int idRole = roles.key("windowId", -1), stateRole = roles.key("state", -1);
    QList<quint64> open; // topmost first
    for (int i = 0; i < model->rowCount(); ++i) {
        const QModelIndex at = model->index(i, 0);
        if (const quint64 id = model->data(at, idRole).toULongLong();
            id && !NoExplorer::minimised(id, model->data(at, stateRole).toInt() == 1)) // Minimized
            open.append(id);
    }
    // Pressed again while the slower ones are still on their way down.
    const bool onTheirWay = m_putDownAt.isValid() && !m_putDownAt.hasExpired(kPutDownMs)
                            && std::all_of(open.cbegin(), open.cend(), [this](quint64 id) { return m_putDown.contains(id); });
    if (!open.isEmpty() && !onTheirWay) {
        // Down again before all were back: those not up yet belong to them.
        for (quint64 id : std::as_const(m_comingBack))
            if (!open.contains(id))
                open.append(id);
        m_comingBack.clear();
        m_topTimer.stop();
        for (quint64 id : std::as_const(open))
            call("minimize", id);
        m_putDown = open;
        m_putDownAt.start();
        return;
    }
    if (m_putDown.isEmpty())
        return;
    m_comingBack = std::exchange(m_putDown, {});
    m_putDownAt.invalidate();
    for (qsizetype i = m_comingBack.size() - 1; i > 0; --i)
        call("restore", m_comingBack.at(i));
    // Each app brings its window back in its own time, and the last one ends
    // up in front: the topmost waits for the others.
    m_comingAt.start();
    m_topTimer.start();
    bringTopBack();
}

void Host::bringTopBack()
{
    const bool waiting = std::any_of(m_comingBack.cbegin() + (m_comingBack.isEmpty() ? 0 : 1), m_comingBack.cend(),
                                     [](quint64 id) { return NoExplorer::minimised(id, false); });
    if (waiting && !m_comingAt.hasExpired(kComeBackMs))
        return;
    m_topTimer.stop();
    const QList<quint64> back = std::exchange(m_comingBack, {});
    if (QObject *windows = back.isEmpty() ? nullptr : windowsReplica()) {
        QMetaObject::invokeMethod(windows, "restore", Q_ARG(quint64, back.first()));
        QMetaObject::invokeMethod(windows, "activate", Q_ARG(quint64, back.first()));
    }
}

void Host::offerExplorer(const QString &target)
{
    // Explorer on a kiosk's screen would be the way out of it.
    if (m_kiosk && m_kiosk->active())
        return;
    const QVariantList actions{QVariantMap{{QStringLiteral("id"), QStringLiteral("start")}, {QStringLiteral("label"), tr("Start Explorer")}}};
    // Settings as a page or as the app the dock has.
    const bool settings = target.startsWith(QLatin1String("ms-settings:"), Qt::CaseInsensitive)
                          || target.startsWith(QLatin1String("windows.immersivecontrolpanel_"), Qt::CaseInsensitive);
    m_notices->offer(settings ? tr("Windows' Settings need Explorer") : tr("This app needs Explorer"),
                     tr("Windows starts apps from the Store and its own Settings only while Explorer runs, and it is not running."),
                     actions, [this, target](const QString &answer) {
                         if (answer != QLatin1String("start"))
                             return;
                         m_afterExplorer = target;
                         if (!m_noExplorer->startExplorer()) {
                             m_afterExplorer.clear();
                             m_notices->post(tr("Explorer did not start"), QString(), QStringLiteral("error"));
                         }
                     });
}

void Host::syncTaskbar()
{
    // Never hidden with nothing of ours on screen to replace it, nor after
    // the user asked for it back (`ushellnt restore-taskbar`).
    const bool replace = m_layout.replaceTaskbar && !m_options.safeMode && !m_taskbarGivenBack && !m_noBars;
    if (replace) {
        if (!Taskbar::hiddenByUs())
            qCInfo(lcHost) << "taskbar hidden (replace-taskbar mode)";
        Taskbar::hide();
        if (m_systemEvents && m_systemEvents->unseen())
            m_taskbarPaused = true; // started when the user is back
        else
            m_taskbarWatch.start();
        return;
    }
    m_taskbarWatch.stop();
    m_taskbarPaused = false;
    // Kiosk mode hides it on its own and gives it back when it ends.
    if (m_kiosk && m_kiosk->active())
        return;
    // Not replaced (any more): a taskbar still hidden - by this run before
    // the edit, or by one killed with no chance to give it back (the guard
    // too) - comes back now.
    if (Taskbar::hiddenByUs()) {
        qCInfo(lcHost) << "taskbar given back (the layout does not replace it)";
        Taskbar::restore();
    }
}

void Host::disableByPolicy(PluginRegistry &registry) const
{
    // One reason for both: the plugin index shows them as the
    // administrator's (PluginIndex: no switch, "turned off by the
    // administrator").
    const QString reason = QString::fromLatin1(PluginIndex::kTurnedOffByPolicy);
    registry.disable(m_policy.disabledPlugins, reason);
    QStringList ids;
    for (const Manifest &m : registry.plugins())
        ids << m.id;
    const QStringList outside = m_policy.notAllowed(ids);
    if (!outside.isEmpty()) {
        qCInfo(lcHost).noquote() << "not on the administrator's list of allowed plugins:" << outside.join(QStringLiteral(", "));
        registry.disable(outside, reason);
    }
}

QString Host::reapplyPolicy()
{
    const Policy::Rules next = Policy::read();
    if (next == m_policy)
        return {};
    const Policy::Rules before = m_policy;
    m_policy = next;
    Policy::setCurrent(next);
    QStringList said;
    // The fixed values and the lock: the editor lays them over the user's
    // layout, and everything that follows the layout follows them.
    if (m_editor && m_editor->forced() != next.forced()) {
        m_editor->setForced(next.forced());
        if (LayoutIO::locked())
            Shell::resetEditMode(); // locked now: out of edit mode (notifyPolicy says so)
        said << QStringLiteral("fixed values applied");
    }
    // Plugins turned off or no longer allowed (or allowed again): the
    // registry anew, and what is built from it.
    if (before.disabledPlugins != next.disabledPlugins || before.allowedPlugins != next.allowedPlugins) {
        const QString plugins = rescanPlugins();
        said << QStringLiteral("plugins looked at again") + (plugins.isEmpty() ? QString() : QStringLiteral(": ") + plugins);
    }
    if (before.defaultLayout != next.defaultLayout || before.forceLayout != next.forceLayout)
        said << QStringLiteral("the layout file applies at the next start");
    Shell::notifyPolicy(); // the panels and the welcome show what is fixed now
    const QString out = (QStringList{QStringLiteral("the administrator's policy changed")} + said).join(QStringLiteral("; "));
    qCInfo(lcHost).noquote() << out << "-" << Policy::describe(next).join(QStringLiteral("; "));
    return out;
}

bool Host::rescanRegistry(QString *summary, PluginDelta *delta)
{
    PluginRegistry next;
    next.setUserRoot(m_options.userPluginRoot);
    next.discover(pluginRoots(), m_options.safeMode);
    disableByPolicy(next);
    const QStringList turnedOff = m_editor ? PluginIndex::userTurnedOff(m_editor->json()) : QStringList();
    next.disable(turnedOff, QString::fromLatin1(PluginIndex::kTurnedOffByUser));
    m_turnedOff = turnedOff;

    auto loaded = [](const PluginRegistry &r) {
        QHash<QString, QString> map; // id -> version and folder
        for (const Manifest &m : r.plugins())
            map.insert(m.id, m.version + QLatin1Char('\n') + m.folder);
        return map;
    };
    const QHash<QString, QString> before = loaded(m_registry), after = loaded(next);
    QStringList added, gone, changed;
    for (auto it = after.begin(); it != after.end(); ++it) {
        if (!before.contains(it.key()))
            added << it.key();
        else if (before.value(it.key()) != it.value())
            changed << it.key();
    }
    for (auto it = before.begin(); it != before.end(); ++it)
        if (!after.contains(it.key()))
            gone << it.key();
    added.sort();
    gone.sort();
    changed.sort();
    QStringList parts{QStringLiteral("%1 plugin(s)").arg(next.plugins().size())};
    if (!added.isEmpty())
        parts << QStringLiteral("new: %1").arg(added.join(QStringLiteral(", ")));
    if (!changed.isEmpty())
        parts << QStringLiteral("changed: %1").arg(changed.join(QStringLiteral(", ")));
    if (!gone.isEmpty())
        parts << QStringLiteral("gone: %1").arg(gone.join(QStringLiteral(", ")));
    if (summary)
        *summary = parts.join(QStringLiteral("; "));
    if (delta)
        *delta = PluginDelta{added, gone, changed};
    const bool differs = !added.isEmpty() || !gone.isEmpty() || !changed.isEmpty();
    // The rejected ones (and why) may differ even when the loaded ones do
    // not: the index shows them, so the registry is taken either way.
    m_registry = next; // the same object: Shell, PluginIndex, Panels ... keep their pointer
    Caller::setRegistry(&m_registry); // its plugins' folders again
    if (m_netGate)
        m_netGate->refresh(m_registry);
    if (m_panels) {
        for (const QString &id : std::as_const(gone) + changed) {
            m_panels->forgetKept(id); // not kept hidden for a next open: it would run the old QML
            m_panels->close(id);      // its window runs what is gone
        }
    }
    // The services: a provider turned off, or one only plugins turned off
    // asked for, ends now and is not started again (no restart, no crash
    // counted); one needed again starts.
    if (m_services) {
        QStringList stopped, started;
        m_services->pluginsChanged(&stopped, &started);
        if (!stopped.isEmpty())
            qCInfo(lcHost).noquote() << "provider(s) stopped, no plugin that is on needs them:" << stopped.join(QStringLiteral(", "));
        if (!started.isEmpty())
            qCInfo(lcHost).noquote() << "provider(s) started again:" << started.join(QStringLiteral(", "));
    }
    for (const PluginRegistry::Rejected &r : m_registry.rejected())
        if (gone.contains(r.id))
            qCInfo(lcHost).noquote() << "plugin" << r.id << "out:" << r.reason;
    qCInfo(lcHost).noquote() << "plugins looked for again:" << parts.join(QStringLiteral("; "));
    emit PluginEvents::instance()->changed();
    Shell::bumpPlugins();
    return differs;
}

void Host::applyPluginSwitch(const PluginDelta &delta)
{
    if (delta.added.isEmpty() && delta.gone.isEmpty())
        return;
    qCInfo(lcHost).noquote() << "plugins switched without a restart - on:"
                             << (delta.added.isEmpty() ? QStringLiteral("-") : delta.added.join(QStringLiteral(", ")))
                             << "off:" << (delta.gone.isEmpty() ? QStringLiteral("-") : delta.gone.join(QStringLiteral(", ")));
    if (!m_engine)
        return;
    // One turned on again: what the engine compiled of it while it ran
    // last, if no one holds it any more (its tiles let go of it when it was
    // turned off), goes before its tiles load it - read from its files.
    if (!delta.added.isEmpty()) {
        m_engine->trimComponentCache();
        // Its translation (i18n/*.qm), before its widgets say anything.
        Translations::apply(m_editor ? m_editor->json().value(QStringLiteral("language")).toString() : QString(),
                            &m_registry);
    }
    // One turned off: its tiles emptied (Shell::bumpPlugins, in
    // rescanRegistry), its objects are deleted later - then trimmed.
    if (!delta.gone.isEmpty())
        m_trimTimer.start();
}

QStringList Host::pluginRoots() const
{
    QStringList roots;
    if (m_dev && m_dev->active())
        roots << m_dev->folder(); // a plugin folder itself (PluginRegistry::discover)
    return roots + m_options.pluginRoots;
}

QString Host::devCommand(const QString &arg, bool *ok)
{
    auto fail = [ok](const QString &why) {
        *ok = false;
        return why;
    };
    if (arg.isEmpty()) {
        if (!m_dev || !m_dev->active())
            return QStringLiteral("no plugin folder is being tried: ushellnt dev <folder>");
        return QStringLiteral("trying %1 from %2: %3")
            .arg(m_dev->pluginId(), QDir::toNativeSeparators(m_dev->folder()), m_dev->lastResult());
    }
    if (arg == QLatin1String("off")) {
        if (!m_dev || !m_dev->active())
            return QStringLiteral("no plugin folder was being tried");
        const QString id = m_dev->pluginId();
        m_dev->stop();
        rescanPlugins(); // an installed copy of it, if there is one, comes back
        return QStringLiteral("stopped trying %1").arg(id);
    }
    if (!m_editor || !m_engine)
        return fail(QStringLiteral("not started"));
    if (m_options.safeMode)
        return fail(QStringLiteral("safe mode: only the plugins that come with µShellNT"));
    const QString refused = DevMode::refusal();
    if (!refused.isEmpty())
        return fail(refused);
    if (!m_dev) {
        m_dev = new DevWatch(this);
        connect(m_dev, &DevWatch::changed, this, &Host::devReload);
    }
    const QString error = m_dev->watch(arg);
    if (!error.isEmpty())
        return fail(error);
    devReload();
    return QStringLiteral("trying %1 from %2: %3 - saved changes load again in a moment; ushellnt dev off ends it")
        .arg(m_dev->pluginId(), QDir::toNativeSeparators(m_dev->folder()), m_dev->lastResult());
}

void Host::devReload()
{
    if (!m_dev || !m_dev->active() || !m_editor || !m_engine)
        return;
    // Its id may have changed with the save: to one in ushellnt.* (which the
    // registry would take for an official plugin's) or one the policy keeps out.
    const QString refused = m_dev->recheck();
    if (!refused.isEmpty()) {
        qCWarning(lcHost).noquote() << "dev: stopped trying" << m_dev->folder() << "-" << refused;
        m_dev->stop();
        rescanPlugins();
        return;
    }
    const QString id = m_dev->pluginId();
    QString summary;
    rescanRegistry(&summary);
    QString result = QStringLiteral("loaded");
    for (const PluginRegistry::Rejected &r : m_registry.rejected())
        if (QDir::cleanPath(r.folder) == m_dev->folder())
            result = QStringLiteral("not loaded: %1").arg(r.reason);
    m_dev->setLastResult(result);
    qCInfo(lcHost).noquote() << "dev:" << id << result;
    if (m_panels)
        m_panels->close(id); // an open panel of it runs the old QML
    const QString theme = m_options.theme.isEmpty() ? m_layout.theme : m_options.theme;
    if (theme == id) {
        applyTheme();
        applyColors();
    }
    // Its translations (i18n/*.qm) read anew too.
    Translations::apply(m_editor->json().value(QStringLiteral("language")).toString(), &m_registry);
    retranslate();
    reloadSurfaces(); // clears the engine's component cache: the saved QML is read anew
    Shell::bumpLayout();
}

// After Translations::apply: what is on screen says it in the new language.
void Host::retranslate()
{
    m_engine->retranslate(); // every qsTr() binding
    if (m_panels)
        m_panels->retitle();
    Shell::bumpLanguage(); // words read from the core
}

QString Host::rescanPlugins()
{
    if (!m_editor || !m_engine)
        return QStringLiteral("not started");
    QString summary;
    const QString theme = m_options.theme.isEmpty() ? m_layout.theme : m_options.theme;
    const Manifest *was = m_registry.find(theme);
    const QString themeBefore = was ? was->version + was->folder : QString();
    PluginDelta delta;
    if (!rescanRegistry(&summary, &delta))
        return summary; // nothing to build again
    const Manifest *is = m_registry.find(theme);
    if ((is ? is->version + is->folder : QString()) != themeBefore) {
        applyTheme(); // the theme in use came, went or changed
        applyColors();
    }
    // A plugin added or removed brings or takes its own translation.
    Translations::apply(m_editor->json().value(QStringLiteral("language")).toString(), &m_registry);
    // Only plugins that came or went (installed, removed, put back, turned
    // off or on by the administrator's policy): in place, as a switch in
    // the plugin index. One that changed: the bars built again.
    if (!delta.changed.isEmpty()) {
        reloadSurfaces();
    } else {
        applyPluginSwitch(delta);
        // A widget whose plugin went: an error tile in its place; one that
        // came: its tile (the same list entry while it was turned off).
        for (Surface *s : surfaces())
            for (const SurfaceConfig &config : std::as_const(m_layout.surfaces))
                if (config.index == s->layoutIndex())
                    s->setWidgets(config, m_registry);
    }
    Shell::bumpLayout();
    return summary;
}

void Host::reloadSurfaces()
{
    for (const QPointer<Surface> &s : std::as_const(m_surfaces))
        delete s.data();
    m_surfaces.clear();
    // Panels kept between uses (the palette) run the old QML: dropped, so
    // the next open loads it anew.
    if (m_panels)
        m_panels->forgetKept();
    // Compiling ahead stops: the cache it fills is cleared here (what it
    // compiled stays in Qt's disk cache, the next open reads it from there).
    if (m_prewarm)
        m_prewarm->stop();
    m_engine->clearComponentCache();
    // What the old bars' scripts held (their arrays, closures, menus made
    // with createObject) goes now, not at the engine's next idle collection
    // - a `msg reload` a day must not leave a day's bars behind in the heap.
    m_engine->collectGarbage();
    buildSurfaces();
}

QList<Surface *> Host::surfaces() const
{
    QList<Surface *> list;
    for (const QPointer<Surface> &s : m_surfaces)
        if (s)
            list.append(s);
    return list;
}

void Host::applyTheme()
{
    QString id = m_options.theme;
    if (id.isEmpty())
        id = m_layout.theme;
    if (id.isEmpty())
        id = QString::fromLatin1(kDefaultTheme);

    QJsonObject tokens;
    const Manifest *theme = m_registry.find(id);
    if (!theme || theme->kind != QLatin1String("theme")) {
        qCWarning(lcHost).noquote() << "theme" << id << "not found - using the built-in tokens";
        id.clear();
    } else {
        QFile file(theme->tokensPath());
        if (file.open(QIODevice::ReadOnly))
            tokens = QJsonDocument::fromJson(file.readAll()).object();
        if (tokens.isEmpty())
            qCWarning(lcHost).noquote() << "theme" << id << "has no readable tokens";
    }
    // Light or dark as the system says - when it says: a platform with no
    // colour scheme of its own (Unknown: the offscreen one the tests run
    // on, a desktop without a portal) keeps what the theme has, instead of
    // forcing light on every theme change (tst_windowlook's dark case ran
    // light in VM run 26: the dark it set was undone here).
    if (const Qt::ColorScheme scheme = QGuiApplication::styleHints()->colorScheme();
        scheme != Qt::ColorScheme::Unknown && !m_forcingScheme)
        Theme::instance()->setDark(scheme == Qt::ColorScheme::Dark);
    Theme::instance()->load(id, tokens);
    qCInfo(lcHost).noquote() << "theme" << (id.isEmpty() ? QStringLiteral("(built-in)") : id)
                             << (Theme::instance()->dark() ? "dark" : "light");
}

const Manifest *Host::pluginOwning(const QString &url) const
{
    const QString file = Caller::pathKey(Caller::localPath(url));
    if (file.isEmpty())
        return nullptr;
    const Manifest *best = nullptr;
    qsizetype bestSize = -1;
    for (const Manifest &m : m_registry.plugins()) {
        if (m.folder.isEmpty())
            continue;
        const QString folder = Caller::pathKey(QDir(m.folder).absolutePath());
        if (Caller::inFolder(file, folder) && folder.size() > bestSize) {
            bestSize = folder.size(); // the innermost, should one sit in another
            best = &m;
        }
    }
    return best;
}

void Host::noteScriptError(const QQmlError &error)
{
    const Manifest *m = pluginOwning(error.url().toString());
    // The shell's own plugins are held to their tests, not stopped here.
    if (!m || m_errorStopped.contains(m->id) || Caller::official(m->id))
        return;
    const QString id = m->id;
    QString reason;
    // Thrown while its widget starts (WidgetSlot brackets the load with
    // Shell.loading()/loaded()): an "Error: ..." the plugin threw itself -
    // a failed binding (TypeError, ReferenceError) is common while data is
    // still on its way and does not count.
    if (Shell::starting() == id && error.description().startsWith(QLatin1String("Error:")))
        reason = tr("Stopped: it failed while starting");
    // Errors without end (a binding loop, a timer that throws): the log
    // would fill and the bar would crawl.
    if (reason.isEmpty()) {
        static const int limit = [] {
            const int n = qEnvironmentVariableIntValue("USHELLNT_ERROR_STORM");
            return n > 0 ? n : 200;
        }();
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        ErrorCount &c = m_scriptErrors[id];
        if (now - c.since > 10000) {
            c.since = now;
            c.count = 0;
        }
        if (++c.count <= limit)
            return;
        reason = tr("Stopped: too many errors");
    }
    m_errorStopped.insert(id);
    m_scriptErrors.remove(id);
    qCWarning(lcHost).noquote() << "plugin" << id << "-" << reason << "(" << error.toString() << ")";
    // Not from inside the engine's warning (the widget may still be in the
    // middle of being made): once it has unwound.
    QMetaObject::invokeMethod(
        this, [id, reason] { Shell::announceWidgetStopped(id, reason); }, Qt::QueuedConnection);
}

void Host::reapplyWidgets()
{
    m_errorStopped.clear();
    for (Surface *s : surfaces())
        for (const SurfaceConfig &config : std::as_const(m_layout.surfaces))
            if (config.index == s->layoutIndex())
                s->setWidgets(config, m_registry);
    Shell::bumpLayout();
}

void Host::buildSurfaces()
{
    for (QScreen *screen : QGuiApplication::screens())
        buildSurfacesOn(screen);
    checkBarsShown();
}

// "screens" (ScreenSpec): every screen, the main one, those no other
// surface names, or one monitor by its serial, model and place - which
// stay the same when monitors are plugged in again in another order.
bool Host::belongsOn(const SurfaceConfig &config, QScreen *screen) const
{
    const int at = int(QGuiApplication::screens().indexOf(screen));
    if (at < 0)
        return false;
    // A mirror shows the main screen (or another) already: the bars meant
    // for every screen, or for the others, are there once, not twice.
    if ((config.screens.kind == ScreenSpec::All || config.screens.kind == ScreenSpec::Others) && mirrored(screen))
        return false;
    const QList<ScreenInfo> infos = Surface::screenInfos();
    // Every surface waits for a monitor that is not there (a laptop away
    // from its desk): they show on the main screen meanwhile - never a
    // shell with nothing on screen.
    bool stranded = true;
    for (const SurfaceConfig &c : std::as_const(m_layout.surfaces))
        stranded = stranded && c.screens.kind != ScreenSpec::All && c.screens.kind != ScreenSpec::Primary
                   && c.screens.kind != ScreenSpec::Others && c.screens.match(infos).isEmpty();
    auto claims = [&](const SurfaceConfig &c) {
        QList<int> where = c.screens.match(infos);
        // Its monitor away: on the main screen for now, if it asks to be.
        if (where.isEmpty() && c.screens.kind != ScreenSpec::Others
            && (stranded || c.otherwise == QLatin1String("primary"))) {
            ScreenSpec primary;
            primary.kind = ScreenSpec::Primary;
            where = primary.match(infos);
        }
        return where.contains(at);
    };
    if (config.screens.kind == ScreenSpec::Others) {
        for (const SurfaceConfig &other : std::as_const(m_layout.surfaces))
            if (other.screens.kind != ScreenSpec::Others && other.screens.kind != ScreenSpec::All && claims(other))
                return false;
        return true;
    }
    return claims(config);
}

void Host::buildSurfacesOn(QScreen *screen)
{
    for (const SurfaceConfig &config : std::as_const(m_layout.surfaces))
        if (belongsOn(config, screen))
            buildSurface(config, screen);
}

// After monitors changed: surfaces no longer wanted where they are go, the
// missing ones are built; those already in place are left alone.
void Host::syncSurfaces()
{
    ++m_screenSyncs;
    m_screenSyncTimer.stop(); // synced now: a burst queued meanwhile is in this one
    m_screenBurst.invalidate();
    const QList<QScreen *> screens = QGuiApplication::screens();
    auto configAt = [this](int index) -> const SurfaceConfig * {
        for (const SurfaceConfig &c : std::as_const(m_layout.surfaces))
            if (c.index == index)
                return &c;
        return nullptr;
    };
    // Each bar by the screen it was built for (Surface::home), not the one
    // its window is on: Qt or Windows may have moved a bar off a screen
    // that left before saying it left. Matched by where it is now, such a
    // stray bar could be kept in place of that screen's own one - with the
    // other monitor's name and its widgets showing the other monitor's
    // windows. Also a second bar of one entry on one screen.
    QList<Surface *> gone;
    QList<QPair<int, QScreen *>> seen;
    for (Surface *s : surfaces()) {
        const SurfaceConfig *config = configAt(s->layoutIndex());
        QScreen *home = s->home();
        const QPair<int, QScreen *> place(s->layoutIndex(), home);
        if (!config || !home || s->retired() || !screens.contains(home) || !belongsOn(*config, home) || seen.contains(place))
            gone.append(s);
        else
            seen.append(place);
    }
    for (Surface *s : std::as_const(gone)) {
        qCInfo(lcHost).noquote() << "surface" << s->pluginId() << "leaves"
                                 << (s->home() ? s->home()->name() : QStringLiteral("a screen that left"));
        s->retire(); // its edge given back now, not when the event loop deletes it
        s->deleteLater();
        m_retiredSurfaces.removeIf([](const QPointer<Surface> &r) { return !r; }); // the deleted ones
        m_retiredSurfaces.append(s);
    }
    m_surfaces.removeIf([&gone](const QPointer<Surface> &s) { return !s || gone.contains(s.data()); });
    for (QScreen *screen : screens) {
        for (const SurfaceConfig &config : std::as_const(m_layout.surfaces)) {
            if (!belongsOn(config, screen))
                continue;
            bool there = false;
            for (Surface *s : surfaces())
                there = there || (s->layoutIndex() == config.index && s->home() == screen);
            if (!there)
                buildSurface(config, screen);
        }
    }
    placeModePill();
    checkBarsShown();
    m_onScreenTimer.start();
    // The windows that show themselves (the OSD, a notice, the trial line)
    // look again once the burst is synced: their screen may have left or
    // changed size.
    ScreenPlace::screensSettled();
    // Widgets kept to the main screen or to the others follow a new main
    // screen, and one more or one fewer screen (WidgetInstance::screens).
    bool split = false;
    for (const SurfaceConfig &config : std::as_const(m_layout.surfaces))
        for (const QList<WidgetInstance> &list : config.widgetSlots)
            for (const WidgetInstance &w : list)
                split = split || w.screens != QLatin1String("all");
    if (!split)
        return;
    for (Surface *s : surfaces())
        for (const SurfaceConfig &config : std::as_const(m_layout.surfaces))
            if (config.index == s->layoutIndex())
                s->setWidgets(config, m_registry);
    Shell::bumpLayout();
}

void Host::keepBarsOnScreen()
{
    const QList<QScreen *> screens = QGuiApplication::screens();
    QScreen *primary = QGuiApplication::primaryScreen();
    if (screens.isEmpty() || !primary)
        return; // no screen at all (a KVM switch): nothing to place on yet
    QList<QRect> rects;
    for (QScreen *screen : screens)
        rects << screen->geometry();
    for (Surface *s : surfaces()) {
        // Away on purpose: hidden by a mode, under a full-screen app, gone
        // with its screen, or an auto-hidden bar that keeps only its edge.
        if (!s->isVisible() || s->retired() || s->hiddenByMode() || s->fullscreenApp()
            || s->mode() == QLatin1String("autohide"))
            continue;
        if (ScreenRescue::onSomeScreen(s->geometry(), rects))
            continue;
        const QRect was = s->geometry();
        // Placed at its edge again first: its own screen may still be there.
        s->resync();
        if (ScreenRescue::onSomeScreen(s->geometry(), rects)) {
            qCWarning(lcHost).noquote() << "surface" << s->pluginId() << "was on no screen - placed at its edge again";
            continue;
        }
        const QRect to = ScreenRescue::placedOn(was, primary->geometry(), s->config().edge);
        qCWarning(lcHost).noquote() << "surface" << s->pluginId() << "was on no screen, even placed again - moved to the primary screen"
                                    << primary->name();
        s->setScreen(primary);
        s->setGeometry(to);
    }
}

void Host::buildSurface(const SurfaceConfig &config, QScreen *screen)
{
    const Manifest *plugin = m_registry.find(config.plugin);
    if (!plugin || plugin->kind != QLatin1String("surface")) {
        qCWarning(lcHost).noquote() << "surface plugin" << config.plugin << "is not available";
        return;
    }
    auto *surface = new Surface(m_engine, *plugin, config, m_registry, screen);
    if (m_docksHidden && !isMenuBar(surface))
        surface->setHidden(true); // a mode (Cinema) hides the docks
    // A close request (Alt+F4 on the bar, taskkill without /f, the end
    // of the session) ends the host the normal way, so every surface
    // removes its AppBar; the guard decides whether to start it again.
    // Not from a retired bar: its screen is leaving (a monitor unplugged,
    // the main display switched) and it only waits to be deleted - a close
    // it gets then is no request of the user's, and the shell must not end
    // because a screen went away.
    QPointer<Surface> closing(surface);
    connect(surface, &QQuickWindow::closing, this, [closing] {
        if (!closing || closing->retired()) {
            qCInfo(lcHost).noquote() << "a retired bar was closed - the shell goes on";
            return;
        }
        qCWarning(lcHost).noquote() << "bar" << closing->pluginId() << "was asked to close - ending the shell";
        QCoreApplication::quit();
    });
    m_surfaces.append(surface);
    if (m_frames)
        m_frames->watch(surface);
    if (config.mode == QLatin1String("autohide"))
        watchAttention();
    qCInfo(lcHost).noquote() << "surface" << plugin->id << "on" << screen->name() << config.edge;
}

void Host::watchAttention()
{
    if (!m_services)
        return;
    QObject *proxy = m_services->get(m_engine, QStringLiteral("windows"), 1);
    QObject *r = proxy ? proxy->property("replica").value<QObject *>() : nullptr;
    if (r && r == m_attentionSource)
        return; // listening already
    if (!r || r->metaObject()->indexOfSignal("attentionRequested(quint64)") < 0) {
        // No windows replica yet (or one without the signal): again in 1,
        // 2, 4 ... s, at most 8 times - not a timer that runs for ever.
        if (m_attentionRetrying || m_attentionTries >= 8)
            return;
        m_attentionRetrying = true;
        QTimer::singleShot(1000 << m_attentionTries++, this, [this] {
            m_attentionRetrying = false;
            watchAttention();
        });
        return;
    }
    m_attentionTries = 0;
    if (!m_attention) {
        m_attention = new AttentionRelay(this);
        connect(m_attention, &AttentionRelay::attention, this, [this] {
            for (Surface *s : surfaces())
                if (s->autoHide() && s->autoHide()->enabled() && s->showsApps())
                    s->autoHide()->peek();
        });
    }
    if (m_attentionSource)
        disconnect(m_attentionSource, nullptr, m_attention, nullptr);
    m_attentionSource = r;
    connect(r, SIGNAL(attentionRequested(quint64)), m_attention, SLOT(attentionRequested(quint64)));
    // The registry keeps one replica per interface for the host's life, and
    // a restarted provider reconnects to that same object - so this
    // connection outlives the restart. Each time it is valid again it is
    // looked at anyway, should the replica ever be a new one.
    if (auto *replica = qobject_cast<QRemoteObjectReplica *>(r))
        connect(replica, &QRemoteObjectReplica::stateChanged, m_attention,
                [this](QRemoteObjectReplica::State state, QRemoteObjectReplica::State) {
                    if (state == QRemoteObjectReplica::Valid)
                        QTimer::singleShot(0, this, &Host::watchAttention);
                });
}

void Host::resync(const QString &reasons)
{
    qCInfo(lcHost).noquote() << "resync:" << reasons;
    // Providers that stopped while the system went down come back now.
    if (m_services && (reasons.contains(QLatin1String("resumed")) || reasons == QLatin1String("asked")))
        m_services->wake();
    // Monitors may have come back in another order, or not at all.
    syncSurfaces();
    // Each bar at its edge again (an RDP session or a resolution change
    // left it elsewhere; Explorer may have put its own taskbar on top).
    for (Surface *s : surfaces())
        s->resync();
    m_onScreenTimer.start();
    // A setting (dark mode on a schedule, the wallpaper) may have changed
    // while asleep, with no message to say so.
    if (m_systemPrefs)
        m_systemPrefs->recheck();
}

// The system's wishes, with what a mode adds (Game: no animations).
void Host::pushPrefs()
{
    Theme::SystemPrefs p = m_rawPrefs;
    if (m_motionOff)
        p.reduceMotion = true;
    p.plainLook = m_plainLook;
    Theme::instance()->setSystemPrefs(p);
}

void Host::updatePlainLook()
{
    PlainLook::Inputs in;
    in.safeMode = m_options.safeMode;
    in.softwareSceneGraph = m_gpu.softwareSceneGraph || GraphicsRecovery::inSoftware()
                            || QQuickWindow::sceneGraphBackend() == QLatin1String("software");
    in.cpuDevice = m_gpu.cpuDevice;
    in.slowFrames = m_frames && m_frames->slow();
    in.effects = m_layout.effects;
    const QString next = PlainLook::withOverride(PlainLook::decide(in));
    if (next == m_plainLook)
        return;
    m_plainLook = next;
    qCInfo(lcHost).noquote() << (next.isEmpty() ? QStringLiteral("effects on")
                                                : QStringLiteral("the plain look (%1): solid glass, no blur, no motion").arg(next));
    if (m_prefsRead)
        pushPrefs();
}

void Host::setMotionOff(bool off)
{
    if (off == m_motionOff)
        return;
    m_motionOff = off;
    pushPrefs();
}

bool Host::isMenuBar(const Surface *surface) const
{
    const Manifest *m = m_registry.find(surface->pluginId());
    return m && m->json.value(QStringLiteral("surface")).toObject().value(QStringLiteral("type")).toString() == QLatin1String("menubar");
}

// Cinema: every bar but the menu bars goes, with its edge. When nothing is
// left on screen, a small pill in the corner says so and ends the mode.
void Host::setDocksHidden(bool hidden)
{
    if (hidden == m_docksHidden)
        return;
    m_docksHidden = hidden;
    bool anyShown = false;
    for (Surface *s : surfaces()) {
        if (isMenuBar(s)) {
            anyShown = true;
            continue;
        }
        s->setHidden(hidden);
        anyShown = anyShown || !hidden;
    }
    showModePill(hidden && !anyShown);
}

// The pill in the corner: which mode is on (the presentation's timer), and
// a way to end it.
void Host::showModePill(bool on)
{
    if (on && !m_modePill) {
        m_modePill = new QQuickView(m_engine, nullptr);
        m_modePill->setFlags(Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool | Qt::WindowDoesNotAcceptFocus);
        m_modePill->setTitle(QStringLiteral("µShellNT mode"));
        NoActivate::apply(m_modePill); // shown when a game or a presentation starts: it keeps the keyboard
        WindowLook::prepare(m_modePill, false);
        m_modePill->setResizeMode(QQuickView::SizeViewToRootObject);
        m_modePill->setSource(QUrl(QStringLiteral("qrc:/qt/qml/UShellNT/qml/ModePill.qml")));
        // The main screen's free area changing (a bar reserving an edge, the
        // resolution) while it shows; deleted with the pill.
        new ScreenPlace::Follower(m_modePill, [this] { placeModePill(); }, {}, m_modePill);
        placeModePill();
        m_modePill->show();
    } else if (!on && m_modePill) {
        delete m_modePill;
        m_modePill = nullptr;
    }
}

// The main screen's top-right corner, again whenever the screens changed: a
// presentation is when a projector is plugged in, the main screen switched
// or the resolution changed - the pill must not stay where that screen was.
void Host::placeModePill()
{
    if (!m_modePill)
        return;
    QScreen *screen = QGuiApplication::primaryScreen();
    if (!screen)
        return;
    ScreenPlace::moveTo(m_modePill, screen,
                        ScreenPlace::position(ScreenPlace::area(screen), m_modePill->size(), ScreenPlace::Spot::TopRight, 16));
}

// The screen is out of QGuiApplication::screens() already, its windows not
// moved yet: right after this Qt moves what is left on it to the main
// screen. Each bar built for it is retired first - hidden, its edge given
// back - so it never reserves the main screen's edge a second time while it
// waits to be deleted. By its own screen too: Windows may have moved the
// window off before Qt said the screen left.
void Host::removeSurfacesOn(QScreen *screen)
{
    auto leaving = [screen](const QPointer<Surface> &s) { return s && (s->home() == screen || s->screen() == screen); };
    for (const QPointer<Surface> &s : std::as_const(m_surfaces)) {
        if (leaving(s)) {
            s->retire();
            s->deleteLater();
            m_retiredSurfaces.removeIf([](const QPointer<Surface> &r) { return !r; });
            m_retiredSurfaces.append(s);
        }
    }
    m_surfaces.removeIf([&leaving](const QPointer<Surface> &s) { return !s || leaving(s); });
    checkBarsShown();
}

static QString g_lastLeave;

void Host::leave(bool restart)
{
    g_lastLeave = restart ? QStringLiteral("restart") : QStringLiteral("quit");
    qCInfo(lcHost).noquote() << (restart ? "restart asked for" : "quit asked for");
    if (qEnvironmentVariableIsSet("USHELLNT_QUIT_DRYRUN"))
        return;
    // A moment later: the answer to msg (or the click's menu closing)
    // still goes out first.
    QTimer::singleShot(100, qApp, [restart] {
        QCoreApplication::exit(restart ? ShellState::kExitRestart : ShellState::kExitQuit);
    });
}

void Host::leaveForSafeMode()
{
    g_lastLeave = QStringLiteral("safe-mode");
    qCInfo(lcHost) << "safe mode asked for";
    if (qEnvironmentVariableIsSet("USHELLNT_QUIT_DRYRUN"))
        return;
    QTimer::singleShot(100, qApp, [] { QCoreApplication::exit(ShellState::kExitSafeMode); });
}

QString Host::lastLeave()
{
    return g_lastLeave;
}

void Host::leaveForUpdate()
{
    g_lastLeave = QStringLiteral("update");
    // Now, not on the way out: a provider still running when the guard asks
    // the Store would keep the package's files busy.
    const int ended = m_services ? m_services->endAll() : 0;
    qCInfo(lcHost).noquote() << QStringLiteral("leaving for a Store update (%1 provider(s) ended)").arg(ended);
    if (qEnvironmentVariableIsSet("USHELLNT_QUIT_DRYRUN"))
        return;
    QTimer::singleShot(100, qApp, [] { QCoreApplication::exit(ShellState::kExitUpdate); });
}

void Host::setUpPackageUpdate()
{
    if constexpr (Edition::kGitHub) {
        return; // no update code in the GitHub edition (docs/store-compliance.md)
    } else {
        PackageUpdate::Hooks hooks;
        hooks.offer = [this](const QString &title, const QString &body, const QVariantList &actions,
                             const std::function<void(const QString &)> &onAnswer) {
            return m_notices && m_notices->offer(title, body, actions, onAnswer);
        };
        hooks.post = [this](const QString &title, const QString &body, const QString &kind) {
            if (m_notices)
                m_notices->post(title, body, kind);
        };
        hooks.leave = [this] { leaveForUpdate(); };
        hooks.mayRestartWhenLocked = [this] {
            return m_editor->json().value(QStringLiteral("updateWhenLocked")).toBool(true) && !(m_kiosk && m_kiosk->active());
        };
        hooks.whatsNewUrl = [] {
            const QString id = StoreLicence::instance()->storeId();
            return id.isEmpty() ? QString() : QStringLiteral("ms-windows-store://pdp/?ProductId=") + id;
        };
        hooks.open = [](const QString &url) { QDesktopServices::openUrl(QUrl(url)); };
        // Only where updates come from the Store: a build of one's own has
        // no "Updated to" to say.
        PackageUpdate::Source *source = PackageUpdate::windowsSource(this);
        if (!source && !ShellState::packaged())
            return;
        // A moment after the start: the Store id (for "What's new") is read
        // on a worker thread meanwhile.
        QTimer::singleShot(5000, this, [hooks] {
            PackageUpdate::noteStart(ShellState::dir(), QCoreApplication::applicationVersion(), hooks);
        });
        m_packageUpdate = new PackageUpdate(source, hooks, ShellState::dir(), this);
        if (m_systemEvents) {
            connect(m_systemEvents, &SystemEvents::happened, m_packageUpdate, [this](SystemEvents::Event e) {
                if (e == SystemEvents::Locked)
                    m_packageUpdate->setLocked(true);
                else if (e == SystemEvents::Unlocked)
                    m_packageUpdate->setLocked(false);
            });
        }
    }
}

QString Host::colorsPath(const QString &name)
{
    if (name.isEmpty())
        return QString();
    if ((name.endsWith(QLatin1String(".json"), Qt::CaseInsensitive) || name.endsWith(QLatin1String(".colors"), Qt::CaseInsensitive))
        && QFile::exists(name))
        return QFileInfo(name).absoluteFilePath();
    // Our own schemes, then KDE Plasma's (.colors) by their file name.
    const QDir user(QDir(ShellState::configDir()).absoluteFilePath(QStringLiteral("colors")));
    for (const char *ext : {".json", ".colors"}) {
        const QString file = user.absoluteFilePath(name + QLatin1String(ext));
        if (QFile::exists(file))
            return file;
    }
    const QString builtIn = QStringLiteral(":/qt/qml/UShellNT/Theme/colors/%1.json").arg(name);
    if (QFile::exists(builtIn))
        return builtIn;
    for (const QString &dir : KdeColors::searchDirs()) {
        const QString file = QDir(dir).absoluteFilePath(name + QLatin1String(".colors"));
        if (QFile::exists(file))
            return file;
    }
    return QString();
}

// The layout's "accent": the theme's own, the system's, the wallpaper's
// (read again only when the file or its time changes) or a colour; and its
// "glassColour": the hue the glass takes - none, the wallpaper's dominant
// colour or the accent's. Colours from outside (the system's, the
// wallpaper's) are fitted to the theme: their lightness moves to keep them
// readable, their hue stays.
void Host::applyAccent()
{
    // The layout's own fonts too: they change with it, as the accent does.
    Theme::instance()->setFonts(m_layout.fonts);
    const Theme::SystemPrefs &p = Theme::instance()->systemPrefs();
    if (m_layout.accent == QLatin1String("wallpaper") || m_layout.glassColour == QLatin1String("wallpaper")) {
        const QFileInfo file(p.wallpaper);
        const QString key = file.absoluteFilePath() + QLatin1Char('@') + file.lastModified().toString(Qt::ISODateWithMs);
        if (key != m_wallpaperKey) {
            m_wallpaperKey = key;
            const Accent::Palette palette =
                file.exists() ? Accent::paletteOf(wallpaperForColours(file.absoluteFilePath())) : Accent::Palette{};
            m_wallpaperAccent = palette.accent;
            m_wallpaperDominant = palette.dominant;
            qCInfo(lcHost).noquote() << "wallpaper" << (p.wallpaper.isEmpty() ? QStringLiteral("(none)") : p.wallpaper)
                                     << "accent" << (m_wallpaperAccent.isValid() ? m_wallpaperAccent.name() : QStringLiteral("(none: the theme's)"))
                                     << "colour" << (m_wallpaperDominant.isValid() ? m_wallpaperDominant.name() : QStringLiteral("(none)"));
        }
    }
    QColor accent;
    bool fitted = false;
    if (m_layout.accent == QLatin1String("system")) {
        accent = p.systemAccent;
        fitted = true;
    } else if (m_layout.accent == QLatin1String("wallpaper")) {
        accent = m_wallpaperAccent;
        fitted = true;
    } else if (m_layout.accent != QLatin1String("theme")) {
        accent = QColor::fromString(m_layout.accent);
    }
    Theme *theme = Theme::instance();
    if (m_layout.glassColour == QLatin1String("wallpaper"))
        theme->setGlassColour(m_wallpaperDominant);
    else if (m_layout.glassColour == QLatin1String("accent"))
        theme->setGlassColour(QColor(), true);
    else
        theme->setGlassColour(QColor());
    theme->setAccent(accent, fitted);
}

// The colour scheme over the theme: ours (JSON) or KDE Plasma's (.colors).
// A scheme file on disk is watched, so a change shows at once - edit it,
// see the shell.
void Host::applyColors()
{
    // The scheme's earlier watcher goes first, with its connection: called
    // again for every `msg colors`, theme change and layout edit, each call
    // used to add a watcher of its own - all of them for the life of the
    // shell, and an old one loaded its old file again whenever that changed.
    delete std::exchange(m_colorsWatch, nullptr);
    const QString name =m_options.colors.isEmpty() ? m_layout.colors : m_options.colors;
    if (name.isEmpty() || name == QLatin1String("theme")) {
        Theme::instance()->setScheme({});
        return;
    }
    const QString path = colorsPath(name);
    if (path.isEmpty()) {
        qCWarning(lcHost).noquote() << "colour scheme" << name << "not found - using the theme's colours";
        Theme::instance()->setScheme({});
        return;
    }
    auto load = [path] {
        QJsonDocument doc;
        if (path.endsWith(QLatin1String(".colors"), Qt::CaseInsensitive)) {
            QString error;
            const QJsonObject scheme = KdeColors::fromFile(path, &error);
            if (scheme.isEmpty()) {
                qCWarning(lcHost).noquote() << "colour scheme" << path << "-" << error;
                return;
            }
            doc = QJsonDocument(scheme);
        } else {
            QFile file(path);
            QJsonParseError parseError;
            doc = file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll(), &parseError) : QJsonDocument();
            if (!doc.isObject()) {
                // Mid-save, or a typo: keep what is shown and say why.
                qCWarning(lcHost).noquote() << "colour scheme" << path << "is not valid JSON:" << parseError.errorString();
                return;
            }
        }
        QStringList errors;
        bool dark = Theme::instance()->dark();
        Theme::schemeColors(doc.object(), &dark, &errors);
        for (const QString &e : std::as_const(errors))
            qCWarning(lcHost).noquote() << "colour scheme" << path << "-" << e;
        Theme::instance()->setScheme(doc.object());
        qCInfo(lcHost).noquote() << "colours" << doc.object().value(QStringLiteral("name")).toString() << "from" << path;
    };
    load();
    if (!path.startsWith(QLatin1Char(':'))) {
        m_colorsWatch = new QFileSystemWatcher({path}, this);
        connect(m_colorsWatch, &QFileSystemWatcher::fileChanged, this, [this, path, load] {
            // Editors save by replacing the file: watch the new one, after a moment.
            QTimer::singleShot(150, m_colorsWatch, [this, path, load] {
                if (!m_colorsWatch->files().contains(path) && QFile::exists(path))
                    m_colorsWatch->addPath(path);
                load();
            });
        });
    }
}

// Qt Quick Controls take light/dark and the accent from the application,
// not from Theme: hand them the theme's (a scheme may fix the mode, and a
// theme's light colours may be white text on blue: darkGround, else its
// fields are white with white text in them).
void Host::syncControls()
{
    Theme *t = Theme::instance();
    QStyleHints *hints = QGuiApplication::styleHints();
    const bool systemDark = !m_forcingScheme ? hints->colorScheme() == Qt::ColorScheme::Dark : m_systemDark;
    if (!m_forcingScheme)
        m_systemDark = systemDark;
    const bool force = t->darkGround() != m_systemDark;
    if (force != m_forcingScheme || force) {
        m_forcingScheme = force;
        hints->setColorScheme(force ? (t->darkGround() ? Qt::ColorScheme::Dark : Qt::ColorScheme::Light)
                                    : Qt::ColorScheme::Unknown);
    }
    // The controls' own colours from the theme as well, not from the
    // platform: the colour scheme above reaches the platform's palette only
    // where the platform has one to switch (offscreen has none, and an older
    // Windows style keeps a light one), and a white field or list in a dark
    // panel is what the user would see - tst_windowlook measured the kiosk
    // panel 18% white in the dark theme (VM run 23).
    const QVariantMap colors = t->colors();
    const auto token = [&colors](const char *name) {
        QColor c = QColor::fromString(colors.value(QLatin1String(name)).toString());
        if (c.isValid())
            c.setAlpha(255);
        return c;
    };
    // `over` laid on `under` at `share` (0..1), opaque.
    const auto mix = [](const QColor &under, const QColor &over, qreal share) {
        return QColor::fromRgbF(float(under.redF() + (over.redF() - under.redF()) * share),
                                float(under.greenF() + (over.greenF() - under.greenF()) * share),
                                float(under.blueF() + (over.blueF() - under.blueF()) * share));
    };
    const QColor accent = token("accent");
    const QColor background = token("background");
    const QColor card = token("card");
    const QColor text = token("text");
    const QColor secondary = token("textSecondary");
    QPalette palette = QGuiApplication::palette();
    if (accent.isValid()) {
        palette.setColor(QPalette::Accent, accent);
        palette.setColor(QPalette::Highlight, accent);
    }
    if (background.isValid() && card.isValid() && text.isValid()) {
        palette.setColor(QPalette::Window, background);
        palette.setColor(QPalette::Base, card);
        palette.setColor(QPalette::AlternateBase, mix(card, text, 0.04));
        palette.setColor(QPalette::Button, mix(card, text, 0.08));
        palette.setColor(QPalette::Light, mix(card, text, 0.04));
        palette.setColor(QPalette::Midlight, mix(card, text, 0.12));
        palette.setColor(QPalette::Mid, mix(card, text, 0.3));
        palette.setColor(QPalette::Dark, mix(card, text, 0.45));
        palette.setColor(QPalette::Shadow, mix(card, text, 0.6));
        palette.setColor(QPalette::ToolTipBase, card);
        for (const QPalette::ColorRole role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText,
                                               QPalette::ToolTipText, QPalette::BrightText})
            palette.setColor(role, text);
        // On the accent: whichever of the text and the card stands out more.
        if (accent.isValid()) {
            const auto apart = [&accent](const QColor &c) { return qAbs(c.lightnessF() - accent.lightnessF()); };
            palette.setColor(QPalette::HighlightedText, apart(text) >= apart(card) ? text : card);
        }
        if (secondary.isValid()) {
            palette.setColor(QPalette::PlaceholderText, secondary);
            for (const QPalette::ColorRole role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText})
                palette.setColor(QPalette::Disabled, role, secondary);
        }
    }
    if (palette != QGuiApplication::palette()) {
        QGuiApplication::setPalette(palette);
        // A style (FluentWinUI3) keeps a palette of its own, taken from the
        // application's when it is loaded and after that only when light and
        // dark change: windows made later had buttons in the accent of
        // before (the Store pictures, 2026-12-22). Told so, it takes it anew;
        // our own handler sees the same mode and does nothing.
        emit hints->colorSchemeChanged(hints->colorScheme());
    }
}
