// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "bugreport.h"
#include "sounds.h"

#include "edition.h"
#include "host.h"
#include "layouteditor.h"
#include "logredact.h"
#include "manifest.h"
#include "pluginregistry.h"
#include "redact.h"
#include "serviceregistry.h"
#include "shellstate.h"
#include "surface.h"
#include "theme.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QImage>
#include <QInputDevice>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMutex>
#include <QPixmap>
#include <QRegularExpression>
#include <QScreen>
#include <QStandardPaths>
#include <QSysInfo>

#ifdef Q_OS_WIN
#  include <windows.h>
#endif

namespace BugReport {

namespace {

constexpr int kLines = 2000;
QMutex g_mutex;
QStringList g_lines;
QtMessageHandler g_previous = nullptr;
Host *g_host = nullptr;

void keep(QtMsgType type, const QMessageLogContext &context, const QString &message)
{
    static const char *const kinds[] = {"debug", "warning", "critical", "fatal", "info"};
    // Cleaned as it is kept (LogRedact): the buffer is only for reports. A
    // debug line is not kept at all - those are off unless asked for, and
    // carry what info lines leave out on purpose (a notification's text).
    if (type == QtDebugMsg) {
        if (g_previous)
            g_previous(type, context, message);
        return;
    }
    const QString line = QStringLiteral("%1 %2 %3: %4")
                             .arg(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss.zzz")),
                                  QString::fromLatin1(type >= 0 && type <= 4 ? kinds[type] : "?"),
                                  QString::fromLatin1(context.category ? context.category : "default"),
                                  LogRedact::capped(LogRedact::text(message)));
    {
        QMutexLocker lock(&g_mutex);
        g_lines.append(line);
        if (g_lines.size() > kLines)
            g_lines.removeFirst();
    }
    if (g_previous)
        g_previous(type, context, message);
}

bool write(const QDir &dir, const QString &name, const QByteArray &data)
{
    QFile f(dir.filePath(name));
    if (!f.open(QIODevice::WriteOnly))
        return false;
    f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    return f.write(data) == data.size();
}

// A text file of the report, cleaned once more (LogRedact): what was logged
// before this version, a crash's stack (module paths in the home folder),
// the plugins' folders. What the user reads in the folder is exactly what
// they would share.
bool writeText(const QDir &dir, const QString &name, const QString &text)
{
    return write(dir, name, LogRedact::text(text).toUtf8());
}

// A log or crash file copied in, cleaned; at most its last `limit` bytes.
void copyText(const QString &from, const QDir &dir, const QString &name, qint64 limit = 4 * 1024 * 1024)
{
    QFile f(from);
    if (!f.open(QIODevice::ReadOnly))
        return;
    if (f.size() > limit)
        f.seek(f.size() - limit);
    QStringList lines = QString::fromUtf8(f.readAll()).split(QLatin1Char('\n'));
    for (QString &line : lines)
        line = LogRedact::capped(line);
    writeText(dir, name, lines.join(QLatin1Char('\n')));
}

QString systemText()
{
    QStringList s;
    s << QStringLiteral("µShellNT %1 (plugin API %2.%3.%4)").arg(QStringLiteral(USHELLNT_VERSION)).arg(kApiMajor).arg(kApiMinor).arg(kApiPatch);
    s << QStringLiteral("Qt %1, platform plugin %2").arg(QString::fromLatin1(qVersion()), QGuiApplication::platformName());
    s << QStringLiteral("System: %1 (kernel %2, %3)").arg(QSysInfo::prettyProductName(), QSysInfo::kernelVersion(), QSysInfo::currentCpuArchitecture());
    s << QStringLiteral("Locale: %1").arg(QLocale().name());
    s << QString();
    const QList<QScreen *> screens = QGuiApplication::screens();
    s << QStringLiteral("Screens: %1").arg(screens.size());
    for (QScreen *screen : screens) {
        const QRect g = screen->geometry();
        s << QStringLiteral("  %1%2: %3x%4 at %5,%6, scale %7, %8 Hz, model \"%9\"")
                 .arg(screen->name(), screen == QGuiApplication::primaryScreen() ? QStringLiteral(" (primary)") : QString())
                 .arg(g.width()).arg(g.height()).arg(g.x()).arg(g.y())
                 .arg(screen->devicePixelRatio()).arg(screen->refreshRate()).arg(screen->model());
    }
    s << QString();
    Theme *t = Theme::instance();
    const Theme::SystemPrefs &p = t->systemPrefs();
    s << QStringLiteral("System wishes: %1, %2, %3%4")
             .arg(p.reduceTransparency ? QStringLiteral("no transparency") : QStringLiteral("transparency"),
                  p.highContrast ? QStringLiteral("high contrast") : QStringLiteral("normal contrast"),
                  p.reduceMotion ? QStringLiteral("no animations") : QStringLiteral("animations"),
                  p.energySaver ? QStringLiteral(", energy saver") : QString());
    s << QStringLiteral("Theme: %1, %2, colours %3, accent %4, glass tint %5")
             .arg(t->id().isEmpty() ? QStringLiteral("(built-in)") : t->id(), t->dark() ? QStringLiteral("dark") : QStringLiteral("light"),
                  t->colorScheme().isEmpty() ? QStringLiteral("(the theme's own)") : QLatin1Char('"') + t->colorScheme() + QLatin1Char('"'),
                  t->colors().value(QStringLiteral("accent")).toString())
             .arg(t->tint());
    s << QStringLiteral("Text readable on the glass: %1").arg(t->legible() ? QStringLiteral("yes") : QStringLiteral("NO"));
    s << QStringLiteral("State folder: %1").arg(QDir::toNativeSeparators(ShellState::dir()));
    return s.join(QLatin1Char('\n')) + QLatin1Char('\n');
}

QString pluginsText(const PluginRegistry &registry)
{
    QStringList s;
    for (const Manifest &m : registry.plugins())
        s << QStringLiteral("%1 %2 (%3)  %4").arg(m.id, m.version, m.kind, QDir::toNativeSeparators(m.folder));
    s.sort();
    s.prepend(QStringLiteral("Loaded:"));
    if (!registry.rejected().isEmpty()) {
        s << QString() << QStringLiteral("Not loaded:");
        for (const PluginRegistry::Rejected &r : registry.rejected())
            s << QStringLiteral("%1 - %2").arg(QDir::toNativeSeparators(r.folder), r.reason);
    }
    return s.join(QLatin1Char('\n')) + QLatin1Char('\n');
}

const char *kReadme =
    "µShellNT problem report\n"
    "=======================\n"
    "\n"
    "Nothing in this folder was sent anywhere. Look at the files, remove what\n"
    "you do not want to share, then attach the folder (zipped) to your report.\n"
    "\n"
    "  summary.txt   the short version: paste it into the issue form\n"
    "  system.txt    versions, the system, screens and their scales, the look\n"
    "  plugins.txt   every plugin and its version; the ones not loaded and why\n"
    "  services.txt  the providers: running, restarts, crashes\n"
    "  layout.json   your bars and widgets (secrets, addresses, monitor serials\n"
    "                and network names are removed)\n"
    "  log.txt       the shell's last log lines\n"
    "  guard.log     the guard's log (it restarts the shell after a crash)\n"
    "  crash.txt     the last crash's call stack, if there was one (or a hang's)\n"
    "  provider-crash.txt, guard-crash.txt  the same for a provider, the guard\n"
    "  screen-*.png  your screens - they may show private things: check them\n"
    "  bar-*.png     each bar\n"
    "\n"
    "In the text files your home folder reads %USERPROFILE%, your user and\n"
    "computer names <user> and <machine>; keys, tokens, passwords, e-mail and\n"
    "IP addresses and the rest of web addresses read <removed> (or <e-mail>,\n"
    "<ip>). Notification texts and window titles are not logged at all.\n"
    "\n"
    "Please also write what you did and what you expected.\n";

} // namespace

QStringList summaryFields()
{
    return {QStringLiteral("Version"), QStringLiteral("Edition"), QStringLiteral("Windows build"),
            QStringLiteral("Safe mode"), QStringLiteral("Plain look"), QStringLiteral("GPU"),
            QStringLiteral("Screens"), QStringLiteral("Touch"), QStringLiteral("Power")};
}

QString summaryText(const Summary &summary)
{
    auto orUnknown = [](const QString &v) { return v.isEmpty() ? QStringLiteral("unknown") : v; };
    const QStringList names = summaryFields();
    QStringList s;
    s << QStringLiteral("%1: %2").arg(names.at(0), orUnknown(summary.version));
    s << QStringLiteral("%1: %2").arg(names.at(1), orUnknown(summary.edition));
    s << QStringLiteral("%1: %2").arg(names.at(2), orUnknown(summary.windowsBuild));
    s << QStringLiteral("%1: %2").arg(names.at(3),
                                      !summary.safeMode ? QStringLiteral("no")
                                      : summary.blamedPlugin.isEmpty() ? QStringLiteral("yes")
                                                                       : QStringLiteral("yes (last loading: %1)").arg(summary.blamedPlugin));
    s << QStringLiteral("%1: %2").arg(names.at(4), summary.plainLook.isEmpty() ? QStringLiteral("no") : summary.plainLook);
    s << QStringLiteral("%1: %2").arg(names.at(5), orUnknown(summary.gpu));
    s << QStringLiteral("%1: %2").arg(names.at(6)).arg(summary.screens.size());
    for (const QString &screen : summary.screens)
        s << QStringLiteral("  ") + screen;
    s << QStringLiteral("%1: %2").arg(names.at(7), orUnknown(summary.touch));
    s << QStringLiteral("%1: %2").arg(names.at(8), orUnknown(summary.power));
    return s.join(QLatin1Char('\n')) + QLatin1Char('\n');
}

QString touchText(int digitizer, int maxTouches)
{
    // NID_* of SM_DIGITIZER (winuser.h), spelled out: the same on every system.
    constexpr int integratedTouch = 0x01, externalTouch = 0x02, integratedPen = 0x04, externalPen = 0x08, ready = 0x80;
    QStringList parts;
    const QString points = maxTouches > 0 ? QStringLiteral(" (%1 touch points)").arg(maxTouches) : QString();
    if (digitizer & integratedTouch)
        parts << QStringLiteral("integrated touch screen") + points;
    if (digitizer & externalTouch)
        parts << QStringLiteral("external touch screen") + ((digitizer & integratedTouch) ? QString() : points);
    if (digitizer & integratedPen)
        parts << QStringLiteral("integrated pen");
    if (digitizer & externalPen)
        parts << QStringLiteral("external pen");
    if (parts.isEmpty())
        return QStringLiteral("none");
    if (digitizer & ready)
        parts << QStringLiteral("ready");
    return parts.join(QStringLiteral(", "));
}

QString powerText(int acLine, int batteryFlag, int percent)
{
    const bool noBattery = batteryFlag != 255 && (batteryFlag & 128);
    const QString charge = percent >= 0 && percent <= 100 ? QStringLiteral("%1%").arg(percent) : QString();
    if (acLine == 1)
        return noBattery ? QStringLiteral("mains, no battery")
               : charge.isEmpty() ? QStringLiteral("mains") : QStringLiteral("mains, battery %1").arg(charge);
    if (acLine == 0)
        return charge.isEmpty() ? QStringLiteral("battery") : QStringLiteral("battery, %1").arg(charge);
    return QStringLiteral("unknown");
}

Summary currentSummary()
{
    Summary s;
    s.version = QStringLiteral(USHELLNT_VERSION);
    s.edition = Edition::name();
    s.windowsBuild = QStringLiteral("%1 (%2, %3)").arg(QSysInfo::kernelVersion(), QSysInfo::prettyProductName(),
                                                       QSysInfo::currentCpuArchitecture());
    if (g_host) {
        s.safeMode = g_host->safeMode();
        s.blamedPlugin = g_host->blamedPlugin();
        s.plainLook = g_host->plainLook();
        s.gpu = PlainLook::describe(g_host->gpu());
    }
    for (QScreen *screen : QGuiApplication::screens()) {
        const QSize px = screen->geometry().size() * screen->devicePixelRatio();
        s.screens << QStringLiteral("%1%2: %3x%4, scale %5%, %6 Hz")
                         .arg(screen->name(), screen == QGuiApplication::primaryScreen() ? QStringLiteral(" (primary)") : QString())
                         .arg(px.width()).arg(px.height())
                         .arg(qRound(screen->devicePixelRatio() * 100))
                         .arg(qRound(screen->refreshRate()));
    }
#ifdef Q_OS_WIN
    s.touch = touchText(GetSystemMetrics(SM_DIGITIZER), GetSystemMetrics(SM_MAXIMUMTOUCHES));
    SYSTEM_POWER_STATUS power{};
    s.power = GetSystemPowerStatus(&power) ? powerText(power.ACLineStatus, power.BatteryFlag, power.BatteryLifePercent)
                                           : QStringLiteral("unknown");
#else
    int touchScreens = 0;
    for (const QInputDevice *device : QInputDevice::devices())
        touchScreens += device->type() == QInputDevice::DeviceType::TouchScreen ? 1 : 0;
    s.touch = touchText(touchScreens > 0 ? 0x01 | 0x80 : 0, 0);
    s.power = QStringLiteral("unknown");
#endif
    return s;
}

void installLogBuffer()
{
    g_previous = qInstallMessageHandler(keep);
}

QStringList recentLog()
{
    QMutexLocker lock(&g_mutex);
    return g_lines;
}

void setHost(Host *host)
{
    g_host = host;
}

QJsonObject redacted(const QJsonObject &object)
{
    // Marked, not dropped: the report shows where they were. Commands and
    // paths stay - they may be the problem, and the user looks first.
    // A monitor's serial and a network's name (Identifiers) say which
    // computer and where: marked too.
    return Redact::cleaned(object, Redact::Secrets | Redact::Addresses | Redact::Identifiers, Redact::How::Mark);
}

QString create(const QString &base)
{
    QString root = base;
    if (root.isEmpty())
        root = qEnvironmentVariable("USHELLNT_REPORT_DIR");
    if (root.isEmpty())
        root = QDir(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)).absoluteFilePath(QStringLiteral("uShellNT reports"));
    QString name = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HHmmss"));
    QDir parent(root);
    for (int n = 2; parent.exists(name); ++n) // two in one second
        name = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HHmmss")) + QStringLiteral(" (%1)").arg(n);
    if (!parent.mkpath(name))
        return QString();
    const QDir dir(parent.absoluteFilePath(name));
    // Only this user opens it (Linux; on Windows Documents is the user's).
    QFile::setPermissions(dir.absolutePath(), QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);

