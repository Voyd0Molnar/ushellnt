// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "modes.h"

#include "host.h"
#include "hermetic.h"
#include "shellstate.h"
#include "statefile.h"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QUrl>
#include <QUuid>

#ifdef Q_OS_WIN
#  include <windows.h>
#  include <powrprof.h>
#  include <shellapi.h>
#else
#  include <csignal>
#  include <sys/prctl.h>
#endif

Q_LOGGING_CATEGORY(lcModes, "ushellnt.modes")

namespace {

Modes *g_instance = nullptr;

QString dryRunFile()
{
    return Hermetic::file("USHELLNT_MODES_DRYRUN", QStringLiteral("modes.log"));
}

QString stateFile()
{
    return QDir(ShellState::dir()).absoluteFilePath(QStringLiteral("mode.json"));
}

#ifdef Q_OS_WIN
// Windows' own plans: High performance, Balanced, Power saver.
const QString kPerformance = QStringLiteral("8c5e7fda-e8bf-4a96-9a85-a6e23a8c635c");

QString planName(const QString &guid)
{
    if (guid == kPerformance)
        return QCoreApplication::translate("Modes", "High performance");
    if (guid == QLatin1String("381b4222-f694-41f0-9685-ff5bb260df2e"))
        return QCoreApplication::translate("Modes", "Balanced");
    if (guid == QLatin1String("a1841308-3541-4fab-bc81-f71556f20b4a"))
        return QCoreApplication::translate("Modes", "Power saver");
    return guid;
}
#else
const QString kPerformance = QStringLiteral("performance");

QString planName(const QString &plan)
{
    return plan;
}

QString powerprofilesctl(const QStringList &args, bool *ok)
{
    QProcess p;
    p.start(QStringLiteral("powerprofilesctl"), args);
    *ok = p.waitForFinished(3000) && p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0;
    if (!*ok)
        p.kill();
    return QString::fromUtf8(p.readAllStandardOutput()).trimmed();
}
#endif

} // namespace

Modes::Modes(Host *host) : QObject(host), m_host(host)
{
    g_instance = this;
    m_untilTimer.setSingleShot(true);
    connect(&m_untilTimer, &QTimer::timeout, this, &Modes::checkUntil);
    restoreAfterCrash();
}

Modes::~Modes()
{
    end(); // a shell that quits in a mode gives everything back
    if (g_instance == this)
        g_instance = nullptr;
}

Modes *Modes::instance()
{
    return g_instance;
}

QStringList Modes::names()
{
    return {QStringLiteral("cinema"), QStringLiteral("game"), QStringLiteral("presentation"), QStringLiteral("dnd")};
}

bool Modes::set(const QString &mode)
{
    return set(mode, QDateTime());
}

bool Modes::set(const QString &mode, const QDateTime &until)
{
    if (!mode.isEmpty() && !names().contains(mode))
        return false;
    if (!mode.isEmpty() && until.isValid() && until <= QDateTime::currentDateTime())
        return false;
    if (mode == m_active) {
        if (mode.isEmpty() || until == m_until)
            return true;
        m_until = until; // the same mode, a new end (or none)
        checkUntil();
        emit changed();
        return true;
    }
    end();
    if (!mode.isEmpty()) {
        start(mode);
        m_until = until;
        checkUntil();
    }
    emit changed();
    return true;
}

// The end of a mode that has one: at least once a minute, so a computer
// that slept past it (or a clock set forward) ends it on waking.
void Modes::checkUntil()
{
    m_untilTimer.stop();
    if (m_active.isEmpty() || !m_until.isValid())
        return;
    const qint64 left = QDateTime::currentDateTime().msecsTo(m_until);
    if (left <= 0) {
        qCInfo(lcModes).noquote() << "mode" << m_active << "ends: its time is up";
        set(QString());
        return;
    }
    m_untilTimer.start(int(qMin<qint64>(left, 60000)));
}

