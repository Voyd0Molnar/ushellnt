// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QBasicTimer>
#include <QPointer>
#include <QQuickItem>
#include <QRect>
#include <QRectF>
#include <QSize>
#include <QtQml/qqmlregistration.h>

class QQuickWindow;

// QML type WindowPreview of the UShellNT module: the live picture of another
// program's window (windows/1's windowId), for the apps' preview cards.
//
//   WindowPreview { windowId: row.windowId; anchors.fill: parent }
//
// Windows draws it (DwmRegisterThumbnail): the shell never has the pixels,
// so neither it nor a plugin can read or keep them. What follows from that:
//   - the picture lies over everything else in our window: nothing can be
//     drawn on it, and it has straight corners;
//   - it is fitted into the item with its proportions kept, centred, never
//     larger than the window itself;
//   - it follows the item's place, scale, opacity and the clip of what the
//     item is in, on each frame of the item's own window.
// `showing` is false where there is no picture (the window went, no desktop
// composition, another platform): what is under the item shows then.
//
// The shell's own (docs/plugin-api.md, "internal"): a third-party plugin's
// stays empty.
class WindowPreview : public QQuickItem
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(qulonglong windowId READ windowId WRITE setWindowId NOTIFY windowIdChanged)
    Q_PROPERTY(bool showing READ showing NOTIFY showingChanged)

public:
    // What draws the picture: Windows' desktop composition, or a test's.
    class Painter
    {
    public:
        virtual ~Painter() = default;
        // 0: no picture of that window in this one.
        virtual quintptr attach(QQuickWindow *into, quint64 windowId) = 0;
        virtual void detach(quintptr picture) = 0;
        virtual QSize sourceSize(quintptr picture) = 0;
        // `source` in the window's pixels, `target` in those of `into`.
        virtual bool update(quintptr picture, const QRect &source, const QRect &target, qreal opacity, bool visible) = 0;
    };
    // Null: the platform's own. The caller keeps it while previews are there.
    static void setPainter(Painter *painter);

    explicit WindowPreview(QQuickItem *parent = nullptr);
    ~WindowPreview() override;

    quint64 windowId() const { return m_windowId; }
    void setWindowId(quint64 id);
    bool showing() const { return m_showing; }

    // `source` fitted into `box`: proportions kept, centred, not enlarged.
    static QRectF fitted(const QSizeF &source, const QRectF &box);

signals:
    void windowIdChanged();
    void showingChanged();

protected:
    void itemChange(ItemChange change, const ItemChangeData &data) override;
    void geometryChange(const QRectF &now, const QRectF &before) override;
    void updatePolish() override;
    void timerEvent(QTimerEvent *event) override;

private:
    void follow(QQuickWindow *window);
    void sync();
    void drop();
    void setShowing(bool showing);
    bool mine() const;

    quint64 m_windowId = 0;
    quintptr m_picture = 0;
    bool m_refused = false; // not asked again until the window or the id changes
    bool m_showing = false;
    mutable int m_mine = -1;
    QPointer<QQuickWindow> m_window;
    QRect m_source, m_target;
    qreal m_opacity = -1;
    bool m_visible = false;
    QBasicTimer m_watch; // the other window's size, while its picture is there
};
