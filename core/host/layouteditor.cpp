// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "layouteditor.h"

#include "layout.h"
#include "statefile.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLoggingCategory>
#include <QSaveFile>
#include <QSet>
#include <QThread>

#include <utility>

Q_LOGGING_CATEGORY(lcEdit, "ushellnt.edit")

namespace {
LayoutEditor *g_instance = nullptr;
constexpr int kMaxUndo = 100;

QJsonArray slotOf(const QJsonObject &root, int surface, const QString &slot)
{
    return root.value(QStringLiteral("surfaces")).toArray().at(surface).toObject()
        .value(QStringLiteral("slots")).toObject().value(slot).toArray();
}

QJsonObject withSlot(QJsonObject root, int surface, const QString &slot, const QJsonArray &widgets)
{
    QJsonArray surfaces = root.value(QStringLiteral("surfaces")).toArray();
    QJsonObject so = surfaces.at(surface).toObject();
    QJsonObject slotsJson = so.value(QStringLiteral("slots")).toObject();
    slotsJson.insert(slot, widgets);
    so.insert(QStringLiteral("slots"), slotsJson);
    surfaces[surface] = so;
    root.insert(QStringLiteral("surfaces"), surfaces);
    return root;
}
} // namespace

LayoutEditor::LayoutEditor(QObject *parent) : QObject(parent)
{
    g_instance = this;
    m_saveLater.setSingleShot(true);
    m_saveLater.setInterval(kSaveMs);
    connect(&m_saveLater, &QTimer::timeout, this, [this] { save(); });
    // At log-off Qt sends aboutToQuit and Windows ends the process soon
    // after (no destructors): the last change is written then, not only in
    // ~LayoutEditor.
    if (QCoreApplication *app = QCoreApplication::instance())
        connect(app, &QCoreApplication::aboutToQuit, this, [this] { flush(); });
    m_outsideLater.setSingleShot(true);
    m_outsideLater.setInterval(kOutsideMs);
    connect(&m_outsideLater, &QTimer::timeout, this, [this] { checkOutside(); });
    m_outsideGiveUp.setSingleShot(true);
    m_outsideGiveUp.setInterval(kOutsideGiveUpMs);
    connect(&m_outsideGiveUp, &QTimer::timeout, this, [this] {
        if (!m_outsidePending)
            return;
        qCWarning(lcEdit).noquote() << m_savePath << "changed outside and is still no layout - not waiting any longer";
        m_outsideLater.stop();
        m_outsidePending = false;
        if (std::exchange(m_heldWrite, false)) {
            // What the user typed elsewhere stays beside it.
            if (QFile::exists(m_savePath))
                keepBroken(m_savePath);
            save();
        }
    });
}

LayoutEditor::~LayoutEditor()
{
    flush(); // the last of a burst of changes is not lost on quit
    if (g_instance == this)
        g_instance = nullptr;
}

void LayoutEditor::flush()
{
    if (m_saveLater.isActive())
        save();
}

LayoutEditor *LayoutEditor::instance()
{
    return g_instance;
}

namespace {

// The file as a layout (a JSON object); false and why not. `opened`:
// whether it could be read at all - a file held open for a moment by a
// sync tool or a virus scanner is not a broken one.
bool readLayout(const QString &path, QJsonObject *json, QByteArray *bytes, QString *why, bool *opened = nullptr)
{
    QFile file(path);
    bool open = file.open(QIODevice::ReadOnly);
    for (int i = 0; !open && i < 3 && QFile::exists(path); ++i) {
        QThread::msleep(200);
        open = file.open(QIODevice::ReadOnly);
    }
    if (opened)
        *opened = open;
    if (!open) {
        *why = QStringLiteral("cannot read %1").arg(path);
        return false;
    }
    *bytes = file.readAll();
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(*bytes, &parseError);
    if (!doc.isObject()) {
        *why = QStringLiteral("%1 is not valid JSON: %2")
                   .arg(path, bytes->isEmpty() ? QStringLiteral("the file is empty") : parseError.errorString());
        return false;
    }
    *json = doc.object();
    return true;
}

// The file's bytes, when it is there, can be read and is no bigger than any
// layout (an editor's swap file or a mistake is not read whole).
bool readSmall(const QString &path, QByteArray *bytes)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > 8 * 1024 * 1024)
        return false;
    *bytes = file.readAll();
    return true;
}

