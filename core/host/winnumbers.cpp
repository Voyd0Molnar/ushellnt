// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "winnumbers.h"

#include "hermetic.h"

#include "caller.h"
#include "surface.h"

#include <QCursor>
#include <QGuiApplication>
#include <QList>
#include <QLoggingCategory>
#include <QPointer>
#include <QQmlEngine>
#include <QScreen>
#include <QStringList>

#include <atomic>
#include <functional>
#include <utility>

#ifdef Q_OS_WIN
#  include "hookthread.h"

#  include <memory>
#  include <windows.h>
#endif

Q_LOGGING_CATEGORY(lcWinNumbers, "ushellnt.winnumbers")

namespace {

// What the hook takes, set by the GUI thread, read on the hook's: whether
// any object takes Win+1..0, and which Win+<letter>s (bit 0 = A).
std::atomic<bool> g_takeNumbers{false};
std::atomic<quint32> g_takeLetters{0};
// Whether any object takes Ctrl+Win+arrows (the workspace grid).
std::atomic<bool> g_takeArrows{false};
// Whether the Windows key alone and Win+<arrow> are ours: only without
// Explorer (WinNumbers::takeDesktopKeys).
std::atomic<bool> g_takeDesktop{false};

// The objects, the hook and who gets a press. Lives in the GUI thread.
class Hub : public QObject
{
public:
    static Hub *instance()
    {
        static QPointer<Hub> hub;
        if (!hub)
            hub = new Hub(qApp);
        return hub;
    }
    ~Hub() override { stopHook(); }

    // Looked at once QML has set the new object's properties (a tray's
    // numbers: false must not start the hook for a moment).
    void add(WinNumbers *o)
    {
        m_objects.append(o);
        QMetaObject::invokeMethod(this, [this] { update(); }, Qt::QueuedConnection);
    }
    void remove(WinNumbers *o) { m_objects.removeAll(o); update(); }

    void update()
    {
        bool numbers = false, arrows = false;
        quint32 letters = 0;
        for (const QPointer<WinNumbers> &o : std::as_const(m_objects)) {
            if (!o || !o->enabled() || !o->mine())
                continue;
            numbers = numbers || o->numbers();
            arrows = arrows || o->takeArrows();
            if (o->takeLetters())
                letters |= letterBits(o->letters());
        }
        g_takeNumbers = numbers;
        g_takeLetters = letters;
        g_takeArrows = arrows;
        g_takeDesktop = bool(m_desktop);
        (numbers || letters || arrows || m_desktop) ? startHook() : stopHook();
    }

    void setDesktop(const std::function<void(const QString &)> &heard)
    {
        if (!heard && !m_desktop)
            return;
        m_desktop = heard;
        update();
    }
    bool deliverDesktop(const QString &what)
    {
        if (!m_desktop)
            return false;
        m_desktop(what);
        return true;
    }

    static quint32 letterBits(const QString &letters)
    {
        quint32 bits = 0;
        for (QChar c : letters) {
            const char16_t u = c.toUpper().unicode();
            if (u >= u'A' && u <= u'Z')
                bits |= 1u << (u - u'A');
        }
        return bits & ~WinNumbers::neverTakenMask();
    }

    // The object a press goes to among `candidates`: the one on the active
    // window's monitor, else on the primary one, else the first.
    static WinNumbers *pick(const QList<WinNumbers *> &candidates, const QString &foregroundScreen)
    {
        if (candidates.isEmpty())
            return nullptr;
        const QString primary = QGuiApplication::primaryScreen()
                                    ? Surface::screenId(QGuiApplication::primaryScreen()) : QString();
        for (const QString &screen : {foregroundScreen, primary}) {
            for (WinNumbers *o : candidates)
                if (!screen.isEmpty() && o->screen() == screen)
                    return o;
        }
        return candidates.first();
    }