    write(dir, QStringLiteral("README.txt"), kReadme);
    // Cleaned like the rest: a screen's or an adapter's name could carry
    // the machine's.
    writeText(dir, QStringLiteral("summary.txt"), summaryText(currentSummary()));
    writeText(dir, QStringLiteral("system.txt"), systemText());
    if (g_host) {
        writeText(dir, QStringLiteral("plugins.txt"), pluginsText(g_host->registry()));
        if (g_host->services())
            writeText(dir, QStringLiteral("services.txt"), g_host->services()->status().join(QLatin1Char('\n')) + QLatin1Char('\n'));
        int bar = 0;
        for (Surface *s : g_host->surfaces()) {
            const QImage image = s->grabWindow();
            if (!image.isNull())
                image.save(dir.filePath(QStringLiteral("bar-%1-%2-%3.png").arg(++bar).arg(s->pluginId(), s->screen()->name())));
        }
    }
    if (LayoutEditor *editor = LayoutEditor::instance())
        writeText(dir, QStringLiteral("layout.json"),
                  QString::fromUtf8(QJsonDocument(redacted(editor->json())).toJson(QJsonDocument::Indented)));
    writeText(dir, QStringLiteral("log.txt"), recentLog().join(QLatin1Char('\n')) + QLatin1Char('\n'));

