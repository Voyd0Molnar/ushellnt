// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// The audio provider's decisions that need no Windows
// (plugins/ushellnt.audio/audiologic.h): which sessions the mixer lists,
// when an app's own name replaces a session's, and caches kept to the
// processes still playing. No real audio is touched.

#include "audiologic.h"

#include <QTest>

using namespace AudioLogic;

class TestAudioLogic : public QObject
{
    Q_OBJECT

private slots:
    void sessionsOfEndedAppsGo()
    {
        // Playing: listed, whatever the process check would say.
        QVERIFY(showSession(SessionState::Active, false, false));
        QVERIFY(showSession(SessionState::Active, false, true));
        // Quiet but running: listed (its volume can still be set).
        QVERIFY(showSession(SessionState::Inactive, false, false));
        // Quiet and its app ended: gone.
        QVERIFY(!showSession(SessionState::Inactive, false, true));
        // Expired: gone, system sounds too.
        QVERIFY(!showSession(SessionState::Expired, false, false));
        QVERIFY(!showSession(SessionState::Expired, true, false));
        // System sounds belong to no app that could end.
        QVERIFY(showSession(SessionState::Inactive, true, true));
    }

    void unreadableNamesAreReplaced()
    {
        QVERIFY(wantsAppName(QString()));
        QVERIFY(wantsAppName(QStringLiteral("   ")));
        QVERIFY(wantsAppName(QStringLiteral("@%SystemRoot%\\System32\\AudioSrv.Dll,-202")));
        QVERIFY(!wantsAppName(QStringLiteral("Spotify")));
        QVERIFY(!wantsAppName(QStringLiteral("Mail @ work")));
    }

    void cachesKeepOnlyPlayingProcesses()
    {
        QHash<quint32, QString> paths{{10, QStringLiteral("C:\\a.exe")},
                                      {20, QStringLiteral("C:\\b.exe")},
                                      {30, QString()}};
        keepOnly(paths, QSet<quint32>{20, 40});
        QCOMPARE(paths.size(), 1);
        QCOMPARE(paths.value(20), QStringLiteral("C:\\b.exe"));
        // A process id seen again later starts without the old app's path.
        QVERIFY(!paths.contains(10));
        keepOnly(paths, QSet<quint32>{});
        QVERIFY(paths.isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestAudioLogic)
#include "tst_audiologic.moc"
