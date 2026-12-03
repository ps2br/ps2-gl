#!/usr/bin/env python3
"""Checks that a screenshot contains enough pixels of the given colors.

usage: check-screenshot.py <png> <name>=<r>,<g>,<b>:<min pixels>[:<max pixels>] ...

Colors are matched with a small tolerance, so blended/filtered pixels
from the emulator still count.
"""
import sys

from PIL import Image

TOLERANCE = 24


def main():
    image = Image.open(sys.argv[1]).convert("RGB")
    pixels = list(image.get_flattened_data() if hasattr(image, "get_flattened_data") else image.getdata())
    ok = True

    for spec in sys.argv[2:]:
        name, rest = spec.split("=")
        rgb, minimum, *maximum = rest.split(":")
        r, g, b = (int(c) for c in rgb.split(","))
        count = sum(
            1
            for (pr, pg, pb) in pixels
            if abs(pr - r) <= TOLERANCE
            and abs(pg - g) <= TOLERANCE
            and abs(pb - b) <= TOLERANCE
        )
        limit = f"min {minimum}"
        good = count >= int(minimum)
        if maximum:
            limit += f", max {maximum[0]}"
            good &= count <= int(maximum[0])
        status = "ok" if good else "FAIL"
        ok &= good
        print(f"{status:4} {name}: {count} pixels ({limit})")

    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
