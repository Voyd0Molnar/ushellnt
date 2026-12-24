// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// ushellnt-guard: starts the host and makes sure a crash never leaves the
// user without a taskbar (ARCHITECTURE.md, "Guard"). It is what the user's
// autostart runs; all its arguments are passed on to the host.
//
// - The host quits (exit code 0): the guard restores the taskbar and ends.
// - The host asks for a restart (exit code 75): started again at once - in
//   safe mode too, as a normal start this time: Restart is how the user
//   leaves safe mode (the crash counting goes on, so a plugin that still
//   brings the shell down brings safe mode back).
// - The host crashes: the taskbar comes back at once, the host is started
//   again after a second. Three crashes in a row, each within 30 s of its
//   start, and the next start is in SAFE MODE (official plugins, the
//   default dock), naming the plugin that was loading. So is five crashes
//   in ten minutes, however long each run lasted (a widget that brings the
//   shell down a minute after every start). If even safe mode crashes that
//   way, the guard gives up and leaves the taskbar on - and says so in a
//   message box with the way back (as when it cannot start the host or the
//   host cannot use the layout): the dock never just vanishes in silence.
// - The host ended for a Store update (exit code 74, the Store edition
//   from its package): no crash counted, nothing given back by the guard
//   (the host's way out gave the taskbar back, as on a restart); the guard
//   asks the Store to install the staged update (storeupdate.h), and
//   Windows ends it and starts it again from the new version. If the Store
//   has nothing to install, cannot, or the install stalls for three
//   minutes, the old shell is started again.
// - The host froze (exit code 76: its watchdog ended it after a minute
//   without an answer, crash.txt has the stack): counted as a crash.
// - The host cannot start (exit code 78: bad layout, no surface): the guard
//   restores the taskbar and ends - retrying would not help.
// - Another shell already runs in this session (exit code 73: a host left
//   running by a guard that was killed): the guard ends and touches
//   nothing - the taskbar and the rest are that shell's.
// - One guard per sign-in (core/common/singleinstance.h): the Start menu
//   entry clicked while the shell runs, or the sign-in task and Windows'
//   restart at once, and the second guard ends at once, touching nothing.
// - Whenever the guard ends with no shell (gives up, cannot start it, exit
//   code 78), the rest the shell may have left on the screen comes back
//   too: a mode's power plan, hidden windows
//   (core/common/leftovers.h; docs/system-changes.md has the whole list).
// - Registered with Windows' restart (RegisterApplicationRestart): a Store
//   update ends the guard and the host at once; Windows starts the guard
//   again afterwards, and it gives the taskbar back before anything else.
//   Only while the guard goes on: whenever it ends (the user quit, it gave
//   up) it unregisters first, so an update never brings back a shell the
//   user closed.
// - Sign-out, restart, shutdown: the shell ending then is Windows' doing,
//   not a crash - never started again (core/common/sessionend.h). The
//   guard knows from a hidden window of its own (WM_QUERYENDSESSION and
//   WM_ENDSESSION go to top-level windows only) and from SM_SHUTTINGDOWN;
//   what the shell had no time to give back is given back, bounded in time.
// - The guard killed (Task Manager) or crashed: the host notices and starts
//   a new guard in "adopt" mode, which starts no shell - it watches the
//   running one and goes on from there (core/common/guardwatch.h). The
//   host knows its guard from USHELLNT_GUARD_PID, set here; the new guard
//   its host from USHELLNT_ADOPT_HOST - each believed only of its own
//   parent.
// - Safe mode asked for (docs/support.md): "--safe-mode" on the guard's
//   command line: the first start is in safe mode, later ones as usual.
//   With a shell already running, that second guard asks it to start again
//   in safe mode (`msg safe-mode`, exit code 77, no crash counted) and
//   ends. So does the way-out key the guard holds itself,
//   Ctrl+Alt+Shift+F11 (GuardPolicy::kSafeModeKey): it works whatever the
//   shell's own keys and layout are; kiosk mode refuses it in the shell.

#include "crashlog.h"
#include "guardpolicy.h"
#include "guardwatch.h"
#include "leftovers.h"
#include "logredact.h"
#include "sessionend.h"
#include "shellstate.h"
#include "singleinstance.h"
#include "storeupdate.h"
#include "taskbar.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QMutex>
#include <QProcess>
#include <QTimer>

