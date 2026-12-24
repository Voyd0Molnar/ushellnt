// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// The notifications provider's decisions that need no Windows, so
// tst_notificationlist can check them anywhere:
//   - one toast read field by field: a field Windows refuses (an app whose
//     name or logo throws, which some desktop apps do) leaves a fallback,
//     never the whole notification lost and never an exception out;
//   - the list: one entry per id, our own package's toasts left out (they
//     would only echo back into our own centre);
//   - the pace: Windows' list read at once after a change, then less and
//     less often while nothing changes; only the access asked while it is
//     not "allowed" (no reading of a list Windows will not give);
//   - taking one out of Windows' list (notifications/1.1's remove): only an
//     id of ours ("w<Windows' id>-<time>"), only while "allowed", a refusal
//     caught.
// The Windows side (UserNotificationListener) is in notifications.cpp: a
// Source over C++/WinRT, and an Item per UserNotification.

#pragma once

#include <QChar>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

#include <algorithm>
#include <functional>
#include <utility>

namespace NotificationList {

// What goes over to the shell (which caps again, Notices::kTitleMax...):
// the newest kMaxItems, each line and the text cut - an app cannot make
// Windows' list a flood here.
constexpr int kMaxItems = 500;
constexpr int kMaxTitle = 256;
constexpr int kMaxBody = 2000;
constexpr int kMaxName = 128;
constexpr int kMaxLines = 9;

inline QString cut(const QString &s, int max)
{
    if (s.size() <= max)
        return s;
    QString out = s.left(max - 1);
    if (!out.isEmpty() && out.back().isHighSurrogate())
        out.chop(1);
    return out + QChar(0x2026);
}

// One toast as Windows hands it over. Every getter may throw (an
// hresult_error from C++/WinRT, or anything else); readItem() asks each on
// its own:
//   quint32     id()      Windows' id for it
//   qint64      timeMs()  when Windows got it, ms since the epoch
//   QString     appId()   the AppUserModelID
//   QString     appName() the app's display name
//   QStringList lines()   the ToastGeneric binding's text lines
// `logo(appId)` gives the file: URL of the app's cached logo or "" (it
// may throw too).
template <class Item>
QVariantMap readItem(const Item &n, const std::function<QString(const QString &)> &logo = {})
{
    quint32 id = 0;
    qint64 ms = 0;
    try {
        id = n.id();
        ms = n.timeMs();
    } catch (...) {
        return {}; // gone while being read: nothing to name it by
    }
    QString appId, appName, iconUrl;
    QStringList lines;
    try {
        appId = n.appId();
    } catch (...) {
    }
    try {
        appName = cut(n.appName(), kMaxName);
    } catch (...) {
    }
    // No app id: the name only marks it ("name:" - never something the
    // shell could start, as an app's own name could be a path).
    if (appId.isEmpty() && !appName.isEmpty())
        appId = QStringLiteral("name:") + appName;
    if (appId.isEmpty())
        appId = QStringLiteral("unknown");
    if (logo) {
        try {
            iconUrl = logo(appId);
        } catch (...) {
        }
    }
    try {
        const QStringList all = n.lines();
        for (const QString &line : all) {
            lines << cut(line, kMaxBody);
            if (lines.size() >= kMaxLines)
                break;
        }
    } catch (...) {
    }
    QVariantMap m;
    m.insert(QStringLiteral("id"), QStringLiteral("w%1-%2").arg(id).arg(ms));
    m.insert(QStringLiteral("time"), ms);
    m.insert(QStringLiteral("appId"), appId);
    m.insert(QStringLiteral("appName"), appName.isEmpty() ? appId : appName);
    m.insert(QStringLiteral("iconUrl"), iconUrl);
    m.insert(QStringLiteral("title"), lines.isEmpty() ? QString() : cut(lines.takeFirst(), kMaxTitle));
    m.insert(QStringLiteral("body"), cut(lines.join(QLatin1Char('\n')), kMaxBody));
    return m;
}

// Windows' own id in one of ours ("w<Windows' id>-<time>", as readItem
// makes it); false for anything else (the stand-in's "f..." ids, the
// shell's own "s<n>", text that is not ours).
inline bool windowsId(const QString &id, quint32 *out)
{
    if (!id.startsWith(QLatin1Char('w')))
        return false;
    const qsizetype dash = id.indexOf(QLatin1Char('-'));
    if (dash < 2 || dash == id.size() - 1)
        return false;
    for (qsizetype i = 1; i < id.size(); ++i)
        if (i != dash && !id.at(i).isDigit())
            return false; // no sign, no space: exactly what readItem wrote
    bool okId = false;
    bool okTime = false;
    const quint32 n = id.mid(1, dash - 1).toUInt(&okId);
    id.mid(dash + 1).toLongLong(&okTime);
    if (!okId || !okTime)
        return false;
    if (out)
        *out = n;
    return true;
}

// One entry per id (the first kept), none without an id, none sent by an
// app of our own package (`ownFamily`: the package family name, empty when
// not packaged - an AppUserModelID is "<family>!<app>").
inline QVariantList tidy(const QVariantList &items, const QString &ownFamily = QString())
{
    const QString own = ownFamily.isEmpty() ? QString() : ownFamily + QLatin1Char('!');
    QSet<QString> seen;
    QVariantList out;
    for (const QVariant &v : items) {
        const QVariantMap m = v.toMap();
        const QString id = m.value(QStringLiteral("id")).toString();
        if (id.isEmpty() || seen.contains(id))
            continue;
        if (!own.isEmpty() && m.value(QStringLiteral("appId")).toString().startsWith(own, Qt::CaseInsensitive))
            continue;
        seen.insert(id);
        out.append(m);
    }
    return out;
}

// Oldest first, the newest kMaxItems.
inline QVariantList ordered(QVariantList items)
{
    std::stable_sort(items.begin(), items.end(), [](const QVariant &a, const QVariant &b) {
        return a.toMap().value(QStringLiteral("time")).toLongLong() < b.toMap().value(QStringLiteral("time")).toLongLong();
    });
    if (items.size() > kMaxItems)
        items.erase(items.begin(), items.end() - kMaxItems);
    return items;
}

// Where Windows' list is read from: the real listener, or a stand-in.
// Both may throw; the Poller catches.
struct Source
{
    virtual ~Source() = default;
    // "allowed", "denied", "not-asked" or "unsupported".
    virtual QString access() = 0;
    // The toasts now, already read (readItem); only asked while "allowed".
    virtual QVariantList list() = 0;
    // Takes Windows' notification `id` out of its list (Action Center);
    // only asked while "allowed". May throw.
    virtual void remove(quint32 id) { Q_UNUSED(id); }
    // What a call that threw says, for the log: its error code, never a
    // notification's text (the exception is current while this runs).
    virtual QString error() { return QStringLiteral("an unknown error"); }
};

// How often to look:
//   - not "allowed": only the access, every kAccessMs (the user may allow
//     it in Windows' Settings; the shell's own "Allow" asks at once);
//   - "allowed": kFirstMs after a change, then kMaxMs while nothing changes -
//     the clock's badge is that late at most. Whoever opens the centre does
//     not wait for it: the shell asks for a read then (Notices::refresh).
//     Windows' change event is never used (notifications.cpp says why).
// The provider applies the machine's pace on top (UShellNT::Pace: doubled
// on battery, the work skipped while nobody sees the session).
class Poller
{
public:
    static constexpr int kFirstMs = 5000;
    static constexpr int kMaxMs = 10000;
    static constexpr int kAccessMs = 60000;

