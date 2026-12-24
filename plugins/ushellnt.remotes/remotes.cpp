// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// Provider of remotes/1.0: places to connect to, for the command palette.
//
//   ssh     the "Host" names of ~/.ssh/config (and the files it includes),
//           not the patterns (*, ?, !); HostName, User and Port as detail
//   rdp     the .rdp files in Documents and on the Desktop, their address
//   wsl     `wsl.exe -l -v` (Windows): the distributions and their state
//   docker  `docker ps -a` where docker is installed: the containers
//   hyperv  Hyper-V's virtual machines (Windows), only where the user may
//           list them without elevation - a member of Hyper-V
//           Administrators: `Get-VM` in a hidden PowerShell, in the
//           background with a time limit; refused or no Hyper-V: none,
//           and one line in the log (never a prompt, never UAC)
//
// Opening one: ssh and wsl in a terminal (Windows Terminal when it is
// there, else a console; Linux: $TERMINAL or the first terminal found);
// Remote Desktop with the .rdp file (mstsc; Linux: the desktop's handler);
// a container's shell (`docker exec -it <name> sh`), started first when it
// is stopped; a virtual machine in Virtual Machine Connection
// (`vmconnect.exe localhost -G <id>`), started first when it is not
// running (Start-VM, which the same membership allows; when that fails the
// window still opens, with Hyper-V's own Start button). Looked at on
// start, every minute and on refresh().
//
// USHELLNT_REMOTES_FAKE names a folder that stands in for tests: its
// .ssh/config, Documents/*.rdp, wsl.txt (as `wsl -l -v` prints it),
// docker.txt (name<TAB>state<TAB>image lines) and hyperv.json (what
// `Get-VM | Select Name, Id, State | ConvertTo-Json` prints; the word
// "denied" instead stands for a user Hyper-V refuses); open() appends the
// command it would run to opened.log instead of running it.

#include <ushellnt/provider.h>

#include "rep_remotes_1_0_source.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QProcess>
#include <QUuid>
#include <QRegularExpression>
#include <QRemoteObjectHostBase>
#include <QSet>
#include <QStandardPaths>
#include <QTimer>

#include <algorithm>

Q_LOGGING_CATEGORY(lcRemotes, "ushellnt.remotes")

namespace {

// A hermetic test run (USHELLNT_HERMETIC=1, core/common/hermetic.h - read
// here, this provider does not link it): no ssh, wsl, mstsc, docker or
// Hyper-V is ever started.
bool hermetic()
{
    static const bool on = qEnvironmentVariable("USHELLNT_HERMETIC") == QLatin1String("1");
    return on;
}

QString fakeDir()
{
    return qEnvironmentVariable("USHELLNT_REMOTES_FAKE");
}

QString home()
{
    return fakeDir().isEmpty() ? QDir::homePath() : fakeDir();
}

struct Host
{
    QString id, kind, name, detail, state;
    QVariantMap toMap() const
    {
        return {{QStringLiteral("id"), id}, {QStringLiteral("kind"), kind}, {QStringLiteral("name"), name},
                {QStringLiteral("detail"), detail}, {QStringLiteral("state"), state}};
    }
};

QString readText(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

// A program's output, or empty when it is not there or takes too long.
QString run(const QString &program, const QStringList &args, bool utf16 = false)
{
    if (QStandardPaths::findExecutable(program).isEmpty())
        return QString();
    QProcess p;
    p.start(program, args);
    if (!p.waitForFinished(4000) || p.exitStatus() != QProcess::NormalExit || p.exitCode() != 0) {
        p.kill();
        return QString();
    }
    const QByteArray out = p.readAllStandardOutput();
    if (utf16) // wsl.exe writes UTF-16 LE
        return QString::fromUtf16(reinterpret_cast<const char16_t *>(out.constData()), out.size() / 2);
    return QString::fromUtf8(out);
}

// ~/.ssh/config, following Include (relative to ~/.ssh, globs allowed).
void readSshConfig(const QString &path, QList<Host> &out, QSet<QString> &seen, int depth = 0)
{
    if (depth > 4)
        return;
    const QString sshDir = QDir(home()).absoluteFilePath(QStringLiteral(".ssh"));
    QStringList names;
    QString hostName, user, port;
    auto flush = [&] {
        for (const QString &n : std::as_const(names)) {
            if (seen.contains(n))
                continue;
            seen.insert(n);
            QString detail = (user.isEmpty() ? QString() : user + QLatin1Char('@')) + (hostName.isEmpty() ? n : hostName);
            if (!port.isEmpty() && port != QLatin1String("22"))
                detail += QLatin1Char(':') + port;
            out.append({QStringLiteral("ssh:") + n, QStringLiteral("ssh"), n, detail, QString()});
        }
        names.clear();
        hostName.clear();
        user.clear();
        port.clear();
    };
    static const QRegularExpression split(QStringLiteral("^\\s*(\\S+)\\s*=?\\s*(.*?)\\s*$"));
    for (const QString &raw : readText(path).split(QLatin1Char('\n'))) {
        const QString line = raw.trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char('#')))
            continue;
        const QRegularExpressionMatch m = split.match(line);
        const QString key = m.captured(1).toLower();
        const QString value = m.captured(2);
        if (key == QLatin1String("host")) {
            flush();
            for (const QString &n : value.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts))
                if (!n.contains(QLatin1Char('*')) && !n.contains(QLatin1Char('?')) && !n.startsWith(QLatin1Char('!')))
                    names << n;
        } else if (key == QLatin1String("match")) {
            flush(); // a Match block is not a host
        } else if (key == QLatin1String("hostname")) {
            hostName = value;
        } else if (key == QLatin1String("user")) {
            user = value;
        } else if (key == QLatin1String("port")) {
            port = value;
        } else if (key == QLatin1String("include")) {
            flush();
            for (QString pattern : value.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts)) {
                if (pattern.startsWith(QLatin1String("~/")))
                    pattern = QDir(home()).absoluteFilePath(pattern.mid(2));
                else if (QDir::isRelativePath(pattern))
                    pattern = QDir(sshDir).absoluteFilePath(pattern);
                const QFileInfo fi(pattern);
                for (const QFileInfo &file : QDir(fi.absolutePath()).entryInfoList({fi.fileName()}, QDir::Files, QDir::Name))
                    readSshConfig(file.absoluteFilePath(), out, seen, depth + 1);
            }
        }
    }
    flush();
}

