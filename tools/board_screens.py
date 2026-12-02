#!/usr/bin/env python3
"""board_screens.py — the screens of the board as PNG images, without the board: runs the simulator of the M4's screen
application (target/h745/sim, built by the host build as h745_screen) and converts what it saves.

  python3 tools/board_screens.py --sim build-host/tests/h745_screen [--out build-host/screens] [--scale 2]
"""
import argparse
import os
import subprocess
import sys

import numpy as np
from matplotlib import image


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--sim", required=True, help="path to h745_screen")
    ap.add_argument("--out", default="build-host/screens")
    ap.add_argument("--scale", type=int, default=2, help="each pixel as scale x scale (the screen is 480 x 272)")
    args = ap.parse_args()
    os.makedirs(args.out, exist_ok=True)
    r = subprocess.run([os.path.abspath(args.sim), args.out])
    if r.returncode:
        sys.exit("h745_screen failed")
    for name in sorted(os.listdir(args.out)):
        if not name.endswith(".ppm"):
            continue
        path = os.path.join(args.out, name)
        with open(path, "rb") as f:
            assert f.readline().strip() == b"P6"
            w, h = (int(v) for v in f.readline().split())
            f.readline()
            rgb = np.frombuffer(f.read(), dtype=np.uint8).reshape(h, w, 3)
        png = path[:-4] + ".png"
        image.imsave(png, np.repeat(np.repeat(rgb, args.scale, axis=0), args.scale, axis=1))
        os.remove(path)
        print(png)
    return 0


if __name__ == "__main__":
    sys.exit(main())
