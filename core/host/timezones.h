// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QString>
#include <QVariant>

// Time zones for the calendar reader (plugins/ushellnt.widget.clock/ical.js).
//
// QML's JavaScript has no time zone database, so an event with a TZID was
// read as local time: a meeting set in New York showed at 9:00 in Warsaw.
// The reader asks here instead, through Shell.zoneOffset(tzid, local).
//
// What a calendar calls a zone:
//   - an IANA id ("Europe/Warsaw"),
//   - the Windows name Outlook and Exchange write ("W. Europe Standard
//     Time", "Central European Standard Time"),
//   - UTC by another name ("tzone://Microsoft/Utc", Outlook.com's; "GMT"),
//   - either with a vendor prefix ("/mozilla.org/20050126_1/Europe/Berlin",
//     "/softwarestudio.org/Olson_20011030_5/America/New_York") or quotes.
// Anything else is unknown here; the reader then uses the file's own
// VTIMEZONE, and failing that local time.
namespace TimeZones {

// The IANA id this TZID names, or "" when it names none Qt knows.
QString ianaId(const QString &tzid);

// Seconds east of UTC in zone `tzid` at the wall-clock time `isoLocal`
// ("2026-03-08T09:00:00", no offset) - what to take off that time to get
// UTC: an int, or an invalid QVariant (undefined in JavaScript) when the
// zone or the time cannot be read. A time skipped by a spring-forward
// switch gets the offset before it (so it lands just after the switch); a
// time that happens twice is the first one.
QVariant offset(const QString &tzid, const QString &isoLocal);

} // namespace TimeZones