QList<Host> rdpFiles()
{
    QList<Host> out;
    QStringList dirs;
    if (!fakeDir().isEmpty())
        dirs << QDir(fakeDir()).absoluteFilePath(QStringLiteral("Documents"));
    else
        dirs << QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)
             << QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
    for (const QString &dir : std::as_const(dirs)) {
        for (const QFileInfo &fi : QDir(dir).entryInfoList({QStringLiteral("*.rdp")}, QDir::Files, QDir::Name)) {
            // UTF-16 when saved by Remote Desktop itself, else plain.
            QFile f(fi.absoluteFilePath());
            QString text;
            if (f.open(QIODevice::ReadOnly)) {
                const QByteArray data = f.readAll();
                text = data.startsWith("\xff\xfe") ? QString::fromUtf16(reinterpret_cast<const char16_t *>(data.constData() + 2), (data.size() - 2) / 2)
                                                   : QString::fromUtf8(data);
            }
            QString address;
            for (const QString &line : text.split(QLatin1Char('\n')))
                if (line.trimmed().startsWith(QLatin1String("full address:s:"), Qt::CaseInsensitive))
                    address = line.trimmed().mid(15);
            out.append({QStringLiteral("rdp:") + fi.absoluteFilePath(), QStringLiteral("rdp"), fi.completeBaseName(), address, QString()});
        }
    }
    return out;
}

QList<Host> wslDistributions()
{
    QString text;
    if (!fakeDir().isEmpty())
        text = readText(QDir(fakeDir()).absoluteFilePath(QStringLiteral("wsl.txt")));
#ifdef Q_OS_WIN
    else
        text = run(QStringLiteral("wsl.exe"), {QStringLiteral("-l"), QStringLiteral("-v")}, true);
#endif
    QList<Host> out;
    const QStringList lines = text.split(QLatin1Char('\n'));
    for (qsizetype i = 1; i < lines.size(); ++i) { // the first line is the heading
        QString line = lines[i];
        line.remove(QChar(0));
        line = line.trimmed();
        if (line.startsWith(QLatin1Char('*')))
            line = line.mid(1).trimmed();
        const QStringList cols = line.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
        if (cols.size() < 2)
            continue;
        const QString state = cols.value(1).toLower();
        out.append({QStringLiteral("wsl:") + cols[0], QStringLiteral("wsl"), cols[0],
                    QStringLiteral("WSL %1").arg(cols.value(2)), state == QLatin1String("running") ? state : QStringLiteral("stopped")});
    }
    return out;
}

