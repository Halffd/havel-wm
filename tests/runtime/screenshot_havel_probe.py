#!/usr/bin/env python3
"""Verify Havel screenshot.capture returns a readable in-memory pixel buffer."""

import argparse
import json
import os
import re
import socket
import time

SNIPPET = r'''
use ffi
scheduled = screenshot.captureAsync(fn(shot, error) {
  if error != nil {
    log("harness-screenshot-error=${error}")
  } else if shot == nil || shot.pixels == nil {
    log("harness-screenshot-error=missing pixel buffer")
  } else {
    first = ffi.get_u8(shot.pixels)
    log("harness-screenshot=${shot.width} ${shot.height} ${shot.format} ${first}")
    ffi.free(shot.pixels)
  }
})
log("harness-screenshot-scheduled=${scheduled}")
'''


def socket_path():
    override = os.environ.get("HAVEL_IPC_SOCKET")
    if override:
        return override
    runtime_dir = os.environ.get("XDG_RUNTIME_DIR") or f"/run/user/{os.getuid()}"
    return os.path.join(runtime_dir, "havel-wm.sock")


def rpc(sock, method, params, request_id):
    request = {
        "jsonrpc": "2.0",
        "id": request_id,
        "method": method,
        "params": params,
    }
    sock.sendall((json.dumps(request) + "\n").encode())
    response = b""
    while b"\n" not in response:
        chunk = sock.recv(65536)
        if not chunk:
            raise RuntimeError(f"compositor closed the connection during {method}")
        response += chunk
    result = json.loads(response.split(b"\n", 1)[0])
    if result.get("id") != request_id or "error" in result:
        raise RuntimeError(f"{method} failed: {result}")
    return result.get("result") or {}


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--log", required=True, help="compositor log file")
    args = parser.parse_args()

    with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as sock:
        sock.settimeout(30)
        sock.connect(socket_path())
        result = rpc(sock, "havel_run", {"source": SNIPPET}, 1)
        if result.get("error"):
            raise RuntimeError(f"havel_run failed: {result['error']}")

    deadline = time.monotonic() + 30
    success = re.compile(r"harness-screenshot=(\d+) (\d+) rgba8 (\d+)")
    failure = re.compile(r"harness-screenshot-error=(.*)")
    rejected = re.compile(r"harness-screenshot-scheduled=false")
    while time.monotonic() < deadline:
        try:
            with open(args.log, "r", errors="replace") as handle:
                text = handle.read()
        except FileNotFoundError:
            text = ""
        error = failure.search(text)
        if error:
            raise RuntimeError(f"capture callback failed: {error.group(1)}")
        if rejected.search(text):
            raise RuntimeError("screenshot.captureAsync rejected the callback")
        match = success.search(text)
        if match:
            width, height, first = map(int, match.groups())
            if width <= 0 or height <= 0 or not 0 <= first <= 255:
                raise RuntimeError(f"invalid screenshot buffer report: {match.group(0)}")
            print(f"PASS screenshot.captureAsync {width}x{height} rgba8 readable")
            return 0
        time.sleep(0.2)
    raise RuntimeError("screenshot.captureAsync callback did not report within 30 seconds")


if __name__ == "__main__":
    raise SystemExit(main())