QByteArray digest(const QByteArray &bytes)
{
    return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
}

bool writeFile(const QString &path, const QByteArray &bytes)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    file.write(bytes);
    return file.commit();
}

} // namespace

void LayoutEditor::keepBroken(const QString &path)
{
    const QString broken = brokenPath(path);
    QFile::remove(broken);
    QFile::copy(path, broken);
}

bool LayoutEditor::load(const QString &path, const QString &savePath, QString *error)
{
    // A write still held back is the file's previous life: what is read now
    // (edited by hand, `msg reload`) wins over it.
    m_saveLater.stop();
    m_lastCoalesce.clear();
    m_outsideLater.stop();
    m_outsideGiveUp.stop();
    m_outsidePending = false;
    m_heldWrite = false;
    QJsonObject json;
    QByteArray bytes;
    QString why;
    bool opened = false;
    bool ok = readLayout(path, &json, &bytes, &why, &opened);
    m_recovered.clear();
    m_fileBroken = !ok && opened;
    const bool own = m_backups && !savePath.isEmpty() && QFileInfo(path) == QFileInfo(savePath);
    if (!ok && own && !opened && QFile::exists(path)) {
        // There but held by someone else: the last good copy for now,
        // nothing written over a file that may well be newer and fine.
        QJsonObject backup;
        QByteArray backupBytes;
        QString backupWhy;
        if (readLayout(backupPath(savePath), &backup, &backupBytes, &backupWhy)) {
            qCWarning(lcEdit).noquote() << why << "- using the last good copy until it can be read";
            m_json = Layout::withIds(backup);
            m_savePath = savePath;
            m_undo.clear();
            m_redo.clear();
            m_known.clear(); // the file itself is unknown: once readable, it is read
            watchPaths();
            return true;
        }
    }
    if (m_fileBroken && own) {
        // The user's own file is there but not a layout: the last good copy.
        QJsonObject backup;
        QByteArray backupBytes;
        QString backupWhy;
        if (readLayout(backupPath(savePath), &backup, &backupBytes, &backupWhy)) {
            qCWarning(lcEdit).noquote() << why << "- using the last good copy" << backupPath(savePath);
            keepBroken(path);
            // The next start finds a good file - once what the user typed
            // is safe beside it.
            if (QFile::exists(brokenPath(path)))
                writeFile(savePath, backupBytes);
            json = backup;
            bytes = backupBytes;
            m_recovered = why;
            ok = true;
        }
    }
    if (!ok) {
        *error = why;
        return false;
    }
    // Written by a newer version (the user went back, the Store rolled an
    // update back): a copy kept as it is before this version saves its own
    // shape over it. Its unknown keys stay in m_json (and so in every save);
    // the format number becomes ours, so the newer version migrates the
    // file from here instead of taking it for its own shape.
    m_newer.clear();
    int format = Layout::kFormat;
    json = Layout::migrate(json, &format);
    if (format > Layout::kFormat) {
        if (own && QFileInfo(path) == QFileInfo(savePath))
            m_newer = StateFile::keepNewer(path, json, Layout::kFormat, QStringLiteral("layout"));
        json.insert(QStringLiteral("format"), Layout::kFormat);
        qCWarning(lcEdit).noquote() << path << "has layout format" << format << "- this version knows"
                                    << Layout::kFormat << (m_newer.isEmpty() ? QString() : QStringLiteral("; kept as ") + m_newer);
    }
    m_json = Layout::withIds(json);
    m_savePath = savePath;
    m_undo.clear();
    m_redo.clear();
    // What the file at savePath holds now, as far as we know: changes to it
    // that are not this are someone else's (watching).
    {
        QByteArray saved;
        if (QFileInfo(path) == QFileInfo(savePath))
            m_known = digest(bytes);
        else
            m_known = readSmall(savePath, &saved) ? digest(saved) : QByteArray();
    }
    watchPaths();
    // A good file of the user's (also one they edited by hand) is the new
    // last good copy; written only when it changed.
    if (own) {
        QFile backup(backupPath(savePath));
        if (!backup.open(QIODevice::ReadOnly) || backup.readAll() != bytes) {
            backup.close();
            writeFile(backupPath(savePath), bytes);
        }
    }
    return true;
}

