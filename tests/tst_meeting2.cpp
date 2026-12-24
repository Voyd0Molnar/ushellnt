// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// The next meeting, as offices write their calendars (ical.js, shared with
// the clock): a TZID as an IANA id, as the Windows name Outlook writes, as
// a name only the file's own VTIMEZONE knows, Outlook.com's UTC; floating
// times; a weekly meeting with an EXDATE, a moved and a cancelled
// occurrence, UNTIL, COUNT and WKST; a date-only EXDATE; all-day events
// are not meetings; the repeats are capped. And the two keys ROADMAP still
// wanted: the microphone muted for every app (the mock's device, never the
// real one) said by the on-screen display, and a problem report - both in
// the shortcuts table, documented, rebindable.
//
// Hermetic: the calendars are made-up text, never downloaded; offscreen,
// no key ever registered for real (a key's press is Host::pressGlobalKey);
// the reports go to a temporary folder and are not opened.

#include "host.h"
#include "osd.h"
#include "panels.h"
#include "shortcuts.h"
#include "surface.h"
#include "testtime.h"
#include "timezones.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QJSEngine>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQmlEngineExtensionPlugin>
#include <QQmlExpression>
#include <QQuickItem>
#include <QQuickView>
#include <QTemporaryDir>
#include <QTest>

#include <functional>
#include "testitems.h"

Q_IMPORT_QML_PLUGIN(UShellNTPlugin)
Q_IMPORT_QML_PLUGIN(UShellNT_ThemePlugin)

// Never on the user's desktop, also when run by hand rather than by ctest;
// never the real taskbar either.
static const bool g_offscreen = [] {
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen");
    if (qEnvironmentVariableIsEmpty("QT_QUICK_BACKEND"))
        qputenv("QT_QUICK_BACKEND", "software");
    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE"))
        qputenv("QT_QUICK_CONTROLS_STYLE", "Basic");
    qputenv("USHELLNT_TASKBAR_DRYRUN", "1");
    qputenv("USHELLNT_LEFTOVERS_DRYRUN", "1");
    return true;
}();

// Shell.zoneOffset for the plain JS engine the calendar is read in.
class MeetingZones : public QObject
{
    Q_OBJECT
public:
    Q_INVOKABLE QVariant offset(const QString &tzid, const QString &wall) const
    {
        return TimeZones::offset(tzid, wall);
    }
};

class TestMeeting2 : public QObject
{
    Q_OBJECT

    QJSEngine m_js;
    MeetingZones m_zones;
    Host *m_host = nullptr;
    QTemporaryDir m_dir;
    QTemporaryDir m_state;
    QTemporaryDir m_reports;

    static QString calendar(const QStringList &lines)
    {
        return QStringLiteral("BEGIN:VCALENDAR\r\nVERSION:2.0\r\n") + lines.join(QStringLiteral("\r\n"))
               + QStringLiteral("\r\nEND:VCALENDAR\r\n");
    }
    // The Windows zone Outlook names, with the VTIMEZONE it writes beside it.
    static QStringList outlookZone(const QString &tzid)
    {
        return {QStringLiteral("BEGIN:VTIMEZONE"), QStringLiteral("TZID:") + tzid,
                QStringLiteral("BEGIN:STANDARD"), QStringLiteral("DTSTART:16010101T030000"),
                QStringLiteral("TZOFFSETFROM:+0200"), QStringLiteral("TZOFFSETTO:+0100"),
                QStringLiteral("RRULE:FREQ=YEARLY;INTERVAL=1;BYDAY=-1SU;BYMONTH=10"), QStringLiteral("END:STANDARD"),
                QStringLiteral("BEGIN:DAYLIGHT"), QStringLiteral("DTSTART:16010101T020000"),
                QStringLiteral("TZOFFSETFROM:+0100"), QStringLiteral("TZOFFSETTO:+0200"),
                QStringLiteral("RRULE:FREQ=YEARLY;INTERVAL=1;BYDAY=-1SU;BYMONTH=3"), QStringLiteral("END:DAYLIGHT"),
                QStringLiteral("END:VTIMEZONE")};
    }
    // "summary@yyyy-MM-ddThh:mm" in UTC, for [from, to) given in UTC; with
    // the shell's time zones (Shell.zoneOffset) unless `withZone` is false.
    QString list(const QString &ics, const QString &from, const QString &to, bool withZone = true)
    {
        m_js.globalObject().setProperty(QStringLiteral("ics"), ics);
        const QJSValue r = m_js.evaluate(
            QStringLiteral("occurrences(parse(ics") + (withZone ? QStringLiteral(", zone") : QString())
            + QStringLiteral("), new Date('") + from + QStringLiteral("'), new Date('") + to
            + QStringLiteral("')).map(o => o.summary + '@' + o.start.toISOString().slice(0, 16)).join(' | ')"));
        return r.isError() ? QStringLiteral("error: ") + r.toString() : r.toString();
    }
    QJSValue eval(const QString &code)
    {
        return m_js.evaluate(code);
    }

