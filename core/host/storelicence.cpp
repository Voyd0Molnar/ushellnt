// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "storelicence.h"

#include "caller.h"

#include "shellstate.h"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTimeZone>
#include <QTimer>
#include <QWindow>

#ifdef Q_OS_WIN
// IInitializeWithWindow is a classic COM interface: <unknwn.h> before
// C++/WinRT's headers lets as<>() query for it.
#  include <unknwn.h>
#  include <windows.h>
#  include <shobjidl_core.h>
#  include <chrono>
#  include <thread>
#  include <winrt/Windows.Foundation.h>
#  include <winrt/Windows.Foundation.Collections.h>
#  include <winrt/Windows.Services.Store.h>
#endif

Q_LOGGING_CATEGORY(lcStore, "ushellnt.store")

namespace {

QString g_lastRequest;

bool faked()
{
    return qEnvironmentVariableIsSet("USHELLNT_STORE_FAKE");
}

#ifdef Q_OS_WIN
using namespace winrt::Windows::Services::Store;

void initApartment()
{
    try {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
    } catch (const winrt::hresult_error &) {
        // Already initialised on this thread: fine.
    }
}

// A desktop app's Store dialogs need an owner window (no CoreWindow).
void giveWindow(const StoreContext &context, quintptr window)
{
    if (!window)
        return;
    if (auto init = context.try_as<::IInitializeWithWindow>())
        init->Initialize(reinterpret_cast<HWND>(window));
}
#endif

} // namespace

struct StoreLicence::Watch
{
#ifdef Q_OS_WIN
    StoreContext context{nullptr};
    winrt::event_token token{};
#endif
};

StoreLicence *StoreLicence::instance()
{
    static QPointer<StoreLicence> self;
    if (!self) {
        self = new StoreLicence(QCoreApplication::instance());
        self->watch();
        self->refresh();
    }
    return self;
}

StoreLicence::StoreLicence(QObject *parent) : QObject(parent) {}

StoreLicence::~StoreLicence()
{
#ifdef Q_OS_WIN
    if (m_watch && m_watch->context) {
        try {
            m_watch->context.OfflineLicensesChanged(m_watch->token);
        } catch (const winrt::hresult_error &) {
        }
    }
#endif
    delete m_watch;
}

QString StoreLicence::way() const
{
    if (faked())
        return QStringLiteral("fake");
#ifdef Q_OS_WIN
    return ShellState::packaged() ? QStringLiteral("store") : QString();
#else
    return QString();
#endif
}

bool StoreLicence::canRate() const
{
    return m_state == QLatin1String("full") || m_state == QLatin1String("trial") || m_state == QLatin1String("inactive");
}

bool StoreLicence::canBuy() const
{
    return m_state == QLatin1String("trial") && !m_storeId.isEmpty();
}

int StoreLicence::answerTimeoutMs()
{
    bool ok = false;
    const int ms = qEnvironmentVariableIntValue("USHELLNT_STORE_TIMEOUT_MS", &ok);
    return ok && ms > 0 ? ms : 15000;
}

QString StoreLicence::lastRequest()
{
    return g_lastRequest;
}

QString StoreLicence::describe() const
{
    QString line;
    if (m_state == QLatin1String("none"))
        line = QStringLiteral("not from the Microsoft Store (a build of its own)");
    else if (m_state == QLatin1String("sideloaded"))
        line = QStringLiteral("a package installed outside the Microsoft Store - no Store licence");
    else if (m_state == QLatin1String("full"))
        line = QStringLiteral("from the Microsoft Store, licence active");
    else if (m_state == QLatin1String("trial"))
        line = m_trialDays < 0 ? QStringLiteral("from the Microsoft Store, trial (no end date)")
                               : QStringLiteral("from the Microsoft Store, trial (%1 days left)").arg(m_trialDays);
    else if (m_state == QLatin1String("inactive"))
        line = QStringLiteral("from the Microsoft Store, licence not active - nothing is limited");
    else if (m_state == QLatin1String("unavailable"))
        line = QStringLiteral("the Microsoft Store could not be asked: ") + m_error;
    else
        return QStringLiteral("not known yet");
    if (!m_storeId.isEmpty())
        line += QStringLiteral("; Store id ") + m_storeId;
    if (m_expires.isValid())
        line += QStringLiteral("; ends ") + m_expires.toString(Qt::ISODate);
    if (m_updates > 0)
        line += QStringLiteral("; %1 update(s) waiting in the Store").arg(m_updates);
    return line;
}

