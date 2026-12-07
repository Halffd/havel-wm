#!/usr/bin/env python3
"""Verify the Havel script surface of the window rules.

The compositor exposes the window rules to config.hv as
window_rule({...}), window_rules() and window_rule_remove(id). This
probe drives those host functions through the embedded interpreter
(havel_eval) and checks that:

  1. window_rule({...}) accepts a rule and returns its id
  2. the rule is stored: window_rules() lists it
  3. a rule without a match criterion is rejected (nil, not stored)
  4. window_rule_remove(id) drops the rule and reports it
  5. a rule that matches the app id of the probe window forces the
     floating state, the size, the position and the workspace when the
     window appears

The probe owns the client: it maps a window, reads its state through
IPC and kills it again.

Usage:
    window_rules_havel_probe.py --socket <path> --client <wlred>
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


def stored_rules(sock, request_id):
    """The rules of the store, read through the IPC twin."""
    result = rpc(sock, "window_rules", {}, request_id)
    if isinstance(result, dict):
        result = result.get("rules", [])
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


def havel_eval(sock, source, request_id):
    """Evaluate a Havel expression and return its serialized result."""
    result = rpc(sock, "havel_eval", {"source": source}, request_id)
    if not result.get("success"):
        raise RuntimeError(f"havel_eval({source!r}) failed: {result}")
    return str(result.get("result", ""))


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
    parser.add_argument("--app-id", default="wlred-rules-havel")
    parser.add_argument("--title", default="wlred-rules-havel-window")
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

    rule_id = ""
    client = None
    try:
        # 1. window_rule({...}) accepts the rule and returns its id.
        source = (
            f'window_rule({{ app_id: "{args.app_id}", floating: true, '
            f"width: {RULE_WIDTH}, height: {RULE_HEIGHT}, "
            f"x: {RULE_X}, y: {RULE_Y}, workspace: {RULE_WORKSPACE} }})"
        )
        try:
            rule_id = havel_eval(sock, source, next_id())
        except RuntimeError as exc:
            check("the Havel script accepts the rule", False, str(exc))
            check("the rule is never applied", False, str(exc))
            return 1
        check(
            "the Havel script accepts the rule",
            rule_id.startswith("r-"),
            f"window_rule returned: {rule_id!r}",
        )

        # 2. The rule is stored: window_rules() lists it.
        try:
            listed = havel_eval(sock, "window_rules()", next_id())
        except RuntimeError as exc:
            listed = ""
            check("the stored rules are listed", False, str(exc))
        else:
            check(
                "the stored rules are listed",
                listed.startswith("[{") and "object" in listed,
                f"window_rules() returned: {listed!r}",
            )

        # 3. The stored rule carries the settings the script asked for.
        rule = next(
            (r for r in stored_rules(sock, next_id()) if r.get("id") == rule_id),
            None,
        )
        check(
            "the stored rule carries the forced settings",
            rule is not None
            and rule.get("floating") is True
            and rule.get("width") == RULE_WIDTH
            and rule.get("height") == RULE_HEIGHT
            and rule.get("x") == RULE_X
            and rule.get("y") == RULE_Y
            and rule.get("workspace") == RULE_WORKSPACE,
            f"the store holds: {rule}",
        )

        # 4. A rule without a match criterion is rejected.
        try:
            rejected = havel_eval(sock, "window_rule({ floating: true })", next_id())
        except RuntimeError as exc:
            rejected = f"error: {exc}"
        check(
            "a rule without a criterion is rejected",
            rejected == "nil",
            f"window_rule({{ floating: true }}) returned: {rejected!r}",
        )

        # 5. The rule applies to the window that appears.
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
            "the Havel rule forces the floating state",
            state.get("floating") is True,
            f"floating is {state.get('floating')}",
        )
        check(
            "the Havel rule forces the size",
            state.get("width") == RULE_WIDTH and state.get("height") == RULE_HEIGHT,
            f"the window is {state.get('width')}x{state.get('height')}, "
            f"expected {RULE_WIDTH}x{RULE_HEIGHT}",
        )
        check(
            "the Havel rule forces the position",
            state.get("x") == RULE_X and state.get("y") == RULE_Y,
            f"the window is at ({state.get('x')},{state.get('y')}), "
            f"expected ({RULE_X},{RULE_Y})",
        )
        check(
            "the Havel rule forces the workspace",
            state.get("workspace") == RULE_WORKSPACE,
            f"the window is on workspace {state.get('workspace')}, "
            f"expected {RULE_WORKSPACE}",
        )

        # 6. window_rule_remove(id) drops the rule and reports it.
        try:
            removed = havel_eval(sock, f'window_rule_remove("{rule_id}")', next_id())
        except RuntimeError as exc:
            removed = f"error: {exc}"
        check(
            "the rule is removed by its id",
            removed == "true",
            f"window_rule_remove returned: {removed!r}",
        )

        try:
            removed_again = havel_eval(
                sock, f'window_rule_remove("{rule_id}")', next_id()
            )
        except RuntimeError as exc:
            removed_again = f"error: {exc}"
        check(
            "removing a removed rule reports that it is gone",
            removed_again == "false",
            f"window_rule_remove returned: {removed_again!r}",
        )
    finally:
        stop_client(client)
        try:
            if rule_id:
                havel_eval(sock, f'window_rule_remove("{rule_id}")', next_id())
        except (RuntimeError, OSError):
            pass
        try:
            sock.close()
        except OSError:
            pass

    failures = [name for name, ok, _ in RESULTS if not ok]
    if failures:
        print(f"window rules (Havel): {len(failures)} check(s) failed")
        return 1
    print("window rules (Havel): all checks passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
