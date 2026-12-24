// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QDateTime>
#include <QObject>
#include <QString>

// The app's licence as the Microsoft Store tells it, and the Store's own
// buttons (rate, buy). The Store signs, updates and sells the app: there is
// no licence or update code of our own, only this reading of it.
//
// - From the Store's package (ShellState::packaged()): Windows.Services.
//   Store.StoreContext through C++/WinRT on a worker thread (get() must not
//   block the UI thread): GetAppLicenseAsync (active, trial, the trial's
//   time left, expiry), GetStoreProductForCurrentAppAsync (the Store id a
//   purchase needs), GetAppAndOptionalStorePackageUpdatesAsync (updates
//   waiting - read only, the Store installs them itself). The licence is
//   read again when Windows says it changed (OfflineLicensesChanged). The
//   Store's dialogs (rate, buy) need a window: a desktop app hands its
//   handle to StoreContext through IInitializeWithWindow.
// - A package installed outside the Store (sideloaded, Developer Mode): the
//   licence carries no Store SKU and the Store does not know the app -
//   "sideloaded", said plainly, nothing to buy.
// - Not packaged (a build of one's own) and elsewhere: "none", no error.
//
// USHELLNT_STORE_FAKE stands in for all of it in tests: a JSON object
// {"active", "trial", "trialDays", "expires" (ISO date), "storeId",
// "updates", "sideloaded", "answerMs" (the answer that late, as from an
// offline Store)} or "none". rate() and buy() are noted
// (lastRequest()); buy() turns a trial into a full licence in the variable,
// as a purchase would. Nothing is asked of the Store then.
//
// Offline (no network, no Store account) the Store may take long or not
// answer at all: the reading runs on its own thread and nothing waits for
// it; after answerTimeoutMs() without an answer the state is "unavailable"
// ("no answer from the Microsoft Store"), and an answer that still comes
// later is taken as usual. USHELLNT_STORE_TIMEOUT_MS changes the wait
// (tests).
//
// What an inactive or expired licence changes is NOT decided (the price
// model is the maintainer's call): restricted() is false, always, and
// nothing in the shell reads the licence to limit anything.
class StoreLicence : public QObject
{
    Q_OBJECT
    // "" until known, then:
    //   none        not from the Store's package (a build of one's own)
    //   sideloaded  a package installed outside the Store
    //   full        from the Store, licence active
    //   trial       from the Store, a trial (trialDays left; -1: no end)
    //   inactive    from the Store, the licence not active (or expired)
    //   unavailable the Store could not be asked (error says why)
    Q_PROPERTY(QString state READ state NOTIFY changed)
    Q_PROPERTY(int trialDays READ trialDays NOTIFY changed)
    // When the licence ends (invalid: it does not).
    Q_PROPERTY(QDateTime expires READ expires NOTIFY changed)
    // The app's Store id ("9N...") when the Store knows the app.
    Q_PROPERTY(QString storeId READ storeId NOTIFY changed)
    // Updates the Store has for the app (0: none known).
    Q_PROPERTY(int updates READ updates NOTIFY changed)
    // The Store's dialogs can be asked for: rate always (from the Store),
    // buy only during a trial with a Store id.
    Q_PROPERTY(bool canRate READ canRate NOTIFY changed)
    Q_PROPERTY(bool canBuy READ canBuy NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    // "store", "fake" or "" (not packaged).
    Q_PROPERTY(QString way READ way CONSTANT)
    Q_PROPERTY(QString error READ error NOTIFY changed)

public:
    static StoreLicence *instance();

    QString state() const { return m_state; }
    int trialDays() const { return m_trialDays; }
    QDateTime expires() const { return m_expires; }
    QString storeId() const { return m_storeId; }
    int updates() const { return m_updates; }
    bool canRate() const;
    bool canBuy() const;
    bool busy() const { return m_busy; }
    QString way() const;
    QString error() const { return m_error; }

    // The one place a licence could ever limit the shell. Not decided: what
    // an inactive or expired licence (or a trial's end) changes is the
    // maintainer's call (ARCHITECTURE.md, "Packaging"). Until then: false,
    // whatever the Store says - nothing is enforced.
    static bool restricted() { return false; }

    // One line for `ushellnt msg store`.
    QString describe() const;

    // From the fake: "rate" or "buy <storeId>" (tests).
    static QString lastRequest();

    Q_INVOKABLE void refresh();
    // How long a reading may take before it is called unavailable.
    static int answerTimeoutMs();
    // The Store's own dialogs, over the window `from` is in (a QQuickItem or
    // a QWindow; else the window that has the focus).
    Q_INVOKABLE void rate(QObject *from = nullptr);
    Q_INVOKABLE void buy(QObject *from = nullptr);

signals:
    void changed();

private:
    explicit StoreLicence(QObject *parent = nullptr);
    ~StoreLicence() override;
    struct Reading {
        QString state;
        int trialDays = -1;
        QDateTime expires;
        QString storeId;
        int updates = 0;
        QString error;
    };
    void finish(const Reading &r);
    void readFake();
    void watch();
    static quintptr windowHandle(QObject *from);

    QString m_state;
    int m_trialDays = -1;
    QDateTime m_expires;
    QString m_storeId;
    int m_updates = 0;
    QString m_error;
    bool m_busy = false;
    // Asked again while reading (the fake set anew, the licence changed):
    // the answer on its way may be older than the ask - read once more.
    bool m_again = false;
    // Which reading the answer timeout belongs to (a newer one has its own).
    int m_asked = 0;
    struct Watch;
    Watch *m_watch = nullptr; // OfflineLicensesChanged (Windows, packaged)
};
