#!/usr/bin/env python3
"""Verify the server-side window decorations.

The decorations of a window (title bar, border, shadow) are drawn into the
window's own scene node: they stack with the window and never cover the
client's content. The probe checks that:

  1. the title bar is drawn above the window, at its real position
  2. the client's content is not covered by the decorations
  3. a script can restyle the decorations while the compositor runs
     (the same plugin_config("server_decoration", key, value) path the
     Havel scripts use)

The magenta probe window (app id "wlred") marks the window: its pixels are
unmistakable in a framebuffer capture.

Usage:
    decoration_probe.py --log <compositor-log> [--socket <path>]
                        [--display <wayland-display>]
"""

import argparse
import json
import os
import socket
import sys
import time

from framebuffer import capture, magenta_bbox

# The title bar the plugin draws by default (DecorationTheme::titleBarHeight).
TITLE_BAR_HEIGHT = 32

# The window buttons at the right end of the title bar: close, maximize,
# minimize. Each BUTTON_SIZE wide, BUTTON_GAP apart, BUTTON_TOP below the
# top edge of the title bar.
BUTTON_SIZE = 20
BUTTON_GAP = 8
BUTTON_TOP = 6

# The colour the probe styles the decorations with. The theme is a
# persisted setting, so the probe sets a known colour instead of relying
# on the value a previous run left behind.
TEST_BLUE = (0, 0, 255)
STYLE_RED = (255, 0, 0)

# The default theme colours: 0.2,0.3,0.4 and 0.15,0.15,0.2 in 0..1.
DEFAULT_FOCUSED = "0.2,0.3,0.4,1"
DEFAULT_UNFOCUSED = "0.15,0.15,0.2,1"

RESULTS = []


def check(name, ok, reason=""):
    RESULTS.append((name, bool(ok), reason))
    if ok:
        print(f"PASS {name}")
    else:
        print(f"FAIL {name}: {reason}")


def socket_path(explicit):
    if explicit:
        return explicit
    override = os.environ.get("HAVEL_IPC_SOCKET")
    if override:
        return override
    runtime_dir = os.environ.get("XDG_RUNTIME_DIR") or f"/run/user/{os.getuid()}"
    return os.path.join(runtime_dir, "havel-wm.sock")


def recv_line(sock):
    data = b""
    while b"\n" not in data:
        chunk = sock.recv(65536)
        if not chunk:
            raise RuntimeError("compositor closed the IPC connection")
        data += chunk
    return data.split(b"\n", 1)[0]


def rpc(sock, method, params, request_id):
    request = {"jsonrpc": "2.0", "id": request_id, "method": method, "params": params}
    sock.sendall((json.dumps(request) + "\n").encode())
    response = json.loads(recv_line(sock))
    if response.get("id") != request_id:
        raise RuntimeError(f"id mismatch for {method}: {response}")
    if "error" in response:
        raise RuntimeError(f"{method} failed: {response['error']}")
    result = response.get("result")
    if result is None:
        result = {}
    if isinstance(result, dict) and result.get("error"):
        raise RuntimeError(f"{method} reported: {result['error']}")
    return result


def set_plugin_style(sock, key, value, request_id):
    """Set a decoration style key through the plugin settings path.

    The settings IPC stores the value as "plugin.<plugin>.<key>" and
    reloads the plugin - the same path plugin_config() takes in a Havel
    script.
    """
    result = rpc(
        sock,
        "settings",
        {"action": "set", "key": f"plugin.server_decoration.{key}", "value": value},
        request_id,
    )
    if not result.get("success"):
        raise RuntimeError(f"settings set {key} rejected: {result}")
    return result


def wait_probe_block(display, timeout_s=30):
    """Wait for the magenta probe window and return its bbox."""
    deadline = time.time() + timeout_s
    last = (0, None)
    while time.time() < deadline:
        count, bbox = magenta_bbox(capture(display))
        last = (count, bbox)
        if count > 500 and bbox is not None:
            return count, bbox
        time.sleep(0.3)
    return last


def colour_ratio(image, box, colour, step=2):
    """Share of the sampled pixels in box that have the given colour."""
    x0, y0, x1, y1 = box
    pixels = image.load()
    matching = 0
    total = 0
    for y in range(max(0, y0), max(0, y1), step):
        for x in range(max(0, x0), max(0, x1), step):
            total += 1
            if pixels[x, y] == colour:
                matching += 1
    if total == 0:
        return 0.0
    return matching / total


def strip_colour(display, bbox):
    """The colour of the title bar above the window (the most common one)."""
    image = capture(display)
    if image is None:
        return None, 0.0
    x0, y0, x1, y1 = bbox
    strip = (x0 + 4, max(0, y0 - TITLE_BAR_HEIGHT), x1 - 4, max(0, y0 - 2))
    pixels = image.load()
    counts = {}
    total = 0
    for y in range(strip[1], strip[3]):
        for x in range(strip[0], strip[2], 2):
            total += 1
            colour = pixels[x, y]
            counts[colour] = counts.get(colour, 0) + 1
    if not counts:
        return None, 0.0
    colour = max(counts, key=counts.get)
    return colour, counts[colour] / total


