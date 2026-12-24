// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QDateTime>
#include <QJsonObject>
#include <QJsonValue>
#include <QObject>
#include <QUrl>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include <QQuickWindow>
#include <QQuickItem>

#include <functional>

class QScreen;

// QML singleton `Shell` of the UShellNT module: what the core tells plugins
// about itself. Grows with the base services (ARCHITECTURE.md).
class Shell : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    Q_PROPERTY(QString version READ version CONSTANT)
    Q_PROPERTY(QString apiVersion READ apiVersion CONSTANT)
    // The Qt the shell runs on (qVersion(), not the one it was built with),
    // and where that version's source is: the LGPL-3.0 notice in About.
    Q_PROPERTY(QString qtVersion READ qtVersion CONSTANT)
    Q_PROPERTY(QString qtSourceUrl READ qtSourceUrl CONSTANT)
    Q_PROPERTY(QString platform READ platform CONSTANT)
    // Running from the Store's MSIX package (ShellState::packaged()).
    Q_PROPERTY(bool packaged READ packaged CONSTANT)
    // Which build: "store" (the Microsoft Store's MSIX) or "github" (the
    // GitHub Releases zip, which also has what the Store would refuse) -
    // core/common/edition.h, docs/store-compliance.md. editionAllows(name)
    // says whether this build has one of the GitHub edition's features
    // ("explorer-taskband"); true for any other name.
    Q_PROPERTY(QString edition READ edition CONSTANT)
    // "Start µShellNT when you sign in" (Autostart: state, busy, way,
    // error; request(), disable(), refresh()) - the welcome's Start page.
    Q_PROPERTY(QObject *autostart READ autostart CONSTANT)
    // The app's licence as the Microsoft Store tells it (StoreLicence:
    // state, trialDays, expires, storeId, updates, canRate, canBuy; rate(),
    // buy(), refresh()) - the welcome's About page. Limits nothing.
    Q_PROPERTY(QObject *storeLicence READ storeLicence CONSTANT)
    // Safe mode: the guard restarted the shell after repeated crashes, with
    // official plugins only; blamedPlugin is the one that was loading.
    Q_PROPERTY(bool safeMode READ safeMode CONSTANT)
    Q_PROPERTY(QString blamedPlugin READ blamedPlugin CONSTANT)
    // Goes up whenever any widget changes the shared state (setState): a
    // binding that reads it with state() is evaluated again.
    Q_PROPERTY(int stateRevision READ stateRevision NOTIFY stateRevisionChanged)
    // No Explorer has the desktop (core/host/noexplorer.h):
    // `command(["explorer", "start"])` starts it.
    Q_PROPERTY(bool explorerMissing READ explorerMissing NOTIFY explorerMissingChanged)
    // Edit mode (ARCHITECTURE.md, "Layout"): every bar shows its widgets as
    // tiles to move, remove and add, with undo. Not in safe mode.
    Q_PROPERTY(bool editMode READ editMode WRITE setEditMode NOTIFY editChanged)
    Q_PROPERTY(bool canEdit READ canEdit NOTIFY editChanged) // also false while the layout is locked
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY editChanged)
    Q_PROPERTY(bool canRedo READ canRedo NOTIFY editChanged)
    // Goes up when the widgets of the bars changed (edit mode): a slot reads
    // widgetsFor() again.
    Q_PROPERTY(int layoutRevision READ layoutRevision NOTIFY layoutChanged)
    // Goes up when the shell's language changed, after qsTr() bindings were
    // made again: for a binding on words the core gives (Shell.presets(),
    // `msg keys tsv`), which hears of it no other way.
    Q_PROPERTY(int languageRevision READ languageRevision NOTIFY languageChanged)
    // Goes up when the plugins were read anew - one turned off or on in the
    // plugin index (or by its undo), installed, removed: pluginOff() may say
    // otherwise now (a widget's tile empties or loads it, the palette drops
    // or adds a command plugin's entries), without a restart.
    Q_PROPERTY(int pluginsRevision READ pluginsRevision NOTIFY pluginsChanged)

