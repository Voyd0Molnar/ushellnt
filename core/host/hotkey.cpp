// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "hotkey.h"

#include "hermetic.h"
#include "shortcuts.h"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QLoggingCategory>
#include <QTimer>

#ifdef Q_OS_WIN
#  include <windows.h>
#endif

Q_LOGGING_CATEGORY(lcHotkey, "ushellnt.hotkey")

namespace {

QStringList &takenForTest()
{
    static QStringList keys;
    return keys;
}

// Said after the constructor returns, so whoever made the key can connect
// first and the host hears every taken key of one start in the same turn.
void report(const QString &keys)
{
    QTimer::singleShot(0, GlobalHotkey::reporter(), [keys] { emit GlobalHotkey::reporter()->taken(keys); });
}

} // namespace

GlobalHotkeyReporter *GlobalHotkey::reporter()
{
    static GlobalHotkeyReporter *r = new GlobalHotkeyReporter;
    return r;
}

void GlobalHotkey::setTakenForTest(const QStringList &keys)
{
    QStringList normalised;
    for (const QString &k : keys)
        normalised << Shortcuts::normalise(k);
    takenForTest() = normalised;
}

GlobalHotkey::GlobalHotkey(const QString &keys, QObject *parent) : QObject(parent), m_keys(Shortcuts::normalise(keys))
{
    if (m_keys.isEmpty()) {
        if (!keys.trimmed().isEmpty())
            qCWarning(lcHotkey).noquote() << "not a key combination:" << keys;
        m_state = State::Invalid;
        return;
    }
    const QKeyCombination combination = Shortcuts::parse(m_keys);
    if (!Shortcuts::globalKeySupported(combination.key())) {
        qCWarning(lcHotkey).noquote() << "unsupported key in" << keys;
        m_state = State::Invalid;
        return;
    }
    // Keys are taken for the whole desktop: never by a shell nobody sees
    // (offscreen - tests, --grab), which would take them from the user's own
    // shell, or from a test running next to it (ctest -j). Nor in a hermetic
    // test run on the real platform (core/common/hermetic.h: the guard and
    // host CTests that start the shipped binaries). A test may still say a
    // key is held by another program (setTakenForTest).
    if (QGuiApplication::platformName() == QLatin1String("offscreen") || Hermetic::on()) {
        if (takenForTest().contains(m_keys)) {
            qCInfo(lcHotkey).noquote() << "test: as if another program had" << m_keys;
            m_state = State::Taken;
            report(m_keys);
            return;
        }
        qCInfo(lcHotkey).noquote() << "offscreen or a hermetic test run: not listening for" << m_keys;
        return;
    }
#ifdef Q_OS_WIN
    UINT mods = MOD_NOREPEAT;
    if (combination.keyboardModifiers() & Qt::ControlModifier) mods |= MOD_CONTROL;
    if (combination.keyboardModifiers() & Qt::AltModifier) mods |= MOD_ALT;
    if (combination.keyboardModifiers() & Qt::ShiftModifier) mods |= MOD_SHIFT;
    if (combination.keyboardModifiers() & Qt::MetaModifier) mods |= MOD_WIN;
    UINT vk = 0;
    const Qt::Key key = combination.key();
    if (key == Qt::Key_Space) vk = VK_SPACE;
    else if (key >= Qt::Key_A && key <= Qt::Key_Z) vk = UINT('A' + (key - Qt::Key_A));
    else if (key >= Qt::Key_0 && key <= Qt::Key_9) vk = UINT('0' + (key - Qt::Key_0));
    else if (key >= Qt::Key_F1 && key <= Qt::Key_F24) vk = UINT(VK_F1 + (key - Qt::Key_F1));
    static int next = 0x5500;
    m_id = ++next;
    if (!RegisterHotKey(nullptr, m_id, mods, vk)) {
        qCWarning(lcHotkey).noquote() << m_keys << "is taken by another program (RegisterHotKey failed)";
        m_state = State::Taken;
        report(m_keys);
        return;
    }
    m_state = State::Listening;
    QCoreApplication::instance()->installNativeEventFilter(this);
    qCInfo(lcHotkey).noquote() << "listening for" << m_keys;
#endif
}

GlobalHotkey::~GlobalHotkey()
{
#ifdef Q_OS_WIN
    if (m_state == State::Listening) {
        UnregisterHotKey(nullptr, m_id);
        QCoreApplication::instance()->removeNativeEventFilter(this);
    }
#endif
}

bool GlobalHotkey::nativeEventFilter(const QByteArray &type, void *message, qintptr *)
{
#ifdef Q_OS_WIN
    if (type == "windows_generic_MSG") {
        const MSG *msg = static_cast<const MSG *>(message);
        if (msg->message == WM_HOTKEY && int(msg->wParam) == m_id) {
            emit pressed();
            return true;
        }
    }
#else
    Q_UNUSED(type)
    Q_UNUSED(message)
#endif
    return false;
}
