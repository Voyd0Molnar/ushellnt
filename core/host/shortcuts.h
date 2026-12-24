// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QHash>
#include <QJsonObject>
#include <QKeyCombination>
#include <QList>
#include <QString>
#include <QStringList>

// Every key the shell takes or answers, in one table: the system-wide ones
// (RegisterHotKey on Windows: the command palette, the Control Center, the
// keys sheet, the microphone's mute, a problem report, kiosk mode's way
// out), the ones in a bar (Win+1 … Win+0,
// Win+T, Win+B, Tab, Esc, the workspace grid's Ctrl+Win+arrows), and the
// ones inside the shell's own panels and popovers. docs/shortcuts.md lists
// every id here (tools/check-sources.py checks it), `ushellnt msg keys`
// and the welcome's Keys page show them, the "Keyboard shortcuts" panel
// (ushellnt.panel.keys) changes the rebindable ones.
//
// Keys are written as people read them: "Ctrl+Alt+Shift+Space",
// "Win+T" - Win for the Windows key (Qt's "Meta"). The user's own keys
// live in the layout's "shortcuts" object, { "<id>": "<keys>" }, "" for
// none; the older top-level "paletteKey" and "controlCenterKey" are still
// read when "shortcuts" does not name the id.
//
// A key a user picks for a system-wide shortcut must:
//   - be one key with Ctrl+Alt (Shift may be added), or F13 … F24 - a key
//     with Ctrl alone or Alt alone is an app's own (Ctrl+C, Alt+F). One
//     exception: Alt+Space for the search ("palette"), its default. It
//     takes the place of the window's menu, which a right click on a title
//     bar opens too; when another program has it, the search listens for
//     its spare() instead;
//   - not be one Windows keeps (refusal "windows"): Alt+Tab, Ctrl+Shift+Esc,
//     Ctrl+Alt+Del, anything with the Windows key, the Magnifier's
//     Ctrl+Alt+Space / Ctrl+Alt+arrows / Ctrl+Alt+D, F, I, L, M, R …;
//   - not type a character with AltGr (which Windows sends as Ctrl+Alt) on
//     one of the keyboards of the shell's languages (refusal "altgr"):
//     Ctrl+Alt+Q is AltGr+Q, the "@" of German keyboards; Ctrl+Alt+E the
//     "€" of most; Ctrl+Alt+A the Polish "ą";
//   - not be another of the shell's keys (refusal "taken"), a scratchpad's
//     included.
namespace Shortcuts {

enum class Scope { Global, Bar, Panel, Popover };

struct Entry
{
    const char *id;
    const char *keys;  // the default, as people read it ("Win+1 … Win+0" for a range)
    Scope scope;
    const char *owner; // "shell", "kiosk" or the plugin's id
    bool rebindable;
    // Taken from Windows on purpose while the shell replaces the taskbar
    // (Win+1 … Win+0, Win+T, Win+B: what the Windows taskbar's own keys do),
    // by an experimental feature the user turned on, or for the search
    // (Alt+Space, see below).
    bool replacesWindows;
    const char *legacyKey; // an older top-level layout key for it, or nullptr
    const char *what;      // English, for `msg keys` in a terminal and docs/shortcuts.md; what() for people
};

// The whole table, in the order people read it.
const QList<Entry> &table();
const Entry *find(const QString &id);
QString scopeName(Scope scope);
// Keys as the user's keyboard has them, in the shell's language:
// "Ctrl+Shift+Space" is "Strg+Umschalt+Leertaste" in German. To show only:
// layouts, `msg` and normalise() keep the English names.
QString shown(const QString &keys);
// What the shortcut does, in the shell's language.
QString what(const Entry &entry);

// One key combination in the shell's spelling ("Ctrl+Alt+Shift+Q",
// modifiers always Ctrl, Alt, Shift, Win in that order), from any spelling
// Qt reads ("ctrl+alt+q", "Meta+T", "Win+T"). Empty when it is not exactly
// one key combination ("Win+1 … Win+0", "Ctrl+K, Ctrl+S", "Ctrl+").
QString normalise(const QString &keys);
// The same, parsed; an empty combination when normalise() would be empty.
QKeyCombination parse(const QString &keys);

// A key RegisterHotKey is asked for: Space, A … Z, 0 … 9, F1 … F24.
bool globalKeySupported(Qt::Key key);

// What Windows does with `keys` itself, in English ("the window list"),
// or empty. Anything with the Windows key is Windows'.
QString reservedBy(const QString &keys);
// What AltGr + that key types, and on which keyboard ("@ on German
// keyboards"), when `keys` is Ctrl+Alt(+Shift)+key; else empty.
QString altGrTypes(const QString &keys);

// The keys used instead of an entry's default when another program holds
// that one ("Ctrl+Alt+Shift+Space" for the search), or empty. Never instead
// of keys the user chose.
QString spare(const QString &id);

// The keys in effect for each rebindable entry, by id: the layout's
// "shortcuts", else the older top-level key, else the default ("" = none).
QString effective(const QJsonObject &layout, const QString &id);
QHash<QString, QString> effectiveAll(const QJsonObject &layout);

// Why `keys` cannot be the keys of `id`, or "" when it can ("" = none is
// always allowed). `others`: every other system-wide key now in use, by
// what it belongs to ("Control Center", "scratchpad terminal").
// Refusals: "fixed" (not one the user changes), "notAKey", "needsCtrlAlt",
// "unsupported", "windows", "altgr", "taken". `detail` gets the English
// detail (what Windows does with it, what AltGr types, whose key it is).
QString refuse(const QString &id, const QString &keys, const QHash<QString, QString> &others, QString *detail = nullptr);

// Pairs of entries whose defaults are the same key where both would hear
// it (both system-wide, or in the same window), "id1 id2" each. Empty in a
// good table (tst_shortcuts).
QStringList defaultConflicts();

} // namespace Shortcuts
