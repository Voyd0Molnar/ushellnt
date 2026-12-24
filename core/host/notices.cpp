// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "notices.h"

#include "modes.h"
#include "noactivate.h"
#include "notificationcenter.h"
#include "rep_notifications_1_0_replica.h"
#include "rep_notifications_1_1_replica.h"
#include "screenplace.h"
#include "serviceregistry.h"
#include "shellstate.h"
#include "sounds.h"
#include "windowlook.h"
#include "statefile.h"

#include <QCoreApplication>
#include <QCursor>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickView>
#include <QSaveFile>
#include <QScreen>

#include <algorithm>
#include <type_traits>

#ifdef Q_OS_WIN
// Asking Windows for the notifications (requestAccess()): C++/WinRT, linked
// through windowsapp as autostart.cpp is.
#  include <winrt/Windows.Foundation.h>
#  include <winrt/Windows.Foundation.Metadata.h>
#  include <winrt/Windows.UI.Notifications.Management.h>
#endif

Q_LOGGING_CATEGORY(lcNotices, "ushellnt.notices")

namespace {
Notices *g_instance = nullptr;

constexpr int kWindowsCap = 300;
constexpr int kTakenCap = 2000;
// The history file holds at most windowsCap() capped notifications (well
// under 2 MB); one much bigger is not ours to trust - not read.
constexpr qint64 kFileMax = 16 * 1024 * 1024;

QJsonObject readJson(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return QJsonObject();
    if (f.size() > kFileMax) {
        qCWarning(lcNotices).noquote() << QDir::toNativeSeparators(path) << "is too big to be ours - not read";
        return QJsonObject();
    }
    return QJsonDocument::fromJson(f.readAll()).object();
}

void writeJson(const QString &path, const QJsonObject &o)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile f(path);
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(o).toJson(QJsonDocument::Compact));
        f.commit();
    }
}

QString historyFile()
{
    return QDir(ShellState::dir()).absoluteFilePath(QStringLiteral("notifications/history.json"));
}

QString rulesFile()
{
    return QDir(ShellState::configDir()).absoluteFilePath(QStringLiteral("notifications.json"));
}
} // namespace

QString Notices::capped(const QString &s, int max)
{
    if (s.size() <= max || max < 1)
        return s;
    QString out = s.left(max - 1);
    if (!out.isEmpty() && out.back().isHighSurrogate())
        out.chop(1); // not half a character
    return out + QChar(0x2026);
}

QUrl Notices::localPicture(const QUrl &url)
{
    if (url.isEmpty() || !url.isValid())
        return QUrl();
    const QString scheme = url.scheme().toLower();
    if (scheme == QLatin1String("qrc") || scheme == QLatin1String("image"))
        return url;
    if (scheme != QLatin1String("file") || !url.host().isEmpty())
        return QUrl();
    const QString path = url.toLocalFile();
    // file:////server/share/... is a share too.
    if (path.startsWith(QLatin1String("//")) || path.startsWith(QLatin1String("\\\\")))
        return QUrl();
    return url;
}

Notices::Notices(QQmlEngine *engine, QObject *parent) : QObject(parent), m_engine(engine)
{
    g_instance = this;
    m_clock.start();
    m_hide.setSingleShot(true);
    m_hide.setInterval(6000);
    // Made now but loaded on the first notice: nothing to pay at the start.
    m_view = new QQuickView(engine, nullptr);
    m_view->setFlags(Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool | Qt::WindowDoesNotAcceptFocus);
    m_view->setTitle(QStringLiteral("µShellNT notice"));
    NoActivate::apply(m_view); // clickable, never the keyboard (the centre is for that)
    WindowLook::prepare(m_view, false);
    m_view->setResizeMode(QQuickView::SizeViewToRootObject);
    m_follower = new ScreenPlace::Follower(m_view, [this] { followScreen(); }, {}, this);
    connect(&m_hide, &QTimer::timeout, this, [this] {
        if (m_view)
            m_view->hide();
        end(m_showing);
        answer(QString()); // an offer's time is up
    });
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(kSaveDelayMs);
    connect(&m_saveTimer, &QTimer::timeout, this, &Notices::saveNow);
    load();
    listen();
    NotificationCenter::noticesMade();
}