QStringList Modes::changes() const
{
    QStringList lines;
    for (const Change &c : m_changes)
        lines << (c.before.isEmpty() ? c.what + QStringLiteral(": ") + c.during
                                     : QStringLiteral("%1: %2 → %3").arg(c.what, c.before, c.during));
    lines += m_notDone;
    // Read now, not when the mode started: Windows' state moves on its own.
    if (m_active == QLatin1String("cinema") || m_active == QLatin1String("presentation"))
        lines << tr("Windows' notifications now: %1").arg(windowsFocus().value(QStringLiteral("text")).toString());
    return lines;
}

QVariantMap Modes::windowsFocus()
{
    QString state = qEnvironmentVariable("USHELLNT_FOCUS_FAKE");
#ifdef Q_OS_WIN
    if (state.isEmpty()) {
        // Documented (shellapi.h): what Windows itself does with its
        // notifications now. Its do not disturb (Focus) is not among the
        // answers - Windows does not tell other apps.
        QUERY_USER_NOTIFICATION_STATE quns = QUNS_ACCEPTS_NOTIFICATIONS;
        if (SUCCEEDED(SHQueryUserNotificationState(&quns))) {
            switch (quns) {
            case QUNS_NOT_PRESENT: state = QStringLiteral("locked"); break;
            case QUNS_BUSY: state = QStringLiteral("busy"); break;
            case QUNS_RUNNING_D3D_FULL_SCREEN: state = QStringLiteral("game"); break;
            case QUNS_PRESENTATION_MODE: state = QStringLiteral("presentation"); break;
            case QUNS_ACCEPTS_NOTIFICATIONS: state = QStringLiteral("open"); break;
            case QUNS_QUIET_TIME: state = QStringLiteral("quiet"); break;
            case QUNS_APP: state = QStringLiteral("app"); break;
            default: state = QStringLiteral("unknown"); break;
            }
        }
    }
#endif
    if (state.isEmpty())
        state = QStringLiteral("unknown");
    QString text;
    if (state == QLatin1String("open"))
        text = tr("Windows shows them (its do not disturb is not reported to other apps)");
    else if (state == QLatin1String("busy"))
        text = tr("Windows holds them back: an app is full screen");
    else if (state == QLatin1String("game"))
        text = tr("Windows holds them back: a game is full screen");
    else if (state == QLatin1String("presentation"))
        text = tr("Windows holds them back: presentation settings are on");
    else if (state == QLatin1String("quiet"))
        text = tr("Windows holds them back: quiet hours after setting up Windows");
    else if (state == QLatin1String("locked"))
        text = tr("Windows holds them back: the screen is locked or you are away");
    else if (state == QLatin1String("app"))
        text = tr("Windows holds them back: an app runs in its own full screen");
    else
        text = tr("Windows does not say");
    const bool holds = state != QLatin1String("open") && state != QLatin1String("unknown");
    return {{QStringLiteral("state"), state}, {QStringLiteral("text"), text}, {QStringLiteral("holds"), holds},
            {QStringLiteral("canHold"), !presentationSettings().isEmpty()}};
}

bool Modes::openSettings(const QString &which)
{
    // Windows' own pages (the documented ms-settings: links): its do not
    // disturb / Focus (Focus assist on Windows 10), night light, the date
    // and time (the clock's menu), and for the quick settings' tiles that
    // Windows lets no app switch, airplane mode and battery saver; the
    // network, Wi-Fi and Bluetooth tiles' pages.
    QString uri;
    if (which == QLatin1String("focus"))
        uri = QStringLiteral("ms-settings:quiethours");
    else if (which == QLatin1String("nightlight"))
        uri = QStringLiteral("ms-settings:nightlight");
    else if (which == QLatin1String("dateandtime"))
        uri = QStringLiteral("ms-settings:dateandtime");
    else if (which == QLatin1String("airplanemode"))
        uri = QStringLiteral("ms-settings:network-airplanemode");
    else if (which == QLatin1String("batterysaver"))
        uri = QStringLiteral("ms-settings:batterysaver");
    else if (which == QLatin1String("network"))
        uri = QStringLiteral("ms-settings:network-status");
    else if (which == QLatin1String("wifi"))
        uri = QStringLiteral("ms-settings:network-wifi");
    else if (which == QLatin1String("bluetooth"))
        uri = QStringLiteral("ms-settings:bluetooth");
    else
        return false;
    if (!dryRunFile().isEmpty()) {
        QFile f(dryRunFile());
        if (f.open(QIODevice::Append))
            f.write("open " + uri.toUtf8() + '\n');
        return true;
    }
#ifdef Q_OS_WIN
    return QDesktopServices::openUrl(QUrl(uri));
#else
    return false; // Windows' pages only
#endif
}