    // The state folder's own logs, and the last crash.
    const QDir state(ShellState::dir());
    for (const char *file : {"guard.log", "activity.txt"})
        if (state.exists(QString::fromLatin1(file)))
            copyText(state.filePath(QString::fromLatin1(file)), dir, QString::fromLatin1(file));
    // The shell's (a crash or a hang), a provider's and the guard's: each
    // writes its own file, so a crashing provider does not hide the shell's.
    const QDir temp(QDir::tempPath());
    for (const char *from : {"ushellnt-crash.txt", "ushellnt-provider-crash.txt", "ushellnt-guard-crash.txt"}) {
        const QString crash = temp.filePath(QString::fromLatin1(from));
        if (QFile::exists(crash))
            copyText(crash, dir, QString::fromLatin1(from).mid(9)); // without "ushellnt-"
    }

    // The screens as they look now (not on Wayland or offscreen: nothing to grab).
    int index = 0;
    for (QScreen *screen : QGuiApplication::screens()) {
        ++index;
        const QPixmap shot = screen->grabWindow(0);
        if (!shot.isNull())
            shot.save(dir.filePath(QStringLiteral("screen-%1-%2.png").arg(index).arg(screen->name().replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9_-]")), QStringLiteral("_")))));
    }
    if (Sounds::instance())
        Sounds::instance()->play(QStringLiteral("screen-capture"));
    return dir.absolutePath();
}

} // namespace BugReport