Notices::~Notices()
{
    flush(); // a change still held back
    if (g_instance == this)
        g_instance = nullptr;
    delete m_view;
}

Notices *Notices::instance()
{
    return g_instance;
}

bool Notices::isShowing() const
{
    return m_view && m_view->isVisible();
}

// The top-right corner of the screen's free area, 16 px in.
void Notices::placeOn(QScreen *screen)
{
    QQuickItem *root = m_view ? m_view->rootObject() : nullptr;
    if (!root || !screen)
        return;
    const QSize size(qRound(root->width()), qRound(root->height()));
    ScreenPlace::moveTo(m_view, screen,
                        ScreenPlace::position(ScreenPlace::area(screen), size, ScreenPlace::Spot::TopRight, 16));
}

void Notices::followScreen()
{
    if (isShowing())
        placeOn(ScreenPlace::screenFor(m_view));
}

QVariantList Notices::history() const
{
    QVariantList out;
    for (const Notice &n : m_history)
        out << QVariantMap{{QStringLiteral("title"), n.title},
                           {QStringLiteral("body"), n.body},
                           {QStringLiteral("kind"), n.kind},
                           {QStringLiteral("when"), n.when},
                           {QStringLiteral("appName"), n.appName}};
    return out;
}

void Notices::post(const QString &title, const QString &body, const QString &kind)
{
    postFor(QString(), QString(), QUrl(), title, body, kind, false, false);
}

void Notices::postFor(const QString &appId, const QString &appName, const QUrl &iconUrl, const QString &titleIn,
                      const QString &bodyIn, const QString &kind, bool hold, bool noSound)
{
    const QString title = capped(titleIn, kTitleMax);
    const QString body = capped(bodyIn, kBodyMax);
    const QString k = kind == QLatin1String("done") || kind == QLatin1String("failed") || kind == QLatin1String("warning")
                          ? kind
                          : QStringLiteral("info");
    // Which app and what kind, never what it says: a notification's title
    // and text are someone's message, a document's name, a meeting - and
    // the log goes into problem reports. Debug lines (off unless asked for)
    // have them.
    qCInfo(lcNotices).noquote() << k << (appName.isEmpty() ? QStringLiteral("(the shell)") : appName.left(kNameMax));
    qCDebug(lcNotices).noquote() << k << title.left(200) << (body.isEmpty() ? QString() : QStringLiteral("- ") + body.left(200));
    Notice n{title, body, k, QDateTime::currentDateTime(), QStringLiteral("s%1").arg(m_nextId++), appId, capped(appName, kNameMax),
             localPicture(iconUrl)};
    n.seq = m_seq++;
    m_history.prepend(n);
    while (m_history.size() > kHistory) {
        end(m_history.constLast().id);
        m_history.removeLast();
    }
    ++m_unseen;
    emit posted(title, body, k);
    emit changed();

    // A mode that wants quiet, or Windows holding back what the app asked
    // to be held: kept, not shown.
    if (hold || (Modes::instance() && !Modes::instance()->active().isEmpty()) || !m_view) {
        end(n.id);
        return;
    }
    // An app sending a flood: kept (above), the card showing stays.
    if (flooding(appId.isEmpty() ? QStringLiteral("ushellnt") : appId)) {
        end(n.id);
        return;
    }
    show(n, noSound);
}

bool Notices::flooding(const QString &source)
{
    const qint64 now = m_clock.elapsed();
    // Flooding until it has been quiet for kBurstMs.
    const auto seen = m_floodSeen.find(source);
    if (seen != m_floodSeen.end()) {
        if (now - seen.value() < kBurstMs) {
            seen.value() = now;
            return true;
        }
        m_floodSeen.erase(seen);
        qCInfo(lcNotices).noquote() << source << "is quiet again: its notifications are shown";
    }
    QList<qint64> &times = m_shownAt[source];
    while (!times.isEmpty() && now - times.constFirst() >= kBurstMs)
        times.removeFirst();
    if (times.size() >= kBurstCount) {
        m_floodSeen.insert(source, now);
        qCWarning(lcNotices).noquote() << source << "sends too many notifications: kept in the centre, not shown";
        return true;
    }
    times.append(now);
    // Sources long quiet are forgotten (an app id per tray icon adds up).
    if (m_shownAt.size() > 64)
        for (auto it = m_shownAt.begin(); it != m_shownAt.end();)
            it = it.value().isEmpty() || now - it.value().constLast() >= kBurstMs ? m_shownAt.erase(it) : std::next(it);
    return false;
}

