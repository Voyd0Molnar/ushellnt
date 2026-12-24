// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

// A cache that never grows past its cap: a shell runs for weeks, and a
// table keyed by app (names, icon files, logos) meets every app that ever
// ran - an app that updates into a new versioned folder is a new key each
// time. At the cap the entry used longest ago goes.
//
//   UShellNT::LruCache<QString, QUrl> m_icons{256};
//   const QUrl icon = m_icons.get(appId, [&] { return WinShell::iconFor(appId); });
//
// Header-only, Qt Core only: providers, the host and tests share it. Not
// thread-safe (each provider keeps its own on its own thread).

#include <QHash>
#include <QtGlobal>

#include <utility>

namespace UShellNT {

template<typename Key, typename Value>
class LruCache
{
public:
    explicit LruCache(qsizetype cap = 256) : m_cap(qMax<qsizetype>(1, cap)) {}

    qsizetype cap() const { return m_cap; }
    qsizetype size() const { return m_entries.size(); }
    bool contains(const Key &key) const { return m_entries.contains(key); }

    // The value for `key` (marked as just used), or a default one.
    Value value(const Key &key, const Value &otherwise = Value())
    {
        auto it = m_entries.find(key);
        if (it == m_entries.end())
            return otherwise;
        it->used = ++m_clock;
        return it->value;
    }

    // The value for `key`; made by `make` and kept when it is not there.
    template<typename Make>
    Value get(const Key &key, Make &&make)
    {
        auto it = m_entries.find(key);
        if (it != m_entries.end()) {
            it->used = ++m_clock;
            return it->value;
        }
        Value made = std::forward<Make>(make)();
        insert(key, made);
        return made;
    }

    void insert(const Key &key, const Value &value)
    {
        auto it = m_entries.find(key);
        if (it != m_entries.end()) {
            it->value = value;
            it->used = ++m_clock;
            return;
        }
        if (m_entries.size() >= m_cap)
            evictOldest();
        m_entries.insert(key, Entry{value, ++m_clock});
    }

    void remove(const Key &key) { m_entries.remove(key); }
    void clear() { m_entries.clear(); }

private:
    struct Entry
    {
        Value value;
        quint64 used = 0;
    };

    // Linear, and only at the cap: caps are a few hundred entries and a
    // miss already costs a trip to the shell (an icon, a display name).
    void evictOldest()
    {
        auto oldest = m_entries.begin();
        for (auto it = m_entries.begin(); it != m_entries.end(); ++it)
            if (it->used < oldest->used)
                oldest = it;
        if (oldest != m_entries.end())
            m_entries.erase(oldest);
    }

    qsizetype m_cap;
    quint64 m_clock = 0;
    QHash<Key, Entry> m_entries;
};

} // namespace UShellNT
