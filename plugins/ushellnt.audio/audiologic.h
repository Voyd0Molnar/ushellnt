// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// The audio provider's decisions that need no Windows, so tst_audiologic
// can check them anywhere: which apps' sessions the mixer lists, when a
// session's own name is not worth showing, and the per-process caches
// kept to the processes still playing.

#pragma once

#include <QHash>
#include <QSet>
#include <QString>

namespace AudioLogic {

enum class SessionState { Inactive, Active, Expired };

// Windows keeps an app's session listed as inactive for a while after the
// app has ended; the mixer drops it then. An expired session is gone
// already. System sounds stay: they belong to no app that could end.
inline bool showSession(SessionState state, bool systemSounds, bool processGone)
{
    if (state == SessionState::Expired)
        return false;
    if (systemSounds || state == SessionState::Active)
        return true;
    return !processGone;
}

// A session's display name is often empty, or a resource reference such as
// "@%SystemRoot%\System32\AudioSrv.Dll,-202" nobody can read: the app's
// own name is shown instead.
inline bool wantsAppName(const QString &displayName)
{
    return displayName.trimmed().isEmpty() || displayName.startsWith(QLatin1Char('@'));
}

// Caches keyed by process id hold only the processes seen in this look,
// so an id Windows hands to a new process later does not show the old
// app's name and icon.
template <typename Key, typename Value>
void keepOnly(QHash<Key, Value> &cache, const QSet<Key> &seen)
{
    for (auto it = cache.begin(); it != cache.end();) {
        if (seen.contains(it.key()))
            ++it;
        else
            it = cache.erase(it);
    }
}

} // namespace AudioLogic