    bool deliverLetter(const QString &letter, const QString &foregroundScreen)
    {
        const quint32 bit = letterBits(letter);
        if (!bit)
            return false;
        QList<WinNumbers *> answering;
        for (const QPointer<WinNumbers> &o : std::as_const(m_objects))
            if (o && o->enabled() && o->mine() && (letterBits(o->letters()) & bit))
                answering.append(o);
        WinNumbers *target = pick(answering, foregroundScreen);
        if (!target)
            return false;
        qCDebug(lcWinNumbers, "Win+%s to the widget on %s", qPrintable(letter.toUpper()), qPrintable(target->screen()));
        emit target->letterPressed(letter.toUpper());
        return true;
    }

    bool deliverArrow(const QString &direction, const QString &foregroundScreen)
    {
        static const QStringList directions{QStringLiteral("left"), QStringLiteral("right"), QStringLiteral("up"),
                                            QStringLiteral("down")};
        if (!directions.contains(direction))
            return false;
        QList<WinNumbers *> answering;
        for (const QPointer<WinNumbers> &o : std::as_const(m_objects))
            if (o && o->enabled() && o->mine() && o->takeArrows())
                answering.append(o);
        WinNumbers *target = pick(answering, foregroundScreen);
        if (!target)
            return false;
        qCDebug(lcWinNumbers, "Ctrl+Win+%s to the widget on %s", qPrintable(direction), qPrintable(target->screen()));
        emit target->arrowPressed(direction);
        return true;
    }

    void deliver(int number, bool shift, const QString &foregroundScreen)
    {
        QList<WinNumbers *> enabled;
        for (const QPointer<WinNumbers> &o : std::as_const(m_objects))
            if (o && o->enabled() && o->numbers() && o->mine())
                enabled.append(o);
        WinNumbers *target = pick(enabled, foregroundScreen);
        if (!target)
            return;
        qCDebug(lcWinNumbers, "Win+%s%d to the widget on %s", shift ? "Shift+" : "", number % 10,
                qPrintable(target->screen()));
        emit target->pressed(number, shift);
    }

    bool hooked() const
    {
#ifdef Q_OS_WIN
        return m_hook && m_hook->hooked();
#else
        return false;
#endif
    }

    // Windows removes a slow hook without telling: set it again at the
    // moments one is most often lost (the host calls this).
    void rehook()
    {
#ifdef Q_OS_WIN
        if (m_hook)
            m_hook->rehook();
#endif
    }

private:
    using QObject::QObject;

#ifdef Q_OS_WIN
    void startHook();
    void stopHook();
    std::unique_ptr<HookThread> m_hook;
#else
    void startHook() {}
    void stopHook() {}
#endif

