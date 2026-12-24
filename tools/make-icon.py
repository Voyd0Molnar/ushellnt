#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.
"""Make assets/brand/ushellnt.ico, the programs' own icon, from the logo.

Windows shows it in the title bars, Alt+Tab, Task Manager and Explorer (the
Store package's pictures come from tools/msix-assets). Every size is drawn
from the SVG at that size; the big ones are stored as PNG. Run it again when
the logo changes. Needs rsvg-convert and Pillow.

Usage: python3 tools/make-icon.py [logo.svg [out.ico]]
"""

import io
import pathlib
import struct
import subprocess
import sys

from PIL import Image

SIZES = (16, 20, 24, 32, 40, 48, 64, 128, 256)


def dib(image: Image.Image) -> bytes:
    """32-bit bitmap as an icon holds it: twice the height, bottom row first, then an empty mask."""
    w, h = image.size
    r, g, b, a = image.split()
    rows = Image.merge("RGBA", (b, g, r, a)).transpose(Image.Transpose.FLIP_TOP_BOTTOM).tobytes()
    mask = bytes(((w + 31) // 32) * 4 * h)
    return struct.pack("<IiiHHIIiiII", 40, w, 2 * h, 1, 32, 0, len(rows) + len(mask), 0, 0, 0, 0) + rows + mask


def main() -> int:
    root = pathlib.Path(__file__).resolve().parent.parent
    logo = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else root / "assets/brand/ushellnt-logo.svg"
    out = pathlib.Path(sys.argv[2]) if len(sys.argv) > 2 else root / "assets/brand/ushellnt.ico"
    pictures = []
    for size in SIZES:
        png = subprocess.run(["rsvg-convert", "-w", str(size), "-h", str(size), str(logo)],
                             check=True, capture_output=True).stdout
        pictures.append(png if size > 64 else dib(Image.open(io.BytesIO(png)).convert("RGBA")))
    head = struct.pack("<HHH", 0, 1, len(SIZES))
    offset = len(head) + 16 * len(SIZES)
    for size, data in zip(SIZES, pictures):
        head += struct.pack("<BBBBHHII", size % 256, size % 256, 0, 0, 1, 32, len(data), offset)
        offset += len(data)
    out.write_bytes(head + b"".join(pictures))
    print(f"{out}: {offset} bytes, {len(SIZES)} sizes")
    return 0


if __name__ == "__main__":
    sys.exit(main())