#include <memory>

#ifdef Q_OS_WIN
#  include <windows.h>

#  include <string>
#endif

Q_LOGGING_CATEGORY(lcGuard, "ushellnt.guard")
Q_LOGGING_CATEGORY(lcHostOutput, "shell")

namespace {

constexpr int kRestartDelayMs = 1000;

QtMessageHandler g_defaultHandler = nullptr;

// Everything also goes to guard.log in the state folder: the guard has no
// console when it runs from autostart. The host's output goes there too, so
// it is kept small: past 2 MiB it becomes guard.log.1 (the one before goes)
// and a new guard.log starts - at most about 4 MiB in all.
constexpr qint64 kLogLimit = 2 * 1024 * 1024;

void logToFile(QtMsgType type, const QMessageLogContext &context, const QString &message)
{
    static QMutex lock; // the session-end thread may log too
    const QMutexLocker locker(&lock);
    static const QString path = QDir(ShellState::dir()).absoluteFilePath(QStringLiteral("guard.log"));
    static QFile file(path);
    // Tried again only after another 2 MiB should it fail (another guard,
    // or an editor, has the file open): never on every line.
    static qint64 rotateAt = kLogLimit;
    const qint64 size = file.isOpen() ? file.size() : QFileInfo(path).size();
    if (size > rotateAt) {
        file.close();
        QFile::remove(path + QStringLiteral(".1"));
        rotateAt = QFile::rename(path, path + QStringLiteral(".1")) ? kLogLimit : size + kLogLimit;
    }
    // Only this user reads it (Linux: the folder may be readable by others;
    // Windows: %LOCALAPPDATA% is the user's own already).
    if (!file.isOpen() && file.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text))
        file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    // Cleaned as it is written: the log goes into problem reports, and the
    // shell's own output (forwarded here) names paths, the user, addresses.
    if (file.isOpen())
        file.write(QStringLiteral("%1 %2\n")
                   .arg(QDateTime::currentDateTime().toString(Qt::ISODateWithMs), LogRedact::capped(LogRedact::text(message)))
                   .toUtf8());
    file.flush();
    g_defaultHandler(type, context, message);
}

// The command-line client next to the guard: ushellnt-msg.exe (the
// package's alias ushellnt.exe runs it), or the GitHub zip's ushellnt.com.
QString msgProgram()
{
    const QDir bin(QCoreApplication::applicationDirPath());
#ifdef Q_OS_WIN
    for (const char *name : {"ushellnt-msg.exe", "ushellnt.com"})
        if (bin.exists(QLatin1String(name)))
            return bin.absoluteFilePath(QLatin1String(name));
    return bin.absoluteFilePath(QStringLiteral("ushellnt-msg.exe"));
#else
    return bin.absoluteFilePath(QStringLiteral("ushellnt-msg"));
#endif
}

// The running shell asked to start again in safe mode; it answers at once
// and leaves a moment later. Not waited for: a shell that does not answer
// is frozen, and its watchdog ends it within a minute anyway.
void askForSafeMode()
{
    const bool started = QProcess::startDetached(msgProgram(), {QStringLiteral("msg"), QStringLiteral("safe-mode")});
    qCInfo(lcGuard).noquote() << (started ? "asked the shell to start again in safe mode"
                                          : "could not ask the shell for safe mode: the command-line client did not start");
}

#ifdef Q_OS_WIN
// The way-out key's id with RegisterHotKey.
constexpr int kSafeModeHotkey = 0x5AFE;