    QList<QPointer<WinNumbers>> m_objects;
    std::function<void(const QString &)> m_desktop;
};

#ifdef Q_OS_WIN

// Hook state: only touched on the hook's thread.
Hub *g_hub = nullptr; // set before the thread starts
bool g_lwin = false, g_rwin = false, g_shift = false, g_ctrl = false, g_alt = false;
bool g_winAlone = false; // Win went down and nothing else since
bool g_digitDown[10] = {};
quint32 g_letterDown = 0; // Win+<letter>s we took whose release is still to come
quint32 g_arrowDown = 0;  // Ctrl+Win+<arrow>s we took (bit per VK_LEFT…VK_DOWN)

constexpr WORD kMaskKey = 0xE8; // an unassigned virtual key

QString foregroundScreen()
{
    HMONITOR monitor = MonitorFromWindow(GetForegroundWindow(), MONITOR_DEFAULTTOPRIMARY);
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof mi;
    return GetMonitorInfoW(monitor, &mi) ? QString::fromWCharArray(mi.szDevice) : QString();
}
// The same, for code where a parameter of that name hides it.
QString foregroundScreen_() { return foregroundScreen(); }

// A release typed on another desktop never reaches the hook: Win+L and
// Ctrl+Alt+Del let go on the secure desktop, so Win (or Ctrl and Alt)
// stayed "down" here after unlocking - a plain 1 became Win+1, or Win+1
// stopped working until Ctrl was pressed again. Before a digit or letter is
// taken, a modifier believed down is checked against the system's state
// (cheap, no other thread). Only ever cleared: the Win keys are passed on,
// so their state is the system's.
void forgetModifiersLetGoElsewhere()
{
    const auto held = [](int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; };
    g_lwin = g_lwin && held(VK_LWIN);
    g_rwin = g_rwin && held(VK_RWIN);
    g_shift = g_shift && held(VK_SHIFT);
    g_ctrl = g_ctrl && held(VK_CONTROL);
    g_alt = g_alt && held(VK_MENU);
}

LRESULT CALLBACK keyboardHook(int code, WPARAM w, LPARAM l)
{
    if (code != HC_ACTION)
        return CallNextHookEx(nullptr, code, w, l);
    const auto *k = reinterpret_cast<const KBDLLHOOKSTRUCT *>(l);
    if (k->flags & LLKHF_INJECTED) // including our own mask key
        return CallNextHookEx(nullptr, code, w, l);
    const bool down = w == WM_KEYDOWN || w == WM_SYSKEYDOWN;
    if (k->vkCode != VK_LWIN && k->vkCode != VK_RWIN) {
        g_winAlone = g_winAlone && !down;
    } else if (down) {
        if (!g_lwin && !g_rwin) // not its repeat
            g_winAlone = !g_ctrl && !g_alt && !g_shift;
    } else if (std::exchange(g_winAlone, false) && g_takeDesktop.load()) {
        QMetaObject::invokeMethod(g_hub, [] { g_hub->deliverDesktop(QStringLiteral("start")); }, Qt::QueuedConnection);
    }
    switch (k->vkCode) {
    case VK_LWIN: g_lwin = down; break;
    case VK_RWIN: g_rwin = down; break;
    case VK_LSHIFT: case VK_RSHIFT: case VK_SHIFT: g_shift = down; break;
    case VK_LCONTROL: case VK_RCONTROL: case VK_CONTROL: g_ctrl = down; break;
    case VK_LMENU: case VK_RMENU: case VK_MENU: g_alt = down; break;
    default: break;
    }
    if (k->vkCode >= VK_LEFT && k->vkCode <= VK_DOWN) {
        // Ctrl+Win+<arrow> for the workspace grid, Win+<arrow> for the
        // window in front (without Explorer). Our own presses (the
        // provider's switch) are injected and went on above.
        const quint32 bit = 1u << (k->vkCode - VK_LEFT);
        if (!down) {
            if (g_arrowDown & bit) {
                g_arrowDown &= ~bit;
                return 1;
            }
            return CallNextHookEx(nullptr, code, w, l);
        }
        const bool grid = g_takeArrows.load(), desktop = g_takeDesktop.load();
        if (grid || desktop)
            forgetModifiersLetGoElsewhere();
        if (!(g_ctrl ? grid : desktop) || !(g_lwin || g_rwin) || g_alt || g_shift)
            return CallNextHookEx(nullptr, code, w, l);
        const bool toGrid = g_ctrl;
        const bool repeat = (g_arrowDown & bit) != 0;
        g_arrowDown |= bit;
        if (!repeat) {
            INPUT in[2] = {}; // keeps the Start menu closed, as for the digits
            in[0].type = INPUT_KEYBOARD;
            in[0].ki.wVk = kMaskKey;
            in[1] = in[0];
            in[1].ki.dwFlags = KEYEVENTF_KEYUP;
            SendInput(2, in, sizeof(INPUT));
            static const char *const names[4] = {"left", "up", "right", "down"}; // VK_LEFT, VK_UP, VK_RIGHT, VK_DOWN
            const QString direction = QString::fromLatin1(names[k->vkCode - VK_LEFT]);
            const QString screen = foregroundScreen();
            QMetaObject::invokeMethod(g_hub, [direction, screen, toGrid] {
                toGrid ? g_hub->deliverArrow(direction, screen) : g_hub->deliverDesktop(direction);
            }, Qt::QueuedConnection);
        }
        return 1;
    }
    if (k->vkCode >= 'A' && k->vkCode <= 'Z') {
        const quint32 bit = 1u << (k->vkCode - 'A');
        if (!down) {
            if (g_letterDown & bit) { // the release of a letter we took
                g_letterDown &= ~bit;
                return 1;
            }
            return CallNextHookEx(nullptr, code, w, l);
        }
        // Win+<letter> alone; Win+Shift/Ctrl/Alt+<letter> stay the system's.
        if (g_takeLetters.load() & bit)
            forgetModifiersLetGoElsewhere();
        if (!(g_takeLetters.load() & bit) || !(g_lwin || g_rwin) || g_ctrl || g_alt || g_shift)
            return CallNextHookEx(nullptr, code, w, l);
        const bool repeat = (g_letterDown & bit) != 0;
        g_letterDown |= bit;
        if (!repeat) {
            INPUT in[2] = {}; // keeps the Start menu closed, as for the digits
            in[0].type = INPUT_KEYBOARD;
            in[0].ki.wVk = kMaskKey;
            in[1] = in[0];
            in[1].ki.dwFlags = KEYEVENTF_KEYUP;
            SendInput(2, in, sizeof(INPUT));
            const QString letter(QChar(char16_t(k->vkCode)));
            const QString screen = foregroundScreen();
            QMetaObject::invokeMethod(g_hub, [letter, screen] {
                g_hub->deliverLetter(letter, screen);
            }, Qt::QueuedConnection);
        }
        return 1;
    }
    if (k->vkCode < '0' || k->vkCode > '9' || !g_takeNumbers.load())
        return CallNextHookEx(nullptr, code, w, l);
    const int digit = int(k->vkCode - '0');
    if (!down) {
        // The release of a digit we took goes nowhere either.
        if (g_digitDown[digit]) {
            g_digitDown[digit] = false;
            return 1;
        }
        return CallNextHookEx(nullptr, code, w, l);
    }
    forgetModifiersLetGoElsewhere();
    if (!(g_lwin || g_rwin) || g_ctrl || g_alt)
        return CallNextHookEx(nullptr, code, w, l);
    const bool repeat = g_digitDown[digit];
    g_digitDown[digit] = true;
    if (!repeat) {
        // Something between Win down and Win up keeps the Start menu closed.
        INPUT in[2] = {};
        in[0].type = INPUT_KEYBOARD;
        in[0].ki.wVk = kMaskKey;
        in[1] = in[0];
        in[1].ki.dwFlags = KEYEVENTF_KEYUP;
        SendInput(2, in, sizeof(INPUT));
        const int number = digit == 0 ? 10 : digit;
        const bool shift = g_shift;
        const QString screen = foregroundScreen(); // before anything changes it
        QMetaObject::invokeMethod(g_hub, [number, shift, screen] {
            g_hub->deliver(number, shift, screen);
        }, Qt::QueuedConnection);
    }
    return 1; // Explorer never sees it
}

void Hub::startHook()
{
    // Not under the offscreen platform (tests), nor in a hermetic test run
    // (core/common/hermetic.h): the keys are the user's.
    if ((m_hook && m_hook->running()) || QGuiApplication::platformName() != QLatin1String("windows") || Hermetic::on())
        return;
    g_hub = this;
    // Its own thread (hookthread.h): a busy GUI thread must not hold up
    // every key press in the system, and Windows drops hooks that answer late.
    if (!m_hook)
        m_hook = std::make_unique<HookThread>(keyboardHook, "Win keys");
    if (!m_hook->start()) {
        qCWarning(lcWinNumbers, "cannot take the Win keys");
        return;
    }
    qCInfo(lcWinNumbers, "Win keys taken from Explorer (Win+1..0: %s, letters: %08x, Ctrl+Win+arrows: %s, Win alone and Win+arrows: %s)",
           g_takeNumbers.load() ? "yes" : "no", unsigned(g_takeLetters.load()), g_takeArrows.load() ? "yes" : "no",
           g_takeDesktop.load() ? "yes" : "no");
}

void Hub::stopHook()
{
    if (!m_hook || !m_hook->running())
        return;
    m_hook->stop();
    qCInfo(lcWinNumbers, "Win keys given back");
}

#endif

} // namespace

