// SPDX-License-Identifier: MPL-2.0
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include <QColor>
#include <QImage>

// The accent colour of a picture (the wallpaper): its most present vivid
// hue - grey, near-black and near-white pixels do not count - made bright
// and saturated enough to stand out as an accent. An invalid colour when
// the picture has no colour to speak of (keep the theme's accent then).
//
// paletteOf() gives that accent and, next to it, the picture's dominant
// colour: the hue most of the picture is, at its own saturation (a muted
// picture gives a muted colour) - what a theme's glass may take a little
// of. Invalid when less than a tenth of the picture has any colour.
namespace Accent {
struct Palette
{
    QColor accent;
    QColor dominant;
};
QColor fromImage(const QImage &image);
Palette paletteOf(const QImage &image);
}