public:
    explicit Shell(QObject *parent = nullptr);

    QString version() const;
    QString apiVersion() const;
    QString qtVersion() const;
    QString qtSourceUrl() const;
    QString platform() const;
    bool packaged() const;
    QString edition() const;
    Q_INVOKABLE bool editionAllows(const QString &feature) const;
    // A provider's words in the user's language (core/host/providertext.h):
    // entry[field], or the code entry[field + "Id"] with its arguments.
    // `scope` is the provider's part of the codes ("security", "audio" ...).
    Q_INVOKABLE QString providerText(const QVariantMap &entry, const QString &field,
                                     const QString &scope = QString()) const;
    // A plain string from a frozen interface, recognised when it is one of
    // the provider's known English texts.
    Q_INVOKABLE QString providerTextOf(const QString &text, const QString &scope = QString()) const;
    // Seconds east of UTC in a calendar's time zone at a wall-clock time
    // ("2026-03-08T09:00:00"), or undefined when the zone is unknown - for
    // the calendar reader (core/host/timezones.h).
    Q_INVOKABLE QVariant zoneOffset(const QString &tzid, const QString &isoLocal) const;
    QObject *autostart() const;
    QObject *storeLicence() const;

    // What plugins asked for that only the user can give - Windows' privacy
    // switches a manifest names in permissions.system, required secret
    // settings, addresses the net gate turned away, plugins the
    // administrator's policy turned off - each { kind, detail, plugins,
    // names, title, state, settings, open, ok } (Permissions). The welcome's
    // "What is missing" lists them.
    Q_INVOKABLE QVariantList permissionNeeds() const;
    // Opens one of those Settings pages (an ms-settings: URI from
    // permissionNeeds(), or the startup apps) for the user to decide there;
    // the shell never changes them itself. Anything else is refused. Under
    // USHELLNT_PERMISSIONS_FAKE or USHELLNT_AUTOSTART_FAKE nothing opens:
    // lastSettingsPage() tells the tests what would have.
    Q_INVOKABLE bool openSettingsPage(const QString &uri) const;
    static QString lastSettingsPage();

    // The licence texts that ship with the shell (LICENSE, LICENSING.md,
    // LICENSES/*.txt): next to the program when installed, else in the
    // source tree the official plugins come from. [{ name, path }].
    Q_INVOKABLE QVariantList licences() const;
    // One of those texts; nothing for a path licences() does not list.
    Q_INVOKABLE QString licenceText(const QString &path) const;
    bool safeMode() const;
    bool explorerMissing() const;
    QString blamedPlugin() const;

    static void setSafeMode(bool safeMode, const QString &blamedPlugin);

    // Called by WidgetSlot right before it loads a widget: if that crashes
    // the host, the guard knows which plugin to name.
    Q_INVOKABLE void loading(const QString &pluginId) const;
    // ... and right after it loaded (or failed): an uncaught exception
    // thrown while it was starting ("Error: ..." from its own file) stops
    // that widget (core/host/host.cpp). Empty when none is starting.
    Q_INVOKABLE void loaded(const QString &pluginId) const;
    static QString starting();

    // Opens the system's Start menu (Windows).
    Q_INVOKABLE void openStartMenu() const;
    // A click on a bar's Start button: the system's Start menu, or the
    // shell's own search when the user chose that (Settings, "Start &
    // search"; the Windows key opens the system's either way).
    Q_INVOKABLE void startPressed() const;
    // Searches the web for `text` in the user's own browser, with the engine
    // they chose there (core/host/websearch.h). Only on their own Enter or
    // click. False: nothing was started.
    Q_INVOKABLE bool searchWeb(const QString &text) const;

    // Panels (plugins of kind "panel"): windows opened on demand. `from`
    // (optional): the item that opens it - an auto-hidden bar it sits on
    // stays out while the panel is open (Shell.togglePanel(id, root)).
    Q_INVOKABLE bool openPanel(const QString &pluginId, QObject *from = nullptr) const;
    Q_INVOKABLE void closePanel(const QString &pluginId) const;
    Q_INVOKABLE void togglePanel(const QString &pluginId, QObject *from = nullptr) const;
    Q_INVOKABLE bool isPanelOpen(const QString &pluginId) const;

    // Small state a widget keeps between runs (the tray's pins, the apps
    // whose titles are hidden), shared by every widget in the shell - one
    // per monitor sees the others' changes at once - and written at once.
    // `file` is a plain name ("tray"), kept as <state folder>/<file>.ini;
    // values come back as strings once read from disk. Bind with
    //   Shell.stateRevision >= 0 ? Shell.state("tray", "pinned", "") : ""
    // Tests point the folder elsewhere with USHELLNT_STATE_DIR.
    Q_INVOKABLE QVariant state(const QString &file, const QString &key, const QVariant &fallback = {}) const;
    Q_INVOKABLE void setState(const QString &file, const QString &key, const QVariant &value);
    int stateRevision() const;

    bool editMode() const;
    void setEditMode(bool on);
    bool canEdit() const;
    bool canUndo() const;
    bool canRedo() const;
    // Layout changes; widgets are named by their instance id, surfaces by
    // their place in the layout (surfaceIndex). Each is saved at once and
    // can be undone; the bars are built again after it.
    // `index` counts the widgets the bar shows; `window`, the bar dragged
    // on, says which are left out there (kept to other screens).
    Q_INVOKABLE bool moveWidget(const QString &id, int surface, const QString &slot, int index, QQuickWindow *window = nullptr);
    Q_INVOKABLE bool removeWidget(const QString &id);
    // A short card about the change just made to the layout, with a button
    // that undoes it (`text`: "Removed: Disks", `label`: "Undo"). The next
    // change, whoever makes it, takes the card away: it never undoes another.
    Q_INVOKABLE bool offerUndo(const QString &text, const QString &label);
    Q_INVOKABLE QString addWidget(const QString &plugin, int surface, const QString &slot, int index = -1);
    Q_INVOKABLE bool undo();
    Q_INVOKABLE bool redo();
    // The widgets one can add, by name: [{ id, name, description }].
    Q_INVOKABLE QVariantList widgetCatalog() const;
    // The layout's surfaces: [{ index, plugin, name, edge }].
    Q_INVOKABLE QVariantList surfaceList() const;
    // The place in the layout of the surface shown in `window`, or -1.
    Q_INVOKABLE int surfaceIndex(QQuickWindow *window) const;
    // Where the bar in `window` shows ("screens" in the layout): `kind` is
    // all, primary, others, monitor (one monitor, wherever it is plugged
    // in), one or index (older layouts); `monitor` names that monitor, `here`
    // the window's own, `pinnedHere` says the two are the same.
    Q_INVOKABLE QVariantMap surfaceScreens(QQuickWindow *window) const;
    // all, primary, others, here (keep it on this window's monitor, by
    // its serial, model and place) or screen:<n> (the n-th screen, from 1:
    // moved there, kept as that monitor); one undo step, on trial (Keep /
    // Back on the bar's new screen). False when the layout is locked or
    // nothing changed.
    Q_INVOKABLE bool setSurfaceScreens(QQuickWindow *window, const QString &where);
    // The same for the layout's surface `index` (`ushellnt msg bar`):
    // where is all, primary, others, screen:<n>, or "monitor" with `screen`.
    bool setBarScreens(int index, const QString &where, QScreen *screen = nullptr);
    // A plugin's settings page, built from the "settings" of its manifest:
    // [{ key, type, title, description, value, default, minimum, maximum,
    //   options: [{ value, title }] }] in the manifest's order, titles in the
    // UI language; "secret" settings are left out (they belong to the
    // secrets store). A number whose 0 means "as usual" may say "usual" (how
    // much that is) and "smallest" (the least it can be). For the bar in `window` or the widget `id`.
    Q_INVOKABLE QVariantList surfaceSettings(QQuickWindow *window) const;
    Q_INVOKABLE QVariantList widgetSettings(const QString &id) const;
    // One setting, checked against its manifest (type, an enum's options;
    // numbers kept within minimum and maximum), saved as one undo step;
    // null puts the default back. The bar changes in place, no rebuild.
    // False when the layout is locked, the key unknown or nothing changed.
    Q_INVOKABLE bool setSurfaceSetting(QQuickWindow *window, const QString &key, const QVariant &value);
    // "Tweaks" in a bar's card: the few settings people look for first
    // (height, icon size, labels, the wheel, magnify, the clock's seconds,
    // the Start button ...), from the bar and the widgets on it - those an
    // official manifest marks "tweak". Keys "bar/<key>" or
    // "widget/<id>/<key>"; setTweak() saves one where it lives, one undo
    // step, refused while the layout is locked (as the settings above).
    Q_INVOKABLE QVariantList tweakSettings(QQuickWindow *window) const;
    Q_INVOKABLE bool setTweak(QQuickWindow *window, const QString &key, const QVariant &value);
    // "surface/autoHide", the first tweak of every bar: its layout "mode"
    // becomes "autohide" (or "reserve" again). Through setTweak only.
    // "look/followTextScale", the next, in every bar's card: the layout's
    // "followTextScale" (fonts follow Windows' text size; off: the theme's
    // sizes, Theme.textScale 1), for the whole shell.
    // "look/blurBehind" (not a row of the card: the Glass page's switch):
    // the layout's "backdrop", true "system" (left out), false "drawn".