def wait_strip_colour(display, bbox, expected, timeout_s=30):
    """Wait until the title bar carries the expected colour."""
    deadline = time.time() + timeout_s
    colour = None
    share = 0.0
    while time.time() < deadline:
        colour, share = strip_colour(display, bbox)
        if colour == expected:
            break
        time.sleep(0.25)
    return colour, share


def log_count(path, needle):
    """How many lines of the compositor log carry the needle."""
    try:
        with open(path, "r", errors="replace") as handle:
            return sum(1 for line in handle if needle in line)
    except OSError:
        return 0


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--log", required=True, help="compositor log file")
    parser.add_argument("--socket", default="", help="IPC socket path")
    parser.add_argument("--display", default="wayland-0", help="wayland display")
    args = parser.parse_args()

    sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    sock.settimeout(60)
    sock.connect(socket_path(args.socket))

    # The probe window must be on screen: its pixels mark where the
    # decorations belong.
    count, bbox = wait_probe_block(args.display, 30)
    if count < 500 or bbox is None:
        check(
            "probe window visible",
            False,
            f"no probe pixels in the framebuffer: count={count} bbox={bbox}",
        )
        return 1
    x0, y0, x1, y1 = bbox

    # ---- 1. the title bar is drawn above the window --------------------
    # A known colour: the theme is a persisted setting, so the probe
    # cannot rely on the value an earlier run left behind.
    set_plugin_style(sock, "focusedColor", "0,0,1,1", 10)
    set_plugin_style(sock, "unfocusedColor", "0,0,1,1", 11)
    colour, share = wait_strip_colour(args.display, bbox, TEST_BLUE, 30)
    check(
        "window title bar is drawn above the window",
        colour == TEST_BLUE and share > 0.5,
        f"title bar colour {colour} ({share:.0%} of the strip), expected {TEST_BLUE}",
    )

    # ---- 2. the decorations do not cover the client --------------------
    client = (x0 + 4, y0 + 4, x1 - 4, y1 - 4)
    image = capture(args.display)
    magenta_share = 0.0
    if image is not None:
        pixels = image.load()
        matching = 0
        total = 0
        for y in range(client[1], client[3], 2):
            for x in range(client[0], client[2], 2):
                total += 1
                r, g, b = pixels[x, y]
                if r > 40 and b > 40 and g < 70:
                    matching += 1
        magenta_share = matching / total if total else 0.0
    check(
        "decorations do not cover the window content",
        magenta_share > 0.9,
        f"only {magenta_share:.0%} of the client area still shows the client",
    )

    # ---- 3. a script restyles the decorations --------------------------
    set_plugin_style(sock, "focusedColor", "1,0,0,1", 12)
    set_plugin_style(sock, "unfocusedColor", "1,0,0,1", 13)
    colour, share = wait_strip_colour(args.display, bbox, STYLE_RED, 30)
    check(
        "script restyles the decorations",
        colour == STYLE_RED,
        f"title bar colour {colour} ({share:.0%}), expected {STYLE_RED}",
    )

    # Leave the theme as it was: the setting is persisted, so the next
    # boot must not start with the probe's colour.
    set_plugin_style(sock, "focusedColor", DEFAULT_FOCUSED, 14)
    set_plugin_style(sock, "unfocusedColor", DEFAULT_UNFOCUSED, 15)

    # ---- 4. one click is one action -------------------------------------
    # A pointer press reaches the plugin layer twice: the seat dispatch
    # hands it to the plugins that consume it, and the broadcast that
    # follows tells every plugin about it. The plugin manager keeps the
    # plugin that consumed the press out of the broadcast, so the maximize
    # button acts once - a double dispatch toggled the window twice and
    # cancelled itself out.
    # The maximize button is the middle one of the three at the right end
    # of the title bar.
    client_width = x1 - x0 + 1
    maximize_x = (
        x0 + client_width - BUTTON_GAP - BUTTON_SIZE - BUTTON_GAP - BUTTON_SIZE // 2
    )
    maximize_y = y0 - TITLE_BAR_HEIGHT + BUTTON_TOP + BUTTON_SIZE // 2
    actions_before = log_count(args.log, "[ServerDecoration] Maximize button clicked")
    rpc(sock, "warp_cursor", {"x": maximize_x, "y": maximize_y}, 16)
    time.sleep(0.5)
    rpc(sock, "click_pointer", {"button": 0x110, "pressed": True}, 17)
    rpc(sock, "click_pointer", {"button": 0x110, "pressed": False}, 18)
    time.sleep(1.0)
    actions = (
        log_count(args.log, "[ServerDecoration] Maximize button clicked")
        - actions_before
    )
    check(
        "the maximize button acts once per click",
        actions == 1,
        f"one click produced {actions} maximize actions",
    )

    sock.close()
    return 0 if all(ok for _, ok, _ in RESULTS) else 1


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Exception as error:
        print(f"FAIL decoration probe: {error}")
        sys.exit(1)