bool Notices::offer(const QString &title, const QString &body, const QVariantList &actions,
                    const std::function<void(const QString &)> &onAnswer)
{
    if (Modes::instance() && !Modes::instance()->active().isEmpty())
        return false; // never asked in a mode that wants quiet
    qCInfo(lcNotices) << "offer with" << actions.size() << "answer(s)"; // not what it says (postFor)
    qCDebug(lcNotices).noquote() << "offer" << title.left(200) << (body.isEmpty() ? QString() : QStringLiteral("- ") + body.left(200));
    Notice n{capped(title, kTitleMax), capped(body, kBodyMax), QStringLiteral("info"), QDateTime::currentDateTime(), QStringLiteral("s%1").arg(m_nextId++), {}, {}, {}};
    n.seq = m_seq++;
    m_history.prepend(n);
    while (m_history.size() > kHistory) {
        end(m_history.constLast().id);
        m_history.removeLast();
    }
    ++m_unseen;
    emit posted(title, body, n.kind);
    emit changed();
    if (!m_view || !show(n, false, actions, qMax(m_timeout, kOfferMs)))
        return false;
    m_answer = onAnswer;
    return true;
}

QString Notices::offerBriefly(const QString &title, const QVariantList &actions,
                              const std::function<void(const QString &)> &onAnswer)
{
    if (Modes::instance() && !Modes::instance()->active().isEmpty())
        return QString();
    const Notice n{capped(title, kTitleMax), {}, QStringLiteral("info"), QDateTime::currentDateTime(), QStringLiteral("s%1").arg(m_nextId++), {}, {}, {}};
    if (!m_view || !show(n, true, actions, kBriefMs))
        return QString();
    m_answer = onAnswer;
    return n.id;
}

void Notices::withdraw(const QString &id)
{
    if (!id.isEmpty() && id == m_showing)
        onChosen(QString());
}

// The offer waiting for an answer gets it, once.
void Notices::answer(const QString &id)
{
    if (!m_answer)
        return;
    const std::function<void(const QString &)> f = std::move(m_answer);
    m_answer = nullptr;
    f(id);
}

// The notice `id` is no longer on screen (gone, replaced, forgotten).
void Notices::end(const QString &id)
{
    if (!id.isEmpty() && id == m_showing)
        m_showing.clear();
}

bool Notices::show(const Notice &n, bool noSound, const QVariantList &actions, int ms)
{
    answer(QString()); // an offer showing is replaced: unanswered
    const QString &title = n.title;
    const QString &body = n.body;
    const QString &k = n.kind;
    if (!m_view->rootObject()) {
        m_view->setSource(QUrl(QStringLiteral("qrc:/qt/qml/UShellNT/qml/Notice.qml")));
        QQuickItem *root = m_view->rootObject();
        if (!root) {
            for (const QQmlError &e : m_view->errors())
                qCWarning(lcNotices).noquote() << e.toString();
            end(n.id);
            return false;
        }
        connect(root, SIGNAL(dismissed()), &m_hide, SLOT(stop()));
        connect(root, SIGNAL(dismissed()), m_view, SLOT(hide()));
        connect(root, SIGNAL(dismissed()), this, SLOT(clickedShowing()));
        connect(root, SIGNAL(chosen(QString)), this, SLOT(onChosen(QString)));
        if (root->metaObject()->indexOfSignal("openApp()") >= 0)
            connect(root, SIGNAL(openApp()), this, SLOT(onOpenApp()));
    }
    // The one showing is replaced.
    if (!m_showing.isEmpty() && m_showing != n.id)
        end(m_showing);
    m_showing = n.id;
    m_showingApp = n.appId;
    QQuickItem *root = m_view->rootObject();
    root->setProperty("title", title);
    root->setProperty("body", body);
    root->setProperty("kind", k);
    root->setProperty("appName", n.appName);
    root->setProperty("iconUrl", n.iconUrl);
    root->setProperty("actions", actions);
    root->setProperty("canOpenApp", !n.appId.isEmpty() && bool(m_openApp));
    // Last and once: one name change, so one announcement (Notice.qml).
    root->setProperty("spoken", n.appName.isEmpty() ? title : n.appName + QStringLiteral(": ") + title);

    QScreen *screen = QGuiApplication::screenAt(QCursor::pos());
    if (!screen)
        screen = QGuiApplication::primaryScreen();
    placeOn(screen);
    if (!m_view->isVisible()) {
        if (root->metaObject()->indexOfMethod("appear()") >= 0)
            QMetaObject::invokeMethod(root, "appear");
        m_view->show(); // WindowDoesNotAcceptFocus: shown without activating
    }
    m_hide.start(ms > 0 ? ms : m_timeout);
    if (noSound)
        return true;
    // Cards in quick succession: one sound, not a pile of them.
    const qint64 now = m_clock.elapsed();
    if (m_lastSound >= 0 && now - m_lastSound < kSoundGapMs)
        return true;
    m_lastSound = now;
    if (Sounds *sounds = Sounds::instance())
        sounds->play(k == QLatin1String("failed") ? QStringLiteral("dialog-error")
                     : k == QLatin1String("done")  ? QStringLiteral("complete")
                                                   : QStringLiteral("message-new-instant"));
    return true;
}