bool LayoutEditor::find(const QString &id, int *surface, QString *slot, int *index) const
{
    const QJsonArray surfaces = m_json.value(QStringLiteral("surfaces")).toArray();
    for (qsizetype si = 0; si < surfaces.size(); ++si) {
        const QJsonObject slotsJson = surfaces.at(si).toObject().value(QStringLiteral("slots")).toObject();
        for (auto it = slotsJson.begin(); it != slotsJson.end(); ++it) {
            const QJsonArray widgets = it->toArray();
            for (qsizetype wi = 0; wi < widgets.size(); ++wi) {
                if (widgets.at(wi).toObject().value(QStringLiteral("id")).toString() == id) {
                    *surface = int(si);
                    *slot = it.key();
                    *index = int(wi);
                    return true;
                }
            }
        }
    }
    return false;
}

bool LayoutEditor::moveWidget(const QString &id, int surface, const QString &slot, int index)
{
    int fromSurface = -1, fromIndex = -1;
    QString fromSlot;
    const int surfaceCount = int(m_json.value(QStringLiteral("surfaces")).toArray().size());
    if (!find(id, &fromSurface, &fromSlot, &fromIndex) || surface < 0 || surface >= surfaceCount || slot.isEmpty())
        return false;
    QJsonArray from = slotOf(m_json, fromSurface, fromSlot);
    const QJsonValue widget = from.at(fromIndex);
    from.removeAt(fromIndex);
    QJsonObject next = withSlot(m_json, fromSurface, fromSlot, from);
    QJsonArray to = slotOf(next, surface, slot);
    if (index < 0 || index > to.size())
        index = int(to.size());
    if (surface == fromSurface && slot == fromSlot && index == fromIndex)
        return true; // dropped where it was
    to.insert(index, widget);
    commit(withSlot(next, surface, slot, to));
    qCInfo(lcEdit).noquote() << "moved" << id << "to" << surface << slot << index;
    return true;
}

bool LayoutEditor::removeWidget(const QString &id)
{
    int surface = -1, index = -1;
    QString slot;
    if (!find(id, &surface, &slot, &index))
        return false;
    QJsonArray widgets = slotOf(m_json, surface, slot);
    widgets.removeAt(index);
    commit(withSlot(m_json, surface, slot, widgets));
    qCInfo(lcEdit).noquote() << "removed" << id;
    return true;
}

QString LayoutEditor::addWidget(const QString &plugin, int surface, const QString &slot, int index, const QJsonObject &more)
{
    const int surfaceCount = int(m_json.value(QStringLiteral("surfaces")).toArray().size());
    if (plugin.isEmpty() || surface < 0 || surface >= surfaceCount || slot.isEmpty())
        return QString();
    // A new id: the plugin's last name part and the first free number.
    QSet<QString> used;
    for (const QJsonValue &sv : m_json.value(QStringLiteral("surfaces")).toArray()) {
        const QJsonObject slotsJson = sv.toObject().value(QStringLiteral("slots")).toObject();
        for (auto it = slotsJson.begin(); it != slotsJson.end(); ++it)
            for (const QJsonValue &wv : it->toArray())
                used.insert(wv.toObject().value(QStringLiteral("id")).toString());
    }
    const QString base = plugin.section(QLatin1Char('.'), -1);
    QString id;
    for (int n = 1; id.isEmpty() || used.contains(id); ++n)
        id = QStringLiteral("%1-%2").arg(base).arg(n);
    QJsonArray widgets = slotOf(m_json, surface, slot);
    if (index < 0 || index > widgets.size())
        index = int(widgets.size());
    QJsonObject widget{{QStringLiteral("id"), id}, {QStringLiteral("plugin"), plugin}};
    for (auto it = more.begin(); it != more.end(); ++it)
        widget.insert(it.key(), it.value());
    widgets.insert(index, widget);
    commit(withSlot(m_json, surface, slot, widgets));
    qCInfo(lcEdit).noquote() << "added" << id << "to" << surface << slot << index;
    return id;
}

bool LayoutEditor::setValue(const QString &key, const QJsonValue &value, const QString &coalesce)
{
    if (key.isEmpty() || key == QLatin1String("surfaces") || m_forced.contains(key) || m_json.value(key) == value)
        return false;
    QJsonObject next = m_json;
    if (value.isNull() || value.isUndefined())
        next.remove(key);
    else
        next.insert(key, value);
    commit(next, coalesce);
    qCInfo(lcEdit).noquote() << "set" << key;
    return true;
}

