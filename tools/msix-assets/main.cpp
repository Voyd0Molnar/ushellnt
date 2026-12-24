// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

// ushellnt-msix-assets: the pictures an MSIX package names in its manifest,
// made from one square picture (SVG or PNG), so a new icon is one file and
// one run (tools/msix-windows.cmd). Not shipped.
//
//   ushellnt-msix-assets <square.svg|png> <output folder>
//
// Writes, for MakePri to resolve (AppxManifest.xml names the plain file):
//  - Square44x44Logo: the taskbar, Start's list, Alt+Tab, Settings. At
//    every scale and at every target size, also "altform-unplated" (the
//    taskbar and the Start list draw these, with no plate behind) and
//    "altform-lightunplated" (the same, for a light taskbar);
//  - Square71x71, Square150x150, Wide310x150, Square310x310: Start's tiles
//    (Windows 10), the picture in the middle of a transparent tile;
//  - StoreLogo: the package's own logo (App Installer, Settings' Apps).
// Each size is drawn from the source at that size (an SVG stays sharp), not
// scaled from a big one.

#include <QDir>
#include <QGuiApplication>
#include <QImage>
#include <QImageReader>
#include <QPainter>

#include <cstdio>

namespace {

struct Out {
    QString name;
    QSize size;
    qreal fraction; // the picture's side as part of the shorter side
};

QImage draw(const QString &source, QSize canvas, qreal fraction, QString *error)
{
    const int side = qMax(1, qRound(qMin(canvas.width(), canvas.height()) * fraction));
    QImageReader reader(source);
    reader.setScaledSize(QSize(side, side));
    const QImage picture = reader.read();
    if (picture.isNull()) {
        *error = source + QStringLiteral(": ") + reader.errorString();
        return {};
    }
    QImage image(canvas, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter p(&image);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.drawImage(QPoint((canvas.width() - side) / 2, (canvas.height() - side) / 2), picture);
    return image;
}

QList<Out> outputs()
{
    QList<Out> list;
    const int scales[] = {100, 125, 150, 200, 400};
    auto scaled = [&](const QString &base, QSize size, qreal fraction) {
        for (int scale : scales)
            list.append({base + QStringLiteral(".scale-%1.png").arg(scale),
                         QSize(qRound(size.width() * scale / 100.0), qRound(size.height() * scale / 100.0)), fraction});
    };
    // Plated (Windows 10's Start list): a little room around the picture.
    scaled(QStringLiteral("Square44x44Logo"), QSize(44, 44), 0.75);
    // Unplated, edge to edge: Windows 11's taskbar and Start draw these.
    for (int t : {16, 20, 24, 30, 32, 36, 40, 48, 60, 64, 72, 80, 96, 256}) {
        const QString base = QStringLiteral("Square44x44Logo.targetsize-%1").arg(t);
        list.append({base + QStringLiteral(".png"), QSize(t, t), 1.0});
        list.append({base + QStringLiteral("_altform-unplated.png"), QSize(t, t), 1.0});
        list.append({base + QStringLiteral("_altform-lightunplated.png"), QSize(t, t), 1.0});
    }
    scaled(QStringLiteral("Square71x71Logo"), QSize(71, 71), 0.6);
    scaled(QStringLiteral("Square150x150Logo"), QSize(150, 150), 0.5);
    scaled(QStringLiteral("Wide310x150Logo"), QSize(310, 150), 0.5);
    scaled(QStringLiteral("Square310x310Logo"), QSize(310, 310), 0.5);
    scaled(QStringLiteral("StoreLogo"), QSize(50, 50), 1.0);
    return list;
}

} // namespace

int main(int argc, char *argv[])
{
    // Fonts and image plugins without a screen.
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);
    const QStringList args = app.arguments();
    if (args.size() != 3) {
        std::fputs("usage: ushellnt-msix-assets <square.svg|png> <output folder>\n", stderr);
        return 2;
    }
    const QString source = args.at(1);
    QImageReader probe(source);
    const QSize natural = probe.size();
    if (!probe.canRead()) {
        std::fprintf(stderr, "%s: %s\n", qPrintable(source), qPrintable(probe.errorString()));
        return 1;
    }
    if (natural.isValid() && natural.width() != natural.height())
        std::fprintf(stderr, "warning: %s is %dx%d, not square; it is drawn square\n",
                     qPrintable(source), natural.width(), natural.height());
    const QDir out(args.at(2));
    if (!QDir().mkpath(out.absolutePath())) {
        std::fprintf(stderr, "cannot make %s\n", qPrintable(out.absolutePath()));
        return 1;
    }
    int written = 0;
    for (const Out &o : outputs()) {
        QString error;
        const QImage image = draw(source, o.size, o.fraction, &error);
        if (image.isNull()) {
            std::fprintf(stderr, "%s\n", qPrintable(error));
            return 1;
        }
        if (!image.save(out.absoluteFilePath(o.name), "PNG")) {
            std::fprintf(stderr, "cannot write %s\n", qPrintable(out.absoluteFilePath(o.name)));
            return 1;
        }
        ++written;
    }
    std::printf("%d pictures in %s\n", written, qPrintable(QDir::toNativeSeparators(out.absolutePath())));
    return 0;
}
