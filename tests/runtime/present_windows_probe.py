#!/usr/bin/env python3
"""Verify the present-windows overview (the "scale" plugin).

The probe drives the compositor through the plugin_command IPC method and
checks the compositor log and the framebuffer:

  1. open   - the overview lists every window of the workspace and moves
              the windows into the grid
  2. search - the filter keeps only the windows matching the query
  3. close  - the windows return to the positions they had before and the
              compositor animates them back (isViewAnimating)
  4. move   - the selected window can be moved to another workspace
  5. drag   - dragging a window onto a workspace cell moves it there

The magenta probe window (app id "wlred") is the position marker: its
pixels are unmistakable in a framebuffer capture.

Usage:
    present_windows_probe.py --log <compositor-log> [--socket <path>]
                              [--display <wayland-display>]
"""

import argparse
import json
import os
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import time

OVERVIEW_RE = re.compile(
    r"\[ScalePlugin\] overview-begin windows=(\d+) output=(\d+)x(\d+) workspace=(\d+)"
)
SLOT_RE = re.compile(
    r'\[ScalePlugin\] slot index=(\d+) id=(\d+) title="(.*)" '
    r"slot=(-?\d+),(-?\d+),(\d+)x(\d+) orig=(-?\d+),(-?\d+),(\d+)x(\d+)"
)
STRIP_RE = re.compile(
    r"\[ScalePlugin\] workspace-strip workspace=(\d+) rect=(-?\d+),(-?\d+),(\d+)x(\d+)"
)
SEARCH_RE = re.compile(
    r'\[ScalePlugin\] search query="(.*)" matches=(\d+) selected=(-?\d+)'
)
RESTORE_RE = re.compile(r"\[ScalePlugin\] restore windows=(\d+) animating=(\d+)")
END_RE = re.compile(r"\[ScalePlugin\] overview-end restored=(\d+) animated=(\d+)")
MOVE_RE = re.compile(
    r'\[ScalePlugin\] move index=(\d+) id=(\d+) title="(.*)" workspace=(\d+)'
)
DROP_RE = re.compile(
    r'\[ScalePlugin\] drag-drop index=(\d+) id=(\d+) title="(.*)" workspace=(\d+)'
)

# The probe window the harness maps: solid magenta, title
# "wlred-thumb-test".
PROBE_APP_ID = "wlred"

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


class LogTail:
    """Reads the compositor log from the last read position.

    The unread tail stays in the buffer: a wait() for one marker must not
    swallow the lines that follow it (the overview prints its slot lines
    right after the overview-begin line).
    """

    def __init__(self, path):
        self.path = path
        self.offset = 0
        self.buffer = ""

    def _fill(self):
        try:
            with open(self.path, "r", errors="replace") as handle:
                handle.seek(self.offset)
                text = handle.read()
                self.offset = handle.tell()
                self.buffer += text
        except FileNotFoundError:
            pass

    def wait(self, pattern, timeout_s=30):
        deadline = time.time() + timeout_s
        regex = re.compile(pattern)
        while time.time() < deadline:
            match = regex.search(self.buffer)
            if match:
                self.buffer = self.buffer[match.end() :]
                return match
            self._fill()
            time.sleep(0.2)
        raise RuntimeError(f"no {pattern!r} in {self.path} within {timeout_s}s")

    def collect(self, pattern, count, timeout_s=30):
        """Wait for `count` matches of pattern, newest read position kept."""
        deadline = time.time() + timeout_s
        regex = re.compile(pattern)
        found = []
        while time.time() < deadline and len(found) < count:
            position = 0
            while True:
                match = regex.search(self.buffer, position)
                if not match:
                    break
                found.append(match.groups())
                position = match.end()
            if position:
                self.buffer = self.buffer[position:]
            if len(found) < count:
                self._fill()
                time.sleep(0.2)
        return found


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