bool LayoutEditor::undo()
{
    if (m_undo.isEmpty())
        return false;
    m_redo.append(m_json);
    m_json = m_undo.takeLast();
    m_lastCoalesce.clear(); // the next change is a step of its own
    save();
    emit changed();
    return true;
}

bool LayoutEditor::redo()
{
    if (m_redo.isEmpty())
        return false;
    m_undo.append(m_json);
    m_json = m_redo.takeLast();
    m_lastCoalesce.clear();
    save();
    emit changed();
    return true;
}

void LayoutEditor::commit(const QJsonObject &next, const QString &coalesce)
{
    // The same setting again, soon after: the step already remembered is
    // the one to go back to (a spin box's arrow held, a value typed in).
    const bool burst = !coalesce.isEmpty() && coalesce == m_lastCoalesce && m_lastStep.isValid()
                       && m_lastStep.elapsed() < kCoalesceMs && !m_undo.isEmpty() && m_redo.isEmpty();
    if (!burst) {
        m_undo.append(m_json);
        if (m_undo.size() > kMaxUndo)
            m_undo.removeFirst();
    }
    m_redo.clear();
    m_json = next;
    // Back where the burst started (on, off): nothing to step back to.
    if (burst && m_undo.last() == m_json)
        m_undo.removeLast();
    m_lastCoalesce = coalesce;
    // A burst writes the file at most every kSaveMs, the last value later;
    // any other change at once (and that write carries a held-back one).
    if (burst && m_lastWrite.isValid() && m_lastWrite.elapsed() < kSaveMs) {
        if (!m_saveLater.isActive())
            m_saveLater.start(int(kSaveMs - m_lastWrite.elapsed()));
    } else {
        save();
    }
    emit changed();
    // The pause that ends a burst is the user's, counted from here: a slow
    // write (a virus scanner on the file) or bars built again for the change
    // do not split one held arrow into steps (VM run 11: burstIsOneStep).
    m_lastStep.start();
}

bool LayoutEditor::save()
{
    m_saveLater.stop();
    if (m_savePath.isEmpty())
        return false;
    if (m_outsidePending) {
        // The file was changed outside and is about to be read: not written
        // over. Should it turn out unreadable for long, this goes out then.
        m_heldWrite = true;
        qCInfo(lcEdit).noquote() << "not written yet:" << m_savePath << "was changed outside";
        return false;
    }
    m_lastWrite.start();
    ++m_writes;
    // Written whole or not at all (QSaveFile), then the last good copy,
    // which load() falls back to should the file still get broken.
    const QByteArray bytes = QJsonDocument(m_json).toJson(QJsonDocument::Indented);
    if (!writeFile(m_savePath, bytes)) {
        qCWarning(lcEdit).noquote() << "cannot write" << m_savePath;
        return false;
    }
    m_known = digest(bytes); // ours: the watcher's event for it is no news
    if (m_backups)
        writeFile(backupPath(m_savePath), bytes);
    // The first write may have made the folder or the file: watched from now.
    if (m_watcher && !m_watcher->files().contains(m_savePath))
        watchPaths();
    return true;
}

void LayoutEditor::setWatching(bool on)
{
    if (on == (m_watcher != nullptr))
        return;
    if (!on) {
        delete std::exchange(m_watcher, nullptr);
        m_outsideLater.stop();
        m_outsideGiveUp.stop();
        m_outsidePending = false;
        if (std::exchange(m_heldWrite, false))
            save();
        return;
    }
    m_watcher = new QFileSystemWatcher(this);
    connect(m_watcher, &QFileSystemWatcher::fileChanged, this, [this] { fileEvent(); });
    connect(m_watcher, &QFileSystemWatcher::directoryChanged, this, [this] { fileEvent(); });
    watchPaths();
}

void LayoutEditor::watchPaths()
{
    if (!m_watcher)
        return;
    const QStringList old = m_watcher->files() + m_watcher->directories();
    if (!old.isEmpty())
        m_watcher->removePaths(old);
    if (m_savePath.isEmpty())
        return;
    // The folder too: a file replaced by a rename (editors, QSaveFile) drops
    // out of the watch, and a file not there yet is seen when it comes.
    const QString folder = QFileInfo(m_savePath).absolutePath();
    if (QFileInfo::exists(folder))
        m_watcher->addPath(folder);
    if (QFile::exists(m_savePath))
        m_watcher->addPath(m_savePath);
}