QList<Host> dockerContainers()
{
    const QString text = !fakeDir().isEmpty()
                             ? readText(QDir(fakeDir()).absoluteFilePath(QStringLiteral("docker.txt")))
                             : run(QStringLiteral("docker"), {QStringLiteral("ps"), QStringLiteral("-a"), QStringLiteral("--format"),
                                                              QStringLiteral("{{.Names}}\t{{.State}}\t{{.Image}}")});
    QList<Host> out;
    for (const QString &line : text.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
        const QStringList cols = line.trimmed().split(QLatin1Char('\t'));
        if (cols.value(0).isEmpty())
            continue;
        out.append({QStringLiteral("docker:") + cols[0], QStringLiteral("docker"), cols[0], cols.value(2),
                    cols.value(1) == QLatin1String("running") ? QStringLiteral("running") : QStringLiteral("stopped")});
    }
    return out;
}

// Hyper-V's machines from Get-VM's JSON: one object or a list of them,
// each with Name, Id and State (as text: Running, Off, Saved, Paused, ...).
QList<Host> hyperVMachines(const QByteArray &json)
{
    const QJsonDocument doc = QJsonDocument::fromJson(json);
    QJsonArray list = doc.isArray() ? doc.array() : QJsonArray();
    if (doc.isObject())
        list.append(doc.object());
    QList<Host> out;
    for (const QJsonValue &v : std::as_const(list)) {
        const QJsonObject vm = v.toObject();
        const QString name = vm.value(QLatin1String("Name")).toString();
        const QUuid id(vm.value(QLatin1String("Id")).toString());
        if (name.isEmpty() || id.isNull())
            continue;
        // Off, saved and paused are all "stopped": opening one starts or resumes it.
        const bool running = vm.value(QLatin1String("State")).toVariant().toString().compare(QLatin1String("running"), Qt::CaseInsensitive) == 0;
        out.append({QStringLiteral("hyperv:") + id.toString(QUuid::WithoutBraces), QStringLiteral("hyperv"), name,
                    QStringLiteral("Hyper-V"), running ? QStringLiteral("running") : QStringLiteral("stopped")});
    }
    return out;
}

#ifdef Q_OS_WIN
// Exit 2: no Hyper-V here (its module is not there); 3: Hyper-V said no
// (not a member of Hyper-V Administrators), the message on stderr. Never
// elevates. State goes out as text, not as the enum's number.
const char kGetVm[] =
    "if (-not (Get-Command Get-VM -ErrorAction SilentlyContinue)) { exit 2 }; "
    "try { @(Get-VM -ErrorAction Stop | Select-Object Name, @{n='Id';e={[string]$_.Id}}, "
    "@{n='State';e={[string]$_.State}}) | ConvertTo-Json -Compress -Depth 2 } "
    "catch { [Console]::Error.WriteLine($_.Exception.Message); exit 3 }";
// The machine is named by its id in the environment, never in the script.
const char kStartVm[] =
    "try { Get-VM -Id $env:USHELLNT_VM_ID -ErrorAction Stop | Start-VM -ErrorAction Stop } "
    "catch { [Console]::Error.WriteLine($_.Exception.Message); exit 3 }";
#endif

// The command that opens a terminal running `args`.
QStringList inTerminal(const QStringList &args)
{
    if (!fakeDir().isEmpty())
        return QStringList{QStringLiteral("terminal")} + args;
#ifdef Q_OS_WIN
    // Never through cmd.exe: it would read & | < > ^ in a host or file name
    // as its own (a container named "a&calc" would start calc). Windows
    // Terminal takes ";" between its own commands, so each is escaped
    // (\;); without it the console host runs the program itself, its
    // arguments quoted for the program, not for a shell.
    if (!QStandardPaths::findExecutable(QStringLiteral("wt.exe")).isEmpty()) {
        QStringList escaped;
        for (const QString &a : args)
            escaped << QString(a).replace(QLatin1Char(';'), QStringLiteral("\\;"));
        return QStringList{QStringLiteral("wt.exe")} + escaped;
    }
    return QStringList{QStringLiteral("conhost.exe")} + args;
#else
    QStringList candidates;
    if (!qEnvironmentVariableIsEmpty("TERMINAL"))
        candidates << qEnvironmentVariable("TERMINAL");
    candidates << QStringLiteral("kitty") << QStringLiteral("alacritty") << QStringLiteral("foot") << QStringLiteral("wezterm")
               << QStringLiteral("konsole") << QStringLiteral("gnome-terminal") << QStringLiteral("xterm");
    for (const QString &t : std::as_const(candidates)) {
        if (QStandardPaths::findExecutable(t).isEmpty())
            continue;
        if (t == QLatin1String("gnome-terminal"))
            return QStringList{t, QStringLiteral("--")} + args;
        if (t == QLatin1String("wezterm"))
            return QStringList{t, QStringLiteral("start"), QStringLiteral("--")} + args;
        return QStringList{t, QStringLiteral("-e")} + args;
    }
    return QStringList{QStringLiteral("xterm"), QStringLiteral("-e")} + args;
#endif
}

