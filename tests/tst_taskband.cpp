// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Windows' own taskbar pins as Explorer lists them (Taskband's Favorites):
// made-up lists of real item ID lists - a program, a shortcut, an app in
// shell:AppsFolder - and damaged ones; the registry is never read.
#include "pinlist.h"
#include "winshell.h"

#include <QDir>
#include <QElapsedTimer>
#include <QTemporaryDir>
#include <QTest>
#include <QtEndian>

#include <windows.h>
#include <shlobj.h>
#include <shobjidl.h>

namespace {

// An item ID list's bytes, as Explorer keeps them.
QByteArray idListOf(const QString &name)
{
    PIDLIST_ABSOLUTE pidl = nullptr;
    if (FAILED(SHParseDisplayName(reinterpret_cast<const wchar_t *>(name.utf16()), nullptr, &pidl, 0, nullptr)) || !pidl)
        return {};
    const QByteArray bytes(reinterpret_cast<const char *>(pidl), qsizetype(ILGetSize(pidl)));
    CoTaskMemFree(pidl);
    return bytes;
}

// One pin's entry: a 0, its size, its bytes.
QByteArray entry(const QByteArray &list)
{
    QByteArray out(5, '\0');
    qToLittleEndian<quint32>(quint32(list.size()), out.data() + 1);
    return out + list;
}

QString windowsDir()
{
    wchar_t windows[MAX_PATH];
    GetWindowsDirectoryW(windows, MAX_PATH);
    return QString::fromWCharArray(windows);
}

// A shortcut to cmd.exe in `dir`.
QString makeShortcut(const QString &dir)
{
    const QString lnk = QDir::toNativeSeparators(dir + QStringLiteral("/Prompt.lnk"));
    const QString target = windowsDir() + QStringLiteral("\\System32\\cmd.exe");
    IShellLinkW *link = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))) || !link)
        return {};
    link->SetPath(reinterpret_cast<const wchar_t *>(target.utf16()));
    IPersistFile *file = nullptr;
    bool saved = false;
    if (SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&file))) && file) {
        saved = SUCCEEDED(file->Save(reinterpret_cast<const wchar_t *>(lnk.utf16()), TRUE));
        file->Release();
    }
    link->Release();
    return saved ? lnk : QString();
}

} // namespace

