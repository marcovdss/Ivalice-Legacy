"""Makes x64/scripts/config/IvaliceLegacy/title/title.ilta, the picture of the title screen, from a PNG."""
import argparse
import struct
import sys
import zlib
from pathlib import Path

import numpy as np
from PIL import Image

EDGE = (16, 4096)


def convert(source, x, y, width, black):
    """x, y and width are on the 1920x1080 canvas; on a wider window the picture keeps to the right edge."""
    image = Image.open(source).convert('RGBA')
    if not all(EDGE[0] <= side <= EDGE[1] for side in image.size):
        raise ValueError(f'{image.size[0]}x{image.size[1]}: each side must be {EDGE[0]} to {EDGE[1]} pixels')
    rgba = np.asarray(image).astype(np.float32)
    colour = np.clip((rgba[..., :3] - black) * 255.0 / (255.0 - black), 0, 255)
    alpha = rgba[..., 3:]
    pixels = np.concatenate([colour * alpha / 255.0, alpha], axis=2).round().astype(np.uint8).tobytes()
    head = struct.pack('<4sIIIfffI', b'ILTA', 1, *image.size, x, y, width, zlib.crc32(pixels))
    return head + pixels


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('png', type=Path)
    p.add_argument('out', type=Path)
    p.add_argument('--x', type=float, required=True, help='left edge on the 1920x1080 canvas')
    p.add_argument('--y', type=float, required=True, help='top edge')
    p.add_argument('--width', type=float, required=True, help='drawn width')
    p.add_argument('--black', type=float, default=0.0, help='values up to this become pure black')
    a = p.parse_args()
    data = convert(a.png, a.x, a.y, a.width, a.black)
    a.out.parent.mkdir(parents=True, exist_ok=True)
    a.out.write_bytes(data)
    print(f'{a.out}: {len(data)} bytes')
    return 0


if __name__ == '__main__':
    sys.exit(main())
