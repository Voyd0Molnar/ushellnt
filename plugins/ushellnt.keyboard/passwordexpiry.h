// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

// When a domain account's password runs out, from what the directory said
// (keyboard/1.1's passwordDays, passwordExpires, passwordAsOf). No Windows
// here: the reading (LDAP, keyboard.cpp) fills a DirectoryAnswer, the tests
// fill one from a file; what it comes to is worked out the same way.
//
// The order, most exact first:
//   1. userAccountControl: "password never expires" or "smart card
//      required" - nothing to count down;
//   2. msDS-UserPasswordExpiryTimeComputed on the user's object: the
//      directory's own answer, fine-grained password policies included
//      (0x7FFFFFFFFFFFFFFF: never; 0: must be changed now);
//   3. pwdLastSet 0: must be changed at the next sign-in - today;
//   4. the user's resulting fine-grained policy (msDS-ResultantPSO) and its
//      msDS-MaximumPasswordAge (a PSO is often readable by administrators
//      only: then step 2 is the way the policy shows);
//   5. the domain's maxPwdAge.
// A maximum age of 0 or of the smallest 64-bit value means "never".
//
// When the directory cannot be reached (away from the office, no VPN), the
// last answer is kept: a small file in the state folder with the dates
// only (when it runs out, when it was read, from what), never a password,
// a hash or a name beyond the domain's - and the widget says "as of".

#include <QDateTime>
#include <QJsonObject>
#include <QString>

namespace PasswordExpiry {

// userAccountControl bits (lmaccess.h's UF_*, written out: no Windows here).
constexpr quint32 kDontExpire = 0x10000;     // UF_DONT_EXPIRE_PASSWD
constexpr quint32 kSmartCardRequired = 0x40000; // UF_SMARTCARD_REQUIRED
// msDS-UserPasswordExpiryTimeComputed's "never".
constexpr qint64 kNever = 0x7FFFFFFFFFFFFFFFLL;

// What the directory said about the signed-in user. A value not read stays
// as it is here (has* false, -1).
struct DirectoryAnswer
{
    bool onDomain = false;  // the computer is a domain member
    bool reached = false;   // a domain controller answered
    QString domain;         // its DNS name

    bool hasComputed = false;
    qint64 computed = -1;   // msDS-UserPasswordExpiryTimeComputed (FILETIME)
    qint64 pwdLastSet = -1; // FILETIME; 0: must change at the next sign-in
    quint32 userAccountControl = 0;
    bool hasPso = false;
    qint64 psoMaxAge = 0;   // the PSO's msDS-MaximumPasswordAge (negative 100 ns)
    bool hasDomainMaxAge = false;
    qint64 domainMaxAge = 0; // the domain's maxPwdAge (negative 100 ns)
};

struct Expiry
{
    enum State { Unknown, Expires, Never, SmartCard };
    State state = Unknown;
    QDateTime expires;  // UTC; valid only for Expires
    QString source;     // "computed", "pso", "domain", "changeNow", "account"; empty when unknown
    QString domain;
    QDateTime asOf;     // UTC; valid only when this is a kept answer (not read now)

    bool operator==(const Expiry &o) const
    {
        return state == o.state && expires == o.expires && source == o.source && domain == o.domain && asOf == o.asOf;
    }
};

// FILETIME (100 ns since 1601) to UTC and back.
QDateTime fromFileTime(qint64 fileTime);
qint64 toFileTime(const QDateTime &utc);

// What the answer comes to (no cache: asOf stays invalid).
Expiry fromAnswer(const DirectoryAnswer &answer);

// The days left, as keyboard/1.0's passwordDays: whole days, 0 when it has
// run out or runs out today, -1 for never, smart card or unknown.
int daysLeft(const Expiry &expiry, const QDateTime &now);

// The whole step the provider takes: a fresh answer is kept in `cacheFile`
// (when not empty) and returned; without a domain controller the kept one
// comes back with its asOf; off a domain, Unknown (and the kept file gone:
// a computer taken off the domain has no password to warn about).
Expiry resolve(const DirectoryAnswer &answer, const QString &cacheFile, const QDateTime &now);

// The kept answer's file (JSON, dates only).
QJsonObject toJson(const Expiry &expiry, const QDateTime &readAt);
Expiry fromJson(const QJsonObject &o); // asOf = the time it was read

// A made-up directory (tests: USHELLNT_KEYBOARD_DIRECTORY_FAKE). Keys as
// DirectoryAnswer's; "computed", "pwdLastSet", "psoMaxAge" and
// "domainMaxAge" in the directory's own encodings, as numbers or decimal
// strings (64-bit values do not fit a JSON double).
DirectoryAnswer answerFromJson(const QJsonObject &o);

} // namespace PasswordExpiry
