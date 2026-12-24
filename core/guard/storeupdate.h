// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QString>

#include <functional>

class QObject;

// The guard's half of a Store update (core/host/packageupdate.h has the
// host's): the host ended with ShellState::kExitUpdate because the Store
// has an update staged and the user asked for it (or the session was
// locked). Only the guard runs from the package now, so the Store can
// install it: StoreContext's GetAppAndOptionalStorePackageUpdatesAsync, then
// TrySilentDownloadAndInstallStorePackageUpdatesAsync - the Store's own
// update, no dialog, nothing of ours installs anything. Windows then ends
// the guard and, because it is registered (RegisterApplicationRestart),
// starts it again from the new version.
//
// Only the Store edition from its package does this. The GitHub edition
// has no update code at all (docs/store-compliance.md): there, and when not
// packaged, the answer is Unsupported at once.
//
// USHELLNT_STORE_UPDATE_FAKE stands in for the Store in tests: "installing",
// "nothing" or "failed".
namespace StoreUpdate {

enum class Result {
    Installing,  // the Store is installing: Windows ends the guard shortly
    Nothing,     // the Store has no update for the package (any more)
    Failed,      // it could not be installed now (why: the text)
    Unsupported, // not the Store's package, or the GitHub edition
};

// Asks the Store, on a worker thread; `done` is called on `context`'s
// thread, once, unless `context` is gone by then.
void installStaged(QObject *context, const std::function<void(Result, const QString &)> &done);

// How long the guard waits for Windows to end it once the Store installs
// before it starts the old shell again (the install stalled).
inline constexpr int kInstallWaitMs = 3 * 60 * 1000;

QString name(Result result);

} // namespace StoreUpdate
