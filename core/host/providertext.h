// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QList>
#include <QString>
#include <QVariantList>
#include <QVariantMap>

// Words a provider puts on screen, in the user's language.
//
// Providers run in their own processes without the shell's translator, so a
// name or a status they make up ("System sounds", "BitLocker on C:") would
// stay English. Where an interface hands over maps (audio's apps,
// brightness's displays, security's checks, aiusage's rows), a provider
// sends next to the English text `<field>Id`, a code from the table in
// providertext.cpp, and `<field>Args`, its arguments; the shell translates
// that here. The English text stays in the field itself, for consumers that
// predate the code. An argument that is a map {id, args} is translated the
// same way first; one that is a list is each element translated and joined
// with ", ".
//
// Frozen fields that are plain strings (machine's rebootReasons, processes'
// failed reason) cannot carry a code: for them the known English texts are
// recognised and translated (fromEnglish); anything else is shown as sent.
//
// QML reaches this through Shell.providerText(entry, field, scope) and
// Shell.providerTextOf(text, scope); the texts are in the "ProviderText"
// context of i18n/ushellnt_*.ts.
namespace ProviderText {

struct Entry
{
    const char *id;
    const char *source; // the English text, %1.. for arguments, %n when plural
    bool plural;        // args[0] is the count
};

// The table: every code with its English text.
QList<Entry> table();

// The text for a code and its arguments; `fallback` when the code is unknown.
QString text(const QString &id, const QVariantList &args, const QString &fallback = QString());

// The text for entry[field]: by entry[field + "Id"] when there is one, else
// entry[field] recognised by fromEnglish, else entry[field] as it is.
// `scope` ("security", "audio" ...) limits recognition to that provider's codes.
QString field(const QVariantMap &entry, const QString &field, const QString &scope = QString());

// A known English text, translated; anything else unchanged.
QString fromEnglish(const QString &english, const QString &scope = QString());

} // namespace ProviderText