private:
    bool setSurfaceAutoHide(QQuickWindow *window, bool on);
public:
    Q_INVOKABLE bool setWidgetSetting(const QString &id, const QString &key, const QVariant &value);
    // Which screens of its bar a widget shows on: "all", "primary" or
    // "others" (WidgetInstance::screens); "" for no such widget. Setting it
    // is one undo step, refused while the layout cannot be edited.
    Q_INVOKABLE QString widgetScreens(const QString &id) const;
    Q_INVOKABLE bool setWidgetScreens(const QString &id, const QString &where);
    // Whether a widget with nothing to show stays on the bar, dimmed, with
    // what it waits for (the default for one the user adds), or takes no room.
    Q_INVOKABLE bool setWidgetShowEmpty(const QString &id, bool on);
    // The Glass slider (the bars' settings page): the layout's "glassTint",
    // 0 clear .. 1 fully tinted, for every bar. glassTintSetting():
    // { value, editable } - not editable when the layout is locked or the
    // administrator set it. previewGlassTint() shows a tint on the bars
    // while the slider is dragged, saving nothing (a negative tint puts the
    // saved one back); setGlassTint() saves it as one undo step when the
    // slider is let go. False when it cannot be saved or nothing changed -
    // the bars then show the saved tint again.
    Q_INVOKABLE QVariantMap glassTintSetting() const;
    Q_INVOKABLE void previewGlassTint(double tint);
    Q_INVOKABLE bool setGlassTint(double tint);
    // Fonts (the fonts panel): installed and bundled families (fixed-pitch
    // only with monoOnly); the user's choice for a role ("ui", "mono"; "" =
    // the theme's), kept in the layout and undoable; the families that come
    // with the shell (Inter, Symbols Nerd Font). Nothing is installed into
    // Windows.
    Q_INVOKABLE QStringList fontFamilies(bool monoOnly = false) const;
    Q_INVOKABLE bool setFont(const QString &role, const QString &family);
    Q_INVOKABLE QStringList bundledFonts() const;
    // The GitHub edition only (editionAllows("fonts-install")): the bundled
    // fonts installed into Windows for this user, and out again - "" when
    // done, else why (always refused in the Store's edition and in kiosk
    // mode). Fonts::installBundled().
    Q_INVOKABLE bool bundledFontsInstalled() const;
    Q_INVOKABLE QString installBundledFonts();
    Q_INVOKABLE QString uninstallBundledFonts();

    // The host hands over its plugins (for the catalogue and names).
    static void setRegistry(const class PluginRegistry *registry);
    // A new host starts out of edit mode.
    static void resetEditMode();
    // The host changed the bars' widgets in place.
    static void bumpLayout();
    static void bumpLanguage();
    int layoutRevision() const;
    int languageRevision() const;
    // The host read the plugins anew (Host::rescanRegistry).
    static void bumpPlugins();
    int pluginsRevision() const;
    // Whether plugin `id` is turned off now - by the user in the plugin
    // index, or by the administrator's policy - rather than loaded (or
    // missing, or broken: those are not "off"). Read again on
    // pluginsChanged. False without a host.
    Q_INVOKABLE bool pluginOff(const QString &id) const;

    // The widget instances the layout puts in slot `name` of the surface
    // shown in `window`. Used by WidgetSlot.
    Q_INVOKABLE QVariantList widgetsFor(QQuickWindow *window, const QString &name) const;

