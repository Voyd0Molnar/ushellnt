// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QString>
#include <QStringList>

// What must not stay in a line of text the user may share: guard.log, the
// shell's last log lines and every text file of a problem report go through
// it (Redact does the same for the layout's JSON, by key). Applied line by
// line where a log is written, and once more to each file of a report.
//
//   the home folder   -> %USERPROFILE% (in any spelling: C:\Users\name,
//                        C:/Users/name, C:\\Users\\name in JSON, /home/name)
//   the user's name   -> <user>      (a whole word, any case)
//   the machine name  -> <machine>
//   a secret by name  "token=…", "apiKey: …", "\"password\": \"…\"",
//                     "Authorization: …", "Bearer …", "kiosk off <code>"
//                     -> the name stays, the value is "<removed>"
//   a secret by shape an API key ("sk-…", "ghp_…", "AIza…", "xoxb-…"), a
//                     JSON web token, 40+ hex digits, a 40+ character run of
//                     upper and lower case letters and digits -> <removed>
//   a web address     only its scheme and host stay ("https://host/<removed>":
//                     a calendar's secret link is in its path or query);
//                     file: and qrc: stay - a QML error needs its file
//   an e-mail address -> <e-mail>
//   an IPv4 address   -> <ip> (not 127.x.x.x or 0.0.0.0); a MAC -> <mac>
//
// Better too much than too little: the report is for finding a bug, and
// none of these is what a bug is found by.
namespace LogRedact {

struct Context {
    QStringList homes; // the home folder, as the system spells it
    QString user;
    QString machine;
};

// This computer's: the home folder (and %USERPROFILE%), %USERNAME% or
// $USER, %COMPUTERNAME% or the host name. Read once.
const Context &current();

QString text(const QString &in, const Context &context);
inline QString text(const QString &in)
{
    return text(in, current());
}

// The longest log line kept (a line longer than this is cut, and says so):
// a widget's runaway output must not fill the log.
constexpr int kLineMax = 2000;
QString capped(const QString &line);

// Debug messages are off unless asked for (USHELLNT_DEBUG=1, or Qt's own
// QT_LOGGING_RULES): they carry what info lines leave out on purpose - a
// notification's text, a window's title, a script widget's output. The
// shell and the guard call it once, early.
void hideDebugUnlessAsked();

} // namespace LogRedact