void Notices::clickedShowing()
{
    end(m_showing);
    answer(QString()); // an offer clicked beside its buttons: unanswered
}

bool Notices::openApp(const QString &appId) const
{
    // "name:<app>": Windows gave no app id, only a name - nothing to start.
    if (appId.isEmpty() || appId == QLatin1String("ushellnt") || appId == QLatin1String("unknown")
        || appId.startsWith(QLatin1String("name:")) || !m_openApp)
        return false;
    return m_openApp(appId);
}

// The app's name or picture clicked: the card goes and the app comes up.
void Notices::onOpenApp()
{
    const QString app = m_showingApp;
    m_hide.stop();
    if (m_view)
        m_view->hide();
    end(m_showing);
    answer(QString());
    openApp(app);
}

void Notices::onChosen(const QString &id)
{
    m_hide.stop();
    if (m_view)
        m_view->hide();
    end(m_showing);
    answer(id);
}

// The notification centre.

int Notices::windowsCap()
{
    const int n = qEnvironmentVariableIntValue("USHELLNT_NOTIFICATIONS_CAP");
    return n > 0 ? n : kWindowsCap;
}

// Windows' list through notifications/1 - only where reading it can work
// (the Store package), or with the provider's stand-in (tests): outside the
// package the provider would only say "store-only", so it is not started.
void Notices::listen()
{
#ifdef Q_OS_WIN
    const bool can = ShellState::packaged();
    m_access = can ? QStringLiteral("not-asked") : QStringLiteral("store-only");
#else
    const bool can = false;
    m_access = QStringLiteral("unsupported");
#endif
    if (!can && qEnvironmentVariableIsEmpty("USHELLNT_NOTIFICATIONS_FAKE"))
        return;
    ServiceRegistry *services = ServiceRegistry::instance();
    QObject *proxy = services ? services->get(m_engine, QStringLiteral("notifications"), 1) : nullptr;
    // The highest version both sides know: 1.1 can take one out of Windows'
    // list, 1.0 (an older provider) only reads it.
    QObject *object = proxy ? proxy->property("replica").value<QObject *>() : nullptr;
    auto *v11 = qobject_cast<NotificationsV1_1Replica *>(object);
    auto *v10 = qobject_cast<NotificationsV1_0Replica *>(object);
    m_replica = v11 ? static_cast<QRemoteObjectReplica *>(v11) : static_cast<QRemoteObjectReplica *>(v10);
    if (!m_replica) {
        qCWarning(lcNotices) << "notifications/1 is not there: Windows' notifications stay out of the centre";
        return;
    }
    auto read = [this] {
        if (!m_replica || m_replica->state() != QRemoteObjectReplica::Valid)
            return;
        const QString access = m_replica->property("access").toString();
        if (!access.isEmpty() && access != m_access) {
            m_access = access;
            emit changed();
        }
        take(m_replica->property("notifications").toList());
    };
    auto hook = [this, &read](auto *replica) {
        using Replica = std::remove_pointer_t<decltype(replica)>;
        connect(replica, &Replica::accessChanged, this, read);
        connect(replica, &Replica::notificationsChanged, this, read);
    };
    connect(m_replica.data(), &QRemoteObjectReplica::stateChanged, this, read);
    if (v11) {
        hook(v11);
        QPointer<NotificationsV1_1Replica> replica(v11);
        m_removeFromWindows = [replica](const QString &id) {
            if (!replica || replica->state() != QRemoteObjectReplica::Valid)
                return false;
            replica->remove(id); // no answer: the list it sends next says what is left
            return true;
        };
    } else {
        hook(v10);
    }
    read();
}

