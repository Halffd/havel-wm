#!/usr/bin/env python3
"""Verify the Havel get_monitors() host function.

The probe drives the compositor's embedded Havel interpreter through the
havel_run IPC command. The snippet calls get_monitors() and logs one
machine-readable line per monitor; the probe reads those lines back from
the compositor log and cross-checks them against the compositor's own
get_outputs IPC command.

Expected result: the Havel view and the IPC view list the same outputs,
with the same names, layout positions and primary flags, and every output
carries a non-zero size.

Usage:
    monitors_probe.py --log <compositor-log>
"""

import argparse
import json
import os
import re
import socket
import sys
import time

COUNT_RE = re.compile(r"harness-monitors-count=(\d+)")
MONITOR_RE = re.compile(
    r"harness-monitor=(?P<name>\S+) "
    r"(?P<x>-?\d+) (?P<y>-?\d+) (?P<w>\d+) (?P<h>\d+) "
    r"(?P<enabled>true|false) (?P<primary>true|false)"
)

# One snippet, one feature: report every monitor the compositor knows
# about. The assertions live in the probe, not in the script - the script
# only reports what the host function returned.
SNIPPET = """
mons = get_monitors()
count = #mons
log("harness-monitors-count=$count")
for m in mons {
  log("harness-monitor=${m.name} ${m.x} ${m.y} ${m.width} ${m.height} ${m.enabled} ${m.primary}")
}
"""


def socket_path():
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
    request = {
        "jsonrpc": "2.0",
        "id": request_id,
        "method": method,
        "params": params,
    }
    sock.sendall((json.dumps(request) + "\n").encode())
    response = json.loads(recv_line(sock))
    if response.get("id") != request_id:
        raise RuntimeError(f"id mismatch for {method}: {response}")
    if "error" in response:
        raise RuntimeError(f"{method} failed: {response['error']}")
    result = response.get("result") or {}
    if isinstance(result, dict) and result.get("error"):
        raise RuntimeError(f"{method} reported: {result['error']}")
    return result


def read_log(path, timeout_s=30):
    """Wait for the monitor markers, then return the parsed reports."""
    deadline = time.time() + timeout_s
    count = None
    monitors = []
    while time.time() < deadline:
        try:
            with open(path, "r", errors="replace") as handle:
                text = handle.read()
        except FileNotFoundError:
            text = ""
        count_match = COUNT_RE.search(text)
        monitors = [m.groupdict() for m in MONITOR_RE.finditer(text)]
        if count_match and len(monitors) >= int(count_match.group(1)):
            return int(count_match.group(1)), monitors
        time.sleep(0.2)
    raise RuntimeError(
        f"no get_monitors report in {path} within {timeout_s}s "
        f"(count={count}, monitor lines={len(monitors)})"
    )


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--log", required=True, help="compositor log file")
    args = parser.parse_args()

    sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    sock.settimeout(30)
    sock.connect(socket_path())

    # The compositor's own view of the outputs, for the cross-check.
    outputs = rpc(sock, "get_outputs", {}, 1)
    ipc_outputs = outputs.get("outputs") or []
    if not isinstance(ipc_outputs, list):
        raise RuntimeError(f"get_outputs returned no output list: {outputs}")

    # Drive the Havel host function. A missing get_monitors() fails here:
    # the snippet cannot compile and havel_run answers with an error.
    rpc(sock, "havel_run", {"source": SNIPPET}, 2)

    count, monitors = read_log(args.log)

    if count < 1:
        raise RuntimeError(
            f"get_monitors reported {count} monitors, expected at least 1"
        )
    if len(monitors) != count:
        raise RuntimeError(
            f"get_monitors reported {count} monitors but {len(monitors)} lines were logged"
        )

    for monitor in monitors:
        if not monitor["name"]:
            raise RuntimeError(f"monitor without a name: {monitor}")
        if int(monitor["w"]) <= 0 or int(monitor["h"]) <= 0:
            raise RuntimeError(f"monitor without a size: {monitor}")

    if count != len(ipc_outputs):
        raise RuntimeError(
            f"get_monitors reported {count} monitors, get_outputs reports "
            f"{len(ipc_outputs)}: {[o.get('name') for o in ipc_outputs]}"
        )

    havel_names = [m["name"] for m in monitors]
    ipc_names = [o.get("name") for o in ipc_outputs]
    if havel_names != ipc_names:
        raise RuntimeError(f"monitor names differ: havel={havel_names} ipc={ipc_names}")

    for monitor, output in zip(monitors, ipc_outputs):
        if int(monitor["x"]) != int(output.get("x", 0)):
            raise RuntimeError(
                f"x differs for {monitor['name']}: {monitor} vs {output}"
            )
        if int(monitor["y"]) != int(output.get("y", 0)):
            raise RuntimeError(
                f"y differs for {monitor['name']}: {monitor} vs {output}"
            )
        if (monitor["primary"] == "true") != bool(output.get("primary")):
            raise RuntimeError(
                f"primary differs for {monitor['name']}: {monitor} vs {output}"
            )

    for monitor in monitors:
        print(
            f"OK monitor {monitor['name']} {monitor['x']},{monitor['y']} "
            f"{monitor['w']}x{monitor['h']} enabled={monitor['enabled']} "
            f"primary={monitor['primary']}"
        )
    print(f"OK get_monitors reported {count} monitor(s)")
    sock.close()
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Exception as error:
        print(f"FAIL monitors probe: {error}")
        sys.exit(1)