public:
    // Writes a problem report folder (BugReport) and opens it in the file
    // manager; returns its path, empty when it could not be written.
    Q_INVOKABLE QString reportProblem() const;

public:
    // The shell's commands from QML (the command palette): the same as
    // `ushellnt msg <args>`, answered with { ok, output }.
    Q_INVOKABLE QVariantMap command(const QStringList &args) const;
    using CommandHandler = std::function<QString(const QStringList &, bool *)>;
    static void setCommandHandler(CommandHandler handler);

public:
    // Modes (Modes, ROADMAP 0.5): "cinema", "game", "presentation", "dnd"
    // (do not disturb, the shell's own), or "" for none; what the active one
    // changed, for people.
    Q_PROPERTY(QString mode READ mode NOTIFY modeChanged)
    QString mode() const;
    Q_INVOKABLE bool setMode(const QString &mode);
    Q_INVOKABLE QStringList modeChanges() const;
    // When the mode (or its timer) started - the presentation's timer.
    Q_PROPERTY(QDateTime modeSince READ modeSince NOTIFY modeChanged)
    QDateTime modeSince() const;
    Q_INVOKABLE void restartModeTimer();
    // When the active mode ends by itself (setModeUntil); invalid: it does not.
    Q_PROPERTY(QDateTime modeUntil READ modeUntil NOTIFY modeChanged)
    QDateTime modeUntil() const;
    // Starts `mode` until a time ("for an hour", "until tomorrow"); the
    // active mode given again only gets the new end. False for an unknown
    // mode or a time not in the future. Internal.
    Q_INVOKABLE bool setModeUntil(const QString &mode, const QDateTime &until);
    // Game mode: a widget that polls (a timer, a download) waits or slows
    // down while this is true and catches up when it turns false.
    Q_PROPERTY(bool quiet READ quiet NOTIFY modeChanged)
    bool quiet() const;
    // What Windows does with its notifications now, read on each call:
    // { state, text, holds, canHold } (Modes::windowsFocus).
    Q_INVOKABLE QVariantMap windowsFocus() const;
    // Windows' own settings page: "focus" (do not disturb), "nightlight",
    // "dateandtime", "airplanemode", "batterysaver", "network", "wifi" or
    // "bluetooth".
    Q_INVOKABLE bool openSystemSettings(const QString &which) const;
    // A time zone, for clocks: an IANA id ("Asia/Tokyo"), a Windows name
    // ("Tokyo Standard Time") or "UTC+05:30", at the time `at`:
    //   { valid, id (IANA), city ("Tokyo"), offset (seconds east of UTC) }
    // valid false for one Qt does not know. Only reads.
    Q_INVOKABLE QVariantMap timeZone(const QString &zone, const QDateTime &at) const;