void Notices::removeFromWindows(const QStringList &ids)
{
    if (!m_removeFromWindows)
        return; // a provider of 1.0: Windows' list stays as it is
    for (const QString &id : ids)
        if (m_inWindows.contains(id))
            m_removeFromWindows(id); // not there any more, or refused: the centre let it go anyway
}

// notifications/1.0 or 1.1: both have requestAccess().
static void askProvider(QRemoteObjectReplica *replica)
{
    if (auto *v11 = qobject_cast<NotificationsV1_1Replica *>(replica))
        v11->requestAccess();
    else if (auto *v10 = qobject_cast<NotificationsV1_0Replica *>(replica))
        v10->requestAccess();
}

QString Notices::ruleOf(const QString &appId) const
{
    return m_rules.value(appId, QStringLiteral("show")).toString();
}

void Notices::remember(const QString &id)
{
    m_taken.append(id);
    m_takenSet.insert(id);
    while (m_taken.size() > kTakenCap)
        m_takenSet.remove(m_taken.takeFirst());
}

// What is in Windows' list now (oldest first): the ones not seen before
// come into the centre, newest first, unless their app's rule hides them.
void Notices::take(const QVariantList &windowsNow)
{
    bool changedAny = false;
    m_inWindows.clear(); // what a dismissal may take out of Windows' list
    for (const QVariant &v : windowsNow) {
        const QVariantMap in = v.toMap();
        const QString id = in.value(QStringLiteral("id")).toString();
        if (!id.isEmpty())
            m_inWindows.insert(id);
        if (id.isEmpty() || m_takenSet.contains(id))
            continue;
        remember(id);
        changedAny = true;
        const QString appId = capped(in.value(QStringLiteral("appId")).toString(), 512);
        const QString name = capped(in.value(QStringLiteral("appName")).toString(), kNameMax);
        const QString appName = name.isEmpty() ? capped(appId, kNameMax) : name;
        const QString iconUrl = localPicture(QUrl(in.value(QStringLiteral("iconUrl")).toString())).toString();
        m_apps.insert(appId, QVariantMap{{QStringLiteral("appName"), appName}, {QStringLiteral("iconUrl"), iconUrl}});
        const QString rule = ruleOf(appId);
        if (rule == QLatin1String("hide"))
            continue;
        const bool silent = rule == QLatin1String("silent");
        m_windows.prepend(QVariantMap{
            {QStringLiteral("id"), id},
            {QStringLiteral("appId"), appId},
            {QStringLiteral("appName"), appName},
            {QStringLiteral("iconUrl"), iconUrl},
            {QStringLiteral("title"), capped(in.value(QStringLiteral("title")).toString(), kTitleMax)},
            {QStringLiteral("body"), capped(in.value(QStringLiteral("body")).toString(), kBodyMax)},
            {QStringLiteral("time"), in.value(QStringLiteral("time")).toLongLong()},
            {QStringLiteral("silent"), silent},
            {QStringLiteral("seq"), m_seq++},
        });
        if (!silent)
            ++m_unseen;
    }
    const int cap = windowsCap();
    while (m_windows.size() > cap)
        m_windows.removeLast();
    if (changedAny) {
        save();
        emit changed();
    }
}

