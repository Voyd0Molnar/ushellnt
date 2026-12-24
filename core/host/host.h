// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include "layout.h"
#include "plainlook.h"
#include "policy.h"
#include "pluginregistry.h"
#include "theme.h"

#include <QHash>
#include <QList>
#include <QSet>
#include <QColor>
#include <QElapsedTimer>
#include <QObject>
#include <QTimer>
#include <QPointer>

#include <functional>
#include <memory>

class QQmlEngine;
class QScreen;
class ServiceRegistry;
class Panels;
class Surface;
class NoExplorer;
class Wallpaper;

// The host's start-up sequence (ARCHITECTURE.md, lifecycle): discover and
// validate plugins, apply the theme, then build every surface of the layout
// on every screen it belongs on, and follow screens coming and going.
class Host : public QObject
{
    Q_OBJECT

public:
    struct Options
    {
        QStringList pluginRoots;
        // The user's plugin folder (also one of pluginRoots): ushellnt.* ids
        // are not taken from it, and the plugin index installs into it.
        // Empty: nothing can be installed (tests that do not need it).
        QString userPluginRoot;
        QString layoutPath;  // empty: the user's layout, else the built-in default
        QString theme;       // overrides the layout's theme
        QString colors;      // overrides the layout's colour scheme
        bool safeMode = false;  // started by the guard after repeated crashes
        QString blamedPlugin;   // ... naming this plugin
        int crashAfterMs = 0;   // tests: crash on purpose (not in safe mode)
        // Compile the official plugins' QML ahead, after the first frame
        // (core/host/qmlprewarm.h). Off unless asked: main() asks when the
        // build has it (QmlPrewarm::wantedByDefault); tests ask for it alone.
        bool prewarmQml = false;
        int prewarmDelayMs = 3000;
        // The providers the bars ask for while they are made start once the
        // first frame is out, this far apart (ServiceRegistry::holdStarts);
        // true: each the moment it is asked for, as before.
        bool startProvidersAtOnce = false;
        int providerStartGapMs = 100;
    };

    explicit Host(const Options &options, QObject *parent = nullptr);
    ~Host() override;

