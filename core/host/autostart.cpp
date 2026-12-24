// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "autostart.h"

#include "caller.h"
#include "hermetic.h"
#include "shellstate.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QPointer>
#include <QTimer>

#ifdef Q_OS_WIN
#  include <windows.h>
#  include <thread>
#  include <winrt/Windows.ApplicationModel.h>
#  include <winrt/Windows.Foundation.h>
#endif

Q_LOGGING_CATEGORY(lcAutostart, "ushellnt.autostart")

namespace {

bool faked()
{
    if (qEnvironmentVariableIsSet("USHELLNT_AUTOSTART_FAKE"))
        return true;
    // A hermetic test run: the fake, starting off - never the real
    // StartupTask or Run key.
    if (Hermetic::on()) {
        qputenv("USHELLNT_AUTOSTART_FAKE", "disabled");
        return true;
    }
    return false;
}

#ifdef Q_OS_WIN
// The manifest's <desktop:StartupTask TaskId=...> (packaging/windows).
constexpr wchar_t kTaskId[] = L"uShellNTAtSignIn";
constexpr wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kApprovedKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run";
constexpr wchar_t kValue[] = L"uShellNT";

using winrt::Windows::ApplicationModel::StartupTask;
using winrt::Windows::ApplicationModel::StartupTaskState;

QString taskState(StartupTaskState s)
{
    switch (s) {
    case StartupTaskState::Enabled: return QStringLiteral("enabled");
    case StartupTaskState::Disabled: return QStringLiteral("disabled");
    case StartupTaskState::DisabledByUser: return QStringLiteral("disabled-by-user");
    case StartupTaskState::DisabledByPolicy: return QStringLiteral("disabled-by-policy");
    case StartupTaskState::EnabledByPolicy: return QStringLiteral("enabled-by-policy");
    }
    return QStringLiteral("unavailable");
}

bool dword(HKEY root, const wchar_t *key, const wchar_t *name, DWORD *out)
{
    DWORD size = sizeof(DWORD);
    return RegGetValueW(root, key, name, RRF_RT_REG_DWORD, nullptr, out, &size) == ERROR_SUCCESS;
}

// Not packaged: the Run key, Task Manager's switch over it, the policy.
QString runState()
{
    DWORD off = 0;
    constexpr wchar_t policy[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\Explorer";
    if ((dword(HKEY_LOCAL_MACHINE, policy, L"DisableCurrentUserRun", &off) && off)
        || (dword(HKEY_CURRENT_USER, policy, L"DisableCurrentUserRun", &off) && off))
        return QStringLiteral("disabled-by-policy");
    DWORD size = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, kRunKey, kValue, RRF_RT_REG_SZ, nullptr, nullptr, &size) != ERROR_SUCCESS)
        return QStringLiteral("disabled");
    // 12 bytes; the first is 2 (or 6) when on, 3 (or 7) when the user
    // turned it off in Task Manager or Settings.
    BYTE approved[12] = {};
    DWORD length = sizeof(approved);
    if (RegGetValueW(HKEY_CURRENT_USER, kApprovedKey, kValue, RRF_RT_REG_BINARY, nullptr, approved, &length) == ERROR_SUCCESS
        && length > 0 && (approved[0] & 1))
        return QStringLiteral("disabled-by-user");
    return QStringLiteral("enabled");
}

QString runValue()
{
    DWORD size = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, kRunKey, kValue, RRF_RT_REG_SZ, nullptr, nullptr, &size) != ERROR_SUCCESS || !size)
        return QString();
    std::wstring value(size / sizeof(wchar_t) + 1, L'\0');
    if (RegGetValueW(HKEY_CURRENT_USER, kRunKey, kValue, RRF_RT_REG_SZ, nullptr, value.data(), &size) != ERROR_SUCCESS)
        return QString();
    return QString::fromWCharArray(value.c_str());
}