    static QQuickItem *find(QQuickItem *root, const std::function<bool(QQuickItem *)> &match)
    {
        if (!root)
            return nullptr;
        if (match(root))
            return root;
        for (QQuickItem *c : root->childItems())
            if (QQuickItem *found = find(c, match))
                return found;
        return nullptr;
    }
    // The next-meeting widget on the bar (the one item with `upcoming`).
    QQuickItem *meetingWidget() const
    {
        if (!m_host)
            return nullptr;
        for (Surface *s : m_host->surfaces())
            if (QQuickItem *found = find(s->contentItem(), [](QQuickItem *i) { return i->property("upcoming").isValid(); }))
                return found;
        return nullptr;
    }
    QString command(const QStringList &args, bool *ok = nullptr)
    {
        bool done = false;
        const QString out = m_host->command(args, &done);
        if (ok)
            *ok = done;
        return out;
    }
    int reportCount() const
    {
        return int(QDir(m_reports.path()).entryList(QDir::Dirs | QDir::NoDotAndDotDot).size());
    }
    QQuickItem *osdRoot() const
    {
        if (!m_host || !m_host->osd() || !m_host->osd()->prepared())
            return nullptr;
        return m_host->osd()->window()->rootObject();
    }

private slots:
    void initTestCase()
    {
        QFile f(QStringLiteral(TEST_SOURCE "/plugins/ushellnt.widget.clock/ical.js"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        QJSEngine::setObjectOwnership(&m_zones, QJSEngine::CppOwnership);
        const QJSValue loaded = m_js.evaluate(QString::fromUtf8(f.readAll()).remove(QStringLiteral(".pragma library")));
        QVERIFY2(!loaded.isError(), qPrintable(loaded.toString()));
        m_js.globalObject().setProperty(QStringLiteral("zones"), m_js.newQObject(&m_zones));
        QVERIFY(!m_js.evaluate(QStringLiteral("var zone = (tzid, wall) => zones.offset(tzid, wall)")).isError());
    }

    // --- The calendar ---

    void tzidIanaId()
    {
        const QString ics = calendar({QStringLiteral("BEGIN:VEVENT"), QStringLiteral("UID:a"), QStringLiteral("SUMMARY:winter"),
                                      QStringLiteral("DTSTART;TZID=Europe/Warsaw:20261208T100000"),
                                      QStringLiteral("DTEND;TZID=Europe/Warsaw:20261208T103000"), QStringLiteral("END:VEVENT"),
                                      QStringLiteral("BEGIN:VEVENT"), QStringLiteral("UID:b"), QStringLiteral("SUMMARY:summer"),
                                      QStringLiteral("DTSTART;TZID=Europe/Warsaw:20260715T100000"), QStringLiteral("END:VEVENT")});
        QCOMPARE(list(ics, QStringLiteral("2026-01-01T00:00:00Z"), QStringLiteral("2027-01-01T00:00:00Z")),
                 QStringLiteral("summer@2026-07-15T08:00 | winter@2026-12-08T09:00"));
    }

    // Outlook: TZID="Central European Standard Time" (quoted or not) and its
    // VTIMEZONE; the shell knows the name (QTimeZone's Windows ids), and the
    // file's VTIMEZONE alone gives the same.
    void tzidWindowsName()
    {
        QCOMPARE(TimeZones::ianaId(QStringLiteral("Central European Standard Time")), QStringLiteral("Europe/Warsaw"));
        const QStringList events = {
            QStringLiteral("BEGIN:VEVENT"), QStringLiteral("UID:a"), QStringLiteral("SUMMARY:plain"),
            QStringLiteral("DTSTART;TZID=Central European Standard Time:20261208T100000"), QStringLiteral("END:VEVENT"),
            QStringLiteral("BEGIN:VEVENT"), QStringLiteral("UID:b"), QStringLiteral("SUMMARY:quoted"),
            QStringLiteral("DTSTART;TZID=\"Central European Standard Time\":20260715T100000"), QStringLiteral("END:VEVENT")};
        const QString ics = calendar(outlookZone(QStringLiteral("Central European Standard Time")) + events);
        const QString expected = QStringLiteral("quoted@2026-07-15T08:00 | plain@2026-12-08T09:00");
        QCOMPARE(list(ics, QStringLiteral("2026-01-01T00:00:00Z"), QStringLiteral("2027-01-01T00:00:00Z")), expected);
        QCOMPARE(list(ics, QStringLiteral("2026-01-01T00:00:00Z"), QStringLiteral("2027-01-01T00:00:00Z"), false), expected);
    }

    // A name no time zone database has (Outlook's display name, with a
    // colon in it): only the file's VTIMEZONE says what it is.
    void tzidOnlyInVtimezone()
    {
        const QString id = QStringLiteral("(UTC+01:00) Amsterdam, Berlin, Bern, Rome, Stockholm, Vienna");
        QCOMPARE(TimeZones::ianaId(id), QString());
        const QStringList events = {
            QStringLiteral("BEGIN:VEVENT"), QStringLiteral("UID:a"), QStringLiteral("SUMMARY:summer"),
            QStringLiteral("DTSTART;TZID=\"") + id + QStringLiteral("\":20260715T100000"), QStringLiteral("END:VEVENT"),
            QStringLiteral("BEGIN:VEVENT"), QStringLiteral("UID:b"), QStringLiteral("SUMMARY:winter"),
            QStringLiteral("DTSTART;TZID=\"") + id + QStringLiteral("\":20261208T100000"), QStringLiteral("END:VEVENT")};
        // The VTIMEZONE after the events, as some calendars write it.
        QCOMPARE(list(calendar(events + outlookZone(id)), QStringLiteral("2026-01-01T00:00:00Z"), QStringLiteral("2027-01-01T00:00:00Z")),
                 QStringLiteral("summer@2026-07-15T08:00 | winter@2026-12-08T09:00"));
    }

    // Outlook.com's UTC, quoted or (against RFC 5545) with its colon bare.
    void tzidMicrosoftUtc()
    {
        QCOMPARE(TimeZones::ianaId(QStringLiteral("tzone://Microsoft/Utc")), QStringLiteral("UTC"));
        QCOMPARE(TimeZones::ianaId(QStringLiteral("GMT")), QStringLiteral("UTC"));
        const QString ics = calendar({QStringLiteral("BEGIN:VEVENT"), QStringLiteral("UID:a"), QStringLiteral("SUMMARY:quoted"),
                                      QStringLiteral("DTSTART;TZID=\"tzone://Microsoft/Utc\":20261208T100000"), QStringLiteral("END:VEVENT"),
                                      QStringLiteral("BEGIN:VEVENT"), QStringLiteral("UID:b"), QStringLiteral("SUMMARY:bare"),
                                      QStringLiteral("DTSTART;TZID=tzone://Microsoft/Utc:20261208T110000"), QStringLiteral("END:VEVENT")});
        QCOMPARE(list(ics, QStringLiteral("2026-12-01T00:00:00Z"), QStringLiteral("2027-01-01T00:00:00Z")),
                 QStringLiteral("quoted@2026-12-08T10:00 | bare@2026-12-08T11:00"));
    }

    // No TZID and no Z: the wall clock wherever the computer is, repeats too.
    void floatingTime()
    {
        m_js.globalObject().setProperty(QStringLiteral("ics"),
                                        calendar({QStringLiteral("BEGIN:VEVENT"), QStringLiteral("UID:f"), QStringLiteral("SUMMARY:float"),
                                                  QStringLiteral("DTSTART:20261208T100000"), QStringLiteral("DTEND:20261208T110000"),
                                                  QStringLiteral("RRULE:FREQ=WEEKLY;COUNT=3"), QStringLiteral("END:VEVENT")}));
        QVERIFY(eval(QStringLiteral("parse(ics, zone)[0].start.getTime() === new Date(2026, 11, 8, 10, 0, 0).getTime()")).toBool());
        QCOMPARE(eval(QStringLiteral("occurrences(parse(ics, zone), new Date(2026, 11, 1), new Date(2027, 0, 31))"
                                     ".map(o => o.start.getDate() + '/' + o.start.getHours()).join(' ')")).toString(),
                 QStringLiteral("8/10 15/10 22/10"));
    }

    // The common case: a weekly stand-up from Outlook, Monday and Wednesday
    // at 9:30 Warsaw time, one Wednesday taken out, one Monday moved to the
    // afternoon, one cancelled, until the first Monday of 2027.
    void weeklyWithExdateAndOverride()
    {
        const QString z = QStringLiteral("Central European Standard Time");
        const QStringList events = {
            QStringLiteral("BEGIN:VEVENT"), QStringLiteral("UID:standup"), QStringLiteral("SUMMARY:Standup"),
            QStringLiteral("DTSTART;TZID=") + z + QStringLiteral(":20261207T093000"),
            QStringLiteral("DTEND;TZID=") + z + QStringLiteral(":20261207T094500"),
            QStringLiteral("RRULE:FREQ=WEEKLY;UNTIL=20270104T083000Z;INTERVAL=1;BYDAY=MO,WE;WKST=MO"),
            QStringLiteral("EXDATE;TZID=") + z + QStringLiteral(":20261209T093000"), QStringLiteral("END:VEVENT"),
            QStringLiteral("BEGIN:VEVENT"), QStringLiteral("UID:standup"), QStringLiteral("SUMMARY:Standup (moved)"),
            QStringLiteral("RECURRENCE-ID;TZID=") + z + QStringLiteral(":20261214T093000"),
            QStringLiteral("DTSTART;TZID=") + z + QStringLiteral(":20261214T130000"),
            QStringLiteral("DTEND;TZID=") + z + QStringLiteral(":20261214T131500"), QStringLiteral("END:VEVENT"),
            QStringLiteral("BEGIN:VEVENT"), QStringLiteral("UID:standup"), QStringLiteral("SUMMARY:Standup (off)"),
            QStringLiteral("RECURRENCE-ID;TZID=") + z + QStringLiteral(":20261221T093000"),
            QStringLiteral("DTSTART;TZID=") + z + QStringLiteral(":20261221T093000"), QStringLiteral("STATUS:CANCELLED"),
            QStringLiteral("END:VEVENT")};
        const QString ics = calendar(outlookZone(z) + events);
        QCOMPARE(list(ics, QStringLiteral("2026-12-07T00:00:00Z"), QStringLiteral("2026-12-19T00:00:00Z")),
                 QStringLiteral("Standup@2026-12-07T08:30 | Standup (moved)@2026-12-14T12:00 | Standup@2026-12-16T08:30"));
        QCOMPARE(list(ics, QStringLiteral("2026-12-21T00:00:00Z"), QStringLiteral("2026-12-24T00:00:00Z")),
                 QStringLiteral("Standup@2026-12-23T08:30"));
        // UNTIL is the last one's start: it is in, the Wednesday after is not.
        QCOMPARE(list(ics, QStringLiteral("2026-12-28T00:00:00Z"), QStringLiteral("2027-01-11T00:00:00Z")),
                 QStringLiteral("Standup@2026-12-28T08:30 | Standup@2026-12-30T08:30 | Standup@2027-01-04T08:30"));
        // COUNT instead of UNTIL: three Tuesdays and no more.
        QCOMPARE(list(calendar({QStringLiteral("BEGIN:VEVENT"), QStringLiteral("UID:c"), QStringLiteral("SUMMARY:sync"),
                                QStringLiteral("DTSTART;TZID=Europe/Warsaw:20261201T110000"),
                                QStringLiteral("RRULE:FREQ=WEEKLY;COUNT=3;BYDAY=TU"), QStringLiteral("END:VEVENT")}),
                      QStringLiteral("2026-11-01T00:00:00Z"), QStringLiteral("2027-02-01T00:00:00Z")),
                 QStringLiteral("sync@2026-12-01T10:00 | sync@2026-12-08T10:00 | sync@2026-12-15T10:00"));
    }

    // Every other week on Sunday and Monday: which Monday goes with which
    // Sunday is the week's start (Outlook writes WKST=SU).
    void weekStart()
    {
        auto rule = [](const QString &wkst) {
            return calendar({QStringLiteral("BEGIN:VEVENT"), QStringLiteral("UID:w"), QStringLiteral("SUMMARY:w"),
                             QStringLiteral("DTSTART:20260104T100000Z"),
                             QStringLiteral("RRULE:FREQ=WEEKLY;INTERVAL=2;BYDAY=SU,MO") + wkst, QStringLiteral("END:VEVENT")});
        };
        QCOMPARE(list(rule(QStringLiteral(";WKST=SU")), QStringLiteral("2026-01-01T00:00:00Z"), QStringLiteral("2026-01-25T00:00:00Z")),
                 QStringLiteral("w@2026-01-04T10:00 | w@2026-01-05T10:00 | w@2026-01-18T10:00 | w@2026-01-19T10:00"));
        QCOMPARE(list(rule(QString()), QStringLiteral("2026-01-01T00:00:00Z"), QStringLiteral("2026-01-25T00:00:00Z")),
                 QStringLiteral("w@2026-01-04T10:00 | w@2026-01-12T10:00 | w@2026-01-18T10:00"));
    }

    // EXDATE;VALUE=DATE on a timed repeat: that day's occurrence goes.
    void dateOnlyExdate()
    {
        QCOMPARE(list(calendar({QStringLiteral("BEGIN:VEVENT"), QStringLiteral("UID:d"), QStringLiteral("SUMMARY:d"),
                                QStringLiteral("DTSTART;TZID=Europe/Warsaw:20261207T093000"),
                                QStringLiteral("RRULE:FREQ=DAILY;COUNT=5"), QStringLiteral("EXDATE;VALUE=DATE:20261209"),
                                QStringLiteral("END:VEVENT")}),
                      QStringLiteral("2026-12-01T00:00:00Z"), QStringLiteral("2027-01-01T00:00:00Z")),
                 QStringLiteral("d@2026-12-07T08:30 | d@2026-12-08T08:30 | d@2026-12-10T08:30 | d@2026-12-11T08:30"));
    }

    // A date alone is an all-day event in the calendar; the next-meeting
    // widget leaves those out (meetingIgnoresAllDay, with the host).
    void allDayIsMarked()
    {
        m_js.globalObject().setProperty(QStringLiteral("ics"),
                                        calendar({QStringLiteral("BEGIN:VEVENT"), QStringLiteral("UID:h"), QStringLiteral("SUMMARY:holiday"),
                                                  QStringLiteral("DTSTART;VALUE=DATE:20261224"), QStringLiteral("DTEND;VALUE=DATE:20261225"),
                                                  QStringLiteral("END:VEVENT")}));
        QVERIFY(eval(QStringLiteral("occurrences(parse(ics, zone), new Date(2026, 11, 1), new Date(2027, 0, 1))[0].allDay")).toBool());
    }

    // One rule cannot run for ever: 5000 steps for one event, 100000 for all.
    void expansionIsCapped()
    {
        m_js.globalObject().setProperty(QStringLiteral("ics"),
                                        calendar({QStringLiteral("BEGIN:VEVENT"), QStringLiteral("UID:e"), QStringLiteral("SUMMARY:e"),
                                                  QStringLiteral("DTSTART:20000101T090000Z"), QStringLiteral("RRULE:FREQ=DAILY"),
                                                  QStringLiteral("END:VEVENT")}));
        const int one = eval(QStringLiteral("occurrences(parse(ics), new Date('2000-01-01T00:00:00Z'), new Date('2040-01-01T00:00:00Z')).length")).toInt();
        QVERIFY2(one > 0 && one <= 5000, qPrintable(QString::number(one)));
        const QJSValue many = eval(QStringLiteral(
            "(() => { let t = 'BEGIN:VCALENDAR\\n';"
            "  for (let i = 0; i < 400; ++i)"
            "    t += 'BEGIN:VEVENT\\nUID:m' + i + '\\nSUMMARY:m\\nDTSTART:20000101T090000Z\\nRRULE:FREQ=DAILY\\nEND:VEVENT\\n';"
            "  t += 'END:VCALENDAR\\n';"
            "  return occurrences(parse(t), new Date('2000-01-01T00:00:00Z'), new Date('2040-01-01T00:00:00Z')).length })()"));
        QVERIFY2(!many.isError(), qPrintable(many.toString()));
        QVERIFY2(many.toInt() > 0 && many.toInt() <= 100000 + 400, qPrintable(many.toString()));
    }

    // --- The shortcuts ---

    void shortcutsInTheTable()
    {
        const struct { const char *id; const char *keys; } wanted[] = {
            {"microphoneMute", "Ctrl+Alt+Shift+M"},
            {"bugReport", "Ctrl+Alt+Shift+B"},
        };
        for (const auto &w : wanted) {
            const Shortcuts::Entry *e = Shortcuts::find(QLatin1String(w.id));
            QVERIFY2(e, w.id);
            QCOMPARE(QString::fromUtf8(e->keys), QString::fromUtf8(w.keys));
            QVERIFY(e->scope == Shortcuts::Scope::Global);
            QVERIFY(e->rebindable);
            QVERIFY(!e->replacesWindows);
            QCOMPARE(QString::fromUtf8(e->owner), QStringLiteral("shell"));
            // Neither Windows' nor an AltGr character, nor another default.
            QVERIFY2(Shortcuts::refuse(QLatin1String(w.id), QLatin1String(w.keys), {}).isEmpty(), w.id);
        }
        QVERIFY2(Shortcuts::defaultConflicts().isEmpty(), qPrintable(Shortcuts::defaultConflicts().join(QStringLiteral("; "))));
    }

    void shortcutsHaveDocRows()
    {
        QFile f(QStringLiteral(TEST_SOURCE "/docs/shortcuts.md"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QString doc = QString::fromUtf8(f.readAll());
        QVERIFY(doc.contains(QStringLiteral("| `microphoneMute` | Ctrl+Alt+Shift+M | shell | yes |")));
        QVERIFY(doc.contains(QStringLiteral("| `bugReport` | Ctrl+Alt+Shift+B | shell | yes |")));
    }

    // A bar with the next-meeting widget, on the mock provider (its audio:
    // never the real microphone); nobody holds the microphone.
    void startTheHost()
    {
        QVERIFY(m_dir.isValid());
        QVERIFY(m_state.isValid());
        QVERIFY(m_reports.isValid());
        qputenv("USHELLNT_STATE_DIR", m_state.path().toUtf8());
        qputenv("USHELLNT_REPORT_DIR", m_reports.path().toUtf8());
        const QString privacy = m_dir.filePath(QStringLiteral("privacy.json"));
        {
            QFile p(privacy);
            QVERIFY(p.open(QIODevice::WriteOnly | QIODevice::Truncate));
            p.write("[]");
        }
        qputenv("USHELLNT_PRIVACY_FAKE", privacy.toUtf8());
        const QString layoutPath = m_dir.filePath(QStringLiteral("layout.json"));
        QFile f(layoutPath);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        // A plain string: moc reads the word "slots" in a raw string literal as Qt's.
        f.write("{ \"surfaces\": [ { \"plugin\": \"ushellnt.dock\", \"sl" "ots\": {"
                " \"end\": [ { \"plugin\": \"ushellnt.widget.meeting\" } ] } } ] }");
        f.close();
        Host::Options o;
        o.pluginRoots = {TEST_SOURCE "/tests/plugins", TEST_SOURCE "/plugins", TEST_SOURCE "/themes"};
        o.layoutPath = layoutPath;
        m_host = new Host(o);
        QString error;
        QVERIFY2(m_host->start(&error), qPrintable(error));
        QTRY_VERIFY_WITH_TIMEOUT(meetingWidget() != nullptr, TestTime::ms(10000));
        QCOMPARE(m_host->globalKeyNow(QStringLiteral("microphoneMute")), QStringLiteral("Ctrl+Alt+Shift+M"));
        QCOMPARE(m_host->globalKeyNow(QStringLiteral("bugReport")), QStringLiteral("Ctrl+Alt+Shift+B"));
    }

    // All-day events (a holiday, someone's leave) are not meetings: the
    // widget counts down to the timed one.
    void meetingIgnoresAllDay()
    {
        QQuickItem *widget = meetingWidget();
        QVERIFY(widget);
        const QDateTime now = QDateTime::currentDateTimeUtc();
        auto stamp = [](const QDateTime &t) { return t.toUTC().toString(QStringLiteral("yyyyMMdd'T'HHmmss'Z'")); };
        const QString today = QDate::currentDate().toString(QStringLiteral("yyyyMMdd"));
        const QString tomorrow = QDate::currentDate().addDays(1).toString(QStringLiteral("yyyyMMdd"));
        const QString ics = calendar({
            QStringLiteral("BEGIN:VEVENT"), QStringLiteral("UID:leave"), QStringLiteral("SUMMARY:Leave"),
            QStringLiteral("DTSTART;VALUE=DATE:") + today, QStringLiteral("DTEND;VALUE=DATE:") + tomorrow, QStringLiteral("END:VEVENT"),
            QStringLiteral("BEGIN:VEVENT"), QStringLiteral("UID:week"), QStringLiteral("SUMMARY:Conference"),
            QStringLiteral("DTSTART;VALUE=DATE:") + today, QStringLiteral("RRULE:FREQ=DAILY;COUNT=3"), QStringLiteral("END:VEVENT"),
            QStringLiteral("BEGIN:VEVENT"), QStringLiteral("UID:review"), QStringLiteral("SUMMARY:Review"),
            QStringLiteral("DTSTART:") + stamp(now.addSecs(30 * 60)), QStringLiteral("DTEND:") + stamp(now.addSecs(60 * 60)),
            QStringLiteral("END:VEVENT")});
        const QString quoted = QString::fromUtf8(QJsonDocument(QJsonArray{ics}).toJson(QJsonDocument::Compact));
        QQmlExpression read(qmlContext(widget), widget, QStringLiteral("root.events = root.readCalendar(") + quoted + QStringLiteral("[0])"));
        read.evaluate();
        QVERIFY2(!read.hasError(), qPrintable(read.error().toString()));
        QTRY_COMPARE_WITH_TIMEOUT(widget->property("upcoming").toList().size(), 1, TestTime::ms(3000));
        QVERIFY2(widget->property("label").toString().startsWith(QStringLiteral("Review")), qPrintable(widget->property("label").toString()));
    }

    // Its key mutes the (mock) microphone for every app and the on-screen
    // display says so - Narrator with it; pressed again, it is back on.
    void microphoneKey()
    {
        QVERIFY(m_host->pressGlobalKey(QStringLiteral("microphoneMute")));
        QTRY_COMPARE_WITH_TIMEOUT(command({QStringLiteral("microphone")}), QStringLiteral("muted"), TestTime::ms(15000));
        QTRY_VERIFY_WITH_TIMEOUT(osdRoot() && osdRoot()->property("kind").toString() == QLatin1String("microphone"), TestTime::ms(5000));
        QCOMPARE(osdRoot()->property("muted").toBool(), true);
        QCOMPARE(osdRoot()->property("spoken").toString(), QStringLiteral("Microphone muted"));
        // The next-meeting widget sees the same device muted.
        QTRY_VERIFY_WITH_TIMEOUT(meetingWidget()->property("micMuted").toBool(), TestTime::ms(5000));

        QVERIFY(m_host->pressGlobalKey(QStringLiteral("microphoneMute")));
        QTRY_COMPARE_WITH_TIMEOUT(command({QStringLiteral("microphone")}), QStringLiteral("on"), TestTime::ms(5000));
        QTRY_COMPARE_WITH_TIMEOUT(osdRoot()->property("spoken").toString(), QStringLiteral("Microphone on"), TestTime::ms(5000));
        QTRY_VERIFY_WITH_TIMEOUT(!meetingWidget()->property("micMuted").toBool(), TestTime::ms(5000));

        // From a command line, the same; nonsense is refused.
        QCOMPARE(command({QStringLiteral("microphone"), QStringLiteral("mute")}), QStringLiteral("muted"));
        QTRY_COMPARE_WITH_TIMEOUT(command({QStringLiteral("microphone")}), QStringLiteral("muted"), TestTime::ms(5000));
        QCOMPARE(command({QStringLiteral("microphone"), QStringLiteral("unmute")}), QStringLiteral("on"));
        QTRY_COMPARE_WITH_TIMEOUT(command({QStringLiteral("microphone")}), QStringLiteral("on"), TestTime::ms(5000));
        bool ok = true;
        command({QStringLiteral("microphone"), QStringLiteral("loud")}, &ok);
        QVERIFY(!ok);
    }

    // Its key writes a problem report (to the test's folder, not opened).
    void bugReportKey()
    {
        const int before = reportCount();
        QVERIFY(m_host->pressGlobalKey(QStringLiteral("bugReport")));
        QTRY_COMPARE_WITH_TIMEOUT(reportCount(), before + 1, TestTime::ms(10000));
        const QStringList folders = QDir(m_reports.path()).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
        QVERIFY(QFile::exists(QDir(m_reports.path()).filePath(folders.last() + QStringLiteral("/README.txt"))));
    }

    // Both are the user's to change, like the palette's key, and listed
    // where the panel and the presets read the keys (`shortcuts tsv`).
    void rebindable()
    {
        QCOMPARE(command({QStringLiteral("shortcut"), QStringLiteral("microphoneMute"), QStringLiteral("Ctrl+Alt+Shift+J")}),
                 QStringLiteral("Ctrl+Alt+Shift+J"));
        QCOMPARE(m_host->globalKeyNow(QStringLiteral("microphoneMute")), QStringLiteral("Ctrl+Alt+Shift+J"));
        bool ok = true;
        QVERIFY(command({QStringLiteral("shortcut"), QStringLiteral("bugReport"), QStringLiteral("Ctrl+Alt+Shift+J")}, &ok)
                    .startsWith(QStringLiteral("taken")));
        QVERIFY(!ok);
        QCOMPARE(command({QStringLiteral("shortcut"), QStringLiteral("microphoneMute"), QStringLiteral("default")}),
                 QStringLiteral("Ctrl+Alt+Shift+M"));
        QCOMPARE(command({QStringLiteral("shortcut"), QStringLiteral("bugReport"), QStringLiteral("none")}), QStringLiteral("none"));
        QCOMPARE(m_host->globalKeyNow(QStringLiteral("bugReport")), QString());
        QVERIFY(!m_host->pressGlobalKey(QStringLiteral("bugReport")));
        QCOMPARE(command({QStringLiteral("shortcut"), QStringLiteral("bugReport"), QStringLiteral("default")}),
                 QStringLiteral("Ctrl+Alt+Shift+B"));
        const QString tsv = command({QStringLiteral("shortcuts"), QStringLiteral("tsv")});
        QVERIFY(tsv.contains(QStringLiteral("\nmicrophoneMute\tglobal\tshell\t1\t")));
        QVERIFY(tsv.contains(QStringLiteral("\nbugReport\tglobal\tshell\t1\t")));
    }

    void thePanelListsThem()
    {
        QCOMPARE(command({QStringLiteral("shortcuts"), QStringLiteral("edit")}), QStringLiteral("open"));
        QTRY_VERIFY_WITH_TIMEOUT(m_host->panels()->isOpen(QStringLiteral("ushellnt.panel.keys")), TestTime::ms(5000));
        QQuickView *view = m_host->panels()->window(QStringLiteral("ushellnt.panel.keys"));
        QVERIFY(view);
        QTRY_VERIFY_WITH_TIMEOUT(view->rootObject() && TestItems::findChild<QObject *>(view->rootObject(), QStringLiteral("keys:microphoneMute")),
                                 TestTime::ms(5000));
        QVERIFY(TestItems::findChild<QObject *>(view->rootObject(), QStringLiteral("keys:bugReport")));
        QCOMPARE(TestItems::findChild<QObject *>(view->rootObject(), QStringLiteral("keys:microphoneMute"))->property("text").toString(),
                 QStringLiteral("Ctrl+Alt+Shift+M"));
    }

    void cleanupTestCase()
    {
        delete m_host;
        m_host = nullptr;
        qunsetenv("USHELLNT_PRIVACY_FAKE");
    }
};

QTEST_MAIN(TestMeeting2)
#include "tst_meeting2.moc"