    bool start(QString *error);
    const PluginRegistry &registry() const { return m_registry; }
    ServiceRegistry *services() const { return m_services; }
    QList<Surface *> surfaces() const;
    // No bar left on screen (every surface plugin gone or stopped, a
    // layout edit, monitors in flux): after kNoBarsMs Explorer's taskbar is
    // given back for as long as that lasts, never a desktop with nothing to
    // start an app from; the first bar back hides it again. Called whenever
    // the bars change; public for the tests.
    void checkBarsShown();
    static constexpr int kNoBarsMs = 3000;
    // From Explorer's return to starting what waited for it.
    static constexpr int kAfterExplorerMs = 2500;
    static constexpr int kPutDownMs = 1000;  // windows on their way down (showDesktop())
    static constexpr int kComeBackMs = 1000; // the topmost waits this long for the others
    // `ushellnt restore-taskbar` / `msg taskbar give-back`: Explorer's
    // taskbar back until the shell restarts, whatever the layout says.
    bool taskbarGivenBack() const { return m_taskbarGivenBack; }
    bool noBarsShown() const { return m_noBars; }
    // The screens changing under the shell (docs/system-changes.md, "Monitors"):
    // a dock station, a lid closed, a KVM switch, sleep and Remote Desktop
    // send bursts of added, removed and main-screen changes - the bars are
    // laid out again once per burst, kScreenSettleMs after its last event
    // (at most kScreenBurstMaxMs after its first, should it never settle;
    // USHELLNT_SCREEN_SETTLE_MS in tests). A bar on a screen that left goes
    // at once (removeSurfacesOn). For kTopologyGraceMs after such a change no
    // bar on screen is not yet a reason to give Explorer's taskbar back:
    // the screens are still coming back. Public for the tests.
    void noteTopologyChange();
    void queueScreenSync();
    int screenSyncs() const { return m_screenSyncs; } // syncSurfaces runs so far
    static constexpr int kScreenSettleMs = 500;
    static constexpr int kScreenBurstMaxMs = 3000;
    static constexpr int kTopologyGraceMs = 10000;
    // A screen showing what another shows (mirrored, "Duplicate these
    // displays"): the same rectangle as the main screen, or as one before
    // it. Bars for every screen skip it - one set, not two stacked.
    static bool mirrored(QScreen *screen);
    // The default layout's bars are on the main screen only, and it offers
    // the other screens (the layout's "offerOtherScreens": true until
    // answered): on the welcome's Start page, and - if the welcome was
    // closed without an answer - one quiet notice once more than one screen
    // is seen (welcome.ini "otherScreensOffered": never a second one).
    // Checked kOtherScreensMs after the start, a screen added or a panel
    // closed; public for the tests. otherScreensOffers(): notices shown.
    void maybeOfferOtherScreens();
    int otherScreensOffers() const { return m_otherScreensOffers; }
    static constexpr int kOtherScreensMs = 3000;
    Panels *panels() const { return m_panels; }
    // The volume and brightness display; null in safe mode.
    class Osd *osd() const { return m_osd; }
    // The shell's own notifications and the background jobs.
    class Notices *notices() const { return m_notices; }
    // A system-wide shortcut's key (core/host/shortcuts.h) as registered
    // now ("" when it has none) and how that went: "listening", "taken"
    // (another program has it), "off" (offscreen, a hermetic test, not
    // Windows), "invalid", "paused", or "" for no key.
    QString globalKeyNow(const QString &id) const;
    QString globalKeyState(const QString &id) const;
    // What a press of that shortcut's key does, without the key (tests; the
    // key is never registered offscreen). False when it has no key now.
    bool pressGlobalKey(const QString &id);
    class Jobs *jobs() const { return m_jobs; }
    const class NetGate *netGate() const { return m_netGate; }
    // Sleep, lock, reconnects, display and clock changes (tests simulate them).
    class SystemEvents *systemEvents() const { return m_systemEvents; }
    // The official plugins' QML compiled ahead (Options::prewarmQml); null
    // when off, in safe mode, or before the first frame.
    class QmlPrewarm *prewarm() const { return m_prewarm; }
    // The bars' first frame is out: a bar drew (its frame was swapped), or
    // kFirstFrameWaitMs passed with none drawn (every bar hidden by a mode or
    // a full-screen app). Work nobody sees in that frame waits for it
    // (afterFirstFrame): the OSD's QML.
    bool firstFrameOut() const { return m_firstFrameOut; }
    // Milliseconds from start()'s beginning to it; -1 until then. Logged too
    // ("first frame ... ms after the start began"), for docs/lightness.md.
    qint64 firstFrameMs() const { return m_firstFrameMs; }
    static constexpr int kFirstFrameWaitMs = 1000;
    // Back from sleep, unlocked, the displays lit: how long the watchdog
    // lets a slow shell be (Watchdog::graceFor).
    static constexpr int kWakeGraceMs = 30000;
    // The watchdog, for tests.
    class Watchdog *watchdog() const { return m_watchdog; }
    // Everything checked again as after waking up: the bars on the right
    // monitors, shown at their edges at their size, the system's settings
    // read again. `reasons` goes to the log.
    void resync(const QString &reasons);

    // Where colour scheme `name` comes from: a file path as given, else
    // <config>/colors/<name>.json, else the built-in one; empty if none.
    static QString colorsPath(const QString &name);

    // Ends the shell the one way there is - `ushellnt msg quit|restart`,
    // the Start button's menu, the Control Center: a moment later the
    // event loop ends with ShellState::kExitQuit (the guard gives the
    // taskbar back and ends too) or kExitRestart (the guard starts the
    // shell again, no crash counted). On the way out the usual teardown
    // runs (aboutToQuit and the destructors): Explorer's taskbar comes
    // back, the bars give their space back, the keyboard hook goes.
    // With USHELLNT_QUIT_DRYRUN set it only
    // remembers the request (tests): lastLeave() is "quit" or "restart".
    static void leave(bool restart);
    static QString lastLeave();
    // The same for a staged Store update (core/host/packageupdate.h): the
    // providers are ended at once (no process of the package may stay, or
    // the Store cannot install), then the event loop ends with
    // ShellState::kExitUpdate and the guard asks the Store to install.
    // lastLeave() is "update"; USHELLNT_QUIT_DRYRUN keeps the shell running
    // (the providers are ended all the same, for the test to see).
    void leaveForUpdate();
    // The same into safe mode (`msg safe-mode`, the guard's way-out key,
    // the "safe mode" Start menu entry while the shell runs): the event
    // loop ends with ShellState::kExitSafeMode, the guard starts the shell
    // again in safe mode, no crash counted. lastLeave() is "safe-mode".
    static void leaveForSafeMode();
    // The Store update's watcher (the Store edition; null in the GitHub one).
    class PackageUpdate *packageUpdate() const { return m_packageUpdate; }