QString setRun(bool on, QString *error)
{
    LSTATUS status;
    if (on) {
        const std::wstring command = Autostart::runCommand().toStdWString();
        status = RegSetKeyValueW(HKEY_CURRENT_USER, kRunKey, kValue, REG_SZ, command.c_str(),
                                 DWORD((command.size() + 1) * sizeof(wchar_t)));
    } else {
        status = RegDeleteKeyValueW(HKEY_CURRENT_USER, kRunKey, kValue);
        if (status == ERROR_FILE_NOT_FOUND)
            status = ERROR_SUCCESS;
    }
    if (status != ERROR_SUCCESS)
        *error = QStringLiteral("the Run key could not be changed (error %1)").arg(status);
    return runState();
}

// A read: the state, and the value looked at against this copy. A value
// whose program is gone is pointed here (the user's "on" stands; the folder
// moved under it); another copy's is reported, never taken over unasked.
QString readRun(QString *elsewhere)
{
    const QString state = runState();
    if (state != QLatin1String("enabled") && state != QLatin1String("disabled-by-user"))
        return state;
    const QString stored = runValue();
    const QString ours = Autostart::runCommand();
    switch (Autostart::runEntry(stored, ours, [](const QString &path) { return QFileInfo::exists(path); })) {
    case Autostart::RunEntry::Ours:
        return state;
    case Autostart::RunEntry::Elsewhere:
        *elsewhere = Autostart::programOf(stored);
        return state;
    case Autostart::RunEntry::Moved:
        break;
    }
    // Task Manager's "disabled" stays as the user left it: only the path
    // is mended (StartupApproved is keyed by the value's name, not touched).
    QString error;
    const QString now = setRun(true, &error);
    if (error.isEmpty())
        qCInfo(lcAutostart).noquote() << "start at sign-in pointed at a program that is gone - now at" << Autostart::programOf(ours);
    else
        qCWarning(lcAutostart).noquote() << "start at sign-in points at a program that is gone:" << error;
    return now;
}
#endif

} // namespace

Autostart *Autostart::instance()
{
    static QPointer<Autostart> self;
    if (!self) {
        self = new Autostart(QCoreApplication::instance());
        self->refresh();
    }
    return self;
}

Autostart::Autostart(QObject *parent) : QObject(parent) {}

QString Autostart::way() const
{
    if (faked())
        return QStringLiteral("fake");
#ifdef Q_OS_WIN
    return ShellState::packaged() ? QStringLiteral("task") : QStringLiteral("run");
#else
    return QString();
#endif
}

QString Autostart::programOf(const QString &command)
{
    const QString c = command.trimmed();
    if (c.startsWith(QLatin1Char('"'))) {
        const int end = c.indexOf(QLatin1Char('"'), 1);
        return end < 0 ? c.mid(1) : c.mid(1, end - 1);
    }
    const int space = c.indexOf(QLatin1Char(' '));
    return space < 0 ? c : c.left(space);
}

Autostart::RunEntry Autostart::runEntry(const QString &stored, const QString &ours,
                                        const std::function<bool(const QString &)> &exists)
{
    // As Windows compares paths: no case, either slash.
    const auto same = [](QString a, QString b) {
        a.replace(QLatin1Char('/'), QLatin1Char('\\'));
        b.replace(QLatin1Char('/'), QLatin1Char('\\'));
        return a.compare(b, Qt::CaseInsensitive) == 0;
    };
    const QString program = programOf(stored);
    if (same(program, programOf(ours)))
        return RunEntry::Ours;
    if (program.isEmpty() || !exists(program))
        return RunEntry::Moved;
    return RunEntry::Elsewhere;
}