WinNumbers::WinNumbers(QObject *parent) : QObject(parent)
{
    Hub::instance()->add(this);
}

WinNumbers::~WinNumbers()
{
    Hub::instance()->remove(this);
}

void WinNumbers::setEnabled(bool enabled)
{
    if (m_enabled == enabled)
        return;
    m_enabled = enabled;
    emit enabledChanged();
    Hub::instance()->update();
}

void WinNumbers::setScreen(const QString &screen)
{
    if (m_screen == screen)
        return;
    m_screen = screen;
    emit screenChanged();
}

// A system-wide keyboard hook is the shell's own (docs/plugin-api.md,
// "internal"): a third-party plugin declaring WinNumbers would otherwise
// swallow Win+1...0 and any Win+letter for every app. Asked once, of the
// file that made the object (its maker counts, Caller::current), once QML
// has set it up; code made from C++ (tests, tools) is the core's.
bool WinNumbers::mine() const
{
    if (m_mine >= 0)
        return m_mine == 1;
    const bool yes = Caller::internal(QStringLiteral("take Win+ keys"), this);
    if (QQmlEngine::contextForObject(this)) // known for good once QML made it
        m_mine = yes ? 1 : 0;
    return yes;
}

void WinNumbers::setNumbers(bool numbers)
{
    if (m_numbers == numbers)
        return;
    m_numbers = numbers;
    emit numbersChanged();
    Hub::instance()->update();
}