    // Store updates (the Store edition): the staged update's offer, the
    // restart when locked, "Updated to" once after a start.
    void setUpPackageUpdate();

    // One `ushellnt msg` command (see Control); its output, *ok on success.
    QString command(const QStringList &args, bool *ok);

    // Looks for plugins again - one installed, removed, turned off or on:
    // the registry anew from the plugin folders, and the bars, widgets,
    // panels, Control Center cards and the theme from it. Providers that
    // run keep running until the next start. What changed, for people.
    QString rescanPlugins();
    void retranslate();

    // The administrator's policy read again (Policy::Watcher: gpupdate,
    // Intune; `msg policy refresh`) and applied without a restart: the
    // fixed values, the lock, the plugins turned off or not allowed. A
    // default or given layout file applies at the next start. What
    // changed, for people ("" when nothing did).
    QString reapplyPolicy();
    const Policy::Rules &policy() const { return m_policy; }

    // `msg dev <folder>|off` (devmode.h): an author's plugin folder loaded
    // for this session and loaded again after every save. The answer, for
    // people; *ok false when refused.
    QString devCommand(const QString &arg, bool *ok);

private:
    // The policy's DisablePlugins and AllowPlugins on a registry.
    void disableByPolicy(PluginRegistry &registry) const;
    void applyTheme();
    void applyColors();
    void applyAccent();
public:
    // What modes (Modes) switch: the docks hidden, the shell's animations off.
    bool docksHidden() const { return m_docksHidden; }
    void setDocksHidden(bool hidden);
    void showModePill(bool on);
    void placeModePill();
    bool motionOff() const { return m_motionOff; }
    void setMotionOff(bool off);
    // The plain look's reason ("" none; core/host/plainlook.h) and what
    // draws the bars (known after the first frame): the problem report
    // says both.
    QString plainLook() const { return m_plainLook; }
    PlainLook::Gpu gpu() const { return m_gpu; }
    bool safeMode() const { return m_options.safeMode; }
    QString blamedPlugin() const { return m_options.blamedPlugin; }
    // Every bar's window on some screen, else placed again; a bar no
    // placing brings back goes to the primary screen (ScreenRescue).
    void keepBarsOnScreen();
private:
    void pushPrefs();
    // The plain look decided again (safe mode, software, slow frames, the
    // layout's "effects"); pushed to the theme when it changed.
    void updatePlainLook();
    bool isMenuBar(const class Surface *surface) const;
    void syncControls();
    void buildSurfaces();
    // What a new read of the plugins changed: ids loaded now and not before,
    // loaded before and not now, loaded both times from another version or
    // folder.
    struct PluginDelta
    {
        QStringList added, gone, changed;
    };
    // The registry anew; true when what is loaded changed (ids, versions or
    // folders). `summary`: what came and went; `delta`: the ids. A provider
    // no loaded plugin needs any more stops, one needed again starts
    // (ServiceRegistry::pluginsChanged); the panels of plugins gone or
    // changed close and are not kept.
    bool rescanRegistry(QString *summary, PluginDelta *delta = nullptr);
    // Plugins turned off or on (the plugin index, its undo, a preset): in
    // place, without a restart and without building the bars again - the
    // tiles of a plugin turned off empty and those of one turned on load it
    // (WidgetSlot, Shell.pluginsRevision), the palette drops or adds a
    // command plugin's entries, and the engine drops the compiled QML no
    // one uses any more (m_trimTimer), so a plugin turned on again is read
    // from its files.
    void applyPluginSwitch(const PluginDelta &delta);
    // The folders the registry is made from: the dev folder first (it wins
    // over an installed copy of its plugin), then the options' roots.
    QStringList pluginRoots() const;
    // The dev folder changed: its plugin read again and everything that
    // shows it built anew, even when its version did not change.
    void devReload();
public:
    // Throws the surfaces away and builds them again from files read anew
    // (the widget sandbox, when a widget's QML changed). Services stay.
    void reloadSurfaces();
    // Every bar's widget lists built again from the layout (a stopped
    // widget tried again).
    void reapplyWidgets();
    // The plugin whose folder holds `url` (a script's file), or nullptr.
    const Manifest *pluginOwning(const QString &url) const;
    // One of the engine's errors: a plugin that does not come with the
    // shell and throws without end (more than USHELLNT_ERROR_STORM, 200,
    // in 10 s) or throws while its widget starts has its widgets stopped
    // for the session.
    void noteScriptError(const class QQmlError &error);
private:
    void applyEdit();
    // What StateFile noted (files restored from their last good copy,
    // started afresh, or kept as written by a newer version): one notice.
    void postStateNotes();
    // The shell's system-wide keys (core/host/shortcuts.h) as the layout
    // has them now: each one whose keys changed registered again, at once
    // (no restart). Not in safe mode.
    void syncShortcuts();
    // Keys another program holds already (GlobalHotkey::reporter()): one
    // notice for all found in a moment, each key said once a session.
    void noteTakenKey(const QString &keys);
    // Every system-wide key in use but `except`'s: by its keys, whose it is.
    QHash<QString, QString> keysInUse(const QString &except) const;
    // `microphone [toggle|mute|unmute]`: the microphone muted for every app
    // (audio/1.2), said by the on-screen display (microphoneMute's key).
    QString microphone(const QStringList &args, bool *ok);
    // Explorer's taskbar hidden while the layout replaces it, given back
    // when it no longer does (an edit, a reload, safe mode) - also a taskbar
    // left hidden by a run that was killed.
    void syncTaskbar();
    // The desktop without Explorer (noexplorer.h): its keys, its room, the
    // offer to start it.
    void watchExplorer();
    void explorersKey(const QString &what);
    void offerExplorer(const QString &target);
    // The windows service as the provider has it, or null.
    QObject *windowsReplica(QObject **proxy = nullptr) const;
private slots:
    void followFullscreen();
private:
    void buildSurfacesOn(QScreen *screen);
    void buildSurface(const SurfaceConfig &config, QScreen *screen);
    void removeSurfacesOn(QScreen *screen);
    void syncSurfaces();
    bool belongsOn(const SurfaceConfig &config, QScreen *screen) const;
    // An auto-hide bar is there: an app asking for attention (windows/1)
    // makes the auto-hidden bars with the apps peek out. Connected once to
    // the windows replica, looked at again on each of its (re)connects, and
    // tried again a few times (backing off) while there is none yet.
    void watchAttention();
    // `work` once the first frame is out (firstFrameOut); later, at once.
    void afterFirstFrame(std::function<void()> work);
    void firstFrameDone(bool drawn);

