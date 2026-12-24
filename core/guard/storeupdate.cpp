// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "storeupdate.h"

#include "shellstate.h"

#include <QMetaObject>
#include <QObject>
#include <QPointer>

#include <thread>

#if defined(Q_OS_WIN) && !defined(USHELLNT_EDITION_GITHUB)
#  define USHELLNT_STORE_UPDATE 1
#  include <windows.h>
#  include <winrt/Windows.Foundation.h>
#  include <winrt/Windows.Foundation.Collections.h>
#  include <winrt/Windows.Services.Store.h>
#endif

namespace StoreUpdate {

namespace {

// `context` was taken on its own thread (a QPointer made on the worker
// from a raw pointer could already dangle).
void answer(const QPointer<QObject> &context, const std::function<void(Result, const QString &)> &done, Result result,
            const QString &why)
{
    QObject *target = context.data();
    if (!target)
        return;
    QMetaObject::invokeMethod(
        target,
        [context, done, result, why] {
            if (context)
                done(result, why);
        },
        Qt::QueuedConnection);
}

#ifdef USHELLNT_STORE_UPDATE
// Blocks (a worker thread only): the Store's answer, or Installing once the
// install has begun - Windows usually ends the process before get() returns.
Result ask(QString *why)
{
    using namespace winrt::Windows::Services::Store;
    try {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
    } catch (const winrt::hresult_error &) {
        // Initialised already on this thread.
    }
    try {
        const StoreContext context = StoreContext::GetDefault();
        const auto updates = context.GetAppAndOptionalStorePackageUpdatesAsync().get();
        if (updates.Size() == 0)
            return Result::Nothing;
        const StorePackageUpdateResult result = context.TrySilentDownloadAndInstallStorePackageUpdatesAsync(updates).get();
        switch (result.OverallState()) {
        case StorePackageUpdateState::Completed:
            // Installed and we are still here: Windows ends us next (or
            // registers the new version when nothing of the package runs).
            return Result::Installing;
        case StorePackageUpdateState::Canceled:
            *why = QStringLiteral("cancelled");
            return Result::Failed;
        case StorePackageUpdateState::ErrorLowBattery:
            *why = QStringLiteral("the battery is low");
            return Result::Failed;
        case StorePackageUpdateState::ErrorWiFiRecommended:
        case StorePackageUpdateState::ErrorWiFiRequired:
            *why = QStringLiteral("the Store waits for Wi-Fi");
            return Result::Failed;
        default:
            *why = QStringLiteral("the Store's state %1").arg(int(result.OverallState()));
            return Result::Failed;
        }
    } catch (const winrt::hresult_error &e) {
        *why = QString::fromWCharArray(e.message().c_str());
        return Result::Failed;
    }
}
#endif

} // namespace

void installStaged(QObject *contextObject, const std::function<void(Result, const QString &)> &done)
{
    const QPointer<QObject> context(contextObject);
    const QByteArray fake = qgetenv("USHELLNT_STORE_UPDATE_FAKE");
    if (!fake.isEmpty()) {
        const Result r = fake == "installing" ? Result::Installing
                         : fake == "nothing"  ? Result::Nothing
                                              : Result::Failed;
        answer(context, done, r, r == Result::Failed ? QStringLiteral("pretended (USHELLNT_STORE_UPDATE_FAKE)") : QString());
        return;
    }
#ifdef USHELLNT_STORE_UPDATE
    if (!ShellState::packaged()) {
        answer(context, done, Result::Unsupported, QStringLiteral("not running from the Store's package"));
        return;
    }
    std::thread([context, done] {
        QString why;
        const Result r = ask(&why);
        answer(context, done, r, why);
    }).detach();
#else
    answer(context, done, Result::Unsupported, QStringLiteral("this edition has no Store updates"));
#endif
}

QString name(Result result)
{
    switch (result) {
    case Result::Installing:
        return QStringLiteral("installing");
    case Result::Nothing:
        return QStringLiteral("nothing to install");
    case Result::Failed:
        return QStringLiteral("failed");
    case Result::Unsupported:
        return QStringLiteral("not supported here");
    }
    return QString();
}

} // namespace StoreUpdate
