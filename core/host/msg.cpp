// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// ushellnt-msg: the console client of `ushellnt msg` (see control.h). On
// Windows it is also installed as ushellnt.com, next to ushellnt.exe: a
// command prompt runs the .com first, so `ushellnt msg edit` works there
// with output and an exit code, which the GUI ushellnt.exe cannot give.
//
//   ushellnt-msg ping | ushellnt msg panel ushellnt.panel.tasks
//
// `ushellnt new`, `ushellnt check` and `ushellnt dev` (plugin scaffolding,
// scaffold.h),
// `ushellnt install` and `ushellnt remove` (plugininstall.h) and
// `ushellnt restore-taskbar` (rescue.h) are answered here, without the
// running shell.

#include "control.h"
#include "plugininstall.h"
#include "rescue.h"
#include "scaffold.h"
#include "shellstate.h"

#include <QCoreApplication>
#include <QTextStream>

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    QStringList args = app.arguments().mid(1);
    if (args.value(0) == QLatin1String("msg"))
        args.removeFirst(); // as ushellnt.com: "ushellnt msg …"
    if (Scaffold::handles(args.value(0)))
        return Scaffold::run(args); // "ushellnt new …", "ushellnt check …"
    if (PluginInstall::handles(args.value(0)))
        return PluginInstall::run(args); // "ushellnt install …", "ushellnt remove …"
    if (Rescue::handles(args.value(0))) {
        // "ushellnt restore-taskbar": works with no shell, or a frozen one.
        ShellState::usePortable(); // the GitHub edition's folders, as the guard's
        const Rescue::Result result = Rescue::restoreTaskbar([](const QStringList &a, QString *output) {
            switch (Control::ask(a, output)) {
            case Control::Answer::Done:
                return Rescue::Answer::Done;
            case Control::Answer::Failed:
                return Rescue::Answer::Failed;
            case Control::Answer::NotRunning:
                return Rescue::Answer::NotRunning;
            case Control::Answer::NoAnswer:
                return Rescue::Answer::NoAnswer;
            }
            return Rescue::Answer::NotRunning;
        });
        QTextStream(result.exitCode == 0 ? stdout : stderr) << result.message << "\n";
        return result.exitCode;
    }
    if (args.isEmpty() || args.value(0) == QLatin1String("--help") || args.value(0) == QLatin1String("-h")) {
        QTextStream(stdout) << "Usage: ushellnt msg <command> [arguments]\n"
                               "Commands: ping, version, startup [line], edit [on|off|toggle], undo, redo,\n"
                               "  panel <id> [open|close|toggle], control [open|close|toggle],\n"
                               "  colors [<scheme>|theme], theme [<id>],\n"
                               "  font [ui|mono <family|theme>],\n"
                               "  palette [open|close], schemes, themes, panels,\n"
                               "  focus apps|tray (the keyboard into the bar's apps or tray, as Win+T / Win+B),\n"
                               "  reload, resync, widgets, start, quit,\n"
                               "  bar <n> screens [all|primary|others|screen:<m>] (where bar n of `widgets` shows; on trial for 15 s,\n"
                               "    Keep / Back on its new screen; screen:<m> is the m-th of `bar <n> screens` alone),\n"
                               "  dev [<folder> | off] (a plugin folder tried in the shell, loaded again on every save),\n"
                               "  plugins [rescan] (the plugins loaded; rescan: look for new and removed ones now),\n"
                               "  bug [show] (writes a problem report folder and prints where; show: opens it too),\n"
                               "  microphone [toggle|mute|unmute] (the microphone muted for every app; alone: muted or on),\n"
                               "  mode [cinema|game|presentation|dnd|off] (a mode that gives everything back when it ends),\n"
                               "  preset [<id> [bars|look] | keep | back] (presets, on trial for 15 s),\n"
                               "  preset save <name> [bars|look] (the desktop as a preset of yours),\n"
                               "  layout [lock|unlock|export <file>|import <file>|import-yasb <file>] (lock, take along, bring in; a YASB config.yaml's bars as ours)\n"
                               "  scratchpad [<name>] (bring a scratchpad over the work or put it away; alone: the list),\n"
                               "  kiosk [on <code> [--policies] <appId>... | off <code> | reset | limits] (kiosk mode; --policies: GitHub edition),\n"
                               "  policy (what the administrator set for this machine),\n"
                               "  sound <name>, sounds [on | off] (the shell's sounds, through Windows' sound scheme),\n"
                               "  language [<code> | system] (en, pl, de, da, ru; system: Windows' display language),\n"
                               "  settings [home | look | bars | dock | start | widgets | keys | windows | plugins | about] (the Settings window at that page),\n"
                               "  welcome [look | start | missing | keys | about], keys, missing (first start, the shortcuts, what does not work, the licences),\n"
                               "  autostart [on | off] (start µShellNT when you sign in; alone: whether it does),\n"
                               "  store [refresh] (the app's licence as the Microsoft Store tells it; it limits nothing),\n"
                               "  taskbar [give-back] (Windows' own taskbar: replaced or shown; give-back: shown until µShellNT restarts),\n"
                               "The way back (no running shell needed, also from Win+R):\n"
                               "  ushellnt restore-taskbar (Windows' taskbar back: from the shell if it answers; if it is\n"
                               "    frozen or not running, directly - with what a crashed shell left behind),\n"
                               "Plugins (no running shell needed):\n"
                               "  ushellnt new <kind> <id> [--name <text>] [--into <folder>] [--license <spdx>]\n"
                               "    (a new plugin from a template; kinds: " << Scaffold::kinds().join(QStringLiteral(", ")) << "),\n"
                               "  ushellnt check [<folder>...] (a plugin's manifest, checked; what it asks to do),\n"
                               "  ushellnt install <folder or archive> [--yes] (a plugin you have, into your plugin folder,\n"
                               "    after it says what it asks to do; nothing is downloaded),\n"
                               "  ushellnt remove <id> [--yes] (one of your plugins; kept aside to put back),\n"
                               "Exit code: 0 done, 1 the command failed, 2 µShellNT is not running.\n";
        return args.isEmpty() ? 1 : 0;
    }
    return Control::send(args);
}