QVariantList Notices::centre() const
{
    QList<QVariantMap> all;
    for (const Notice &n : m_history)
        all.append(QVariantMap{{QStringLiteral("id"), n.id},
                    {QStringLiteral("source"), n.appId.isEmpty() ? QStringLiteral("shell") : QStringLiteral("tray")},
                    {QStringLiteral("appId"), n.appId.isEmpty() ? QStringLiteral("ushellnt") : n.appId},
                    {QStringLiteral("appName"), n.appId.isEmpty() ? QStringLiteral("µShellNT") : n.appName},
                    {QStringLiteral("iconUrl"), n.iconUrl.toString()},
                    {QStringLiteral("title"), n.title},
                    {QStringLiteral("body"), n.body},
                    {QStringLiteral("kind"), n.kind},
                    {QStringLiteral("when"), n.when},
                    {QStringLiteral("silent"), false},
                    {QStringLiteral("seq"), n.seq}});
    for (const QVariantMap &w : m_windows) {
        QVariantMap n = w;
        n.insert(QStringLiteral("source"), QStringLiteral("windows"));
        n.insert(QStringLiteral("kind"), QStringLiteral("info"));
        n.insert(QStringLiteral("when"), QDateTime::fromMSecsSinceEpoch(w.value(QStringLiteral("time")).toLongLong()));
        n.remove(QStringLiteral("time"));
        all.append(n);
    }
    // By arrival, not by the time on it: a clock moved back must not sink
    // a new one below old ones.
    std::stable_sort(all.begin(), all.end(), [](const QVariantMap &a, const QVariantMap &b) {
        return a.value(QStringLiteral("seq")).toLongLong() > b.value(QStringLiteral("seq")).toLongLong();
    });
    QVariantList out;
    for (const QVariantMap &n : std::as_const(all))
        out.append(n);
    return out;
}

QVariantList Notices::search(const QString &text) const
{
    const QStringList words = text.simplified().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    const QVariantList all = centre();
    if (words.isEmpty())
        return all;
    QVariantList out;
    for (const QVariant &v : all) {
        const QVariantMap n = v.toMap();
        const QString hay = n.value(QStringLiteral("appName")).toString() + QLatin1Char(' ') + n.value(QStringLiteral("title")).toString()
                            + QLatin1Char(' ') + n.value(QStringLiteral("body")).toString();
        if (std::all_of(words.cbegin(), words.cend(), [&](const QString &w) { return hay.contains(w, Qt::CaseInsensitive); }))
            out.append(n);
    }
    return out;
}

QVariantList Notices::apps() const
{
    QVariantList out;
    for (auto it = m_apps.cbegin(); it != m_apps.cend(); ++it) {
        QVariantMap app = it.value().toMap();
        app.insert(QStringLiteral("appId"), it.key());
        app.insert(QStringLiteral("rule"), ruleOf(it.key()));
        out.append(app);
    }
    std::sort(out.begin(), out.end(), [](const QVariant &a, const QVariant &b) {
        return a.toMap().value(QStringLiteral("appName")).toString().compare(b.toMap().value(QStringLiteral("appName")).toString(),
                                                                             Qt::CaseInsensitive)
               < 0;
    });
    return out;
}

// Windows' question needs a single-threaded apartment with a window to
// belong to: this, the GUI thread (Qt's Windows platform makes it one), not
// the provider's process, which has neither. Asked without waiting; the
// answer comes on a thread of Windows', then the provider reads again
// (its requestAccess() only re-reads). The stand-in (tests) has the
// provider "ask".
void Notices::requestAccess()
{
    if (!m_replica || m_access != QLatin1String("not-asked"))
        return;
#ifdef Q_OS_WIN
    if (qEnvironmentVariableIsEmpty("USHELLNT_NOTIFICATIONS_FAKE")) {
        if (m_asking)
            return; // Windows' question is up already
        QPointer<Notices> self(this);
        auto reread = [self] {
            if (!self)
                return;
            self->m_asking = false;
            if (self->m_replica)
                askProvider(self->m_replica);
        };
        try {
            namespace wunm = winrt::Windows::UI::Notifications::Management;
            if (!winrt::Windows::Foundation::Metadata::ApiInformation::IsTypePresent(
                    L"Windows.UI.Notifications.Management.UserNotificationListener"))
                return;
            m_asking = true;
            wunm::UserNotificationListener::Current().RequestAccessAsync().Completed(
                [reread](const winrt::Windows::Foundation::IAsyncOperation<wunm::UserNotificationListenerAccessStatus> &,
                         winrt::Windows::Foundation::AsyncStatus) {
                    // Nothing may throw out of here (a thread of Windows'): only queued.
                    if (QCoreApplication *app = QCoreApplication::instance())
                        QMetaObject::invokeMethod(app, reread, Qt::QueuedConnection);
                });
        } catch (const winrt::hresult_error &e) {
            m_asking = false;
            qCWarning(lcNotices, "asking Windows for the notifications: 0x%08x", unsigned(e.code()));
        }
        return;
    }
#endif
    askProvider(m_replica);
}