// Windows asks top-level windows only whether the session may end; the
// guard has none of its own (QCoreApplication), so this hidden one hears
// it. Qt's event loop dispatches its messages.
LRESULT CALLBACK sessionWindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
{
    switch (message) {
    case WM_QUERYENDSESSION:
        SessionEnd::setEnding();
        return TRUE; // never in the way of a sign-out
    case WM_ENDSESSION:
        if (wParam)
            SessionEnd::setEnding();
        else
            SessionEnd::cancelled(); // another app said no: the session goes on
        return 0;
    case WM_HOTKEY:
        if (wParam == WPARAM(kSafeModeHotkey)) {
            qCInfo(lcGuard) << "the way-out key (" << GuardPolicy::kSafeModeKey << ") was pressed";
            askForSafeMode();
        }
        return 0;
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

void listenForSessionEnd()
{
    WNDCLASSW wc{};
    wc.lpfnWndProc = sessionWindowProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"uShellNTGuardSession";
    RegisterClassW(&wc);
    // A real top-level window (not HWND_MESSAGE: those hear no broadcasts),
    // never shown.
    const HWND window = CreateWindowExW(WS_EX_TOOLWINDOW, wc.lpszClassName, L"uShellNT guard", WS_POPUP, 0, 0, 0, 0,
                                        nullptr, nullptr, wc.hInstance, nullptr);
    // The way out into safe mode, held by the guard: not in a test run
    // (a key for the whole desktop) - GuardPolicy::mayShowMessage() is
    // false there for the same reason.
    if (window && GuardPolicy::mayShowMessage()) {
        if (RegisterHotKey(window, kSafeModeHotkey, MOD_CONTROL | MOD_ALT | MOD_SHIFT | MOD_NOREPEAT, VK_F11))
            qCInfo(lcGuard) << "the way-out key" << GuardPolicy::kSafeModeKey << "starts the shell again in safe mode";
        else
            qCWarning(lcGuard).noquote() << QStringLiteral("the way-out key %1 is taken by another program (error %2)")
                                                .arg(QLatin1String(GuardPolicy::kSafeModeKey))
                                                .arg(GetLastError());
    }
}
#endif

class Guard : public QObject
{
public:
    explicit Guard(const QStringList &hostArgs) : m_hostArgs(hostArgs)
    {
        connect(&m_host, &QProcess::finished, this, [this](int exitCode, QProcess::ExitStatus status) {
            onEnded(exitCode, status == QProcess::CrashExit);
        });
        connect(&m_host, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
            if (e == QProcess::FailedToStart) {
                qCCritical(lcGuard).noquote() << "cannot start" << m_host.program() << ":" << m_host.errorString();
                giveBack();
                tellUser(QStringLiteral("The shell (ushellnt.exe) could not be started: %1. Reinstalling µShellNT may help.")
                             .arg(m_host.errorString()));
                endWith(1);
            }
        });
        // The host's (and its providers') output goes to the guard's log
        // too: autostart gives neither of them a console.
        m_host.setProcessChannelMode(QProcess::MergedChannels);
        // A GUI program on Windows logs to OutputDebugString unless told
        // otherwise; we want its messages in our log.
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert(QStringLiteral("QT_FORCE_STDERR_LOGGING"), QStringLiteral("1"));
        // Who the host's guard is, so it notices if this one goes
        // (core/common/guardwatch.h); never what adopt mode was told.
        env.insert(QLatin1String(GuardWatch::kGuardPidVar), QString::number(QCoreApplication::applicationPid()));
        env.remove(QLatin1String(GuardWatch::kAdoptVar));
        env.remove(QLatin1String(GuardWatch::kAdoptSafeModeVar));
        m_host.setProcessEnvironment(env);
        connect(&m_host, &QProcess::readyReadStandardOutput, this, [this] { forwardOutput(false); });
    }

    // The first start in safe mode (asked for): later ones as usual.
    void setSafeModeFirst(bool safeMode) { m_safeMode = safeMode; }

    void start()
    {
        // A taskbar still hidden by an earlier run that nobody restored.
        if (Taskbar::hiddenByUs()) {
            qCWarning(lcGuard) << "the taskbar was left hidden by an earlier run - restoring it";
            Taskbar::restore();
        }
        registerRestart();
        launch();
    }

    // Adopt mode: the host whose guard ended started this one. No shell
    // started, the taskbar left as that shell has it; its end is handled
    // as if this guard had started it.
    void adopt(quint32 pid, bool safeMode)
    {
        m_safeMode = safeMode;
        m_adopted.ended = [this](quint32 exitCode, bool crashed) { onEnded(int(exitCode), crashed); };
        if (!m_adopted.watch(pid)) {
            qCWarning(lcGuard).noquote() << QStringLiteral("the shell to watch (process %1) has ended already - starting it").arg(pid);
            start();
            return;
        }
        registerRestart();
        m_uptime.start();
        // It ran before this guard did: its crash is never a "quick" one.
        m_uptimeBefore = GuardPolicy::CrashCounter::kQuickMs;
        qCInfo(lcGuard).noquote() << QStringLiteral("watching the shell (process %1) its last guard left running%2")
                                         .arg(pid)
                                         .arg(safeMode ? QStringLiteral(", in SAFE MODE") : QString());
    }

private:
    void registerRestart()
    {
#ifdef Q_OS_WIN
        // Windows ends us to update or repair the package (the Store) -
        // the host with us, so nothing gives the taskbar back: started
        // again afterwards, the guard does (above) and starts the shell.
        // Not after a crash, a hang or a reboot (the sign-in task is for that).
        // The arguments as the user gave them: never --safe-mode or --blame
        // (the guard adds those for one start only), so the shell comes back
        // normally.
        const std::wstring restartArgs = GuardPolicy::restartCommandLine(m_hostArgs).toStdWString();
        if (restartArgs.size() < RESTART_MAX_CMD_LINE)
            RegisterApplicationRestart(restartArgs.c_str(), RESTART_NO_CRASH | RESTART_NO_HANG | RESTART_NO_REBOOT);
        else
            qCWarning(lcGuard) << "the arguments are too long for Windows' restart after an update - not registered";
#endif
    }

    // The guard gives up (safe mode crashes too, the host cannot be
    // started): Windows must not start it again after an update. Not on the
    // way out of a session or an update (onEnded's first case): Windows
    // may need the registration then.
    static void endWith(int code)
    {
#ifdef Q_OS_WIN
        UnregisterApplicationRestart();
#endif
        QCoreApplication::exit(code);
    }

    // The shell is gone for good: what it left on the screen comes back.
    static void giveBack()
    {
        const QStringList given = Leftovers::giveBack();
        if (!given.isEmpty())
            qCInfo(lcGuard).noquote() << "given back:" << given.join(QStringLiteral(", "));
    }

    // The guard ends with no shell (gives up, cannot start it, a layout it
    // cannot use): without a word the user would only see the dock gone.
    // A plain message box - the guard has no window and no translations of
    // its own, so it is English. Never in tests (hermetic, offscreen), where
    // it would wait for a click forever; always in guard.log.
    static void tellUser(const QString &text)
    {
        const QString full = GuardPolicy::strandedNote(text, QDir::toNativeSeparators(ShellState::dir()));
        qCWarning(lcGuard).noquote() << "told the user:" << full;
        if (!GuardPolicy::mayShowMessage())
            return;
#ifdef Q_OS_WIN
        MessageBoxW(nullptr, reinterpret_cast<const wchar_t *>(full.utf16()), L"µShellNT",
                    MB_OK | MB_ICONWARNING | MB_SETFOREGROUND | MB_TOPMOST);
#endif
    }

    void forwardOutput(bool all)
    {
        while (m_host.canReadLine() || (all && m_host.bytesAvailable() > 0)) {
            const QString line = QString::fromUtf8(m_host.canReadLine() ? m_host.readLine() : m_host.readAll()).trimmed();
            if (!line.isEmpty())
                qCInfo(lcHostOutput).noquote() << line;
        }
    }

    void launch()
    {
        QStringList args = m_hostArgs;
        if (m_safeMode) {
            args << QStringLiteral("--safe-mode");
            if (!m_blamed.isEmpty())
                args << QStringLiteral("--blame") << m_blamed;
        }
#ifdef Q_OS_WIN
        const QString exe = QStringLiteral("ushellnt.exe");
#else
        const QString exe = QStringLiteral("ushellnt");
#endif
        m_uptime.start();
        m_uptimeBefore = 0;
        m_host.start(QDir(QCoreApplication::applicationDirPath()).absoluteFilePath(exe), args);
        qCInfo(lcGuard).noquote() << "started the shell" << (m_safeMode ? "in SAFE MODE" : "");
    }

    void onEnded(int exitCode, bool crashExit)
    {
        forwardOutput(true); // the last lines, often the reason
        if (!SessionEnd::guardMayRestart()) {
            // Sign-out or shutdown: whatever ended the shell, it is not
            // started again. What it had no time to give back comes back
            // now, without waiting on an Explorer that may be ending too.
            qCInfo(lcGuard).noquote() << QStringLiteral("the session is ending - not starting the shell again (exit code 0x%1)")
                                             .arg(quint32(exitCode), 0, 16);
            const QStringList given = SessionEnd::end({});
            if (!given.isEmpty())
                qCInfo(lcGuard).noquote() << "given back:" << given.join(QStringLiteral(", "));
            QCoreApplication::exit(0);
            return;
        }
        const GuardPolicy::Outcome outcome = GuardPolicy::outcome(exitCode, crashExit);
#ifdef Q_OS_WIN
        // The user quit (or nothing can be started): an update must not
        // bring the shell back - the guard ends right below.
        if (!GuardPolicy::keepUpdateRestart(outcome))
            UnregisterApplicationRestart();
#endif
        switch (outcome) {
        case GuardPolicy::Outcome::Config:
            giveBack();
            qCCritical(lcGuard) << "the shell cannot start with this configuration (see above) - not retrying";
            tellUser(QStringLiteral("µShellNT cannot start with its layout or settings (the reason is in guard.log)."));
            QCoreApplication::exit(ShellState::kExitConfig);
            return;
        case GuardPolicy::Outcome::AlreadyRunning:
            // That shell's taskbar and records: nothing restored, nothing
            // given back.
            qCWarning(lcGuard) << "another shell already runs in this session - leaving it be";
            QCoreApplication::exit(0);
            return;
        case GuardPolicy::Outcome::Quit:
            Taskbar::restore(); // the host did it already; harmless
            qCInfo(lcGuard) << "the shell quit - so does the guard";
            QCoreApplication::exit(0);
            return;
        case GuardPolicy::Outcome::Restart:
            m_crashes.ranCleanly(uptime());
            if (m_safeMode) {
                qCInfo(lcGuard) << "the shell asked for a restart in safe mode - starting it normally";
                m_safeMode = false;
                m_blamed.clear();
            } else {
                qCInfo(lcGuard) << "the shell asked for a restart";
            }
            launch();
            return;
        case GuardPolicy::Outcome::SafeMode:
            m_crashes.ranCleanly(uptime());
            qCInfo(lcGuard) << "the shell asked to start again in safe mode";
            m_safeMode = true;
            m_blamed.clear();
            launch();
            return;
        case GuardPolicy::Outcome::Update:
            installUpdate();
            return;
        case GuardPolicy::Outcome::Hung:
        case GuardPolicy::Outcome::Crash:
            break;
        }

        // A crash: the taskbar first, then decide how to start again.
        Taskbar::restore();
        const QString loading = ShellState::activity();
        ShellState::setActivity(QString());
        const qint64 uptime = this->uptime();
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        const bool safeModeDue = m_crashes.crashed(uptime, now);
        if (outcome == GuardPolicy::Outcome::Hung)
            qCWarning(lcGuard) << "the shell froze and its watchdog ended it (the stack is in ushellnt-crash.txt)";
        qCWarning(lcGuard).noquote() << QStringLiteral("crash %1 of %2 (exit code 0x%3 after %4 ms), loading: %5")
                                            .arg(m_crashes.quick())
                                            .arg(GuardPolicy::CrashCounter::kQuickForSafeMode)
                                            .arg(quint32(exitCode), 0, 16)
                                            .arg(uptime)
                                            .arg(loading.isEmpty() ? QStringLiteral("(nothing)") : loading);
        if (!loading.isEmpty())
            m_blamed = loading;

        if (safeModeDue) {
            if (m_safeMode) {
                qCCritical(lcGuard) << "even safe mode crashes - giving up; the taskbar stays on";
                giveBack();
                tellUser(QStringLiteral("µShellNT stopped: it crashed again and again, even in safe mode%1.")
                             .arg(m_blamed.isEmpty() ? QString() : QStringLiteral(" (last loading: %1)").arg(m_blamed)));
                endWith(1);
                return;
            }
            if (m_crashes.quick() < GuardPolicy::CrashCounter::kQuickForSafeMode)
                qCWarning(lcGuard) << m_crashes.recent(now) << "crashes in 10 minutes - safe mode";
            m_safeMode = true;
            m_crashes.reset();
        }
        QTimer::singleShot(kRestartDelayMs, this, [this] {
            if (!SessionEnd::guardMayRestart()) { // signing out in the meantime
                qCInfo(lcGuard) << "the session is ending - not starting the shell again";
                QCoreApplication::exit(0);
                return;
            }
            launch();
        });
    }

    // The host ended so the Store can install its staged update: no crash
    // is counted, the restart registration stays (Windows starts the guard
    // again from the new version), nothing more is given back - the host's
    // own way out did that, as on a restart.
    void installUpdate()
    {
        m_crashes.ranCleanly(uptime());
        qCInfo(lcGuard) << "the shell ended for a Store update - asking the Store to install it";
        StoreUpdate::installStaged(this, [this](StoreUpdate::Result result, const QString &why) {
            if (result == StoreUpdate::Result::Installing) {
                qCInfo(lcGuard) << "the Store installs the update; Windows starts the guard again from the new version";
                // Windows normally ends us long before this.
                QTimer::singleShot(StoreUpdate::kInstallWaitMs, this, [this] {
                    qCWarning(lcGuard) << "the update has not ended the guard after three minutes - starting the shell again";
                    launch();
                });
                return;
            }
            qCWarning(lcGuard).noquote() << QStringLiteral("the update was not installed (%1%2) - starting the shell again")
                                                .arg(StoreUpdate::name(result),
                                                     why.isEmpty() ? QString() : QStringLiteral(": ") + why);
            launch();
        });
    }

    qint64 uptime() const { return m_uptime.elapsed() + m_uptimeBefore; }

    QStringList m_hostArgs;
    QProcess m_host;
    GuardWatch::ProcessWatch m_adopted; // adopt mode: the shell a killed guard left
    QElapsedTimer m_uptime;
    qint64 m_uptimeBefore = 0;
    GuardPolicy::CrashCounter m_crashes; // this sign-in's only
    bool m_safeMode = false;
    QString m_blamed;
};

} // namespace