public:
    // Nobody can see the bars now: the session is locked or disconnected,
    // or the displays are dark. Endless animations and timers that only
    // keep something moving for the eye stop meanwhile (woke() follows
    // when the user is back).
    Q_PROPERTY(bool unseen READ unseen NOTIFY unseenChanged)
    bool unseen() const;
    // The host says so (SystemEvents::unseenChanged): every Shell tells.
    static void setUnseen(bool unseen);
    // On battery, or battery saver / energy saver on: polling for the eye
    // goes half as often and endless animations that only decorate stop
    // (docs/power.md). Plugins may honour it the same way.
    Q_PROPERTY(bool powerSaving READ powerSaving NOTIFY powerSavingChanged)
    bool powerSaving() const;
    // The host says so (SystemEvents::powerSavingChanged); tests too.
    static void setPowerSaving(bool saving);
    // The time jumped (back from sleep, unlocked, the clock set): every
    // Shell emits woke(), and clocks and timers read the time again.
    static void announceWake(const QString &reason);
    // A plugin's script was stopped (the watchdog: it ran too long): every
    // Shell emits widgetStopped(), and the plugin's tiles show an error tile.
    static void announceWidgetStopped(const QString &pluginId, const QString &reason);
    // "Try again" on the error tile of a stopped widget (internal): its
    // record goes (StoppedPlugins), every Shell emits widgetRetried(), and
    // the tiles load it again; `reapply` (set by the host) builds the
    // bars' widget lists anew for tiles made as error tiles at start.
    Q_INVOKABLE bool retryWidget(const QString &pluginId);
    static void setReapplyWidgets(const std::function<void()> &reapply);

public:
    // Presets made of parts (Presets) and safe apply (Trial).
    //   presets()            [{ id, name, description, parts, shortcutCount, builtIn }]
    //   applyPreset(id, parts) parts of a preset ([] = all it has), on trial
    //   presetNote()         what the last applyPreset left out ("" = nothing):
    //                        keys the shell refused, keys the policy sets
    //   presetSources()      [{ part, key, preset, presetName, changed }]
    //   resetSetting(key)    back to its preset's value
    //   ownShortcutCount()   how many keys the user changed (a saved
    //                        preset's shortcuts part)
    Q_PROPERTY(bool trialActive READ trialActive NOTIFY trialChanged)
    Q_PROPERTY(int trialSeconds READ trialSeconds NOTIFY trialChanged)
    Q_PROPERTY(QString trialText READ trialText NOTIFY trialChanged)
    Q_INVOKABLE QVariantList presets() const;
    // For the Settings window: the bars of the layout, one per layout entry
    // (on several screens, the main screen's), in layout order:
    //   { index, plugin, name, edge, screen, window } - `window` is what
    //   surfaceSettings(), tweakSettings() and the like take.
    Q_INVOKABLE QVariantList bars() const;
    // Every installed theme with its colours, for swatches:
    //   { id, name, current, light: {surface, text, accent, background},
    //     dark: {...} } - background is empty when the theme has none.
    Q_INVOKABLE QVariantList themeSwatches() const;
    // The look kept in the layout, one undo step each, refused while the
    // layout cannot change or the administrator's policy sets the key:
    //   "theme"   an installed theme's id
    //   "colors"  "theme" or a colour scheme's name
    //   "accent"  "theme", "system", "wallpaper" or a colour ("#rrggbb")
    //   "backdrop" "system" (Windows' blur) or "drawn"
    // lookValue() reads it ("" when the layout leaves it to the default).
    Q_INVOKABLE QString lookValue(const QString &key) const;
    Q_INVOKABLE bool setLook(const QString &key, const QString &value);
    Q_INVOKABLE bool applyPreset(const QString &id, const QStringList &parts);
    Q_INVOKABLE QString presetNote() const;
    Q_INVOKABLE int ownShortcutCount() const;
    Q_INVOKABLE QVariantList presetSources() const;
    Q_INVOKABLE bool resetSetting(const QString &key);
    Q_INVOKABLE void keepTrial();
    Q_INVOKABLE void revertTrial();
    bool trialActive() const;
    int trialSeconds() const;
    QString trialText() const;