bool Notices::setRule(const QString &appId, const QString &rule)
{
    static const QStringList rules = {QStringLiteral("show"), QStringLiteral("silent"), QStringLiteral("hide")};
    if (appId.isEmpty() || !rules.contains(rule))
        return false;
    if (rule == QLatin1String("show"))
        m_rules.remove(appId);
    else
        m_rules.insert(appId, rule);
    saveRules();
    if (rule == QLatin1String("hide")) {
        m_windows.erase(std::remove_if(m_windows.begin(), m_windows.end(),
                                       [&](const QVariantMap &n) { return n.value(QStringLiteral("appId")).toString() == appId; }),
                        m_windows.end());
    } else {
        for (QVariantMap &n : m_windows)
            if (n.value(QStringLiteral("appId")).toString() == appId)
                n.insert(QStringLiteral("silent"), rule == QLatin1String("silent"));
    }
    if (!m_apps.contains(appId))
        m_apps.insert(appId, QVariantMap{{QStringLiteral("appName"), appId}, {QStringLiteral("iconUrl"), QString()}});
    save();
    flush(); // the user's say: on the disk now
    emit changed();
    return true;
}

void Notices::refresh()
{
    if (m_replica && m_access == QLatin1String("allowed"))
        askProvider(m_replica); // allowed already: it only reads again
}

void Notices::seen()
{
    if (m_unseen == 0)
        return;
    m_unseen = 0;
    save();
    emit changed();
}

bool Notices::forget(const QString &id)
{
    const auto own = m_history.size();
    m_history.erase(std::remove_if(m_history.begin(), m_history.end(), [&](const Notice &n) { return n.id == id; }), m_history.end());
    if (m_history.size() != own)
        end(id); // no longer the one on screen
    const auto windows = m_windows.size();
    m_windows.erase(std::remove_if(m_windows.begin(), m_windows.end(),
                                   [&](const QVariantMap &n) { return n.value(QStringLiteral("id")).toString() == id; }),
                    m_windows.end());
    if (m_history.size() == own && m_windows.size() == windows)
        return false;
    save();
    flush(); // taken away: off the disk now, too
    emit changed();
    if (m_windows.size() != windows)
        removeFromWindows({id}); // after: gone here whatever Windows says
    return true;
}

void Notices::clear()
{
    for (const Notice &n : std::as_const(m_history))
        end(n.id);
    m_history.clear();
    QStringList windowsIds; // Windows' ones only: the shell's own never go to Windows
    for (const QVariantMap &w : std::as_const(m_windows))
        windowsIds << w.value(QStringLiteral("id")).toString();
    m_windows.clear();
    m_unseen = 0;
    save();
    flush(); // taken away: off the disk now, too
    emit changed();
    removeFromWindows(windowsIds); // after: gone here whatever Windows says
}