class Remotes : public RemotesV1_0SimpleSource
{
public:
    // No timer: asking wsl.exe, docker and PowerShell (Hyper-V) costs a
    // process each, so they are asked when someone looks - the palette
    // calls refresh() each time it opens - not once a minute at rest.
    Remotes()
    {
        refresh();
    }

    void refresh() override
    {
        m_wsl = wslDistributions();
        m_docker = dockerContainers();
        queryHyperV();
        publish();
    }

    // The files looked at again, with the last answers of wsl, docker and
    // Hyper-V (Hyper-V answers later and publishes again: not a second run
    // of the others).
    void publish()
    {
        QList<Host> all;
        QSet<QString> seen;
        readSshConfig(QDir(home()).absoluteFilePath(QStringLiteral(".ssh/config")), all, seen);
        all += rdpFiles();
        all += m_wsl;
        all += m_docker;
        all += m_hyperV;
        static const QStringList order{QStringLiteral("ssh"), QStringLiteral("rdp"), QStringLiteral("wsl"), QStringLiteral("docker"),
                                       QStringLiteral("hyperv")};
        std::stable_sort(all.begin(), all.end(), [](const Host &a, const Host &b) {
            return a.kind != b.kind ? order.indexOf(a.kind) < order.indexOf(b.kind) : a.name.localeAwareCompare(b.name) < 0;
        });
        QVariantList list;
        for (const Host &h : std::as_const(all))
            list.append(h.toMap());
        if (list != hosts())
            setHosts(list);
    }

    void open(QString id) override
    {
        Host host;
        for (const QVariant &v : hosts())
            if (v.toMap().value(QStringLiteral("id")).toString() == id)
                host = {id, v.toMap().value(QStringLiteral("kind")).toString(), v.toMap().value(QStringLiteral("name")).toString(),
                        QString(), v.toMap().value(QStringLiteral("state")).toString()};
        if (host.kind.isEmpty())
            return;
        if (host.kind == QLatin1String("ssh")) {
            // "--": a host name from a config file is never read as an option
            // of ssh (a "Host -oProxyCommand=..." entry would run a command).
            start(inTerminal({QStringLiteral("ssh"), QStringLiteral("--"), host.name}));
        } else if (host.kind == QLatin1String("wsl")) {
            start(inTerminal({QStringLiteral("wsl.exe"), QStringLiteral("-d"), host.name}));
        } else if (host.kind == QLatin1String("rdp")) {
            const QString file = id.mid(4);
#ifdef Q_OS_WIN
            start({QStringLiteral("mstsc.exe"), QDir::toNativeSeparators(file)});
#else
            start({QStringLiteral("xdg-open"), file});
#endif
        } else if (host.kind == QLatin1String("docker")) {
            if (host.state != QLatin1String("running"))
                start({QStringLiteral("docker"), QStringLiteral("start"), host.name}, true);
            start(inTerminal({QStringLiteral("docker"), QStringLiteral("exec"), QStringLiteral("-it"), host.name, QStringLiteral("sh")}));
            QTimer::singleShot(fakeDir().isEmpty() ? 3000 : 0, this, [this] { refresh(); });
        } else if (host.kind == QLatin1String("hyperv")) {
            const QString vmId = id.mid(7);
            if (host.state != QLatin1String("running"))
                startVm(vmId);
            start({QStringLiteral("vmconnect.exe"), QStringLiteral("localhost"), QStringLiteral("-G"), vmId});
            QTimer::singleShot(fakeDir().isEmpty() ? 5000 : 0, this, [this] { refresh(); });
        }
    }

private:
    // Hyper-V's machines into m_hyperV: from the fake at once; on Windows
    // in the background (PowerShell takes a second or two to start), the
    // list published again when the answer differs. One query at a time,
    // given up after 20 s.
    void queryHyperV()
    {
        if (!fakeDir().isEmpty()) {
            QFile f(QDir(fakeDir()).absoluteFilePath(QStringLiteral("hyperv.json")));
            const QByteArray data = f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
            if (data.trimmed() == "denied") {
                hyperVRefused(QStringLiteral("access denied (fake)"));
                m_hyperV.clear();
            } else {
                m_hyperV = hyperVMachines(data);
            }
            return;
        }
#ifdef Q_OS_WIN
        if (m_hyperVOff || m_query)
            return;
        auto *p = new QProcess(this);
        m_query = p;
        auto *limit = new QTimer(p);
        limit->setSingleShot(true);
        QObject::connect(limit, &QTimer::timeout, p, [p] { p->kill(); });
        QObject::connect(p, &QProcess::finished, this, [this, p](int code, QProcess::ExitStatus status) {
            m_query = nullptr;
            p->deleteLater();
            QList<Host> found;
            if (status != QProcess::NormalExit) {
                qCInfo(lcRemotes) << "Hyper-V: no answer in time";
                return; // the last list stays; asked again next time
            }
            if (code == 2) {
                m_hyperVOff = true; // no Hyper-V on this machine: not asked again
            } else if (code != 0) {
                hyperVRefused(QString::fromLocal8Bit(p->readAllStandardError()).trimmed());
                m_hyperVOff = true; // a new membership needs a new sign-in anyway
            } else {
                found = hyperVMachines(p->readAllStandardOutput());
            }
            bool same = found.size() == m_hyperV.size();
            for (qsizetype i = 0; same && i < found.size(); ++i)
                same = found[i].toMap() == m_hyperV[i].toMap();
            if (!same) {
                m_hyperV = found;
                publish();
            }
        });
        QObject::connect(p, &QProcess::errorOccurred, this, [this, p](QProcess::ProcessError e) {
            if (e != QProcess::FailedToStart)
                return;
            m_query = nullptr;
            m_hyperVOff = true; // no PowerShell: nothing to ask
            p->deleteLater();
        });
        p->start(QStringLiteral("powershell.exe"), {QStringLiteral("-NoProfile"), QStringLiteral("-NonInteractive"),
                                                    QStringLiteral("-Command"), QString::fromLatin1(kGetVm)});
        limit->start(20000);
#endif
    }

