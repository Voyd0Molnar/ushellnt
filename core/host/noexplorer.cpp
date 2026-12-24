// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "noexplorer.h"

#include "hermetic.h"
#include "winnumbers.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QLoggingCategory>
#include <QProcess>
#include <QRegularExpression>
#include <QScreen>
#include <QXmlStreamReader>

#include <utility>

#ifdef Q_OS_WIN
#  include <QWinEventNotifier>
#  include <windows.h>
#  include <appmodel.h>
#  include <shellapi.h>

#  include <vector>
#endif

Q_LOGGING_CATEGORY(lcNoExplorer, "ushellnt.noexplorer")

namespace {

NoExplorer *g_instance = nullptr;

#ifdef Q_OS_WIN
struct Key
{
    UINT modifiers;
    UINT key;
    const char *what;
};
// Explorer's own, as it has them. Not Win+L (Windows' itself), not Win+X,
// Win+Tab and Win+V (menus, desktops and a history only Explorer has), not
// Win+1...0, T and B (WinNumbers has them already).
constexpr Key kKeys[] = {
    {MOD_WIN, 'E', "files"},      {MOD_WIN, 'R', "run"},         {MOD_WIN, 'D', "desktop"},
    {MOD_WIN, 'M', "desktop"},    {MOD_WIN, 'S', "search"},      {MOD_WIN, 'Q', "search"},
    {MOD_WIN | MOD_SHIFT, 'S', "snip"},
};
constexpr int kFirstId = 0x5400;

LRESULT CALLBACK heard(HWND window, UINT message, WPARAM w, LPARAM l)
{
    if (message == WM_HOTKEY && int(w) >= kFirstId && int(w) < kFirstId + int(std::size(kKeys))) {
        // Queued: what it leads to opens windows, not inside this call.
        const char *what = kKeys[int(w) - kFirstId].what;
        if (g_instance)
            QMetaObject::invokeMethod(g_instance, [what] { if (g_instance) emit g_instance->keyPressed(QLatin1String(what)); },
                                      Qt::QueuedConnection);
        return 0;
    }
    return DefWindowProcW(window, message, w, l);
}

// Where Windows keeps a minimised window when Explorer runs. Windows
// remembers the place per window: moved once, it goes there by itself.
constexpr int kAway = -32000;

void tuckAway(HWND window)
{
    if (!IsIconic(window) || !IsWindowVisible(window) || (GetWindowLongPtrW(window, GWL_STYLE) & WS_CHILD))
        return;
    RECT r{};
    if (!GetWindowRect(window, &r) || r.left <= kAway || r.top <= kAway)
        return;
    // Async: a window that hangs holds nothing up here.
    SetWindowPos(window, nullptr, kAway, kAway, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
}

void CALLBACK minimising(HWINEVENTHOOK, DWORD, HWND window, LONG object, LONG, DWORD, DWORD)
{
    if (object != OBJID_WINDOW || !window || !g_instance)
        return;
    // Told before the window gets there: looked at a moment later, and once
    // more for one that is slow.
    for (int ms : {30, 300})
        QTimer::singleShot(ms, g_instance, [window] { tuckAway(window); });
}

// The command of an app from the Store ("<package family>!<app>") as a file
// in the user's WindowsApps folder; empty: it has none.
QString commandFile(const QString &appId)
{
    const QString family = appId.section(QLatin1Char('!'), 0, 0), app = appId.section(QLatin1Char('!'), 1);
    UINT32 count = 0, length = 0;
    const auto *name = reinterpret_cast<const wchar_t *>(family.utf16());
    if (GetPackagesByPackageFamily(name, &count, nullptr, &length, nullptr) != ERROR_INSUFFICIENT_BUFFER || !count)
        return {};
    std::vector<PWSTR> packages(count);
    std::vector<wchar_t> text(length);
    if (GetPackagesByPackageFamily(name, &count, packages.data(), &length, text.data()) != ERROR_SUCCESS)
        return {};
    const QDir commands(qEnvironmentVariable("LOCALAPPDATA") + QStringLiteral("/Microsoft/WindowsApps/") + family);
    for (PWSTR package : packages) {
        UINT32 n = 0;
        if (GetPackagePathByFullName(package, &n, nullptr) != ERROR_INSUFFICIENT_BUFFER)
            continue;
        std::vector<wchar_t> path(n);
        if (GetPackagePathByFullName(package, &n, path.data()) != ERROR_SUCCESS)
            continue;
        QFile manifest(QDir(QString::fromWCharArray(path.data())).filePath(QStringLiteral("AppxManifest.xml")));
        if (!manifest.open(QIODevice::ReadOnly))
            continue;
        const QString command = NoExplorer::commandIn(manifest.readAll(), app);
        if (command.isEmpty())
            continue;
        const QString file = QDir::toNativeSeparators(commands.filePath(command));
        // A link of a kind of its own: Qt and CreateFile do not open it.
        if (GetFileAttributesW(reinterpret_cast<const wchar_t *>(file.utf16())) != INVALID_FILE_ATTRIBUTES)
            return file;
    }
    return {};
}
#endif

} // namespace

NoExplorer::NoExplorer(QObject *parent) : QObject(parent)
{
    if (!g_instance)
        g_instance = this;
    m_settle.setSingleShot(true);
    m_settle.setInterval(kSettleMs);
    connect(&m_settle, &QTimer::timeout, this, [this] {
#ifdef Q_OS_WIN
        if (!GetShellWindow())
            setActive(true);
        else
            look();
#endif
    });
    m_look.setInterval(kLookMs);
    connect(&m_look, &QTimer::timeout, this, &NoExplorer::look);
    connect(qApp, &QCoreApplication::aboutToQuit, this, [this] {
        m_settle.stop();
        m_look.stop();
        giveKeys();
        tuckMinimised(false);
    });
#ifdef Q_OS_WIN
    // Not offscreen and not in a test run: the machine's Explorer is none
    // of their business.
    if (QGuiApplication::platformName() == QLatin1String("windows") && !Hermetic::on())
        look();
    else
        m_test = true;
#else
    m_test = true;
#endif
}

NoExplorer::~NoExplorer()
{
    giveKeys();
    tuckMinimised(false);
#ifdef Q_OS_WIN
    delete m_ended;
    if (m_process)
        CloseHandle(m_process);
#endif
    if (g_instance == this)
        g_instance = nullptr;
}

NoExplorer *NoExplorer::instance()
{
    return g_instance;
}

// Explorer there: waits for its process to end. Not there: active once it
// has stayed away.
void NoExplorer::look()
{
#ifdef Q_OS_WIN
    if (m_test)
        return;
    const HWND shell = GetShellWindow();
    if (!shell) {
        if (!m_active && !m_settle.isActive())
            m_settle.start();
        return;
    }
    m_settle.stop();
    setActive(false);
    if (m_ended)
        return;
    DWORD pid = 0;
    GetWindowThreadProcessId(shell, &pid);
    m_process = OpenProcess(SYNCHRONIZE, FALSE, pid);
    if (!m_process) {
        // Another user's or a stronger one: looked at now and then instead.
        m_look.start();
        return;
    }
    m_ended = new QWinEventNotifier(m_process);
    connect(m_ended, &QWinEventNotifier::activated, this, [this] {
        m_ended->setEnabled(false);
        m_ended->deleteLater(); // inside its own signal
        m_ended = nullptr;
        CloseHandle(m_process);
        m_process = nullptr;
        qCInfo(lcNoExplorer) << "Explorer ended";
        m_settle.start();
    });
#endif
}

void NoExplorer::setActive(bool active)
{
    if (active == m_active)
        return;
    m_active = active;
    if (active) {
        qCInfo(lcNoExplorer) << "no Explorer: the bars keep their own room, its keys are answered here";
        if (!m_test)
            m_look.start();
        tuckMinimised(true);
        takeKeys();
    } else {
        qCInfo(lcNoExplorer) << "Explorer is back";
        m_look.stop();
        giveKeys();
        tuckMinimised(false);
    }
    emit activeChanged(active);
}

void NoExplorer::setGoneForTest(bool gone)
{
    m_test = true;
    setActive(gone);
}

void NoExplorer::setKeys(bool on)
{
    if (on == m_keys)
        return;
    m_keys = on;
    if (on && m_active)
        takeKeys();
    else
        giveKeys();
}

void NoExplorer::takeKeys()
{
    if (!m_keys)
        return;
    WinNumbers::takeDesktopKeys([](const QString &what) {
        if (g_instance)
            emit g_instance->keyPressed(what);
    });
#ifdef Q_OS_WIN
    if (m_test || m_window)
        return;
    const HINSTANCE instance = GetModuleHandleW(nullptr);
    WNDCLASSW wc{};
    wc.lpfnWndProc = heard;
    wc.hInstance = instance;
    wc.lpszClassName = L"uShellNT.NoExplorer";
    RegisterClassW(&wc); // again: fails, the class is there
    const HWND window = CreateWindowExW(0, wc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, instance, nullptr);
    if (!window)
        return;
    m_window = window;
    QStringList taken;
    for (int i = 0; i < int(std::size(kKeys)); ++i)
        if (!RegisterHotKey(window, kFirstId + i, kKeys[i].modifiers | MOD_NOREPEAT, kKeys[i].key))
            taken << QLatin1String(kKeys[i].what);
    if (!taken.isEmpty())
        qCInfo(lcNoExplorer).noquote() << "another program has the keys for" << taken.join(QStringLiteral(", "));
#endif
}

void NoExplorer::giveKeys()
{
    WinNumbers::takeDesktopKeys(nullptr);
#ifdef Q_OS_WIN
    const HWND window = HWND(std::exchange(m_window, nullptr));
    if (!window)
        return;
    for (int i = 0; i < int(std::size(kKeys)); ++i)
        UnregisterHotKey(window, kFirstId + i);
    DestroyWindow(window);
#endif
}

void NoExplorer::tuckMinimised(bool on)
{
#ifdef Q_OS_WIN
    if (m_test)
        return;
    if (on && !m_minimising) {
        m_minimising = SetWinEventHook(EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZESTART, nullptr, minimising, 0, 0,
                                       WINEVENT_OUTOFCONTEXT);
        // The ones minimised already.
        EnumWindows([](HWND window, LPARAM) -> BOOL { tuckAway(window); return TRUE; }, 0);
    } else if (!on && m_minimising) {
        UnhookWinEvent(HWINEVENTHOOK(std::exchange(m_minimising, nullptr)));
    }
#else
    Q_UNUSED(on)
#endif
}

bool NoExplorer::needsExplorerFor(const QString &target)
{
    // "<package name>_<publisher's 13 characters>!<app>": links and paths may
    // have a "!" too, and come this way.
    static const QRegularExpression packaged(QStringLiteral("^[A-Za-z0-9.-]+_[a-z0-9]{13}![A-Za-z0-9._-]+$"));
    return packaged.match(target).hasMatch()
           || target.startsWith(QLatin1String("ms-settings:"), Qt::CaseInsensitive);
}

bool NoExplorer::holdBack(const QString &target, bool withFiles)
{
    if (!m_active || !needsExplorerFor(target))
        return false;
    if (!withFiles && startByCommand(target))
        return true;
    qCInfo(lcNoExplorer).noquote() << "Windows starts it only while Explorer runs:" << target;
    emit needsExplorer(target);
    return true;
}

QString NoExplorer::commandIn(const QByteArray &manifest, const QString &application)
{
    // <Applications><Application Id="App"><Extensions><uap3:Extension ...>
    // <uap3:AppExecutionAlias><desktop:ExecutionAlias Alias="notepad.exe"/>
    QXmlStreamReader xml(manifest);
    bool mine = false;
    while (!xml.atEnd()) {
        const auto token = xml.readNext();
        if (token == QXmlStreamReader::StartElement && xml.name() == QLatin1String("Application")) {
            mine = xml.attributes().value(QLatin1String("Id")).compare(application, Qt::CaseInsensitive) == 0;
        } else if (token == QXmlStreamReader::EndElement && xml.name() == QLatin1String("Application")) {
            mine = false;
        } else if (mine && token == QXmlStreamReader::StartElement && xml.name() == QLatin1String("ExecutionAlias")) {
            const QString alias = xml.attributes().value(QLatin1String("Alias")).toString();
            // A file's name and no more: it is looked up in one folder.
            if (alias.endsWith(QLatin1String(".exe"), Qt::CaseInsensitive) && QFileInfo(alias).fileName() == alias
                && !alias.contains(QLatin1Char('\\')))
                return alias;
        }
    }
    return {};
}

bool NoExplorer::startByCommand(const QString &appId)
{
#ifdef Q_OS_WIN
    if (m_test || Hermetic::on() || !appId.contains(QLatin1Char('!')))
        return false;
    const QString file = commandFile(appId);
    if (file.isEmpty())
        return false;
    qCInfo(lcNoExplorer).noquote() << "started by its own command:" << file;
    return INT_PTR(ShellExecuteW(nullptr, L"open", reinterpret_cast<const wchar_t *>(file.utf16()), nullptr, nullptr,
                                 SW_SHOWNORMAL)) > 32;
#else
    Q_UNUSED(appId)
    return false;
#endif
}

bool NoExplorer::startExplorer()
{
    if (m_test || Hermetic::on())
        return true;
#ifdef Q_OS_WIN
    if (GetShellWindow())
        return true;
    wchar_t dir[MAX_PATH] = {};
    if (!GetWindowsDirectoryW(dir, MAX_PATH))
        return false;
    const QString exe = QDir(QString::fromWCharArray(dir)).absoluteFilePath(QStringLiteral("explorer.exe"));
    if (!QProcess::startDetached(exe, {}))
        return false;
    m_look.start(1000); // seen soon after it is there (setActive stops it)
    return true;
#else
    return false;
#endif
}

void NoExplorer::press(const QString &what)
{
    emit keyPressed(what);
}

QRect NoExplorer::workAreaOf(quint64 window)
{
#ifdef Q_OS_WIN
    MONITORINFO mi{};
    mi.cbSize = sizeof mi;
    if (GetMonitorInfoW(MonitorFromWindow(reinterpret_cast<HWND>(window), MONITOR_DEFAULTTOPRIMARY), &mi))
        return QRect(mi.rcWork.left, mi.rcWork.top, mi.rcWork.right - mi.rcWork.left, mi.rcWork.bottom - mi.rcWork.top);
#else
    Q_UNUSED(window)
#endif
    const QScreen *screen = QGuiApplication::primaryScreen();
    return screen ? screen->availableGeometry() : QRect();
}

bool NoExplorer::minimised(quint64 window, bool said)
{
#ifdef Q_OS_WIN
    if (const HWND h = reinterpret_cast<HWND>(window); IsWindow(h))
        return IsIconic(h);
#else
    Q_UNUSED(window)
#endif
    return said;
}

NoExplorer::Move NoExplorer::moveFor(const QString &direction, bool maximised, const QRect &work)
{
    const int half = work.width() / 2;
    if (direction == QLatin1String("left"))
        return {QStringLiteral("place"), QRect(work.left(), work.top(), half, work.height())};
    if (direction == QLatin1String("right"))
        return {QStringLiteral("place"), QRect(work.left() + half, work.top(), work.width() - half, work.height())};
    if (direction == QLatin1String("up"))
        return {maximised ? QString() : QStringLiteral("maximize"), {}};
    if (direction == QLatin1String("down"))
        return {maximised ? QStringLiteral("restore") : QStringLiteral("minimize"), {}};
    return {};
}
