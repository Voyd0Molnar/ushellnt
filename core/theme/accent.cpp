// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "accent.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace Accent {

QColor fromImage(const QImage &image)
{
    return paletteOf(image).accent;
}

Palette paletteOf(const QImage &image)
{
    Palette palette;
    if (image.isNull())
        return palette;
    // 64 px is plenty for a colour and keeps this fast for a 4K wallpaper.
    const QImage small = image.scaled(64, 64, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                             .convertToFormat(QImage::Format_RGB32);
    constexpr int kBins = 36; // 10 degrees each
    struct Bin { double weight = 0, r = 0, g = 0, b = 0; };
    // vivid: weighted by how vivid a pixel is (the accent); area: by how
    // much of the picture it covers, softer colours counting too (the
    // dominant colour).
    std::array<Bin, kBins> vivid{};
    std::array<Bin, kBins> area{};
    auto add = [](Bin &bin, const QColor &c, double w) {
        bin.weight += w;
        bin.r += c.redF() * w;
        bin.g += c.greenF() * w;
        bin.b += c.blueF() * w;
    };
    double total = 0;
    for (int y = 0; y < small.height(); ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(small.constScanLine(y));
        for (int x = 0; x < small.width(); ++x) {
            const QColor c = QColor::fromRgb(line[x]);
            const double s = c.hsvSaturationF();
            const double v = c.valueF();
            total += 1;
            const int hue = c.hsvHue();
            if (hue < 0)
                continue; // grey
            const int i = hue * kBins / 360;
            if (s >= 0.12 && v >= 0.08 && v <= 0.98)
                add(area[i], c, 1);
            if (s >= 0.25 && v >= 0.2 && v <= 0.98)
                add(vivid[i], c, s * v); // grey, black, white: not an accent
        }
    }
    // The strongest hue, with its neighbours (a hue on a bin edge).
    auto strongest = [](const std::array<Bin, kBins> &bins, double *weight) {
        int best = -1;
        *weight = 0;
        for (int i = 0; i < kBins; ++i) {
            const double w = bins[i].weight + 0.5 * (bins[(i + kBins - 1) % kBins].weight + bins[(i + 1) % kBins].weight);
            if (w > *weight) {
                *weight = w;
                best = i;
            }
        }
        return best;
    };
    auto mean = [](const Bin &bin) {
        return QColor::fromRgbF(float(bin.r / bin.weight), float(bin.g / bin.weight), float(bin.b / bin.weight));
    };
    double weight = 0;
    int best = strongest(vivid, &weight);
    // Too little colour (under ~3 % of a fully vivid picture): no accent.
    if (best >= 0 && weight >= 0.03 * total && vivid[best].weight > 0) {
        // Vivid and mid-bright, so it reads as an accent on light and dark.
        float h, s, v, a;
        mean(vivid[best]).getHsvF(&h, &s, &v, &a);
        s = std::clamp(s, 0.5f, 0.9f);
        v = std::clamp(v, 0.6f, 0.85f);
        palette.accent = QColor::fromHsvF(h, s, v);
    }
    best = strongest(area, &weight);
    // The dominant colour: a tenth of the picture at least.
    if (best >= 0 && weight >= 0.1 * total && area[best].weight > 0)
        palette.dominant = mean(area[best]);
    return palette;
}

} // namespace Accent
