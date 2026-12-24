// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QString>
#include <QStringList>

#include <memory>

// One guard and one host per sign-in (ARCHITECTURE.md, "Guard"). The Start
// menu entry, the sign-in task (StartupTask, or the GitHub edition's Run
// value) and Windows' restart after an update all start the guard: clicked
// while the shell runs, or two of them at once, a second guard would start
// a second host - two docks, both hiding the taskbar, the one that ends
// first giving it back under the other. So each holds a named mutex in the
// session's own namespace (Local\, with the session id in the name as
// well); a second one ends at once and touches nothing.
//
// The name: "uShellNT-<role>-<session>", and "-<key>" when
// USHELLNT_INSTANCE (or, failing that, USHELLNT_CONTROL - a control pipe of
// its own is a shell of its own) is set: tests run beside each other and
// beside the user's shell.
class SingleInstance
{
public:
    explicit SingleInstance(const QString &role);
    ~SingleInstance();
    SingleInstance(const SingleInstance &) = delete;
    SingleInstance &operator=(const SingleInstance &) = delete;

    // False when another process of this role holds the name.
    bool isFirst() const { return m_first; }
    QString name() const { return m_name; }

    // The name for a role, a session and the override key ("" for none);
    // what is not a letter, a digit, '.', '_' or '-' in the key becomes '_'.
    static QString nameFor(const QString &role, quint32 session, const QString &key);
    // The override key from the environment (see above).
    static QString keyFromEnvironment();
    // Whether a run with these arguments is the shell at all: --grab,
    // --list-plugins, --help and --version end on their own and may run
    // beside the user's shell.
    static bool needed(const QStringList &args);

private:
    QString m_name;
    bool m_first = true;
    struct Native;
    std::unique_ptr<Native> m_native;
};