void Modes::dryRun(const QString &line) const
{
    QFile f(dryRunFile());
    if (f.open(QIODevice::Append))
        f.write(line.toUtf8() + '\n');
}

void Modes::restartTimer()
{
    if (m_active.isEmpty())
        return;
    m_since = QDateTime::currentDateTime();
    emit changed();
}

void Modes::writeState(const QJsonObject &state)
{
    // Whole or not at all: a record cut short would lose what to put back.
    StateFile::saveJson(stateFile(), state);
}

// Whether Windows takes this PC for a laptop: it has a battery (or the user
// told Windows' mobility settings not to look for one). On any other PC
// PresentationSettings.exe only opens a message box, "Presentation settings
// are available only on mobile PCs" (2026-12-22, VM) - over the presentation.
static bool isLaptop()
{
    if (!dryRunFile().isEmpty())
        return !QFile::exists(dryRunFile() + QStringLiteral(".nobattery"));
#ifdef Q_OS_WIN
    SYSTEM_POWER_STATUS power = {};
    constexpr BYTE kNoBattery = 128, kUnknown = 255;
    if (GetSystemPowerStatus(&power) && power.BatteryFlag != kUnknown && !(power.BatteryFlag & kNoBattery))
        return true;
    DWORD skip = 0, size = sizeof skip;
    return RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\MobilePC\\AdaptableSettings", L"SkipBatteryCheck",
                        RRF_RT_REG_DWORD, nullptr, &skip, &size) == ERROR_SUCCESS
           && skip == 1;
#else
    return false;
#endif
}

// Windows' presentation settings (Windows Mobility Center's "I am giving a
// presentation": notifications and the screen saver off); empty where the
// PC does not have them: Windows Home, and any PC without a battery.
QString Modes::presentationSettings()
{
    if (!isLaptop())
        return QString();
    if (!dryRunFile().isEmpty())
        return QStringLiteral("PresentationSettings.exe");
#ifdef Q_OS_WIN
    wchar_t dir[MAX_PATH] = {};
    if (GetSystemDirectoryW(dir, MAX_PATH)) {
        const QString exe = QDir(QString::fromWCharArray(dir)).absoluteFilePath(QStringLiteral("PresentationSettings.exe"));
        if (QFile::exists(exe))
            return exe;
    }
#endif
    return QString();
}

void Modes::runPresentationSettings(bool on)
{
    if (!on)
        m_presentationStopped.start();
    if (!dryRunFile().isEmpty()) {
        dryRun(on ? QStringLiteral("presentation settings on") : QStringLiteral("presentation settings off"));
        return;
    }
    const QString exe = presentationSettings();
    if (!exe.isEmpty())
        QProcess::startDetached(exe, {on ? QStringLiteral("/start") : QStringLiteral("/stop")});
}

