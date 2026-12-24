// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "shortcuts.h"

#include <QCoreApplication>
#include <QKeySequence>
#include <QRegularExpression>

namespace Shortcuts {

namespace {

using S = Scope;

// The table. docs/shortcuts.md names every id (tools/check-sources.py:
// a row `| `<id>` |` for each `{"<id>",` here), tests/tst_shortcuts.cpp
// checks the defaults against each other and against Windows' own keys.
//
// The system-wide defaults are all Ctrl+Alt+Shift+<key>: Ctrl+Alt+<key> is
// what Windows sends for AltGr+<key>, which types a character on many
// keyboards (Ctrl+Alt+Q is the German "@"), and the Magnifier keeps
// Ctrl+Alt+Space; with Shift added none of the shell's languages' keyboards
// types anything on these. The search has Alt+Space, as people know it from
// other launchers (shortcuts.h: the one exception, and spare()).
const QList<Entry> g_table = {
    // System-wide (Windows: RegisterHotKey; elsewhere the desktop's own
    // shortcut settings run the `ushellnt msg` command instead).
    {"palette", "Alt+Space", S::Global, "shell", true, true, "paletteKey", QT_TRANSLATE_NOOP("Shortcuts", "search: apps, windows, files, settings and commands")},
    {"controlCenter", "Ctrl+Alt+Shift+Q", S::Global, "shell", true, false, "controlCenterKey", QT_TRANSLATE_NOOP("Shortcuts", "the Control Center")},
    {"keySheet", "Ctrl+Alt+Shift+H", S::Global, "shell", true, false, nullptr, QT_TRANSLATE_NOOP("Shortcuts", "these keys (the welcome's Keys page)")},
    // The microphone muted for every app (audio/1.2, as the next-meeting
    // widget's button), said on screen and to Narrator; a problem report.
    {"microphoneMute", "Ctrl+Alt+Shift+M", S::Global, "shell", true, false, nullptr,
     QT_TRANSLATE_NOOP("Shortcuts", "mute or unmute the microphone for every app (the on-screen display says which)")},
    {"bugReport", "Ctrl+Alt+Shift+B", S::Global, "shell", true, false, nullptr,
     QT_TRANSLATE_NOOP("Shortcuts", "save a problem report (logs, versions, settings) and open its folder")},
    {"kioskExit", "Ctrl+Alt+Shift+K", S::Global, "kiosk", false, false, nullptr,
     QT_TRANSLATE_NOOP("Shortcuts", "leave kiosk mode (asks for the administrator's code; only in kiosk mode)")},
    // In a bar. Win+1 … Win+0, Win+T and Win+B are the Windows taskbar's
    // own keys, taken from Explorer only while the shell replaces it.
    {"appByNumber", "Win+1 … Win+0", S::Bar, "ushellnt.widget.apps", false, true, nullptr,
     QT_TRANSLATE_NOOP("Shortcuts", "the 1st … 10th app on the bar: its window to the front, or the app started")},
    {"newWindowByNumber", "Win+Shift+1 … Win+Shift+0", S::Bar, "ushellnt.widget.apps", false, true, nullptr,
     QT_TRANSLATE_NOOP("Shortcuts", "a new window of the 1st … 10th app on the bar")},
    {"barApps", "Win+T", S::Bar, "shell", false, true, nullptr, QT_TRANSLATE_NOOP("Shortcuts", "the keyboard into the bar's apps")},
    {"barTray", "Win+B", S::Bar, "shell", false, true, nullptr, QT_TRANSLATE_NOOP("Shortcuts", "the keyboard into the bar's tray")},
    {"barNext", "Tab / Shift+Tab", S::Bar, "shell", false, false, nullptr, QT_TRANSLATE_NOOP("Shortcuts", "the next / previous widget on the bar")},
    {"barMove", "Left / Right / Up / Down", S::Bar, "shell", false, false, nullptr, QT_TRANSLATE_NOOP("Shortcuts", "between the apps or the tray's icons")},
    {"barOpen", "Enter / Space", S::Bar, "shell", false, false, nullptr, QT_TRANSLATE_NOOP("Shortcuts", "what a click does: the app, the widget's card")},
    {"barMenu", "Shift+F10 / Menu", S::Bar, "shell", false, false, nullptr, QT_TRANSLATE_NOOP("Shortcuts", "the menu a right click opens")},
    {"barLeave", "Esc", S::Bar, "shell", false, false, nullptr, QT_TRANSLATE_NOOP("Shortcuts", "the keyboard back to the window that had it")},
    {"gridMove", "Ctrl+Win+Left / Right / Up / Down", S::Bar, "ushellnt.widget.workspaces", false, true, nullptr,
     QT_TRANSLATE_NOOP("Shortcuts", "the desktop beside, above or below in the workspace grid (experimental, when its keys are turned on)")},
    // In the shell's panels (each a window of its own).
    {"panelClose", "Esc", S::Panel, "shell", false, false, nullptr, QT_TRANSLATE_NOOP("Shortcuts", "close the panel")},
    {"panelNext", "Tab / Shift+Tab", S::Panel, "shell", false, false, nullptr, QT_TRANSLATE_NOOP("Shortcuts", "the next / previous control")},
    {"panelPage", "PgUp / PgDown", S::Panel, "shell", false, false, nullptr, QT_TRANSLATE_NOOP("Shortcuts", "a page up / down in a long panel")},
    {"panelEnds", "Ctrl+Home / Ctrl+End", S::Panel, "shell", false, false, nullptr, QT_TRANSLATE_NOOP("Shortcuts", "to the top / bottom of a long panel")},
    {"tasksFilter", "Ctrl+F", S::Panel, "ushellnt.panel.tasks", false, false, nullptr, QT_TRANSLATE_NOOP("Shortcuts", "the filter field")},
    {"tasksGroup", "Ctrl+G", S::Panel, "ushellnt.panel.tasks", false, false, nullptr, QT_TRANSLATE_NOOP("Shortcuts", "group the processes by app, or not")},
    {"tasksEnd", "Del", S::Panel, "ushellnt.panel.tasks", false, false, nullptr, QT_TRANSLATE_NOOP("Shortcuts", "end the chosen process")},
    {"tasksKill", "Shift+Del", S::Panel, "ushellnt.panel.tasks", false, false, nullptr, QT_TRANSLATE_NOOP("Shortcuts", "end the chosen process at once")},
    {"paletteMove", "Up / Down", S::Panel, "ushellnt.panel.palette", false, false, nullptr, QT_TRANSLATE_NOOP("Shortcuts", "the result before / after")},
    {"paletteRun", "Enter", S::Panel, "ushellnt.panel.palette", false, false, nullptr, QT_TRANSLATE_NOOP("Shortcuts", "run the chosen result")},
    // In a widget's card and the shell's menus.
    {"popoverClose", "Esc", S::Popover, "shell", false, false, nullptr, QT_TRANSLATE_NOOP("Shortcuts", "close the card or menu; the keyboard back where it was")},
    {"popoverNext", "Tab / Shift+Tab", S::Popover, "shell", false, false, nullptr, QT_TRANSLATE_NOOP("Shortcuts", "the next / previous control")},
    {"popoverChoose", "Enter / Space", S::Popover, "shell", false, false, nullptr, QT_TRANSLATE_NOOP("Shortcuts", "press the control or choose the item")},
    {"overviewMove", "Left / Right / Up / Down, Enter", S::Popover, "ushellnt.widget.workspaces", false, false, nullptr,
     QT_TRANSLATE_NOOP("Shortcuts", "move in the desktops' overview and show the chosen one")},
};

bool hasWin(const QString &keys)
{
    static const QRegularExpression win(QStringLiteral("(^|\\+)\\s*(win|meta)\\s*\\+"), QRegularExpression::CaseInsensitiveOption);
    return win.match(keys).hasMatch();
}

QString keyName(Qt::Key key)
{
    return QKeySequence(key).toString(QKeySequence::PortableText);
}

// What AltGr + a key types, on the keyboards of the shell's languages
// (Polish programmers', German, Danish, United Kingdom, Russian).
struct AltGr
{
    Qt::Key key;
    bool shift;
    const char *what;
};

const QList<AltGr> g_altGr = {
    {Qt::Key_A, false, "ą on Polish keyboards, á on British ones"},
    {Qt::Key_A, true, "Ą on Polish keyboards, Á on British ones"},
    {Qt::Key_C, false, "ć on Polish keyboards"},
    {Qt::Key_C, true, "Ć on Polish keyboards"},
    {Qt::Key_E, false, "€ on German, Danish and British keyboards, ę on Polish ones"},
    {Qt::Key_E, true, "Ę on Polish keyboards, É on British ones"},
    {Qt::Key_I, false, "í on British keyboards"},
    {Qt::Key_I, true, "Í on British keyboards"},
    {Qt::Key_L, false, "ł on Polish keyboards"},
    {Qt::Key_L, true, "Ł on Polish keyboards"},
    {Qt::Key_M, false, "µ on German and Danish keyboards"},
    {Qt::Key_N, false, "ń on Polish keyboards"},
    {Qt::Key_N, true, "Ń on Polish keyboards"},
    {Qt::Key_O, false, "ó on Polish and British keyboards"},
    {Qt::Key_O, true, "Ó on Polish and British keyboards"},
    {Qt::Key_Q, false, "@ on German keyboards"},
    {Qt::Key_S, false, "ś on Polish keyboards"},
    {Qt::Key_S, true, "Ś on Polish keyboards"},
    {Qt::Key_U, false, "€ on Polish keyboards, ú on British ones"},
    {Qt::Key_U, true, "Ú on British keyboards"},
    {Qt::Key_X, false, "ź on Polish keyboards"},
    {Qt::Key_X, true, "Ź on Polish keyboards"},
    {Qt::Key_Z, false, "ż on Polish keyboards"},
    {Qt::Key_Z, true, "Ż on Polish keyboards"},
    {Qt::Key_2, false, "² on German keyboards, @ on Danish ones"},
    {Qt::Key_3, false, "³ on German keyboards, £ on Danish ones"},
    {Qt::Key_4, false, "$ on Danish keyboards, € on British ones"},
    {Qt::Key_5, false, "€ on Danish keyboards"},
    {Qt::Key_7, false, "{ on German and Danish keyboards"},
    {Qt::Key_8, false, "[ on German and Danish keyboards, ₽ on Russian ones"},
    {Qt::Key_9, false, "] on German and Danish keyboards"},
    {Qt::Key_0, false, "} on German and Danish keyboards"},
    {Qt::Key_Plus, false, "~ on German keyboards"},
    {Qt::Key_Less, false, "| on German keyboards, \\ on Danish ones"},
    {Qt::Key_ssharp, false, "\\ on German keyboards"},
};

// Windows' own keys without the Windows key (those with it are all
// Windows'). The Magnifier's are kept while it runs, which is exactly when
// someone who needs it would lose them.
const QHash<QString, const char *> &reservedTable()
{
    static const QHash<QString, const char *> table = {
        {QStringLiteral("Alt+Tab"), "switching between windows"},
        {QStringLiteral("Alt+Shift+Tab"), "switching between windows"},
        {QStringLiteral("Ctrl+Alt+Tab"), "the window switcher that stays open"},
        {QStringLiteral("Alt+Esc"), "the next window"},
        {QStringLiteral("Alt+F4"), "closing the window"},
        {QStringLiteral("Alt+Space"), "the window's menu"},
        {QStringLiteral("Ctrl+Esc"), "the Start menu"},
        {QStringLiteral("Ctrl+Shift+Esc"), "Task Manager"},
        {QStringLiteral("Ctrl+Alt+Del"), "the Windows Security screen"},
        {QStringLiteral("Ctrl+Space"), "turning the input method on and off"},
        {QStringLiteral("Shift+Space"), "the input method's full and half width"},
        {QStringLiteral("Print"), "the Snipping Tool"},
        {QStringLiteral("Alt+Print"), "a picture of the window"},
        {QStringLiteral("Ctrl+Alt+Space"), "the Magnifier's view of the whole desktop"},
        {QStringLiteral("Ctrl+Alt+D"), "the Magnifier docked"},
        {QStringLiteral("Ctrl+Alt+F"), "the Magnifier full screen"},
        {QStringLiteral("Ctrl+Alt+L"), "the Magnifier's lens"},
        {QStringLiteral("Ctrl+Alt+M"), "the Magnifier's next view"},
        {QStringLiteral("Ctrl+Alt+I"), "the Magnifier's inverted colours"},
        {QStringLiteral("Ctrl+Alt+R"), "the Magnifier's lens size"},
        {QStringLiteral("Ctrl+Alt+Left"), "moving the Magnifier"},
        {QStringLiteral("Ctrl+Alt+Right"), "moving the Magnifier"},
        {QStringLiteral("Ctrl+Alt+Up"), "moving the Magnifier"},
        {QStringLiteral("Ctrl+Alt+Down"), "moving the Magnifier"},
    };
    return table;
}

} // namespace

const QList<Entry> &table()
{
    return g_table;
}

const Entry *find(const QString &id)
{
    for (const Entry &e : g_table)
        if (id == QLatin1String(e.id))
            return &e;
    return nullptr;
}

QString shown(const QString &keys)
{
    static const char *const names[] = {
        QT_TRANSLATE_NOOP("KeyNames", "Ctrl"),  QT_TRANSLATE_NOOP("KeyNames", "Shift"), QT_TRANSLATE_NOOP("KeyNames", "Space"),
        QT_TRANSLATE_NOOP("KeyNames", "Enter"), QT_TRANSLATE_NOOP("KeyNames", "Del"),   QT_TRANSLATE_NOOP("KeyNames", "Left"),
        QT_TRANSLATE_NOOP("KeyNames", "Right"), QT_TRANSLATE_NOOP("KeyNames", "Up"),    QT_TRANSLATE_NOOP("KeyNames", "Down"),
        QT_TRANSLATE_NOOP("KeyNames", "Home"),  QT_TRANSLATE_NOOP("KeyNames", "End"),   QT_TRANSLATE_NOOP("KeyNames", "PgUp"),
        QT_TRANSLATE_NOOP("KeyNames", "PgDown"), QT_TRANSLATE_NOOP("KeyNames", "Menu"),
    };
    static const QRegularExpression word(QStringLiteral("[A-Za-z]+"));
    QString out;
    qsizetype from = 0;
    for (auto it = word.globalMatch(keys); it.hasNext();) {
        const QRegularExpressionMatch m = it.next();
        out += QStringView(keys).mid(from, m.capturedStart() - from);
        QString name = m.captured();
        for (const char *known : names) {
            if (name == QLatin1String(known)) {
                name = QCoreApplication::translate("KeyNames", known);
                break;
            }
        }
        out += name;
        from = m.capturedEnd();
    }
    out += QStringView(keys).mid(from);
    return out;
}

QString what(const Entry &entry)
{
    return QCoreApplication::translate("Shortcuts", entry.what);
}

QString scopeName(Scope scope)
{
    switch (scope) {
    case Scope::Global:
        return QStringLiteral("global");
    case Scope::Bar:
        return QStringLiteral("bar");
    case Scope::Panel:
        return QStringLiteral("panel");
    case Scope::Popover:
        return QStringLiteral("popover");
    }
    return QString();
}

QKeyCombination parse(const QString &keys)
{
    QString s = keys.trimmed();
    if (s.isEmpty() || s.contains(QChar(0x2026)) || s.contains(QLatin1Char(',')) || s.contains(QLatin1Char('/')))
        return QKeyCombination();
    // Spaces around "+" ("Ctrl + Alt + p"): Qt 6.8's QKeySequence::fromString
    // (the Windows build's) reads "ctrl +" as no modifier and gives nothing;
    // newer Qt skips them. Taken out here, so every Qt reads the same keys.
    static const QRegularExpression spacedPlus(QStringLiteral("\\s*\\+\\s*"));
    s.replace(spacedPlus, QStringLiteral("+"));
    static const QRegularExpression win(QStringLiteral("\\bwin\\+"), QRegularExpression::CaseInsensitiveOption);
    s.replace(win, QStringLiteral("Meta+"));
    const QKeySequence sequence = QKeySequence::fromString(s, QKeySequence::PortableText);
    if (sequence.count() != 1)
        return QKeyCombination();
    const QKeyCombination combination = sequence[0];
    const Qt::Key key = combination.key();
    if (key == Qt::Key_unknown || key == 0 || key == Qt::Key_Control || key == Qt::Key_Alt || key == Qt::Key_Shift
        || key == Qt::Key_Meta || key == Qt::Key_AltGr)
        return QKeyCombination();
    return combination;
}

QString normalise(const QString &keys)
{
    const QKeyCombination c = parse(keys);
    if (c.key() == Qt::Key_unknown || c.key() == 0)
        return QString();
    const QString name = keyName(c.key());
    if (name.isEmpty())
        return QString();
    QStringList parts;
    const Qt::KeyboardModifiers m = c.keyboardModifiers();
    if (m & Qt::ControlModifier)
        parts << QStringLiteral("Ctrl");
    if (m & Qt::AltModifier)
        parts << QStringLiteral("Alt");
    if (m & Qt::ShiftModifier)
        parts << QStringLiteral("Shift");
    if (m & Qt::MetaModifier)
        parts << QStringLiteral("Win");
    parts << name;
    return parts.join(QLatin1Char('+'));
}

bool globalKeySupported(Qt::Key key)
{
    return key == Qt::Key_Space || (key >= Qt::Key_A && key <= Qt::Key_Z) || (key >= Qt::Key_0 && key <= Qt::Key_9)
           || (key >= Qt::Key_F1 && key <= Qt::Key_F24);
}

QString reservedBy(const QString &keys)
{
    if (hasWin(keys))
        return QStringLiteral("the Windows key's combinations are Windows' own");
    const QString n = normalise(keys);
    if (n.isEmpty())
        return QString();
    const auto it = reservedTable().constFind(n);
    return it == reservedTable().constEnd() ? QString() : QString::fromUtf8(it.value());
}

QString altGrTypes(const QString &keys)
{
    const QKeyCombination c = parse(keys);
    const Qt::KeyboardModifiers m = c.keyboardModifiers();
    if (!(m & Qt::ControlModifier) || !(m & Qt::AltModifier) || (m & Qt::MetaModifier))
        return QString();
    const bool shift = m & Qt::ShiftModifier;
    for (const AltGr &a : g_altGr)
        if (a.key == c.key() && a.shift == shift)
            return QString::fromUtf8(a.what);
    return QString();
}

QString spare(const QString &id)
{
    return id == QLatin1String("palette") ? QStringLiteral("Ctrl+Alt+Shift+Space") : QString();
}

QString effective(const QJsonObject &layout, const QString &id)
{
    const Entry *e = find(id);
    if (!e)
        return QString();
    auto read = [](const QJsonValue &v, QString *out) {
        if (!v.isString())
            return false;
        const QString s = v.toString();
        if (s.trimmed().isEmpty()) {
            *out = QString(); // the user's "none"
            return true;
        }
        const QString n = normalise(s);
        if (n.isEmpty())
            return false; // not a key: the default, rather than nothing
        *out = n;
        return true;
    };
    QString keys;
    if (read(layout.value(QStringLiteral("shortcuts")).toObject().value(id), &keys))
        return keys;
    if (e->legacyKey && read(layout.value(QLatin1String(e->legacyKey)), &keys))
        return keys;
    return normalise(QString::fromUtf8(e->keys));
}

QHash<QString, QString> effectiveAll(const QJsonObject &layout)
{
    QHash<QString, QString> out;
    for (const Entry &e : g_table)
        if (e.rebindable)
            out.insert(QLatin1String(e.id), effective(layout, QLatin1String(e.id)));
    return out;
}

QString refuse(const QString &id, const QString &keys, const QHash<QString, QString> &others, QString *detail)
{
    auto no = [detail](const char *why, const QString &more = QString()) {
        if (detail)
            *detail = more;
        return QString::fromLatin1(why);
    };
    if (detail)
        detail->clear();
    const Entry *e = find(id);
    if (!e || !e->rebindable)
        return no("fixed");
    if (keys.trimmed().isEmpty())
        return QString(); // none: always allowed
    const QString n = normalise(keys);
    if (n.isEmpty())
        return no("notAKey");
    // The search's own default, the one key taken from Windows (shortcuts.h).
    const bool ownDefault = id == QLatin1String("palette") && n == normalise(QString::fromUtf8(e->keys));
    const QString windows = reservedBy(n);
    if (!windows.isEmpty() && !ownDefault)
        return no("windows", windows);
    const QKeyCombination c = parse(n);
    const Qt::KeyboardModifiers m = c.keyboardModifiers();
    const bool extraFKey = c.key() >= Qt::Key_F13 && c.key() <= Qt::Key_F24;
    if (!ownDefault && !extraFKey && !((m & Qt::ControlModifier) && (m & Qt::AltModifier)))
        return no("needsCtrlAlt");
    if (!globalKeySupported(c.key()))
        return no("unsupported");
    const QString altGr = altGrTypes(n);
    if (!altGr.isEmpty())
        return no("altgr", altGr);
    for (auto it = others.constBegin(); it != others.constEnd(); ++it)
        if (normalise(it.key()) == n)
            return no("taken", it.value());
    return QString();
}

QStringList defaultConflicts()
{
    QStringList out;
    for (int i = 0; i < g_table.size(); ++i) {
        const Entry &a = g_table.at(i);
        const QString ka = normalise(QString::fromUtf8(a.keys));
        if (ka.isEmpty())
            continue;
        for (int j = i + 1; j < g_table.size(); ++j) {
            const Entry &b = g_table.at(j);
            if (normalise(QString::fromUtf8(b.keys)) != ka)
                continue;
            const bool sameWindow = a.scope == b.scope && qstrcmp(a.owner, b.owner) == 0;
            if (a.scope == Scope::Global || b.scope == Scope::Global || sameWindow)
                out << QStringLiteral("%1 %2").arg(QLatin1String(a.id), QLatin1String(b.id));
        }
    }
    return out;
}

} // namespace Shortcuts