void Notices::load()
{
    const QJsonObject o = readJson(historyFile());
    // Read as it would have been taken: the same caps, local pictures only.
    for (const QJsonValue &v : o.value(QStringLiteral("items")).toArray()) {
        if (m_windows.size() >= windowsCap())
            break;
        const QJsonObject in = v.toObject();
        const QString id = in.value(QStringLiteral("id")).toString();
        if (id.isEmpty())
            continue;
        m_windows.append(QVariantMap{
            {QStringLiteral("id"), id},
            {QStringLiteral("appId"), capped(in.value(QStringLiteral("appId")).toString(), 512)},
            {QStringLiteral("appName"), capped(in.value(QStringLiteral("appName")).toString(), kNameMax)},
            {QStringLiteral("iconUrl"), localPicture(QUrl(in.value(QStringLiteral("iconUrl")).toString())).toString()},
            {QStringLiteral("title"), capped(in.value(QStringLiteral("title")).toString(), kTitleMax)},
            {QStringLiteral("body"), capped(in.value(QStringLiteral("body")).toString(), kBodyMax)},
            {QStringLiteral("time"), qint64(in.value(QStringLiteral("time")).toDouble())},
            {QStringLiteral("silent"), in.value(QStringLiteral("silent")).toBool()},
        });
    }
    // The file is newest first, in the order they reached the shell.
    const qint64 kept = m_windows.size();
    for (qint64 i = 0; i < kept; ++i)
        m_windows[i].insert(QStringLiteral("seq"), kept - i);
    m_seq = kept + 1;
    for (const QJsonValue &v : o.value(QStringLiteral("taken")).toArray())
        remember(v.toString());
    const QJsonObject apps = o.value(QStringLiteral("apps")).toObject();
    for (auto it = apps.constBegin(); it != apps.constEnd(); ++it) {
        const QJsonObject app = it.value().toObject();
        m_apps.insert(it.key(), QVariantMap{
            {QStringLiteral("appName"), capped(app.value(QStringLiteral("appName")).toString(), kNameMax)},
            {QStringLiteral("iconUrl"), localPicture(QUrl(app.value(QStringLiteral("iconUrl")).toString())).toString()}});
    }
    m_unseen = qMax(0, o.value(QStringLiteral("unseen")).toInt());
    // The user's own rules: a broken file falls back to its last good copy
    // (StateFile), and the user is told rather than finding them gone.
    m_rules = StateFile::loadJson(rulesFile(), QStringLiteral("notification rules"))
                  .json.value(QStringLiteral("rules")).toObject().toVariantMap();
    m_apps = prunedApps(m_apps, m_windows, m_rules); // a file from before the map was kept short
}

QVariantMap Notices::prunedApps(const QVariantMap &apps, const QList<QVariantMap> &windows, const QVariantMap &rules, int cap)
{
    // Who refers to what: a rule first (the user set it - it stays listed
    // to be changed back), then the kept notifications, newest first.
    QStringList order;
    QSet<QString> seen;
    auto add = [&](const QString &appId) {
        if (!appId.isEmpty() && apps.contains(appId) && !seen.contains(appId)) {
            seen.insert(appId);
            order.append(appId);
        }
    };
    for (auto it = rules.cbegin(); it != rules.cend(); ++it)
        add(it.key());
    for (const QVariantMap &n : windows)
        add(n.value(QStringLiteral("appId")).toString());
    QVariantMap out;
    for (const QString &appId : std::as_const(order)) {
        if (cap > 0 && out.size() >= cap)
            break;
        out.insert(appId, apps.value(appId));
    }
    return out;
}

void Notices::save()
{
    m_apps = prunedApps(m_apps, m_windows, m_rules);
    m_dirty = true;
    // Not restarted by every change: a steady stream is still written once
    // per kSaveDelayMs, never held back for ever.
    if (!m_saveTimer.isActive())
        m_saveTimer.start();
}

void Notices::flush()
{
    if (m_dirty)
        saveNow();
}

// Only once something of Windows' was read: the shell's own notices live in
// memory, and a shell that never read Windows' list writes nothing.
void Notices::saveNow()
{
    m_saveTimer.stop();
    m_dirty = false;
    if (m_taken.isEmpty() && m_apps.isEmpty() && !QFile::exists(historyFile()))
        return;
    QJsonArray items;
    for (const QVariantMap &n : m_windows) {
        QJsonObject item = QJsonObject::fromVariantMap(n);
        item.remove(QStringLiteral("seq")); // the file's own order says it
        items.append(item);
    }
    writeJson(historyFile(), QJsonObject{{QStringLiteral("items"), items},
                                         {QStringLiteral("taken"), QJsonArray::fromStringList(m_taken)},
                                         {QStringLiteral("apps"), QJsonObject::fromVariantMap(m_apps)},
                                         {QStringLiteral("unseen"), m_unseen}});
    ++m_writes;
}

// The user's settings file keeps anything else in it.
void Notices::saveRules() const
{
    QJsonObject o = readJson(rulesFile());
    o.insert(QStringLiteral("rules"), QJsonObject::fromVariantMap(m_rules));
    // Whole or not at all, with a last good copy to fall back to.
    StateFile::saveJson(rulesFile(), o, true, QJsonDocument::Compact);
}