int main(int argc, char *argv[])
{
    installCrashLog();
    QCoreApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("uShellNT guard"));
    ShellState::usePortable(); // the same folders as the shell it starts
    LogRedact::hideDebugUnlessAsked();
    g_defaultHandler = qInstallMessageHandler(logToFile);

    // One guard per sign-in: a second one (the Start menu entry clicked
    // while the shell runs, the sign-in task and Windows' restart at once)
    // ends here, before it touches the taskbar or registers anything.
    const GuardPolicy::StartRequest request = GuardPolicy::startRequest(app.arguments().mid(1));
    const QStringList hostArgs = request.hostArgs;
    std::unique_ptr<SingleInstance> instance;
    if (SingleInstance::needed(hostArgs)) {
        instance = std::make_unique<SingleInstance>(QStringLiteral("guard"));
        if (!instance->isFirst()) {
            // "--safe-mode" while the shell runs: that shell is asked to
            // start again in safe mode.
            if (request.safeMode) {
                qCInfo(lcGuard).noquote() << QStringLiteral("a guard already runs in this session (%1) - asking its shell for safe mode")
                                                 .arg(instance->name());
                askForSafeMode();
                return 0;
            }
            qCInfo(lcGuard).noquote() << QStringLiteral("a guard already runs in this session (%1) - nothing to do").arg(instance->name());
            return 0;
        }
    }