def plugin_command(sock, cmd, arg="", request_id=1):
    result = rpc(
        sock, "plugin_command", {"plugin": "scale", "cmd": cmd, "arg": arg}, request_id
    )
    if not result.get("success"):
        raise RuntimeError(f"plugin_command {cmd} rejected: {result}")
    return result


def _dominant_run(histogram, peak):
    """The longest contiguous index range with a substantial pixel count.

    The framebuffer holds more than the probe window: the panel draws
    icons and the metrics overlay draws a graph, and a few of those
    pixels fall into the probe's colour range. The window itself is a
    solid block, so its columns and rows carry far more pixels than the
    noise - the block is what the probe follows.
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


def capture_probe(display):
    """Return (pixel count, bbox) of the magenta probe window, or None.

    The probe window is magenta (see wlred.c): the compositor's
    performance metrics overlay draws a red FPS graph in the top-left
    corner, and a red probe window would be lost in it.
    """
    if not shutil.which("grim"):
        return None
    try:
        from PIL import Image
    except ImportError:
        return None

    handle, path = tempfile.mkstemp(suffix=".png", prefix="havel-present-")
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
        image = Image.open(path).convert("RGB")
        pixels = image.load()
        width, height = image.size
        columns = {}
        rows = {}
        count = 0
        for y in range(height):
            for x in range(width):
                r, g, b = pixels[x, y]
                # Magenta, full brightness or dimmed by the overview
                # overlay: red and blue clearly above green.
                if r > 40 and b > 40 and g < 70 and g * 2 < r and g * 2 < b:
                    count += 1
                    columns[x] = columns.get(x, 0) + 1
                    rows[y] = rows.get(y, 0) + 1
        if count == 0:
            return (0, None)
        x_range = _dominant_run(columns, max(columns.values()))
        y_range = _dominant_run(rows, max(rows.values()))
        if not x_range or not y_range:
            return (count, None)
        return (count, (x_range[0], y_range[0], x_range[1], y_range[1]))
    finally:
        try:
            os.unlink(path)
        except OSError:
            pass


def wait_probe_at(display, target, tolerance=12, timeout_s=30):
    """Wait until the probe window's top-left corner sits at target."""
    deadline = time.time() + timeout_s
    last = None
    while time.time() < deadline:
        measured = capture_probe(display)
        if measured:
            count, bbox = measured
            last = (count, bbox)
            if count > 500 and bbox is not None:
                if (
                    abs(bbox[0] - target[0]) <= tolerance
                    and abs(bbox[1] - target[1]) <= tolerance
                ):
                    return True, (count, bbox)
        time.sleep(0.3)
    return False, last


def parse_slots(tail, count):
    """The slot lines of the last overview that opened."""
    slots = {}
    for groups in tail.collect(SLOT_RE.pattern, count, 30):
        slots[int(groups[0])] = {
            "index": int(groups[0]),
            "id": int(groups[1]),
            "title": groups[2],
            "slot": (
                int(groups[3]),
                int(groups[4]),
                int(groups[5]),
                int(groups[6]),
            ),
            "orig": (
                int(groups[7]),
                int(groups[8]),
                int(groups[9]),
                int(groups[10]),
            ),
        }
    return slots


def parse_strip(tail):
    """The workspace strip cells of the last overview that opened."""
    cells = {}
    for groups in tail.collect(STRIP_RE.pattern, 1, 5):
        cells[int(groups[0])] = (
            int(groups[1]),
            int(groups[2]),
            int(groups[3]),
            int(groups[4]),
        )
    return cells


