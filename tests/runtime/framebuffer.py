"""Framebuffer helpers for the runtime probes.

The probes read the compositor's output with grim and look for the solid
colour block of the probe window (magenta). The compositor's performance
metrics overlay draws a red graph in the top-left corner, so a red probe
window would be lost in it.
"""

import os
import shutil
import subprocess
import tempfile


def capture(display):
    """Capture the output with grim. Returns a PIL image, or None."""
    if not shutil.which("grim"):
        return None
    try:
        from PIL import Image
    except ImportError:
        return None

    handle, path = tempfile.mkstemp(suffix=".png", prefix="havel-capture-")
    os.close(handle)
    try:
        env = dict(os.environ, WAYLAND_DISPLAY=display)
        proc = subprocess.run(
            ["grim", path],
            env=env,
            timeout=120,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
        )
        if proc.returncode != 0:
            return None
        return Image.open(path).convert("RGB")
    finally:
        try:
            os.unlink(path)
        except OSError:
            pass


def dominant_run(histogram, peak):
    """The longest contiguous index range with a substantial pixel count.

    The framebuffer holds more than the probe window: the panel draws
    icons and the metrics overlay draws a graph, and a few of those pixels
    fall into the probe's colour range. The window itself is a solid
    block, so its columns and rows carry far more pixels than the noise -
    the block is what the probe follows.
    """
    if not histogram:
        return None
    threshold = max(3, peak // 10)
    best = None
    current = None
    for index, count in sorted(histogram.items()):
        if count >= threshold:
            if current is None:
                current = [index, index]
            else:
                current[1] = index
        else:
            if current is not None and (
                best is None or current[1] - current[0] > best[1] - best[0]
            ):
                best = current
            current = None
    if current is not None and (
        best is None or current[1] - current[0] > best[1] - best[0]
    ):
        best = current
    return tuple(best) if best else None


def magenta_bbox(image):
    """(count, bbox) of the magenta probe block in the capture.

    Magenta, full brightness or dimmed by an overlay: red and blue clearly
    above green.
    """
    if image is None:
        return (0, None)
    pixels = image.load()
    width, height = image.size
    columns = {}
    rows = {}
    count = 0
    for y in range(height):
        for x in range(width):
            r, g, b = pixels[x, y]
            if r > 40 and b > 40 and g < 70 and g * 2 < r and g * 2 < b:
                count += 1
                columns[x] = columns.get(x, 0) + 1
                rows[y] = rows.get(y, 0) + 1
    if count == 0:
        return (0, None)
    x_range = dominant_run(columns, max(columns.values()))
    y_range = dominant_run(rows, max(rows.values()))
    if not x_range or not y_range:
        return (count, None)
    return (count, (x_range[0], y_range[0], x_range[1], y_range[1]))