void Modes::start(const QString &mode)
{
    m_active = mode;
    m_since = QDateTime::currentDateTime();
    qCInfo(lcModes).noquote() << "mode" << mode << "on";

    if (mode == QLatin1String("cinema")) {
        if (!m_host->docksHidden()) {
            m_host->setDocksHidden(true);
            m_changes.append({tr("Docks"), tr("shown"), tr("hidden"),
                              [this] { return m_host->docksHidden(); },
                              [this] { m_host->setDocksHidden(false); }});
        }
        m_notDone << tr("Windows' do not disturb: not changed (Windows has no public way to turn it on; the bar's menu opens its settings)");
        m_notDone << tr("Night light: left as it is (Windows has no public way to change it; the bar's menu opens its settings)");
    }
    if (mode == QLatin1String("game")) {
        if (!m_host->motionOff()) {
            m_host->setMotionOff(true);
            m_changes.append({tr("The shell's animations"), tr("on"), tr("off"),
                              [this] { return m_host->motionOff(); },
                              [this] { m_host->setMotionOff(false); }});
        }
        // The widgets and providers that poll: slower or waiting until the
        // mode ends, then they catch up (Shell.quiet, the registry's
        // "quiet" interest).
        m_quiet = true;
        m_changes.append({tr("The widgets' polling"), tr("as usual"), tr("slowed down"),
                          [] { return true; }, [this] { m_quiet = false; }});
        const QString before = powerPlan();
        if (before.isEmpty()) {
            m_notDone << tr("Power plan: cannot be read here");
        } else if (before != kPerformance) {
            if (setPowerPlan(kPerformance)) {
                m_changes.append({tr("Power plan"), planName(before), planName(kPerformance),
                                  [this] { return powerPlan() == kPerformance; },
                                  [this, before] { setPowerPlan(before); }});
                writeState(QJsonObject{{QStringLiteral("mode"), mode},
                                       {QStringLiteral("powerBefore"), before},
                                       {QStringLiteral("powerDuring"), kPerformance}});
            } else {
                // Modern Standby PCs have only the Balanced plan; their
                // "power mode" slider (best performance) has no documented
                // way for other apps to set it, so it is left alone.
                m_notDone << tr("Power plan: could not switch to performance (this PC may have no such plan; Windows' power mode is left as it is)");
            }
        }
    }
    if (mode == QLatin1String("presentation")) {
        // On already, and not by a mode that ended a moment ago (Windows
        // takes a second or two to turn them off): the user's own, left on
        // when the mode ends.
        const bool ending = m_presentationStopped.isValid() && m_presentationStopped.elapsed() < 5000;
        if (!ending && windowsFocus().value(QStringLiteral("state")) == QLatin1String("presentation")) {
            m_notDone << tr("Windows' presentation settings: on already, left as they are");
        } else if (!presentationSettings().isEmpty()) {
            runPresentationSettings(true);
            m_changes.append({tr("Windows' presentation settings (notifications, screen saver)"), tr("off"),
                              tr("on"), [] { return true; }, [this] { runPresentationSettings(false); }});
            writeState(QJsonObject{{QStringLiteral("mode"), mode}, {QStringLiteral("presentationSettings"), true}});
        } else {
            m_notDone << tr("Windows' notifications: not changed (this PC has no presentation settings; Windows has no public do not disturb)");
        }
        m_host->showModePill(true);
        m_changes.append({tr("Timer"), QString(), tr("in the corner"),
                          [] { return true; }, [this] { m_host->showModePill(false); }});
    }
    if (mode == QLatin1String("dnd")) {
        // Notices keeps everything back in any mode; this one says so.
        m_changes.append({tr("The shell's notifications"), tr("shown"), tr("kept in the centre"),
                          [] { return true; }, [] {}});
        m_notDone << tr("Windows' do not disturb: not changed (Windows has no public way to turn it on; the bar's menu opens its settings)");
        return; // the computer may sleep as usual
    }
    // All the others: nothing goes to sleep while the mode is on.
    keepAwake(true);
    m_changes.append({tr("Sleep and screen off"), QString(), tr("held off"),
                      [] { return true; }, [this] { keepAwake(false); }});
}

