#!/usr/bin/env python3
"""Verify compositor IO capabilities and adapters in a headless session."""

import argparse
import json
import os
import re
import socket
import subprocess
import tempfile
import time

SNIPPET = """
ioAvailable = system.hasModule("io")
devicesAvailable = system.hasModule("io.devices")
unknownAvailable = system.hasModule("io.notAvailable")
log("harness-io-capabilities=${ioAvailable} ${devicesAvailable} ${unknownAvailable}")
keybind("F2", fn() { log("harness-io-key-fired") })
keySent = io.sendKey("F2")
textSent = io.sendKeys("A!")
pointerMoved = io.mouseMoveTo(30, 40)
pointerMovedRel = io.mouseMove(5, -3)
pointerPosition = io.getMousePosition()
log("harness-io-adapters=${keySent} ${textSent} ${pointerMoved} ${pointerMovedRel} ${pointerPosition.x} ${pointerPosition.y}")
"""


def socket_path():
    override = os.environ.get("HAVEL_IPC_SOCKET")
    if override:
        return override
    runtime_dir = os.environ.get("XDG_RUNTIME_DIR") or f"/run/user/{os.getuid()}"
    return os.path.join(runtime_dir, "havel-wm.sock")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--log", help="compositor log file when using an existing instance")
    parser.add_argument("--binary", help="launch this compositor in an isolated headless session")
    args = parser.parse_args()

    if not args.binary and not args.log:
        parser.error("provide --binary or --log")

    with tempfile.TemporaryDirectory(prefix="havel-io-capabilities-") as temp_dir:
        runtime_dir = os.path.join(temp_dir, "runtime")
        os.mkdir(runtime_dir, 0o700)
        log_path = args.log or os.path.join(temp_dir, "compositor.log")
        child = None
        log_handle = None
        env = os.environ.copy()
        if args.binary:
            env.update({
                "HOME": temp_dir,
                "XDG_RUNTIME_DIR": runtime_dir,
                "WAYLAND_DISPLAY": "wayland-io-capabilities",
                "HAVEL_IPC_SOCKET": os.path.join(runtime_dir, "havel-wm.sock"),
                "WLR_BACKENDS": "headless",
                "WLR_RENDERER": "pixman",
                "WLR_HEADLESS_OUTPUTS": "1",
            })
            log_handle = open(log_path, "w", encoding="utf-8")
            child = subprocess.Popen(
                [os.path.abspath(args.binary)],
                env=env,
                stdout=log_handle,
                stderr=subprocess.STDOUT,
            )

        try:
            deadline = time.monotonic() + 120
            connected = False
            while time.monotonic() < deadline:
                if child and child.poll() is not None:
                    raise RuntimeError(f"compositor exited with status {child.returncode}")
                try:
                    with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as probe:
                        probe.settimeout(1)
                        probe.connect(socket_path() if not args.binary else env["HAVEL_IPC_SOCKET"])
                    connected = True
                    break
                except OSError:
                    time.sleep(0.2)
            if not connected:
                raise RuntimeError("compositor IPC socket did not become ready within 120 seconds")

            input_deadline = time.monotonic() + 30
            input_ready = False
            while time.monotonic() < input_deadline:
                if child and child.poll() is not None:
                    raise RuntimeError(f"compositor exited with status {child.returncode}")
                try:
                    with open(log_path, "r", errors="replace") as handle:
                        if "Self-keyboard ready" in handle.read():
                            input_ready = True
                            break
                except FileNotFoundError:
                    pass
                time.sleep(0.2)
            if not input_ready:
                raise RuntimeError("compositor input injector was not ready within 30 seconds")

            with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as sock:
                sock.settimeout(30)
                sock.connect(socket_path() if not args.binary else env["HAVEL_IPC_SOCKET"])
                request = {
                    "jsonrpc": "2.0",
                    "id": 1,
                    "method": "havel_run",
                    "params": {"source": SNIPPET},
                }
                sock.sendall((json.dumps(request) + "\n").encode())
                response = b""
                while b"\n" not in response:
                    chunk = sock.recv(65536)
                    if not chunk:
                        raise RuntimeError("compositor closed the connection during havel_run")
                    response += chunk
                result = json.loads(response.split(b"\n", 1)[0])
                if result.get("id") != 1 or "error" in result:
                    raise RuntimeError(f"havel_run failed: {result}")
                if (result.get("result") or {}).get("error"):
                    raise RuntimeError(f"havel_run reported: {result['result']['error']}")

            report_deadline = time.monotonic() + 30
            capabilities = re.compile(
                r"harness-io-capabilities=(true|false) (true|false) (true|false)"
            )
            adapters = re.compile(
                r"harness-io-adapters=(true|false) (true|false) "
                r"(true|false) (true|false) (-?\d+(?:\.\d+)?) (-?\d+(?:\.\d+)?)"
            )
            text = ""
            while time.monotonic() < report_deadline:
                try:
                    with open(log_path, "r", errors="replace") as handle:
                        text = handle.read()
                except FileNotFoundError:
                    text = ""
                capability_match = capabilities.search(text)
                adapter_match = adapters.search(text)
                key_fired = "harness-io-key-fired" in text
                if capability_match and adapter_match and key_fired:
                    io_available, devices_available, unknown_available = (
                        capability_match.groups()
                    )
                    if (io_available, devices_available, unknown_available) != (
                            "true", "false", "false"):
                        raise RuntimeError(
                            "unexpected capability results: "
                            f"io={io_available}, io.devices={devices_available}, "
                            f"io.notAvailable={unknown_available}"
                        )
                    key_sent, text_sent, moved, moved_rel, x, y = adapter_match.groups()
                    if (key_sent, text_sent, moved, moved_rel) != (
                            "true", "true", "true", "true"):
                        raise RuntimeError(
                            "an IO adapter rejected valid input: "
                            f"key={key_sent}, text={text_sent}, "
                            f"absolute={moved}, relative={moved_rel}"
                        )
                    if (float(x), float(y)) != (35.0, 37.0):
                        raise RuntimeError(
                            f"unexpected compositor pointer position: ({x}, {y})"
                        )
                    print(
                        "PASS system.hasModule and compositor keyboard/mouse adapters"
                    )
                    return 0
                time.sleep(0.2)
            raise RuntimeError(
                "IO adapter report did not complete within 30 seconds; "
                f"compositor log tail:\n{text[-5000:]}"
            )
        finally:
            if child and child.poll() is None:
                child.terminate()
                try:
                    child.wait(timeout=10)
                except subprocess.TimeoutExpired:
                    child.kill()
                    child.wait()
            if log_handle:
                log_handle.close()


if __name__ == "__main__":
    raise SystemExit(main())