#ifdef Q_OS_WIN
    listenForSessionEnd();
#endif

    // Adopt mode (core/common/guardwatch.h): started by a host whose guard
    // ended - only the process that really started this guard is believed.
    // Read before Guard copies the environment for the hosts it starts.
    const quint32 adoptClaim = GuardWatch::claimedFromEnvironment(GuardWatch::kAdoptVar);
    const bool adoptSafeMode = qEnvironmentVariableIsSet(GuardWatch::kAdoptSafeModeVar);
    qunsetenv(GuardWatch::kAdoptVar);
    qunsetenv(GuardWatch::kAdoptSafeModeVar);
    const quint32 adopt = GuardWatch::verifiedParent(adoptClaim);
    if (adoptClaim && !adopt)
        qCWarning(lcGuard).noquote() << QStringLiteral("asked to watch process %1, which did not start this guard - starting the shell as usual")
                                            .arg(adoptClaim);

    Guard guard(hostArgs);
    if (request.safeMode && !adopt) {
        qCInfo(lcGuard) << "safe mode asked for: the first start is in safe mode";
        guard.setSafeModeFirst(true);
    }
    if (adopt)
        QTimer::singleShot(0, &guard, [&guard, adopt, adoptSafeMode] { guard.adopt(adopt, adoptSafeMode); });
    else
        QTimer::singleShot(0, &guard, &Guard::start);
    return app.exec();
}
