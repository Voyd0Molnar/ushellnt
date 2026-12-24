// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QJsonObject>
#include <QJsonValue>
#include <QString>
#include <QStringList>

// What must not leave this computer in a file the user shares, in one
// place: a shared preset (PresetShare), an exported layout (LayoutIO) and a
// problem report (BugReport) all go through it.
//
//   Secrets    a value under a key that looks like one ("key", "token",
//              "secret", "password", "apikey", "auth"; better too much
//              than too little: "keyboard" goes too)
//   Commands   a value under "command", "exec", "program", "script",
//              "args", "run" …: a script widget's command line
//   Addresses  a string with a scheme ("https://", "webcal:", "file:" …):
//              a calendar's secret .ics link, an account's server; or with
//              an e-mail address in it (an account). A page of Windows'
//              Settings by its name ("ms-settings:sound", a card's item) is
//              no address: it says nothing about this computer or its user
//   Paths      a string that is a path on this computer (absolute, under
//              the home folder or a variable, or going up), or with the
//              home folder anywhere in it (it names the user); a drive
//              alone ("C:\") and a display device ("\\.\DISPLAY2", a bar's
//              monitor) are not paths
//   Identifiers  a monitor's serial number ("serial", a bar kept to its
//              monitor: its model and display still find it) and the name
//              of a network the user connects to (a profile's "network":
//              the condition stays, with no name in it, so the rule never
//              holds instead of holding on every network)
//
// A share drops them (the key goes, or the item of a list); a problem
// report marks them ("<removed>"), so the shape of the layout still shows.
// `leftOut` gets one line for each: "<plugin>: <key> (<why>)".
namespace Redact {

enum What {
    Secrets = 0x1,
    Commands = 0x2,
    Addresses = 0x4,
    Paths = 0x8,
    Identifiers = 0x10,
    Everything = Secrets | Commands | Addresses | Paths | Identifiers,
};

enum class How {
    Drop, // the key (or the list's item) is left out
    Mark, // the value becomes "<removed>"
};

// Why `value` under `key` (empty for a list's item) must not travel, as
// the user reads it ("a secret", "a command", "an address", "a path on
// this computer", "a serial number", "a network's name"), or empty.
QString whyNot(const QString &key, const QJsonValue &value, int what = Everything);

// A copy of `object` with what `what` names dropped or marked. `where`
// names the place in `leftOut` until an object names its own "plugin".
QJsonObject cleaned(const QJsonObject &object, int what, How how, const QString &where = QString(),
                    QStringList *leftOut = nullptr);

} // namespace Redact