public:
    // Lock layout, export and import (LayoutIO); the desktop saved as a
    // preset. The import answers "" when done, else why not; the export
    // { error: "" when done, leftOut: what must not leave this computer and
    // was left out (Redact) }.
    Q_PROPERTY(bool layoutLocked READ layoutLocked NOTIFY editChanged)
    bool layoutLocked() const;
    // The administrator's policy as the UI needs it (Policy): { any,
    // fixed: [the layout values it sets - "theme", "replaceTaskbar",
    // "shortcuts", "locked", …], pluginInstallOff, layoutGiven (one layout
    // for everyone, read only) }. A choice for a fixed value is disabled,
    // with "Set by your organisation" by it.
    Q_PROPERTY(QVariantMap policy READ policy NOTIFY editChanged)
    QVariantMap policy() const;
    Q_INVOKABLE bool fixedByPolicy(const QString &key) const;
    // The host read a changed policy: everything bound to policy (and to
    // canEdit, layoutLocked) reads it again.
    static void notifyPolicy();
    Q_INVOKABLE bool setLayoutLocked(bool locked);
    Q_INVOKABLE QVariantMap exportLayout(const QUrl &file) const;
    Q_INVOKABLE QString importLayout(const QUrl &file);
    // A YASB configuration's bars as ours, on trial (YasbImport):
    //   { error, widgets: [ { name, type, plugin, note, mapped } ], notes,
    //     mapped, unmapped }
    // and the folder YASB keeps it in, for the file dialog.
    Q_INVOKABLE QVariantMap importYasb(const QUrl &file);
    Q_INVOKABLE QUrl yasbFolder() const;
    Q_INVOKABLE QString savePreset(const QString &name, const QStringList &parts);

public:
    // What a preset's thumbnail draws: its bars (or the current ones when
    // it has none) - [{ edge, shape: dock|bar|islands|menubar, start, center,
    // end }] with the number of widgets per slot - and its look's colours
    // (or the current look's): surface, surfaceBorder, accent, text,
    // background, dark.
    Q_INVOKABLE QVariantMap presetPreview(const QString &id) const;

public:
    // Looks to share (PresetShare): one preset as one file with its picture.
    //   presetPicture()      a new picture of the bars on the main screen,
    //                        to show before it goes into the file (a file
    //                        URL), or "" when no bar is shown
    //   exportPreset(id, file, picture, author)
    //                        { error, leftOut: [what did not travel] };
    //                        picture: presetPicture()'s URL, or "" for none
    //   importPreset(file)   { error, id, name, leftOut, needs, missing:
    //                        [plugins it uses that are not installed] }; the
    //                        preset is saved among yours, not applied
    Q_INVOKABLE QString presetPicture() const;
    Q_INVOKABLE QVariantMap exportPreset(const QString &id, const QUrl &file, const QUrl &picture, const QString &author) const;
    Q_INVOKABLE QVariantMap importPreset(const QUrl &file);

