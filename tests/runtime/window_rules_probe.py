#!/usr/bin/env python3
"""Verify the window rules.

A window rule matches a window by app id, title, class (X11 WM_CLASS) or
role (X11 WM_WINDOW_ROLE) and forces floating, size, position and
workspace. The rules are applied when the window appears, and the settings
of the windows they manage are remembered per window.

The probe checks that:

  1. a rule that matches the app id of the probe window forces the
     floating state, the size, the position and the workspace
  2. the remembered settings of that window come back when the window
     appears again and the rule no longer forces them

The probe owns the client: it maps a window, reads its state through IPC,
kills it and maps it again.

Usage:
    window_rules_probe.py --socket <path> --client <wlred>
                          [--app-id <id>] [--title <title>]
                          [--display <wayland-display>]
"""

import argparse
import json
import os
import socket
import subprocess
import sys
import time

RESULTS = []

# The settings the rule forces. The values are arbitrary but fixed: the
# probe compares the window against exactly these numbers.
RULE_WIDTH = 400
RULE_HEIGHT = 300
RULE_X = 120
RULE_Y = 140
RULE_WORKSPACE = 2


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


def windows(sock, request_id):
    result = rpc(sock, "get_windows", {}, request_id)
    if isinstance(result, dict):
        result = result.get("windows", [])
    return result


def find_window(sock, app_id, request_id):
    for window in windows(sock, request_id):
        if window.get("appId") == app_id or window.get("app_id") == app_id:
            return window
    return None


def wait_for_window(sock, app_id, request_id, timeout_s=30):
    deadline = time.time() + timeout_s
    while time.time() < deadline:
        window = find_window(sock, app_id, request_id)
        if window is not None:
            return window
        time.sleep(0.2)
    return None


def wait_for_window_gone(sock, app_id, request_id, timeout_s=30):
    deadline = time.time() + timeout_s
    while time.time() < deadline:
        if find_window(sock, app_id, request_id) is None:
            return True
        time.sleep(0.2)
    return False


def window_state(sock, window_id, request_id):
    return rpc(sock, "get_window", {"id": window_id}, request_id)


def wait_for_state(sock, window_id, next_id, expected, timeout_s=30):
    """Wait until the window reports the expected state.

    The window shows up in the window list before the rules have been
    applied to it, so a single read can catch the window mid-way. The
    state is polled until it matches (or the timeout expires) - the
    loaded compositor needs a few frames for the rule to land.
    """
    deadline = time.time() + timeout_s
    state = {}
    while True:
        state = window_state(sock, window_id, next_id())
        if all(state.get(key) == value for key, value in expected.items()):
            return state
        if time.time() >= deadline:
            return state
        time.sleep(0.2)


def spawn_client(client, app_id, title, display):
    env = dict(os.environ)
    if display:
        env["WAYLAND_DISPLAY"] = display
    # "follow": the client adopts the size the compositor asks for, so the
    # forced size really reaches the window instead of staying a request
    # the client ignores.
    return subprocess.Popen(
        [client, "magenta", "follow", f"--app-id={app_id}", f"--title={title}"],
        env=env,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
        start_new_session=True,
    )