    Options m_options;
    QElapsedTimer m_startClock; // from start()'s beginning
    bool m_firstFrameOut = false;
    qint64 m_firstFrameMs = -1;
    QList<std::function<void()>> m_afterFirstFrame;
    class AttentionRelay *m_attention = nullptr;
    QPointer<QObject> m_attentionSource; // the replica it listens to
    int m_attentionTries = 0;            // retries while there is none
    bool m_attentionRetrying = false;
    PluginRegistry m_registry;
    QStringList m_turnedOff; // the user's "disabledPlugins" the registry was made with
    Layout m_layout;
    ServiceRegistry *m_services = nullptr;
    QQmlEngine *m_engine = nullptr;
    Panels *m_panels = nullptr;
    class LayoutEditor *m_editor = nullptr;
    class NetGate *m_netGate = nullptr;
    class DevWatch *m_dev = nullptr; // `msg dev`; made on first use
    class Control *m_control = nullptr;
    class QFileSystemWatcher *m_colorsWatch = nullptr;
    class SystemPrefs *m_systemPrefs = nullptr;
    class SystemEvents *m_systemEvents = nullptr;
    class PackageUpdate *m_packageUpdate = nullptr;
    bool m_prefsRead = false;
    Theme::SystemPrefs m_rawPrefs;
    bool m_docksHidden = false;
    QTimer m_screenSyncTimer;  // one shot: syncSurfaces once a burst of screen changes settled
    QElapsedTimer m_screenBurst; // since the burst's first event
    QElapsedTimer m_topologyChanged; // since the screens last changed (invalid: never)
    int m_screenSyncs = 0;
    int m_screenSettleMs = kScreenSettleMs;
    bool m_motionOff = false;
    QString m_plainLook;
    PlainLook::Gpu m_gpu;
    PlainLook::FrameMonitor *m_frames = nullptr;
    QTimer m_onScreenTimer; // one shot: keepBarsOnScreen once the screens settled
    static constexpr int kOnScreenCheckMs = 1500;
    class Modes *m_modes = nullptr;
    class QQuickView *m_modePill = nullptr;
    class Osd *m_osd = nullptr;
    class QmlPrewarm *m_prewarm = nullptr;
    class Notices *m_notices = nullptr;
    class Sounds *m_sounds = nullptr;
    class Jobs *m_jobs = nullptr;
    class InstallJob *m_installJob = nullptr;
    class Trial *m_trial = nullptr;
    class Scratchpads *m_scratchpads = nullptr;
    NoExplorer *m_noExplorer = nullptr;
    Wallpaper *m_wallpaper = nullptr;
    // "Show the desktop" without Explorer: the windows put down and when,
    // and the ones on their way back; topmost first.
    void showDesktop();
    void bringTopBack();
    QList<quint64> m_putDown;
    QElapsedTimer m_putDownAt;
    QList<quint64> m_comingBack;
    QElapsedTimer m_comingAt;
    QTimer m_topTimer; // the topmost once the others are up
    QString m_afterExplorer;  // what was asked for and starts once Explorer is there
    class Kiosk *m_kiosk = nullptr;
    class Watchdog *m_watchdog = nullptr;
    struct ErrorCount
    {
        qint64 since = 0; // ms, the window's start
        int count = 0;
    };
    QHash<QString, ErrorCount> m_scriptErrors; // plugin id -> errors in the window
    QSet<QString> m_errorStopped;              // stopped this session for errors
    QString m_layoutRecovery; // said once the notices exist (start)
    QHash<QString, class GlobalHotkey *> m_globalKeys; // shortcut id -> its key now
    QHash<QString, QString> m_spareFor; // shortcut id -> its default, taken: its key now is the spare
    QStringList m_takenKeys;  // found taken, waiting for the notice
    QSet<QString> m_toldTaken; // said already this session
    QTimer m_takenTimer;
    // While the Keyboard shortcuts panel waits for a key to be pressed, the
    // system-wide keys are let go (`shortcuts pause`), so pressing one of
    // them reaches the panel instead of opening the palette; back with
    // `shortcuts resume`, or by themselves after kKeysPauseMs.
    bool m_keysPaused = false;
    QTimer m_keysPauseTimer;
    static constexpr int kKeysPauseMs = 30000;
    // The microphone's key pressed while the audio provider still starts:
    // since when it waits (ms since the epoch, 0 = not waiting).
    qint64 m_microphoneWaitSince = 0;
    static constexpr qint64 kMicrophoneWaitMs = 10000;
    Policy::Rules m_policy;
    Policy::Watcher *m_policyWatcher = nullptr;
    QString m_wallpaperKey;
    QString m_layoutPath;
    QTimer m_taskbarWatch; // keeps it hidden after Explorer restarts
    QTimer m_noBarsTimer; // one shot: no bar for kNoBarsMs (checkBarsShown)
    QTimer m_trimTimer;   // one shot: the engine's unused compiled QML dropped (applyPluginSwitch)
    QTimer m_otherScreensTimer; // one shot: maybeOfferOtherScreens after things settled
    int m_otherScreensOffers = 0;
    bool m_noBars = false;
    bool m_taskbarGivenBack = false;
    bool m_taskbarPaused = false; // ... stopped while nobody sees the screen
    // Sign-out and shutdown: gives everything back before Windows ends us
    // (core/common/sessionend.h); removes itself when destroyed.
    std::unique_ptr<class QAbstractNativeEventFilter> m_sessionEnd;
    QColor m_wallpaperAccent;
    QColor m_wallpaperDominant; // the wallpaper's own colour, for "glassColour": "wallpaper"
    bool m_forcingScheme = false; // we set the controls' light/dark ourselves
    bool m_systemDark = false;    // ... and this is what the system wanted
    QList<QPointer<Surface>> m_surfaces;
    // Retired (their screen left), deleteLater() pending: deleted in ~Host
    // if the event loop ended before it got to them.
    QList<QPointer<Surface>> m_retiredSurfaces;
};