public:
    // Kiosk mode (Kiosk): on or off; its allowed apps (the apps widget
    // shows only those); leaving it with the administrator's code - "" when
    // done, else why not; the code prompt put away.
    Q_PROPERTY(bool kiosk READ kiosk NOTIFY kioskChanged)
    Q_PROPERTY(QStringList kioskApps READ kioskApps NOTIFY kioskChanged)
    bool kiosk() const;
    QStringList kioskApps() const;
    Q_INVOKABLE QString leaveKiosk(const QString &code);
    Q_INVOKABLE void cancelKioskExit();
    // Kiosk set-up (the kiosk panel): turns it on with these apps and this
    // code, options { resetAt: "HH:mm", resetAfterIdle: seconds }
    // - "" when done, else why; what it cannot enforce on this PC.
    Q_INVOKABLE QString turnOnKiosk(const QStringList &apps, const QString &code, const QVariantMap &options);
    Q_INVOKABLE QStringList kioskLimits() const;

public:
    // Whether the plugin calling may do what `permission` allows
    // ("launch", "processes", "windows", "secrets"; "files" with a folder in
    // `detail`): its manifest asks for it (core/host/caller.h). To ask first
    // and say so, instead of finding out from a refusal.
    Q_INVOKABLE bool may(const QString &permission, const QString &detail = QString()) const;

public:
    // One of the shell's sounds by name ("audio-volume-change", "bell",
    // "complete" ... - core/host/sounds.h), played through Windows' sound
    // scheme; false when shell sounds are off, the name is not one of them,
    // or the scheme has no sound for it.
    Q_INVOKABLE bool playSound(const QString &name) const;