def stop_client(process):
    if process is None:
        return
    process.terminate()
    try:
        process.wait(timeout=10)
    except subprocess.TimeoutExpired:
        process.kill()
        process.wait(timeout=10)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--socket", default="")
    parser.add_argument("--client", required=True, help="path to the wlred probe")
    parser.add_argument("--app-id", default="wlred-rules")
    parser.add_argument("--title", default="wlred-rules-window")
    parser.add_argument(
        "--display", default=os.environ.get("WAYLAND_DISPLAY", "wayland-0")
    )
    args = parser.parse_args()

    path = socket_path(args.socket)
    request_id = 1

    def next_id():
        nonlocal request_id
        request_id += 1
        return request_id

    sock = socket.socket(socket.AF_UNIX)
    sock.settimeout(30)
    sock.connect(path)

    rule = {
        "app_id": args.app_id,
        "floating": True,
        "width": RULE_WIDTH,
        "height": RULE_HEIGHT,
        "x": RULE_X,
        "y": RULE_Y,
        "workspace": RULE_WORKSPACE,
    }

    # 1. The rule is accepted and gets an id.
    rule_id = ""
    try:
        result = rpc(sock, "window_rule", rule, next_id())
        rule_id = result.get("id", "")
        check(
            "window rule is accepted",
            bool(result.get("success")) and bool(rule_id),
            f"the compositor answered: {result}",
        )
    except RuntimeError as exc:
        check("window rule is accepted", False, str(exc))
        print(f"FAIL the rule is never applied: {exc}")
        sock.close()
        return 1

    client = None
    try:
        # 2. The rule applies to the window that appears.
        client = spawn_client(args.client, args.app_id, args.title, args.display)
        window = wait_for_window(sock, args.app_id, next_id())
        check(
            "the probe window appears",
            window is not None,
            f"no window with app id {args.app_id} appeared",
        )
        if window is None:
            return 1

        state = wait_for_state(
            sock,
            window.get("id"),
            next_id,
            {
                "floating": True,
                "width": RULE_WIDTH,
                "height": RULE_HEIGHT,
                "x": RULE_X,
                "y": RULE_Y,
                "workspace": RULE_WORKSPACE,
            },
        )
        check(
            "the rule forces the floating state",
            state.get("floating") is True,
            f"floating is {state.get('floating')}",
        )
        check(
            "the rule forces the size",
            state.get("width") == RULE_WIDTH and state.get("height") == RULE_HEIGHT,
            f"the window is {state.get('width')}x{state.get('height')}, "
            f"expected {RULE_WIDTH}x{RULE_HEIGHT}",
        )
        check(
            "the rule forces the position",
            state.get("x") == RULE_X and state.get("y") == RULE_Y,
            f"the window is at ({state.get('x')},{state.get('y')}), "
            f"expected ({RULE_X},{RULE_Y})",
        )
        check(
            "the rule forces the workspace",
            state.get("workspace") == RULE_WORKSPACE,
            f"the window is on workspace {state.get('workspace')}, "
            f"expected {RULE_WORKSPACE}",
        )

        # 3. The window goes away; its settings are remembered.
        stop_client(client)
        client = None
        gone = wait_for_window_gone(sock, args.app_id, next_id())
        check(
            "the probe window is gone",
            gone,
            f"the window with app id {args.app_id} is still there",
        )

        # 4. A rule that only forces the floating state: the remembered
        #    size, position and workspace come back.
        result = rpc(
            sock, "window_rule", {"app_id": args.app_id, "floating": True}, next_id()
        )
        check(
            "the rule is replaced by the same criteria",
            bool(result.get("success")) and result.get("id") == rule_id,
            f"the compositor answered: {result}",
        )

        client = spawn_client(args.client, args.app_id, args.title, args.display)
        window = wait_for_window(sock, args.app_id, next_id())
        check(
            "the probe window appears again",
            window is not None,
            f"no window with app id {args.app_id} appeared",
        )
        if window is None:
            return 1

        state = wait_for_state(
            sock,
            window.get("id"),
            next_id,
            {
                "width": RULE_WIDTH,
                "height": RULE_HEIGHT,
                "x": RULE_X,
                "y": RULE_Y,
                "workspace": RULE_WORKSPACE,
            },
        )
        check(
            "the remembered size comes back",
            state.get("width") == RULE_WIDTH and state.get("height") == RULE_HEIGHT,
            f"the window is {state.get('width')}x{state.get('height')}, "
            f"expected {RULE_WIDTH}x{RULE_HEIGHT}",
        )
        check(
            "the remembered position comes back",
            state.get("x") == RULE_X and state.get("y") == RULE_Y,
            f"the window is at ({state.get('x')},{state.get('y')}), "
            f"expected ({RULE_X},{RULE_Y})",
        )
        check(
            "the remembered workspace comes back",
            state.get("workspace") == RULE_WORKSPACE,
            f"the window is on workspace {state.get('workspace')}, "
            f"expected {RULE_WORKSPACE}",
        )
    finally:
        stop_client(client)
        try:
            rpc(sock, "window_rule_remove", {"id": rule_id}, next_id())
        except RuntimeError:
            pass
        sock.close()

    failures = [name for name, ok, _ in RESULTS if not ok]
    if failures:
        print(f"window rules: {len(failures)} check(s) failed")
        return 1
    print("window rules: all checks passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