void StoreLicence::refresh()
{
    if (m_busy) {
        m_again = true;
        return;
    }
    m_busy = true;
    emit changed();

    // Offline the Store may not answer for a long time: said so, nothing
    // waits for it (an answer that comes later is still taken - finish()).
    const int asked = ++m_asked;
    QTimer::singleShot(answerTimeoutMs(), this, [this, asked] {
        if (!m_busy || asked != m_asked)
            return;
        qCWarning(lcStore) << "no answer from the Microsoft Store after" << answerTimeoutMs() << "ms";
        m_state = QStringLiteral("unavailable");
        m_error = QStringLiteral("no answer from the Microsoft Store (offline?)");
        m_busy = false; // asked again, a new reading may start
        emit changed();
        if (m_again) {
            m_again = false;
            refresh();
        }
    });

    if (faked()) {
        // Later, like the real one: the page sees busy first. "answerMs":
        // an offline Store's late answer.
        const int late = QJsonDocument::fromJson(qgetenv("USHELLNT_STORE_FAKE")).object().value(QStringLiteral("answerMs")).toInt();
        QTimer::singleShot(qMax(0, late), this, [this] { readFake(); });
        return;
    }

#ifdef Q_OS_WIN
    if (!ShellState::packaged()) {
        QTimer::singleShot(0, this, [this] { finish(Reading{QStringLiteral("none")}); });
        return;
    }
    QPointer<StoreLicence> self(this);
    std::thread([self] {
        initApartment();
        Reading r;
        try {
            const StoreContext context = StoreContext::GetDefault();
            const StoreAppLicense licence = context.GetAppLicenseAsync().get();
            const QString sku = QString::fromWCharArray(licence.SkuStoreId().c_str());
            // The Store id a purchase needs; a sideloaded package's is not
            // known to the Store (an error here, not a failure).
            QString storeId;
            try {
                const StoreProductResult product = context.GetStoreProductForCurrentAppAsync().get();
                if (product.Product())
                    storeId = QString::fromWCharArray(product.Product().StoreId().c_str());
                else
                    qCDebug(lcStore) << "the Store does not know this app: 0x" << Qt::hex << quint32(product.ExtendedError().value);
            } catch (const winrt::hresult_error &e) {
                qCDebug(lcStore).noquote() << "Store product:" << QString::fromWCharArray(e.message().c_str());
            }
            if (storeId.isEmpty() && !sku.isEmpty())
                storeId = sku.section(QLatin1Char('/'), 0, 0); // "9N.../0010"
            r.storeId = storeId;

            if (sku.isEmpty() && storeId.isEmpty())
                r.state = QStringLiteral("sideloaded");
            else if (!licence.IsActive())
                r.state = QStringLiteral("inactive");
            else if (licence.IsTrial())
                r.state = QStringLiteral("trial");
            else
                r.state = QStringLiteral("full");

            if (r.state == QLatin1String("trial")) {
                const auto left = licence.TrialTimeRemaining();
                // A trial with no end reports a time span of centuries.
                if (left < std::chrono::hours(24 * 365 * 10)) {
                    const auto hours = std::chrono::duration_cast<std::chrono::hours>(left).count();
                    r.trialDays = int(qMax<qint64>(0, (hours + 23) / 24));
                }
            }
            const winrt::Windows::Foundation::DateTime end = licence.ExpirationDate();
            if (end != winrt::Windows::Foundation::DateTime{} && r.state != QLatin1String("sideloaded")) {
                const QDateTime when = QDateTime::fromSecsSinceEpoch(qint64(winrt::clock::to_time_t(end)), QTimeZone::UTC);
                if (when.date().year() < 3000) // a licence that never ends: year 9999
                    r.expires = when;
            }

            if (r.state != QLatin1String("sideloaded")) {
                try {
                    r.updates = int(context.GetAppAndOptionalStorePackageUpdatesAsync().get().Size());
                } catch (const winrt::hresult_error &e) {
                    qCDebug(lcStore).noquote() << "Store updates:" << QString::fromWCharArray(e.message().c_str());
                }
            }
        } catch (const winrt::hresult_error &e) {
            r = Reading{};
            r.state = QStringLiteral("unavailable");
            r.error = QString::fromWCharArray(e.message().c_str());
        }
        winrt::uninit_apartment();
        // From a thread that may outlive the application (the exit does not wait for it).
        if (QCoreApplication *app = QCoreApplication::instance())
            QMetaObject::invokeMethod(app, [self, r] {
                if (self)
                    self->finish(r);
            },
            Qt::QueuedConnection);
    }).detach();
#else
    QTimer::singleShot(0, this, [this] { finish(Reading{QStringLiteral("none")}); });
#endif
}

void StoreLicence::readFake()
{
    const QByteArray value = qgetenv("USHELLNT_STORE_FAKE");
    Reading r;
    const QJsonObject o = QJsonDocument::fromJson(value).object();
    if (value.trimmed() == "none" || o.isEmpty()) {
        r.state = QStringLiteral("none");
    } else if (o.value(QStringLiteral("sideloaded")).toBool()) {
        r.state = QStringLiteral("sideloaded");
    } else {
        if (!o.value(QStringLiteral("active")).toBool(true))
            r.state = QStringLiteral("inactive");
        else if (o.value(QStringLiteral("trial")).toBool())
            r.state = QStringLiteral("trial");
        else
            r.state = QStringLiteral("full");
        if (r.state == QLatin1String("trial"))
            r.trialDays = o.value(QStringLiteral("trialDays")).toInt(-1);
        r.expires = QDateTime::fromString(o.value(QStringLiteral("expires")).toString(), Qt::ISODate);
        r.storeId = o.value(QStringLiteral("storeId")).toString();
        r.updates = o.value(QStringLiteral("updates")).toInt();
    }
    finish(r);
}