class TestTaskband : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase() { CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED); }

    // Whole lists only, in order; a damaged one is skipped, a size past
    // the end ends the list, 0xFF ends it.
    void itemsAreChecked()
    {
        const QByteArray a = QByteArray::fromHex("05000102030000");  // one SHITEMID, then 0
        const QByteArray b = QByteArray::fromHex("0400aabb0300cc0000"); // two
        const QByteArray damaged = QByteArray::fromHex("0100ff0000");  // an SHITEMID of 1 byte
        const QByteArray empty = QByteArray::fromHex("0000");          // no SHITEMID at all
        QByteArray blob = entry(a) + entry(damaged) + entry(empty) + entry(b) + QByteArray(1, '\xff') + entry(a);
        QCOMPARE(WinShell::taskbandItems(blob), (QList<QByteArray>{a, b}));
        QByteArray cut = entry(a) + entry(b);
        cut.chop(3);
        QCOMPARE(WinShell::taskbandItems(cut), (QList<QByteArray>{a}));
        QVERIFY(WinShell::taskbandItems({}).isEmpty());
        QVERIFY(WinShell::taskbandItems(QByteArray(3, 'x')).isEmpty());
    }

    // A program is its lowercase path, a shortcut the app it starts, an
    // app in shell:AppsFolder its AUMID (Settings: a Store app pinned from
    // Start, which leaves no shortcut); each once, in the list's order.
    void appIdsOfPins()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString lnk = makeShortcut(dir.path());
        QVERIFY(!lnk.isEmpty());
        const QString explorer = windowsDir() + QStringLiteral("\\explorer.exe");
        const QString settings = QStringLiteral("windows.immersivecontrolpanel_cw5n1h2txyewy!microsoft.windows.immersivecontrolpanel");
        const QByteArray exe = idListOf(explorer);
        const QByteArray shortcut = idListOf(lnk);
        const QByteArray app = idListOf(QStringLiteral("shell:AppsFolder\\") + settings);
        QVERIFY(!exe.isEmpty());
        QVERIFY(!shortcut.isEmpty());
        QVERIFY(!app.isEmpty());

        const QByteArray blob = entry(app) + entry(exe) + entry(QByteArray::fromHex("0100ff0000")) + entry(shortcut)
                                + entry(exe) + QByteArray(1, '\xff');
        QCOMPARE(WinShell::appIdsOfTaskband(blob),
                 (QStringList{settings, explorer.toLower(), (windowsDir() + QStringLiteral("\\System32\\cmd.exe")).toLower()}));
        QVERIFY(WinShell::appIdsOfTaskband({}).isEmpty());
    }

    // An app that is there, one that is gone, and what cannot be told at once.
    void appsThere()
    {
        const QString windows = windowsDir();
        QVERIFY(WinShell::isThere((windows + QStringLiteral("\\explorer.exe")).toLower()));
        QVERIFY(WinShell::isThere(QStringLiteral("windows.immersivecontrolpanel_cw5n1h2txyewy!microsoft.windows.immersivecontrolpanel")));
        QVERIFY(!WinShell::isThere(windows + QStringLiteral("\\no-such-program.exe")));
        QVERIFY(!WinShell::isThere(windows + QStringLiteral("\\no-such-folder\\program.exe")));
        QVERIFY(!WinShell::isThere(QStringLiteral("NoSuch.App_0000000000000!App")));
        QVERIFY(!WinShell::isThere(QStringLiteral("No.Such.Program")));
        QElapsedTimer clock;
        clock.start();
        QVERIFY(WinShell::isThere(QStringLiteral("\\\\no-such-server\\share\\program.exe")));
        QVERIFY2(clock.elapsed() < 500, "waited for a server");
        // Ten pins are looked at while windows change: not a frame's worth of time.
        clock.restart();
        for (int i = 0; i < 10; ++i)
            WinShell::isThere(QStringLiteral("NoSuch.App_%1!App").arg(i));
        qInfo("ten apps looked for in %lld ms", clock.elapsed());
    }

    // Pins whose app is gone are left out and kept; a pin goes where the
    // shown ones say, the hidden ones stay around it.
    void pinPlaces()
    {
        const QStringList pins{"a", "gone", "b", "c"};
        const QStringList shown = PinList::shown(pins, [](const QString &id) { return id != QLatin1String("gone"); });
        QCOMPARE(shown, (QStringList{"a", "b", "c"}));
        QCOMPARE(PinList::withPin(pins, shown, "new", -1), (QStringList{"a", "gone", "b", "c", "new"}));
        QCOMPARE(PinList::withPin(pins, shown, "new", 9), (QStringList{"a", "gone", "b", "c", "new"}));
        QCOMPARE(PinList::withPin(pins, shown, "new", 1), (QStringList{"a", "gone", "new", "b", "c"}));
        QCOMPARE(PinList::withPin(pins, shown, "new", 0), (QStringList{"new", "a", "gone", "b", "c"}));
        // Moved: counted without itself, as the dock counts.
        QCOMPARE(PinList::withPin(pins, shown, "c", 0), (QStringList{"c", "a", "gone", "b"}));
        QCOMPARE(PinList::withPin(pins, shown, "a", 1), (QStringList{"gone", "b", "a", "c"}));
        QCOMPARE(PinList::withPin(pins, shown, "a", 2), (QStringList{"gone", "b", "c", "a"}));
        // With none gone it is plain insertion, as before.
        const QStringList all{"a", "b", "c"};
        for (int i = 0; i <= 3; ++i) {
            QStringList plain = all;
            plain.insert(i, "new");
            QCOMPARE(PinList::withPin(all, all, "new", i), plain);
        }
    }

    // What a Start entry, a pin or a dropped path stands for.
    void entries()
    {
        QCOMPARE(WinShell::appIdOfEntry(QStringLiteral("MSEdge")), QStringLiteral("MSEdge"));
        QCOMPARE(WinShell::appIdOfEntry(QStringLiteral("Microsoft.WindowsStore_8wekyb3d8bbwe!App")),
                 QStringLiteral("Microsoft.WindowsStore_8wekyb3d8bbwe!App"));
        QCOMPARE(WinShell::appIdOfEntry(QStringLiteral("{6D809377-6AF0-444B-8957-A3773F02200E}/LibreOffice/program/scalc.exe")),
                 QStringLiteral("{6d809377-6af0-444b-8957-a3773f02200e}\\libreoffice\\program\\scalc.exe"));
        QCOMPARE(WinShell::appIdOfEntry(QStringLiteral("C:/Tools/App.EXE")), QStringLiteral("c:\\tools\\app.exe"));
    }
};

QTEST_GUILESS_MAIN(TestTaskband)
#include "tst_taskband.moc"