void LayoutEditor::fileEvent()
{
    if (!m_watcher || m_savePath.isEmpty())
        return;
    if (QFile::exists(m_savePath) && !m_watcher->files().contains(m_savePath))
        m_watcher->addPath(m_savePath); // replaced by a rename: watched again
    QByteArray bytes;
    if (!readSmall(m_savePath, &bytes))
        return; // away for a moment (deleted, then written): the next event says
    if (digest(bytes) == m_known) {
        if (m_outsidePending)
            m_outsideLater.start(); // back to ours: checkOutside() ends the wait
        return; // our own write, or nothing new
    }
    if (!m_outsidePending) {
        m_outsidePending = true;
        m_outsideGiveUp.start();
        if (m_saveLater.isActive()) {
            // Seen at once, before the held-back write could go over it.
            m_saveLater.stop();
            m_heldWrite = true;
            qCInfo(lcEdit).noquote() << m_savePath << "changed outside: a change of ours waiting to be written gives way";
        }
    }
    m_outsideLater.start(); // the editor may not be done: read when it is quiet
}

void LayoutEditor::endOutside()
{
    m_outsideLater.stop();
    m_outsideGiveUp.stop();
    m_outsidePending = false;
    if (std::exchange(m_heldWrite, false))
        save();
}

void LayoutEditor::checkOutside()
{
    if (!m_outsidePending)
        return;
    QByteArray bytes;
    if (!readSmall(m_savePath, &bytes))
        return; // still away: the next event, or the give-up timer
    if (digest(bytes) == m_known) {
        endOutside(); // put back as it was
        return;
    }
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(bytes, &parseError);
    if (!doc.isObject() || doc.object().value(QStringLiteral("surfaces")).toArray().isEmpty()) {
        // Half written, or broken by hand: nothing touched - the file and its
        // last good copy stay as they are - until the next change.
        qCInfo(lcEdit).noquote() << m_savePath << "changed outside but is no layout yet ("
                                 << (doc.isObject() ? QStringLiteral("no bars") : parseError.errorString())
                                 << ") - waiting for the next change";
        return;
    }
    if (m_outsideAllowed && !m_outsideAllowed()) {
        qCWarning(lcEdit).noquote() << m_savePath << "changed outside; not applied now (kiosk mode)";
        m_known = digest(bytes); // not asked again for this version
        endOutside();
        return;
    }
    if (std::exchange(m_heldWrite, false))
        qCInfo(lcEdit).noquote() << "a change of ours not written: the file changed outside wins";
    m_outsideLater.stop();
    m_outsideGiveUp.stop();
    m_outsidePending = false;
    m_saveLater.stop();
    m_lastCoalesce.clear();
    m_json = Layout::withIds(doc.object());
    m_undo.clear();
    m_redo.clear();
    m_known = digest(bytes);
    // A good file of the user's, also one edited by hand: the new last good copy.
    if (m_backups)
        writeFile(backupPath(m_savePath), bytes);
    qCInfo(lcEdit).noquote() << "read again:" << m_savePath << "was changed outside";
    emit changed();
    emit reloadedFromFile();
}

QJsonObject LayoutEditor::json() const
{
    if (m_forced.isEmpty())
        return m_json;
    QJsonObject out = m_json;
    for (auto it = m_forced.begin(); it != m_forced.end(); ++it)
        out.insert(it.key(), it.value());
    return out;
}

void LayoutEditor::setForced(const QJsonObject &values)
{
    if (values == m_forced)
        return;
    m_forced = values;
    emit changed();
}

QJsonObject LayoutEditor::merged(QJsonObject base, const QJsonObject &values) const
{
    for (auto it = values.begin(); it != values.end(); ++it) {
        if (m_forced.contains(it.key()))
            continue; // the administrator's
        if (it.value().isNull() || it.value().isUndefined())
            base.remove(it.key());
        else
            base.insert(it.key(), it.value());
    }
    return Layout::withIds(base); // new bars get their widget ids
}

bool LayoutEditor::setValues(const QJsonObject &values, const QString &coalesce)
{
    const QJsonObject next = merged(m_json, values);
    if (next == m_json)
        return false;
    commit(next, coalesce);
    qCInfo(lcEdit).noquote() << "set" << values.keys().join(QStringLiteral(", "));
    return true;
}