void Modes::end()
{
    if (m_active.isEmpty())
        return;
    qCInfo(lcModes).noquote() << "mode" << m_active << "off";
    // Backwards: the last change first.
    for (auto it = m_changes.rbegin(); it != m_changes.rend(); ++it) {
        if (it->stillOurs())
            it->restore();
        else
            qCInfo(lcModes).noquote() << it->what << "was changed meanwhile - left as it is";
    }
    m_changes.clear();
    m_notDone.clear();
    m_quiet = false;
    m_active.clear();
    m_since = QDateTime();
    m_until = QDateTime();
    m_untilTimer.stop();
    QFile::remove(stateFile());
}

void Modes::keepAwake(bool on)
{
    if (!dryRunFile().isEmpty()) {
        dryRun(on ? QStringLiteral("awake on") : QStringLiteral("awake off"));
        return;
    }
#ifdef Q_OS_WIN
    SetThreadExecutionState(on ? ES_CONTINUOUS | ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED : ES_CONTINUOUS);
#else
    if (on && !m_inhibitor) {
        m_inhibitor = new QProcess(this);
        // Ends with the shell, also when it crashes.
        m_inhibitor->setChildProcessModifier([] { ::prctl(PR_SET_PDEATHSIG, SIGTERM); });
        m_inhibitor->start(QStringLiteral("systemd-inhibit"),
                           {QStringLiteral("--what=idle:sleep"), QStringLiteral("--who=uShellNT"),
                            QStringLiteral("--why=a mode is on"), QStringLiteral("sleep"), QStringLiteral("infinity")});
    } else if (!on && m_inhibitor) {
        m_inhibitor->terminate();
        m_inhibitor->waitForFinished(1000);
        delete m_inhibitor;
        m_inhibitor = nullptr;
    }
#endif
}

QString Modes::powerPlan() const
{
    if (!dryRunFile().isEmpty()) {
        QFile f(dryRunFile() + QStringLiteral(".power"));
        return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()).trimmed() : QStringLiteral("balanced");
    }
#ifdef Q_OS_WIN
    GUID *guid = nullptr;
    if (PowerGetActiveScheme(nullptr, &guid) != ERROR_SUCCESS || !guid)
        return QString();
    const QString s = QUuid(*guid).toString(QUuid::WithoutBraces);
    LocalFree(guid);
    return s;
#else
    bool ok = false;
    const QString plan = powerprofilesctl({QStringLiteral("get")}, &ok);
    return ok ? plan : QString();
#endif
}

bool Modes::setPowerPlan(const QString &plan)
{
    if (!dryRunFile().isEmpty()) {
        dryRun(QStringLiteral("power ") + plan);
        QFile f(dryRunFile() + QStringLiteral(".power"));
        return f.open(QIODevice::WriteOnly) && f.write(plan.toUtf8()) > 0;
    }
#ifdef Q_OS_WIN
    const QUuid id(plan);
    const GUID guid = id;
    return PowerSetActiveScheme(nullptr, &guid) == ERROR_SUCCESS;
#else
    bool ok = false;
    powerprofilesctl({QStringLiteral("set"), plan}, &ok);
    return ok;
#endif
}

// A shell that crashed in a mode left the power plan as the mode set it:
// put it back, unless the user changed it since.
void Modes::restoreAfterCrash()
{
    QFile f(stateFile());
    if (!f.open(QIODevice::ReadOnly))
        return;
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    f.close();
    const QString before = o.value(QStringLiteral("powerBefore")).toString();
    const QString during = o.value(QStringLiteral("powerDuring")).toString();
    if (!before.isEmpty() && powerPlan() == during) {
        setPowerPlan(before);
        qCInfo(lcModes).noquote() << "mode" << o.value(QStringLiteral("mode")).toString()
                                  << "was on when the shell stopped: power plan back to" << planName(before);
    }
    if (o.value(QStringLiteral("presentationSettings")).toBool()) {
        runPresentationSettings(false);
        qCInfo(lcModes) << "presentation was on when the shell stopped: Windows' presentation settings off";
    }
    QFile::remove(stateFile());
}
