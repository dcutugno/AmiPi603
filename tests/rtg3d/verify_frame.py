# SPDX-License-Identifier: MPL-2.0
"""Check two RGBA8 acceptance-scene frame dumps."""

import argparse
import sys
from pathlib import Path


WIDTH, HEIGHT = 640, 480
BLACK = bytes((0, 0, 0, 255))
FRAME_A = (bytes((255, 0, 0, 255)), bytes((0, 255, 0, 255)))
FRAME_B = (bytes((0, 0, 255, 255)), bytes((255, 255, 0, 255)))


def verify(path, stride, texture):
    expected_size = HEIGHT * stride
    with path.open("rb") as stream:
        if stream.seek(0, 2) != expected_size:
            raise ValueError(f"{path}: expected {expected_size} bytes")
        stream.seek(0)
        for y in range(HEIGHT):
            row = stream.read(stride)
            for x in range(WIDTH):
                # Pixel centres and hypotenuse equation 3x + 4y = 1920.
                px, py = x + 0.5, y + 0.5
                edge = 1920 - 3 * px - 4 * py
                if abs(px - 64) < 1 or abs(py - 48) < 1 or abs(edge) < 5:
                    continue
                color = BLACK
                if px > 64 and py > 48 and edge > 0:
                    if abs(px - 320) < 1:
                        continue
                    color = texture[int(px > 320)]
                pixel = row[4 * x : 4 * x + 4]
                if pixel != color:
                    raise ValueError(
                        f"{path}: pixel ({x}, {y}) has RGBA {pixel.hex()}, "
                        f"expected {color.hex()}"
                    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("frame_a", type=Path)
    parser.add_argument("frame_b", type=Path)
    parser.add_argument("--stride", type=int, default=WIDTH * 4)
    args = parser.parse_args()
    if args.stride < WIDTH * 4:
        parser.error("a row must hold 640 RGBA8 pixels")
    try:
        verify(args.frame_a, args.stride, FRAME_A)
        verify(args.frame_b, args.stride, FRAME_B)
    except (OSError, ValueError, OverflowError) as error:
        print(error, file=sys.stderr)
        return 1
    print("Both frames match the acceptance scene.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