    // Said once: why the list has no virtual machines.
    void hyperVRefused(const QString &why)
    {
        if (m_hyperVLogged)
            return;
        m_hyperVLogged = true;
        qCInfo(lcRemotes).noquote() << "Hyper-V's machines left out (only a member of Hyper-V Administrators may list them"
                                       " without elevation):"
                                    << why.left(300);
    }

    // Starts (or resumes) a machine, up to 30 s, before its window opens.
    void startVm(const QString &vmId)
    {
        if (!fakeDir().isEmpty()) {
            start({QStringLiteral("Start-VM"), vmId});
            return;
        }
#ifdef Q_OS_WIN
        QProcess p;
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert(QStringLiteral("USHELLNT_VM_ID"), vmId);
        p.setProcessEnvironment(env);
        p.start(QStringLiteral("powershell.exe"), {QStringLiteral("-NoProfile"), QStringLiteral("-NonInteractive"),
                                                   QStringLiteral("-Command"), QString::fromLatin1(kStartVm)});
        if (!p.waitForFinished(30000)) {
            p.kill();
            qCInfo(lcRemotes) << "Hyper-V: starting the machine took too long; opening its window anyway";
        } else if (p.exitStatus() != QProcess::NormalExit || p.exitCode() != 0) {
            qCInfo(lcRemotes).noquote() << "Hyper-V: the machine did not start:"
                                        << QString::fromLocal8Bit(p.readAllStandardError()).trimmed().left(300);
        }
#else
        Q_UNUSED(vmId)
#endif
    }

    // Runs a command on its own; `wait`: until it ends (docker start).
    void start(const QStringList &command, bool wait = false)
    {
        if (!fakeDir().isEmpty()) {
            QFile f(QDir(fakeDir()).absoluteFilePath(QStringLiteral("opened.log")));
            if (f.open(QIODevice::Append))
                f.write(command.join(QLatin1Char(' ')).toUtf8() + '\n');
            return;
        }
        if (hermetic())
            return;
        if (wait) {
            QProcess p;
            p.start(command.first(), command.mid(1));
            p.waitForFinished(15000);
            return;
        }
        QProcess::startDetached(command.first(), command.mid(1));
    }

    QList<Host> m_wsl, m_docker;
    QList<Host> m_hyperV;        // Hyper-V's last answer
    QProcess *m_query = nullptr; // Get-VM on its way
    bool m_hyperVOff = false;    // no Hyper-V, or refused: not asked again
    bool m_hyperVLogged = false;
};

} // namespace

class RemotesPlugin : public QObject, public UShellNT::ProviderPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID UShellNT_ProviderPlugin_iid)
    Q_INTERFACES(UShellNT::ProviderPlugin)

public:
    bool start(QRemoteObjectHostBase *host, const QJsonObject &) override
    {
        return host->enableRemoting<RemotesV1_0SourceAPI>(&m_remotes);
    }

private:
    Remotes m_remotes;
};

#include "remotes.moc"