    explicit Poller(Source &source, QString ownFamily = QString())
        : m_source(source)
        , m_ownFamily(std::move(ownFamily))
    {
    }

    struct Result
    {
        QString access;
        QVariantList items; // oldest first; empty unless "allowed"
        bool changed = false;
        int nextMs = kFirstMs;
        bool failed = false; // Windows refused a call this time
        QString error;       // then: Source::error()
    };

    Result poll()
    {
        Result r;
        r.access = m_access;
        try {
            r.access = m_source.access();
        } catch (...) {
            r.failed = true; // keep what was known
            r.error = m_source.error();
        }
        if (r.access != QLatin1String("allowed")) {
            m_step = kFirstMs;
            r.changed = !m_items.isEmpty() || r.access != m_access;
            m_items.clear();
            m_access = r.access;
            r.nextMs = kAccessMs;
            return r;
        }
        QVariantList now = m_items;
        bool read = false;
        try {
            ++m_lists;
            now = ordered(tidy(m_source.list(), m_ownFamily));
            read = true;
        } catch (...) {
            r.failed = true; // the last list stays: no flash of an empty centre
            r.error = m_source.error();
        }
        r.changed = (read && now != m_items) || r.access != m_access;
        m_items = now;
        m_access = r.access;
        r.items = m_items;
        if (r.changed) {
            m_step = kFirstMs;
            r.nextMs = m_step;
        } else {
            m_step = (std::min)(m_step * 2, kMaxMs); // (): windows.h's min macro, where NOMINMAX is missing
            r.nextMs = m_step;
        }
        return r;
    }

    // The notification `id` (one of the ids poll() gave) taken out of
    // Windows' list: true when Windows took the call. Asked only while the
    // access is "allowed" now (asked again, not the last poll's), and only
    // for an id of ours. A refusal (an id Windows no longer has, or one it
    // will not take away) is caught: false, and `error` says its code for
    // the log. The list stays as it was until the next poll(), which the
    // caller makes at once.
    bool remove(const QString &id, QString *error = nullptr)
    {
        quint32 n = 0;
        if (!windowsId(id, &n))
            return false;
        try {
            if (m_source.access() != QLatin1String("allowed"))
                return false;
            ++m_removes;
            m_source.remove(n);
            return true;
        } catch (...) {
            if (error)
                *error = m_source.error();
            return false;
        }
    }

    // How many times the list was asked for (tests).
    int lists() const { return m_lists; }
    // How many times Windows was asked to take one away (tests).
    int removes() const { return m_removes; }
    QString access() const { return m_access; }

private:
    Source &m_source;
    QString m_ownFamily;
    QString m_access = QStringLiteral("unsupported");
    QVariantList m_items;
    int m_step = kFirstMs;
    int m_lists = 0;
    int m_removes = 0;
};

} // namespace NotificationList
