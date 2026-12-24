// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QElapsedTimer>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QString>
#include <QTimer>

#include <functional>

class QFileSystemWatcher;

// Edit mode's side of the layout (ARCHITECTURE.md, "Layout"): keeps the
// layout as JSON - unknown keys survive - changes it, writes it back and
// remembers every step for undo / redo. Widgets are named by their "id";
// surfaces by their place in "surfaces". The host rebuilds the bars on
// changed().
class LayoutEditor : public QObject
{
    Q_OBJECT

public:
    explicit LayoutEditor(QObject *parent = nullptr);
    ~LayoutEditor() override;

    // The one editor of the running shell (null before the host starts).
    static LayoutEditor *instance();

    // Reads `path`; edits are written to `savePath` (the user's layout when
    // the shell started from the built-in one).
    //
    // With backups on (the user's own layout; not a file given with
    // --layout, not the tests' checked-in ones): every save and every good
    // load also writes `savePath`.bak, the last good copy. When the file
    // read is that one (path == savePath) and cannot be read as a layout
    // (cut short, emptied, broken by hand or by a sync tool), the last good
    // copy is used instead: the broken file is kept as `savePath`.broken,
    // the good one written back, and recovered() says so (once: the next
    // start finds a good file).
    bool load(const QString &path, const QString &savePath, QString *error);
    void setBackups(bool on) { m_backups = on; }
    // What load() fell back from, for the user ("" when nothing happened).
    QString recovered() const { return m_recovered; }
    // Whether load() failed because the file was read but is no layout (not
    // because it could not be opened): only such a file is moved aside.
    bool fileBroken() const { return m_fileBroken; }
    // The copy load() kept of a file written by a newer version (a higher
    // "format", Layout::kFormat), "" when the file was not newer.
    QString newerKept() const { return m_newer; }
    // The last good copy of `savePath` (LayoutEditor writes it on save).
    static QString backupPath(const QString &savePath) { return savePath + QStringLiteral(".bak"); }
    // A file that could not be read as a layout is kept under this name.
    static QString brokenPath(const QString &savePath) { return savePath + QStringLiteral(".broken"); }
    // Keeps the unreadable `path` aside (brokenPath) before anything is
    // written over it: the user may want what they typed.
    static void keepBroken(const QString &path);
    // The layout as it is in effect: the user's, with the administrator's
    // forced values over it (Policy).
    QJsonObject json() const;
    QString savePath() const { return m_savePath; }

    // Values that win over the user's layout and that edits leave alone
    // (the administrator's policy); never written to the user's file.
    void setForced(const QJsonObject &values);
    QJsonObject forced() const { return m_forced; }

    // Each returns false (and changes nothing) when the target is unknown.
    bool moveWidget(const QString &id, int surface, const QString &slot, int index);
    bool removeWidget(const QString &id);
    // Adds a new instance of `plugin`; returns its id, or empty.
    QString addWidget(const QString &plugin, int surface, const QString &slot, int index, const QJsonObject &more = {});
    // A top-level value of the layout ("fonts", "accent" …); null removes it.
    // `coalesce` (see setValues) names a setting that changes in a burst.
    bool setValue(const QString &key, const QJsonValue &value, const QString &coalesce = QString());
    bool undo();
    bool redo();
    bool canUndo() const { return !m_undo.isEmpty(); }
    bool canRedo() const { return !m_redo.isEmpty(); }

    // Several top-level keys at once ("surfaces" too) as ONE undo step; a
    // null value removes the key. False when nothing would change.
    //
    // `coalesce`: a name for the one setting this changes ("glassTint",
    // "widget:clock/format"). Changes of the same setting within
    // kCoalesceMs of each other are one undo step (a spin box's arrow held
    // down, a field typed into), and the file is written at most every
    // kSaveMs while they come - the last value always (flush()).
    bool setValues(const QJsonObject &values, const QString &coalesce = QString());


    // A write held back for a burst of changes, now.
    void flush();

    // Changes made outside the shell (a text editor, a sync tool): with
    // watching on, savePath() and its folder are watched (editors and
    // QSaveFile write a new file and rename it over the old one). A change
    // that is not one of ours - what was last written or read is
    // remembered - is read kOutsideMs after the last event: a layout (a
    // JSON object with bars) replaces the one in effect as if read anew
    // (undo and redo cleared; changed(), then reloadedFromFile()). A file
    // that is no layout yet (half written) is left alone - the file and its
    // last good copy - and the next change is waited for. A write of ours
    // still held back gives way: the change from outside wins. Should the
    // file stay unreadable for kOutsideGiveUpMs, a change of ours waiting
    // meanwhile is written after all, the unreadable file kept aside first
    // (brokenPath). The lock (layoutLocked) is no reason to wait: it keeps
    // the bars' own editing away, not the user's editor.
    void setWatching(bool on);
    bool watching() const { return m_watcher != nullptr; }
    // Asked before a change from outside is applied (the host: not in kiosk
    // mode, whose settings live in the layout too).
    void setOutsideAllowed(std::function<bool()> allowed) { m_outsideAllowed = std::move(allowed); }

    static constexpr int kOutsideMs = 400;
    static constexpr int kOutsideGiveUpMs = 30000;
    // How many times the layout file was written (for the tests).
    int writes() const { return m_writes; }

    static constexpr int kCoalesceMs = 500;
    static constexpr int kSaveMs = 300;

signals:
    void changed();
    // The file was changed outside the shell and is now the layout in effect
    // (after changed()).
    void reloadedFromFile();

private:
    // Where widget `id` is: surface, slot and index; false if nowhere.
    bool find(const QString &id, int *surface, QString *slot, int *index) const;
    void commit(const QJsonObject &next, const QString &coalesce = QString());
    bool save();
    // `values` over `base`: null removes a key; the administrator's stay.
    QJsonObject merged(QJsonObject base, const QJsonObject &values) const;
    // The watched paths again (savePath() changed, or its folder appeared).
    void watchPaths();
    // Something happened to the file or its folder: one of ours or not.
    void fileEvent();
    // kOutsideMs after the last event: read again, or wait.
    void checkOutside();
    // No change from outside waiting any more; a write of ours held for it
    // goes out.
    void endOutside();

    QJsonObject m_json;
    QJsonObject m_forced;
    QString m_savePath;
    QString m_recovered;
    QString m_newer;
    bool m_backups = false;
    bool m_fileBroken = false;
    QList<QJsonObject> m_undo;
    QList<QJsonObject> m_redo;
    // The last step's coalesce name and when it was made.
    QString m_lastCoalesce;
    QElapsedTimer m_lastStep;
    // When the file was last written; a write held back for a burst.
    QElapsedTimer m_lastWrite;
    QTimer m_saveLater;
    int m_writes = 0;
    // Watching the file for changes made outside the shell.
    QFileSystemWatcher *m_watcher = nullptr;
    QTimer m_outsideLater;
    QTimer m_outsideGiveUp;
    // A digest of the file as last written or read by us.
    QByteArray m_known;
    // A change from outside seen and not yet read (or given up on); a write
    // of ours held back meanwhile.
    bool m_outsidePending = false;
    bool m_heldWrite = false;
    std::function<bool()> m_outsideAllowed;
};