void WinNumbers::setLetters(const QString &letters)
{
    if (m_letters == letters)
        return;
    m_letters = letters;
    emit lettersChanged();
    Hub::instance()->update();
}

void WinNumbers::setTakeLetters(bool take)
{
    if (m_takeLetters == take)
        return;
    m_takeLetters = take;
    emit lettersChanged();
    Hub::instance()->update();
}

void WinNumbers::press(int number, bool shift, const QString &foregroundScreen)
{
    Hub::instance()->deliver(number, shift, foregroundScreen);
}

bool WinNumbers::pressLetter(const QString &letter, const QString &foregroundScreen)
{
    QString screen = foregroundScreen;
    if (screen.isEmpty()) {
#ifdef Q_OS_WIN
        if (QGuiApplication::platformName() == QLatin1String("windows"))
            screen = foregroundScreen_();
#endif
        if (screen.isEmpty())
            if (QScreen *s = QGuiApplication::screenAt(QCursor::pos()))
                screen = Surface::screenId(s);
    }
    return Hub::instance()->deliverLetter(letter, screen);
}

void WinNumbers::takeDesktopKeys(const std::function<void(const QString &)> &heard)
{
    Hub::instance()->setDesktop(heard);
}

bool WinNumbers::pressDesktopKey(const QString &what)
{
    return Hub::instance()->deliverDesktop(what);
}

void WinNumbers::setTakeArrows(bool take)
{
    if (m_takeArrows == take)
        return;
    m_takeArrows = take;
    emit takeArrowsChanged();
    Hub::instance()->update();
}

bool WinNumbers::pressArrow(const QString &direction, const QString &foregroundScreen)
{
    QString screen = foregroundScreen;
    if (screen.isEmpty()) {
#ifdef Q_OS_WIN
        if (QGuiApplication::platformName() == QLatin1String("windows"))
            screen = foregroundScreen_();
#endif
        if (screen.isEmpty())
            if (QScreen *s = QGuiApplication::screenAt(QCursor::pos()))
                screen = Surface::screenId(s);
    }
    return Hub::instance()->deliverArrow(direction, screen);
}

bool WinNumbers::keysTaken()
{
    return Hub::instance()->hooked();
}

void WinNumbers::rehookKeys()
{
    Hub::instance()->rehook();
}