def probe_window(windows):
    for window in windows:
        if window.get("appId") == PROBE_APP_ID or window.get("app_id") == PROBE_APP_ID:
            return window
    return None


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--log", required=True, help="compositor log file")
    parser.add_argument("--socket", default="", help="IPC socket path")
    parser.add_argument("--display", default="wayland-0", help="wayland display")
    args = parser.parse_args()

    sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    sock.settimeout(60)
    sock.connect(socket_path(args.socket))
    tail = LogTail(args.log)

    # The workspace must hold the probe window and a second window, so the
    # overview has something to lay out. Exactly one probe window: the
    # framebuffer check follows its pixels.
    windows = rpc(sock, "get_windows", {}, 1)
    if not isinstance(windows, list) or len(windows) < 2:
        raise RuntimeError(f"expected at least 2 windows, got {windows}")
    probes = [
        w
        for w in windows
        if w.get("appId") == PROBE_APP_ID or w.get("app_id") == PROBE_APP_ID
    ]
    if len(probes) != 1:
        raise RuntimeError(f"expected exactly one {PROBE_APP_ID} window, got {probes}")

    # Where the probe window sits before the overview moves it.
    before = capture_probe(args.display)
    if not before or before[0] < 500 or before[1] is None:
        check(
            "probe window visible before the overview",
            False,
            f"no probe pixels in the framebuffer: {before}",
        )
        return 1
    origin = (before[1][0], before[1][1])

    # ---- 1. open -------------------------------------------------------
    plugin_command(sock, "open", request_id=2)
    overview = tail.wait(OVERVIEW_RE.pattern, 30)
    window_count = int(overview.group(1))
    check(
        "overview opens with every workspace window",
        window_count >= 2,
        f"overview listed {window_count} windows",
    )

    slots = parse_slots(tail, window_count)
    check(
        "overview lists a slot per window",
        len(slots) == window_count,
        f"{len(slots)} slot lines for {window_count} windows",
    )

    # ---- 2. the windows moved into the grid ----------------------------
    probe_slot = None
    for slot in slots.values():
        if PROBE_APP_ID in slot["title"]:
            probe_slot = slot
            break
    if probe_slot is None:
        check(
            "windows move into the grid",
            False,
            f"no {PROBE_APP_ID} slot in {[s['title'] for s in slots.values()]}",
        )
        return 1

    target = (probe_slot["slot"][0], probe_slot["slot"][1])
    moved_ok, moved = wait_probe_at(args.display, target, tolerance=24, timeout_s=30)
    check(
        "windows move into the grid",
        moved_ok,
        f"probe window at {moved}, expected near {target}",
    )

    # ---- 3. search filters the windows ---------------------------------
    plugin_command(sock, "search", PROBE_APP_ID, request_id=3)
    search = tail.wait(SEARCH_RE.pattern, 30)
    matches = int(search.group(2))
    check(
        "search filters the windows",
        matches == 1,
        f"query {PROBE_APP_ID!r} matched {matches} windows, expected 1",
    )

    # ---- 4. closing animates the windows back --------------------------
    plugin_command(sock, "close", request_id=4)
    restore = tail.wait(RESTORE_RE.pattern, 30)
    restored = int(restore.group(1))
    animating = int(restore.group(2))
    check(
        "closing the overview animates the windows back",
        restored == window_count and animating == restored,
        f"restored={restored} animating={animating} windows={window_count}",
    )
    end = tail.wait(END_RE.pattern, 30)
    check(
        "overview reports the end of the restore",
        int(end.group(1)) == window_count and int(end.group(2)) == window_count,
        f"overview-end {end.group(0)}",
    )

    back_ok, back = wait_probe_at(args.display, origin, tolerance=16, timeout_s=45)
    check(
        "windows return to their real positions",
        back_ok,
        f"probe window at {back}, expected near {origin}",
    )

    # ---- 5. the selected window can be moved to another workspace ------
    plugin_command(sock, "open", request_id=5)
    tail.wait(OVERVIEW_RE.pattern, 30)
    # The workspace cells of the strip are the drop targets of the drag
    # gesture - they also tell how many workspaces there are. Read them
    # before the search: the search line comes after them and the log
    # tail moves past what it matched.
    cells = parse_strip(tail)
    plugin_command(sock, "search", PROBE_APP_ID, request_id=6)
    tail.wait(SEARCH_RE.pattern, 30)
    if not cells:
        check(
            "the selected window moves to another workspace",
            False,
            "the overview drew no workspace cells",
        )
        return 1
    workspace_count = len(cells)
    # Move the window to a workspace it is not on yet.
    windows = rpc(sock, "get_windows", {}, 7)
    current = probe_window(windows)
    current_ws = current.get("workspace") if current else 0
    target_ws = (current_ws + 1) % workspace_count
    plugin_command(sock, "move", str(target_ws), request_id=8)
    move = tail.wait(MOVE_RE.pattern, 30)
    check(
        "the selected window moves to another workspace",
        int(move.group(4)) == target_ws,
        f"move line {move.group(0)}, expected workspace {target_ws}",
    )

    windows = rpc(sock, "get_windows", {}, 9)
    moved_probe = probe_window(windows)
    check(
        "the moved window sits on the target workspace",
        moved_probe is not None and moved_probe.get("workspace") == target_ws,
        f"probe window workspace: {moved_probe}",
    )

    # ---- 6. dragging a window onto a workspace cell moves it -----------
    # The probe window left the workspace it was on: the other windows
    # keep theirs. Switch to the workspace that still holds them and
    # drag one of them onto a workspace cell.
    windows = rpc(sock, "get_windows", {}, 10)
    others = [w for w in windows if w.get("appId") != PROBE_APP_ID]
    if not others:
        check(
            "dragging a window onto a workspace cell moves it",
            False,
            f"no other window left: {windows}",
        )
        return 1
    source_ws = others[0].get("workspace")
    drop_ws = (source_ws + 1) % workspace_count
    rpc(sock, "workspace", {"workspace": source_ws}, 11)
    time.sleep(1.0)
    plugin_command(sock, "open", request_id=12)
    overview = tail.wait(OVERVIEW_RE.pattern, 30)
    remaining = int(overview.group(1))
    slots = parse_slots(tail, remaining)
    cells = parse_strip(tail)
    if remaining < 1 or not slots or drop_ws not in cells:
        check(
            "dragging a window onto a workspace cell moves it",
            False,
            f"windows={remaining} slots={len(slots)} strip cells={sorted(cells)}",
        )
        return 1

    victim = None
    for slot in slots.values():
        if PROBE_APP_ID not in slot["title"]:
            victim = slot
            break
    if victim is None:
        check(
            "dragging a window onto a workspace cell moves it",
            False,
            f"no second window in the overview: {slots}",
        )
        return 1

    slot_x, slot_y, slot_w, slot_h = victim["slot"]
    cell_x, cell_y, cell_w, cell_h = cells[drop_ws]
    rpc(sock, "warp_cursor", {"x": slot_x + slot_w // 2, "y": slot_y + slot_h // 2}, 13)
    rpc(sock, "click_pointer", {"button": 0x110, "pressed": True}, 14)
    rpc(sock, "warp_cursor", {"x": cell_x + cell_w // 2, "y": cell_y + cell_h // 2}, 15)
    rpc(sock, "click_pointer", {"button": 0x110, "pressed": False}, 16)

    drop = tail.wait(DROP_RE.pattern, 30)
    check(
        "dragging a window onto a workspace cell moves it",
        int(drop.group(4)) == drop_ws,
        f"drag-drop line {drop.group(0)}, expected workspace {drop_ws}",
    )

    windows = rpc(sock, "get_windows", {}, 17)
    on_target = [
        w
        for w in windows
        if w.get("workspace") == drop_ws and w.get("appId") != PROBE_APP_ID
    ]
    check(
        "the dragged window sits on the target workspace",
        len(on_target) >= 1,
        f"windows on workspace {drop_ws}: {on_target}",
    )

    sock.close()
    return 0 if all(ok for _, ok, _ in RESULTS) else 1


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Exception as error:
        print(f"FAIL present-windows probe: {error}")
        sys.exit(1)
