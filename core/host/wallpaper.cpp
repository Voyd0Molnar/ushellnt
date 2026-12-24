// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "wallpaper.h"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QImageReader>
#include <QPainter>
#include <QRasterWindow>
#include <QScreen>
#include <QThreadPool>

#ifdef Q_OS_WIN
#  include <windows.h>
#endif

// A plain painted window: no scene graph, the picture kept once in the size
// the screen needs.
class WallpaperWindow : public QRasterWindow
{
public:
    explicit WallpaperWindow(QScreen *on)
    {
        setScreen(on);
        setTitle(QStringLiteral("µShellNT wallpaper"));
        // A tool window: no taskbar button, not in Alt+Tab.
        setFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnBottomHint);
        setProperty("_q_showWithoutActivating", true);
        fit();
        connect(on, &QScreen::geometryChanged, this, [this] { fit(); read(); });
    }

    void set(const QString &file, const QString &position, const QColor &colour, const QDateTime &changed)
    {
        const bool again = file != m_file || position != m_position || changed != m_changed;
        m_file = file;
        m_position = position;
        m_changed = changed;
        m_colour = colour.isValid() ? colour : QColor(Qt::black);
        update();
        if (again)
            read();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        const QRect whole(QPoint(0, 0), size());
        p.fillRect(whole, m_colour);
        if (m_picture.isNull())
            return;
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        if (m_position != QLatin1String("tile")) {
            p.drawImage(m_at, m_picture);
            return;
        }
        for (qreal y = 0; y < height(); y += m_at.height())
            for (qreal x = 0; x < width(); x += m_at.width())
                p.drawImage(QRectF(QPointF(x, y), m_at.size()), m_picture);
    }
#ifdef Q_OS_WIN
    // Alt+F4 with the desktop in front closes nothing. (Not by refusing
    // closeEvent(): the shell could not quit then.)
    bool nativeEvent(const QByteArray &type, void *message, qintptr *result) override
    {
        const MSG *m = static_cast<const MSG *>(message);
        if (m->message == WM_SYSCOMMAND && (m->wParam & 0xFFF0) == SC_CLOSE) {
            *result = 0;
            return true;
        }
        return QRasterWindow::nativeEvent(type, message, result);
    }
#endif

private:
    void fit()
    {
        if (screen())
            setGeometry(screen()->geometry());
    }

    // Not on the interface's thread: a large photo takes a while.
    void read()
    {
        const int turn = ++m_turn;
        if (m_file.isEmpty() || !screen()) {
            m_picture = {};
            update();
            return;
        }
        const QSizeF on = screen()->geometry().size();
        const QRectF all = QRectF(screen()->virtualGeometry()).translated(-screen()->geometry().topLeft());
        const qreal ratio = screen()->devicePixelRatio();
        const QPointer<WallpaperWindow> self(this);
        QThreadPool::globalInstance()->start([self, turn, on, all, ratio, file = m_file, position = m_position] {
            QImageReader reader(file);
            reader.setAutoTransform(true);
            QSize own = reader.size();
            const bool turned = reader.transformation() & QImageIOHandler::TransformationRotate90;
            if (turned)
                own.transpose();
            // Its own pixels ("center", "tile") are the screen's, not scaled.
            const QRectF at = Wallpaper::placeFor(position, QSizeF(own) / ratio, on, all);
            const QSize needed = (at.size() * ratio).toSize();
            if (own.isValid() && !needed.isEmpty() && needed.width() < own.width())
                reader.setScaledSize(turned ? needed.transposed() : needed);
            const QImage image = reader.read().convertToFormat(QImage::Format_RGB32);
            // From a thread that may outlive the application.
            if (QCoreApplication *app = QCoreApplication::instance())
                QMetaObject::invokeMethod(app, [self, turn, at, image] {
                    if (!self || self->m_turn != turn)
                        return;
                    self->m_picture = image;
                    self->m_at = at;
                    self->update();
                }, Qt::QueuedConnection);
        });
    }

    QString m_file, m_position;
    QDateTime m_changed;
    QColor m_colour = Qt::black;
    QImage m_picture;
    QRectF m_at;
    int m_turn = 0;
};

Wallpaper::Wallpaper(QObject *parent) : QObject(parent)
{
    connect(qApp, &QGuiApplication::screenAdded, this, &Wallpaper::sync);
    connect(qApp, &QGuiApplication::screenRemoved, this, [this](QScreen *gone) { delete m_windows.take(gone); });
}

Wallpaper::~Wallpaper()
{
    hide();
}

void Wallpaper::show(const Theme::SystemPrefs &prefs)
{
    m_shown = true;
    m_prefs = prefs;
    sync();
}

void Wallpaper::hide()
{
    m_shown = false;
    qDeleteAll(m_windows);
    m_windows.clear();
}

void Wallpaper::sync()
{
    if (!m_shown)
        return;
    for (QScreen *screen : QGuiApplication::screens()) {
        WallpaperWindow *&window = m_windows[screen];
        const bool fresh = !window;
        if (fresh)
            window = new WallpaperWindow(screen);
        window->set(m_prefs.screenWallpapers.value(screen->name(), m_prefs.wallpaper).toString(), m_prefs.wallpaperPosition,
                    m_prefs.desktopColour, m_prefs.wallpaperTime);
        if (fresh) {
            window->show();
            window->lower();
        }
    }
}

QList<QWindow *> Wallpaper::windows() const
{
    QList<QWindow *> out;
    for (WallpaperWindow *w : m_windows)
        out.append(w);
    return out;
}

QRectF Wallpaper::placeFor(const QString &position, const QSizeF &picture, const QSizeF &screen, const QRectF &all)
{
    if (picture.isEmpty() || screen.isEmpty())
        return {};
    if (position == QLatin1String("stretch"))
        return QRectF(QPointF(0, 0), screen);
    if (position == QLatin1String("tile"))
        return QRectF(QPointF(0, 0), picture);
    if (position == QLatin1String("center"))
        return QRectF(QPointF((screen.width() - picture.width()) / 2, (screen.height() - picture.height()) / 2), picture);
    // "fill" covers the screen, cut at the long side; "span" all of them
    // together; "fit" shows all of it, the desktop's colour beside it.
    const QRectF on = position == QLatin1String("span") && !all.isEmpty() ? all : QRectF(QPointF(0, 0), screen);
    const QSizeF size = picture.scaled(on.size(), position == QLatin1String("fit") ? Qt::KeepAspectRatio
                                                                                   : Qt::KeepAspectRatioByExpanding);
    return QRectF(on.center() - QPointF(size.width() / 2, size.height() / 2), size);
}