void StoreLicence::finish(const Reading &r)
{
    if (!r.error.isEmpty())
        qCWarning(lcStore).noquote() << "the Microsoft Store:" << r.error;
    m_state = r.state;
    m_trialDays = r.trialDays;
    m_expires = r.expires;
    m_storeId = r.storeId;
    m_updates = r.updates;
    m_error = r.error;
    m_busy = false;
    emit changed();
    if (m_again) {
        m_again = false;
        refresh();
    }
}

// Windows says the licence changed (bought, a trial ended, gone offline
// and back): read it again.
void StoreLicence::watch()
{
#ifdef Q_OS_WIN
    if (faked() || !ShellState::packaged() || m_watch)
        return;
    m_watch = new Watch;
    try {
        m_watch->context = StoreContext::GetDefault();
        QPointer<StoreLicence> self(this);
        m_watch->token = m_watch->context.OfflineLicensesChanged([self](const StoreContext &, const winrt::Windows::Foundation::IInspectable &) {
            // From a thread that may outlive the application (the exit does not wait for it).
            if (QCoreApplication *app = QCoreApplication::instance())
                QMetaObject::invokeMethod(app, [self] {
                    if (self)
                        self->refresh();
                },
                Qt::QueuedConnection);
        });
    } catch (const winrt::hresult_error &e) {
        qCDebug(lcStore).noquote() << "licence changes not watched:" << QString::fromWCharArray(e.message().c_str());
        m_watch->context = nullptr;
    }
#endif
}

quintptr StoreLicence::windowHandle(QObject *from)
{
    QWindow *window = nullptr;
    if (auto *item = qobject_cast<QQuickItem *>(from))
        window = item->window();
    else if (auto *w = qobject_cast<QWindow *>(from))
        window = w;
    if (!window)
        window = QGuiApplication::focusWindow();
    if (!window) {
        const QWindowList windows = QGuiApplication::topLevelWindows();
        for (QWindow *w : windows)
            if (w->isVisible()) {
                window = w;
                break;
            }
    }
    return window ? quintptr(window->winId()) : 0;
}

void StoreLicence::rate(QObject *from)
{
    USHELLNT_INTERNAL_ONLY();
    if (!canRate())
        return;
    if (faked()) {
        g_lastRequest = QStringLiteral("rate");
        return;
    }
#ifdef Q_OS_WIN
    const quintptr window = windowHandle(from);
    std::thread([window] {
        initApartment();
        try {
            const StoreContext context = StoreContext::GetDefault();
            giveWindow(context, window);
            const StoreRateAndReviewResult result = context.RequestRateAndReviewAppAsync().get();
            qCDebug(lcStore) << "rate and review:" << int(result.Status());
        } catch (const winrt::hresult_error &e) {
            qCWarning(lcStore).noquote() << "rate and review:" << QString::fromWCharArray(e.message().c_str());
        }
        winrt::uninit_apartment();
    }).detach();
#else
    Q_UNUSED(from)
#endif
}

void StoreLicence::buy(QObject *from)
{
    USHELLNT_INTERNAL_ONLY();
    if (!canBuy())
        return;
    if (faked()) {
        g_lastRequest = QStringLiteral("buy ") + m_storeId;
        // As a purchase would: the trial becomes the full licence.
        QJsonObject o = QJsonDocument::fromJson(qgetenv("USHELLNT_STORE_FAKE")).object();
        o.insert(QStringLiteral("trial"), false);
        o.insert(QStringLiteral("active"), true);
        qputenv("USHELLNT_STORE_FAKE", QJsonDocument(o).toJson(QJsonDocument::Compact));
        refresh();
        return;
    }
#ifdef Q_OS_WIN
    const quintptr window = windowHandle(from);
    const std::wstring storeId = m_storeId.toStdWString();
    QPointer<StoreLicence> self(this);
    std::thread([self, window, storeId] {
        initApartment();
        try {
            const StoreContext context = StoreContext::GetDefault();
            giveWindow(context, window);
            const StorePurchaseResult result = context.RequestPurchaseAsync(storeId).get();
            qCDebug(lcStore) << "purchase:" << int(result.Status());
        } catch (const winrt::hresult_error &e) {
            qCWarning(lcStore).noquote() << "purchase:" << QString::fromWCharArray(e.message().c_str());
        }
        winrt::uninit_apartment();
        // Whatever came of it, the licence as it is now.
        // From a thread that may outlive the application (the exit does not wait for it).
        if (QCoreApplication *app = QCoreApplication::instance())
            QMetaObject::invokeMethod(app, [self] {
                if (self)
                    self->refresh();
            },
            Qt::QueuedConnection);
    }).detach();
#else
    Q_UNUSED(from)
#endif
}