public:
    // The shell's own notifications (Notices): one shown - kind "info",
    // "done" or "failed" - false when there is nowhere to show it; the
    // last ones, newest first: [{ title, body, kind, when }].
    Q_INVOKABLE bool notify(const QString &title, const QString &body = QString(),
                            const QString &kind = QStringLiteral("info")) const;
    Q_INVOKABLE QVariantList notices() const;
    // The layout's "progressNextToExplorer" (off by default): apps' progress
    // and badges on our buttons while Explorer's taskbar shows too, passed
    // on to it as well (windows/1.5). Undoable; refused while the layout is
    // locked or in safe mode. The GitHub edition's alone ("explorer-taskband"):
    // always false in the Store's.
    Q_PROPERTY(bool progressNextToExplorer READ progressNextToExplorer NOTIFY editChanged)
    bool progressNextToExplorer() const;
    Q_INVOKABLE bool setProgressNextToExplorer(bool on);
    // Keyboard in the bars (BarFocus): Win+T into the apps, Win+B into the
    // tray, Tab between the widgets of a bar. takeKeys(item) lets `item`'s
    // bar take the keyboard for a while and focuses `item`; giveKeysBack()
    // ends it - Esc: true, the window that had the keyboard comes back.
    // keyboardBar is the bar window that has it, or null (a widget shows
    // its focus ring only then). Internal: takeKeys false for plugins.
    Q_PROPERTY(QQuickWindow *keyboardBar READ keyboardBar NOTIFY keyboardBarChanged)
    QQuickWindow *keyboardBar() const;
    Q_INVOKABLE bool takeKeys(QQuickItem *item);
    // The item takeKeys() focused while its bar still has the keyboard
    // (null otherwise): a keyboard left loose in the bar goes back to it.
    Q_INVOKABLE QQuickItem *keysItem() const;
    Q_INVOKABLE void giveKeysBack(bool restorePrevious = true);
    // A window of the shell's own QML that shows itself (the edit toolbar):
    // never takes the keyboard or the front (noactivate.h).
    Q_INVOKABLE void neverActivates(QWindow *window);
    // Where `item`'s middle is in physical screen pixels ({ x, y }): the
    // place tray/1 wants for an app's menu opened from the keyboard.
    Q_INVOKABLE QVariantMap physicalPoint(QQuickItem *item) const;
    // The layout's "replaceTaskbar" (Explorer's taskbar hidden while the
    // shell runs; not in safe mode): only then are Win+T and Win+B ours,
    // Explorer's taskbar keeps them otherwise.
    Q_PROPERTY(bool replacesTaskbar READ replacesTaskbar NOTIFY editChanged)
    bool replacesTaskbar() const;
    // The welcome's "Next to Windows' taskbar, or instead of it": sets the
    // layout's "replaceTaskbar" - only on the user's word, never by
    // default. Hiding Windows' taskbar is on trial (Keep / Back, and back
    // by itself when unanswered); showing it again is at once. "" when
    // done (or already so), else why not (not Windows, kiosk mode, the
    // layout locked, safe mode). Internal.
    Q_INVOKABLE QString setReplacesTaskbar(bool on);
    // The default layout's bars are on the main screen only; its
    // "offerOtherScreens": true asks once whether they go on every screen
    // (the welcome's Start page, Host::maybeOfferOtherScreens' notice).
    // otherScreensAsked: that question is open now - the layout still asks
    // and more than one screen is connected.
    Q_PROPERTY(bool otherScreensAsked READ otherScreensAsked NOTIFY otherScreensChanged)
    bool otherScreensAsked() const;
    static bool offersOtherScreens(const QJsonObject &layout, int screenCount);
    // The answer: every bar kept to the main screen goes on every screen
    // (on trial - Keep / Back, back by itself when unanswered), or stays;
    // either way the question is gone from the layout, one undo step.
    // "" when done, else why not (kiosk mode, the layout locked). Internal;
    // chooseOtherScreens is the same for the host's notice.
    Q_INVOKABLE QString answerOtherScreens(bool everyScreen);
    static void chooseOtherScreens(bool everyScreen);
    // "Quit µShellNT" / "Restart µShellNT" (the Start button's menu, the
    // Control Center): the same way out as `ushellnt msg quit|restart`
    // (Host::leave). Refused in kiosk mode; "" when it goes, else why not.
    // Internal: no plugin ends the shell.
    Q_INVOKABLE QString quitShell();
    Q_INVOKABLE QString restartShell();
    // "Show the desktop" (the bar's menu): Windows' own toggle - every
    // window down, or back up again. Not in kiosk mode; on the offscreen
    // platform (the tests) only desktopToggled says it was asked, so a
    // test run never minimises the windows of the machine it runs on.
    Q_INVOKABLE bool showDesktop();
    // The bar's own menu (EditControls) at `x`,`y` in `from`'s coordinates:
    // for a widget's empty space (the apps widget between its buttons) and
    // for Shift+F10 on a tile whose widget has no menu of its own. With
    // `keyboard` the keyboard goes back to `from` when it closes. False in
    // kiosk mode or on a window without one. Internal.
    Q_INVOKABLE bool openBarMenu(QQuickItem *from, qreal x, qreal y, bool keyboard = false);
    // What a question about the shell needs, on one line: the shell's, Qt's
    // and the system's versions and the language. English, as whoever helps
    // reads it; no names, paths or addresses.
    Q_INVOKABLE QString versions() const;
    // Keys as the user's keyboard has them ("Strg+Umschalt+Q" in German),
    // from the English names the shell keeps; to show only.
    Q_INVOKABLE QString keyNames(const QString &keys) const;
    // Background jobs (Jobs): { program, arguments } or { script }, with
    // { elevated } to ask first and { plugin } for the plugin it is for.
    // The plugin calling needs the "processes" permission, and so does
    // the one named. Runs on after the caller is gone and ends in a
    // notice. The job's id, 0 when it cannot start (kiosk mode, too many
    // running, no such permission). Stopping one needs "processes" too.
    // Or { timer: <seconds> }: a timer, no permission needed - it runs
    // nothing and ends in a notice; listed with { until }.
    Q_INVOKABLE int startJob(const QString &title, const QVariantMap &job) const;
    Q_INVOKABLE QVariantList jobs() const; // [{ id, title, since }]
    // The shell's own long work put together (ShellWork): { busy, count,
    // title, progress: { state, value } | null } - the background jobs,
    // an unpacking, a download. The apps widget draws it on its Start
    // button the way an app's progress is drawn on the app's button.
    Q_PROPERTY(QVariantMap work READ work NOTIFY workChanged)
    QVariantMap work() const;
    Q_INVOKABLE void stopJob(int id) const;
    // Command plugins (kind "command") for the palette:
    // [{ id, name, url, processes }], by name.
    Q_INVOKABLE QVariantList commandPlugins() const;
Q_SIGNALS:
    void kioskChanged();
    void fontsInstalledChanged();

private:
    void screensOnTrial(int index, const QString &pluginId, const QJsonValue &before, const QJsonValue &chosen,
                        const QString &where);

signals:
    void stateRevisionChanged();
    void keyboardBarChanged();
    void editChanged();
    void otherScreensChanged();
    void layoutChanged();
    void languageChanged();
    void pluginsChanged();
    void modeChanged();
    void workChanged();
    void trialChanged();
    // A new trial began (TrialBar says it once to a screen reader).
    void trialStarted();
    void unseenChanged();
    void powerSavingChanged();
    // The system came back or the clock was set (`reason`: "resumed",
    // "unlocked", "time changed" ...): anything that counts time reads it
    // again, anything that went stale while asleep may refresh.
    void woke(const QString &reason);
    void widgetStopped(const QString &plugin, const QString &reason);
    void widgetRetried(const QString &plugin);
    void desktopToggled();
    void explorerMissingChanged();
};
