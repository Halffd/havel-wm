#!/usr/bin/env python3
"""Analyse the alt-tab grid frames of the runtime harness.

The switcher overlay dims the desktop, draws a panel with one cell per
window and shows a thumbnail of every window. The checks need the pixel
counts of those layers, but the counts must not depend on how much of
the desktop happens to be visible: the panel grows with the window count
and the window decorations cover part of the desktop.

So the desktop dimming is measured against a frame captured BEFORE the
overlay opened: the pixels that showed the desktop background then must
show the dimmed background while the overlay is up. Everything the
overlay covers (the panel, its cells) is not part of that set, because
it was not background before either.

Usage:
  alttab_probe.py score  BEFORE.png CANDIDATE.png
      -> "panel=<n> dimmed=<n>" (used while polling for the best frame)

  alttab_probe.py stats  BEFORE.png UP.png DOWN.png
      -> "dim=<n> panel=<n> cell=<n> sel=<n> total=<n> gone=<n> red=<n>"
"""

import sys
from PIL import Image

# The wallpaper plugin's solid background, the same background under the
# switcher's 0.7 black dim, the panel, the cell and the selected cell.
BG = (25, 25, 38)
DIM = (7, 7, 11)
PANEL = (33, 33, 43)
CELL = (40, 40, 51)
SEL = (64, 82, 108)
TOL = 6

# Step of the pixel census (every second pixel in both directions).
STEP = 2


def near(px, target, tol=TOL):
    return all(abs(px[i] - target[i]) <= tol for i in range(3))


def load(path):
    return Image.open(path).convert("RGB")


def desktop_points(before):
    """The sampled pixels that showed the desktop background."""
    px = before.load()
    w, h = before.size
    return [
        (x, y)
        for y in range(0, h, STEP)
        for x in range(0, w, STEP)
        if near(px[x, y], BG)
    ]


def count_panel(image):
    px = image.load()
    w, h = image.size
    return sum(
        1 for y in range(0, h, STEP) for x in range(0, w, STEP) if near(px[x, y], PANEL)
    )


def count_dimmed(points, image):
    """The desktop pixels that the overlay dimmed."""
    px = image.load()
    return sum(1 for (x, y) in points if near(px[x, y], DIM))


def count_color(image, target):
    px = image.load()
    w, h = image.size
    return sum(
        1
        for y in range(0, h, STEP)
        for x in range(0, w, STEP)
        if near(px[x, y], target)
    )


def count_red(image):
    """Red pixels in the grid area: the red window's thumbnail."""
    px = image.load()
    w, h = image.size
    return sum(
        1
        for y in range(int(h * 0.30), int(h * 0.70), 2)
        for x in range(int(w * 0.06), int(w * 0.94), 2)
        if px[x, y][0] > 200 and px[x, y][1] < 80 and px[x, y][2] < 80
    )


def score(before_path, candidate_path):
    before = load(before_path)
    candidate = load(candidate_path)
    points = desktop_points(before)
    print(
        "panel=%d dimmed=%d" % (count_panel(candidate), count_dimmed(points, candidate))
    )


def stats(before_path, up_path, down_path):
    before = load(before_path)
    up = load(up_path)
    points = desktop_points(before)
    w, h = up.size
    total = (w // STEP) * (h // STEP)
    dimmed = count_dimmed(points, up)
    panel = count_color(up, PANEL)
    cell = count_color(up, CELL)
    sel = count_color(up, SEL)
    try:
        down = load(down_path)
        gone = (
            1 if (count_color(down, PANEL) < 50 and count_color(down, SEL) < 50) else 0
        )
    except Exception:
        gone = 0
    red = count_red(up)
    print(
        "dim=%d panel=%d cell=%d sel=%d total=%d gone=%d red=%d desktop=%d"
        % (dimmed, panel, cell, sel, total, gone, red, len(points))
    )


def main(argv):
    if len(argv) < 2:
        print(__doc__.strip(), file=sys.stderr)
        return 2
    mode = argv[1]
    try:
        if mode == "score" and len(argv) == 4:
            score(argv[2], argv[3])
        elif mode == "stats" and len(argv) == 5:
            stats(argv[2], argv[3], argv[4])
        else:
            print(__doc__.strip(), file=sys.stderr)
            return 2
    except Exception as exc:
        print("error: %s" % exc, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