QString Autostart::runCommand()
{
    const QString dir = QCoreApplication::applicationDirPath();
    QString program = QDir(dir).absoluteFilePath(QStringLiteral("ushellnt-guard.exe"));
    if (!QFileInfo::exists(program))
        program = QCoreApplication::applicationFilePath();
    QStringList parts{QLatin1Char('"') + QDir::toNativeSeparators(program) + QLatin1Char('"')};
    // The host's own arguments (the plugin folders of a build of one's own),
    // without what the guard adds for one start only.
    const QStringList args = QCoreApplication::arguments().mid(1);
    for (int i = 0; i < args.size(); ++i) {
        if (args.at(i) == QLatin1String("--safe-mode"))
            continue;
        if (args.at(i) == QLatin1String("--blame")) {
            ++i;
            continue;
        }
        parts << (args.at(i).contains(QLatin1Char(' ')) ? QLatin1Char('"') + args.at(i) + QLatin1Char('"') : args.at(i));
    }
    return parts.join(QLatin1Char(' '));
}

void Autostart::refresh()
{
    start(Op::Read);
}

void Autostart::request()
{
    USHELLNT_INTERNAL_ONLY();
    start(Op::Enable);
}

void Autostart::disable()
{
    USHELLNT_INTERNAL_ONLY();
    start(Op::Disable);
}

void Autostart::start(Op op)
{
    if (m_busy) {
        if (!m_queued || op != Op::Read)
            m_next = op;
        m_queued = true;
        return;
    }
    m_busy = true;
    emit changed();

    if (faked()) {
        // The variable is the fake's whole store: a test sets the state the
        // user or the policy left, request() and disable() change it.
        QString state = qEnvironmentVariable("USHELLNT_AUTOSTART_FAKE");
        if (op == Op::Enable && state == QLatin1String("disabled"))
            state = QStringLiteral("enabled");
        else if (op == Op::Disable && state == QLatin1String("enabled"))
            state = QStringLiteral("disabled");
        qputenv("USHELLNT_AUTOSTART_FAKE", state.toUtf8());
        // Later, like the real one: the page sees busy first.
        QTimer::singleShot(0, this, [this, state] { finish(state, QString()); });
        return;
    }

#ifdef Q_OS_WIN
    if (!ShellState::packaged()) {
        QString error, elsewhere;
        QString state = op == Op::Read ? readRun(&elsewhere) : setRun(op == Op::Enable, &error);
        QTimer::singleShot(0, this, [this, state, error, elsewhere] { finish(state, error, elsewhere); });
        return;
    }
    QPointer<Autostart> self(this);
    std::thread([self, op] {
        QString state = QStringLiteral("unavailable");
        QString error;
        try {
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
        } catch (const winrt::hresult_error &) {
            // Already initialised on this thread: fine.
        }
        try {
            const StartupTask task = StartupTask::GetAsync(kTaskId).get();
            if (op == Op::Enable)
                state = taskState(task.RequestEnableAsync().get());
            else {
                if (op == Op::Disable)
                    task.Disable();
                state = taskState(task.State());
            }
        } catch (const winrt::hresult_error &e) {
            error = QString::fromWCharArray(e.message().c_str());
        }
        winrt::uninit_apartment();
        // From a thread that may outlive the application (the exit does not wait for it).
        if (QCoreApplication *app = QCoreApplication::instance())
            QMetaObject::invokeMethod(app, [self, state, error] {
                if (self)
                    self->finish(state, error);
            },
            Qt::QueuedConnection);
    }).detach();
#else
    Q_UNUSED(op)
    QTimer::singleShot(0, this, [this] { finish(QStringLiteral("unavailable"), QString()); });
#endif
}

void Autostart::finish(const QString &state, const QString &error, const QString &elsewhere)
{
    if (!error.isEmpty())
        qCWarning(lcAutostart).noquote() << "start at sign-in:" << error;
    if (!elsewhere.isEmpty() && elsewhere != m_elsewhere)
        qCInfo(lcAutostart).noquote() << "start at sign-in starts another copy:" << elsewhere;
    m_state = state;
    m_error = error;
    m_elsewhere = elsewhere;
    m_busy = false;
    emit changed();
    if (m_queued) {
        m_queued = false;
        start(m_next);
    }
}
