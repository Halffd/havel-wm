#!/usr/bin/env python3
"""Exercise XWayland input, resize rendering, and decoration teardown.

Runs an isolated headless compositor and a real X client. The client is red;
server decorations are configured blue. Expected: every injected key arrives,
the red bounds track the 500x400 resize, and neither color remains after close.
Artifacts are preserved only when HAVEL_TEST_ARTIFACTS names a directory.
"""

import json
import os
from pathlib import Path
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import time

from PIL import Image

RESIZED_SIZE = (500, 400)
CLIENT_COLOR = (255, 0, 0)
DECORATION_COLOR = (0, 0, 255)
A_EVDEV = 30  # evdev KEY_A, accepted by io.injectKey.
A_X11 = A_EVDEV + 8  # X11 keycode reported by the X client.
T_EVDEV = 20
T_X11 = T_EVDEV + 8
CONTROL_MASK = 4  # X11 ControlMask, expected on the injected Ctrl+T press.


class Probe:
    def __init__(self, binary):
        self.binary = Path(binary).resolve()
        self.temp = Path(tempfile.mkdtemp(prefix="havel-xwayland-regression-"))
        self.runtime = self.temp / "runtime"
        self.runtime.mkdir(mode=0o700)
        self.artifacts = Path(os.environ.get("HAVEL_TEST_ARTIFACTS", self.temp))
        self.artifacts.mkdir(parents=True, exist_ok=True)
        self.log_path = self.artifacts / "compositor.log"
        self.client_log_path = self.artifacts / "client.log"
        self.log = self.log_path.open("w")
        self.client_log = self.client_log_path.open("w")
        self.wm = None
        self.client = None
        self.sock = None
        self.request_id = 0
        self.failures = []

    def check(self, name, ok, detail):
        status = "PASS" if ok else "FAIL"
        print(f"{status}: {name} ({detail})", flush=True)
        if not ok:
            self.failures.append(name)

    def rpc(self, method, params=None):
        self.request_id += 1
        request = {"jsonrpc": "2.0", "id": self.request_id,
                   "method": method, "params": params or {}}
        self.sock.sendall((json.dumps(request) + "\n").encode())
        data = b""
        while b"\n" not in data:
            chunk = self.sock.recv(65536)
            if not chunk:
                raise RuntimeError(f"IPC closed during {method}")
            data += chunk
        response = json.loads(data.split(b"\n", 1)[0])
        if "error" in response:
            raise RuntimeError(f"{method}: {response['error']}")
        result = response.get("result", {})
        if isinstance(result, dict) and result.get("error"):
            raise RuntimeError(f"{method}: {result['error']}")
        return result

    def wait_for(self, description, predicate, timeout=60):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            if predicate():
                return True
            if self.wm and self.wm.poll() is not None:
                raise RuntimeError(f"compositor exited while waiting for {description}")
            time.sleep(0.2)
        return False

    def launch(self):
        env = os.environ.copy()
        env.update({"XDG_RUNTIME_DIR": str(self.runtime), "HOME": str(self.temp),
                    "WLR_BACKENDS": "headless", "WLR_RENDERER": "pixman",
                    "WLR_HEADLESS_OUTPUTS": "1", "WAYLAND_DISPLAY": "wayland-0"})
        env.pop("DISPLAY", None)
        if os.environ.get("HAVEL_XWAYLAND_WAYLAND_DEBUG") == "1":
            # Optional protocol trace inherited by Xwayland; used to verify
            # whether its seat exposes a keyboard resource at all.
            env["WAYLAND_DEBUG"] = "1"
        self.wm = subprocess.Popen([str(self.binary)], env=env,
                                   stdout=self.log, stderr=subprocess.STDOUT)
        socket_path = self.runtime / "havel-wm.sock"
        if not self.wait_for("IPC socket", socket_path.exists, timeout=180):
            raise RuntimeError("compositor IPC socket did not appear")

        display_match = re.compile(r"Starting Xwayland on :([0-9]+)")
        def xwayland_ready():
            text = self.log_path.read_text(errors="replace")
            match = display_match.search(text)
            return match is not None
        if not self.wait_for("Xwayland", xwayland_ready):
            raise RuntimeError("Xwayland did not announce a display")
        match = display_match.search(self.log_path.read_text(errors="replace"))
        self.x_display = ":" + match.group(1)

        self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.sock.settimeout(30)
        self.sock.connect(str(socket_path))

        fixture = self.artifacts / "xwayland-regression-client"
        subprocess.run(["cc", "-O2", "-o", str(fixture),
                        "tests/runtime/xwayland_regression.c", "-lX11"], check=True)
        client_env = os.environ.copy()
        client_env["DISPLAY"] = self.x_display
        self.client = subprocess.Popen([str(fixture)], env=client_env,
                                       stdout=self.client_log,
                                       stderr=subprocess.STDOUT)
        if not self.wait_for("client map", lambda: "READY" in self.client_log_path.read_text()):
            raise RuntimeError("X client did not map")

    def find_window(self):
        result = self.rpc("get_windows")
        windows = result if isinstance(result, list) else result.get("windows", [])
        matches = [w for w in windows if w.get("title") == "xwayland-native-regression"]
        return matches[0] if matches else None

    def dump_x11_commit_gate(self, stage):
        if os.environ.get("HAVEL_XWAYLAND_WAYLAND_DEBUG") != "1":
            return
        env = os.environ.copy()
        env["DISPLAY"] = self.x_display
        result = subprocess.run(
            ["xprop", "-name", "xwayland-native-regression", "_XWAYLAND_ALLOW_COMMITS"],
            env=env, capture_output=True, text=True)
        print(f"DIAG: {stage} allow-commits: {result.stdout.strip()}{result.stderr.strip()}", flush=True)

    def inject_a(self):
        self.rpc("havel_run", {"source": f"io.injectKey({A_EVDEV}, true)"})
        self.rpc("havel_run", {"source": f"io.injectKey({A_EVDEV}, false)"})

    def inject_ctrl_t(self):
        for code, pressed in ((29, True), (T_EVDEV, True), (T_EVDEV, False), (29, False)):
            self.rpc("havel_run", {"source": f"io.injectKey({code}, {str(pressed).lower()})"})

    def capture(self, name):
        path = self.artifacts / name
        env = os.environ.copy()
        env.update({"XDG_RUNTIME_DIR": str(self.runtime), "WAYLAND_DISPLAY": "wayland-0"})
        subprocess.run(["grim", str(path)], env=env, check=True,
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        return Image.open(path).convert("RGB")

    @staticmethod
    def color_box(image, color):
        points = [(x, y) for y in range(image.height) for x in range(image.width)
                  if image.getpixel((x, y)) == color]
        if not points:
            return 0, None
        xs = [p[0] for p in points]
        ys = [p[1] for p in points]
        return len(points), (min(xs), min(ys), max(xs) + 1, max(ys) + 1)

    def run(self):
        self.launch()
        # Unique decoration pixels distinguish a lingering titlebar from the
        # red client. Both colors must be observed before teardown is meaningful.
        self.rpc("settings", {"action": "set", "key": "plugin.server_decoration.focusedColor",
                              "value": "0,0,1,1"})
        self.rpc("settings", {"action": "set", "key": "plugin.server_decoration.unfocusedColor",
                              "value": "0,0,1,1"})

        self.wait_for("window enumeration", lambda: self.find_window() is not None)
        window = self.find_window()
        if not window:
            raise RuntimeError("X client missing from compositor window list")
        self.rpc("focus", {"id": window["id"]})
        focus_arrived = self.wait_for(
            "X focus", lambda: "FOCUSIN" in self.client_log_path.read_text(), timeout=5)
        self.check("programmatic focus activates X client", focus_arrived,
                   "FocusIn observed" if focus_arrived else "FocusIn absent")
        self.dump_x11_commit_gate("before resize")

        # The first injected key is significant: it may create the virtual
        # keyboard after focus was established without any seat keyboard.
        self.inject_a()
        first_arrived = self.wait_for("first X key", lambda: f"KEY {A_X11}" in self.client_log_path.read_text(), timeout=5)
        self.check("Wayland-injected key reaches X client", first_arrived,
                   "first key observed" if first_arrived else "first key absent")
        first_released = self.wait_for(
            "first X key release", lambda: f"KEYUP {A_X11}" in self.client_log_path.read_text(), timeout=5)
        self.check("Wayland-injected key release reaches X client", first_released,
                   "release observed" if first_released else "release absent")
        if not first_arrived:
            self.inject_a()
            later_arrived = self.wait_for("later X key", lambda: f"KEY {A_X11}" in self.client_log_path.read_text(), timeout=5)
            print(f"DIAG: later key after virtual-keyboard initialization observed={later_arrived}", flush=True)

        self.inject_ctrl_t()
        ctrl_t_arrived = self.wait_for(
            "Ctrl+T with ControlMask", lambda: f"KEY {T_X11} state={CONTROL_MASK}" in self.client_log_path.read_text(), timeout=5)
        self.check("virtual Ctrl+T reaches X client with ControlMask", ctrl_t_arrived,
                   f"expected KEY {T_X11} state={CONTROL_MASK}")

        self.rpc("resize", {"id": window["id"], "w": RESIZED_SIZE[0], "h": RESIZED_SIZE[1]})
        configured = self.wait_for(
            "X configure", lambda: f"CONFIGURE {RESIZED_SIZE[0]} {RESIZED_SIZE[1]}" in self.client_log_path.read_text())
        self.check("X client acknowledges resized geometry", configured,
                   f"expected {RESIZED_SIZE}")
        self.dump_x11_commit_gate("after resize")

        # Resize acknowledgement and wl_surface commit are asynchronous.
        # Poll the actual pixels so a slow-but-correct update is not mistaken
        # for the persistent stale-buffer defect.
        image = None
        rendered_size = None
        deadline = time.monotonic() + 10
        while time.monotonic() < deadline:
            image = self.capture("before-close.png")
            _, red_box = self.color_box(image, CLIENT_COLOR)
            rendered_size = None if not red_box else (red_box[2] - red_box[0], red_box[3] - red_box[1])
            if rendered_size == RESIZED_SIZE:
                break
            time.sleep(0.2)
        self.check("rendered buffer follows resized geometry", rendered_size == RESIZED_SIZE,
                   f"expected {RESIZED_SIZE}, got {rendered_size}")
        blue_count, _ = self.color_box(image, DECORATION_COLOR)
        self.check("decoration pixels present before close", blue_count > 0,
                   f"blue pixels={blue_count}")

        self.rpc("close", {"id": window["id"]})
        exited = self.wait_for("WM_DELETE client exit", lambda: self.client.poll() is not None, timeout=10)
        self.check("WM_DELETE closes X client", exited, f"client status={self.client.poll()}")
        red_after = blue_after = None
        deadline = time.monotonic() + 10
        while time.monotonic() < deadline:
            after = self.capture("after-close.png")
            red_after, _ = self.color_box(after, CLIENT_COLOR)
            blue_after, _ = self.color_box(after, DECORATION_COLOR)
            if red_after == 0 and blue_after == 0:
                break
            time.sleep(0.2)
        self.check("client pixels removed after close", red_after == 0,
                   f"red pixels={red_after}")
        self.check("decoration pixels removed after close", blue_after == 0,
                   f"blue pixels={blue_after}")

    def cleanup(self):
        if self.sock:
            self.sock.close()
        for process in (self.client, self.wm):
            if process and process.poll() is None:
                process.terminate()
        for process in (self.client, self.wm):
            if process:
                try:
                    process.wait(timeout=10)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait()
        self.log.close()
        self.client_log.close()
        if "HAVEL_TEST_ARTIFACTS" not in os.environ:
            shutil.rmtree(self.temp, ignore_errors=True)
        else:
            print(f"ARTIFACTS: {self.artifacts}", flush=True)


def main():
    binary = sys.argv[1] if len(sys.argv) > 1 else "build-pinned/bin/havel-wm"
    probe = Probe(binary)
    try:
        probe.run()
    except Exception as error:
        probe.check("regression harness completed", False, str(error))
    finally:
        probe.cleanup()
    return 1 if probe.failures else 0


if __name__ == "__main__":
    sys.exit(main())
