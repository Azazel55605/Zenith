#!/usr/bin/env python3
"""Exercise signed Nebula tabs in a four-vCPU Zenith guest using a retained installed test disk."""

import argparse
import http.server
import json
import re
import sys
import threading
import time
from contextlib import ExitStack
from io import BytesIO
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
from importlib.util import module_from_spec, spec_from_file_location

import boot_image
from guest_cpu_frame import prompt


def load(name, path):
    spec = spec_from_file_location(name, ROOT / path)
    mod = module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def test(keep, disk, elf, baseline):
    boot_image.verify(disk, elf)
    keep.mkdir(parents=True, exist_ok=False)
    headless = load("renderer_vm", "tools/headless-smoke.py")
    login = load("renderer_login", "tools/login-session-smoke.py")
    inputs = load("renderer_input", "deploy/distributor/validation-input.py")
    terminal = load("renderer_terminal", "deploy/distributor/validation-terminal.py")
    load("renderer_accel", "deploy/distributor/validation-accelerator.py").install(
        headless
    )
    inputs.install(headless.Machine)
    slow_started, release = threading.Event(), threading.Event()
    requests = []

    class Site(http.server.BaseHTTPRequestHandler):
        def log_message(self, *args):
            pass

        def do_GET(self):
            requests.append(self.path)
            if self.path == "/slow":
                slow_started.set()
                release.wait(160)
            swatch = "194f7a" if self.path == "/slow" else "278759"
            body = (
                "<!doctype html><title>Renderer " + self.path[1:] + "</title><style>"
                "body{margin:0}div{height:400px;padding:20px;color:white;background:#"
                + swatch
                + "}p{height:500px;margin:0;background:#965173}</style>"
                "<div>First screen</div><p>Second screen</p>"
            ).encode()
            self.send_response(200)
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Content-Type", "text/html")
            self.end_headers()
            try:
                self.wfile.write(body)
            except (ConnectionResetError, BrokenPipeError):
                pass

    with ExitStack() as stack:
        server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Site)
        threading.Thread(target=server.serve_forever, daemon=True).start()
        stack.callback(server.server_close)
        stack.callback(server.shutdown)
        stack.callback(release.set)
        monitor = keep / "ui.sock"
        m = headless.Machine(
            keep / "vm",
            disk=disk,
            argument="session=de smp=native",
            monitor=monitor,
            cpus=4,
            network=[
                "-netdev",
                "user,id=net0",
                "-device",
                "e1000e,netdev=net0",
                "-device",
                "virtio-gpu-pci",
                "-device",
                "virtio-keyboard-pci",
                "-device",
                "virtio-mouse-pci",
            ],
        )
        stack.callback(m.stop)
        mouse = inputs.RenderedMouse(monitor, inputs.monitor_text)
        url = f"http://10.0.2.2:{server.server_port}"

        def key(k):
            inputs.monitor_text(monitor, "sendkey " + k + " 40")

        def type_text(text):
            login.monitor_type(monitor, text)

        def require(marker, offset=0, timeout=80):
            if not m.wait(marker, offset, timeout):
                raise RuntimeError("Missing " + marker)

        def swatch(color, name, timeout=40):
            start = time.monotonic()
            expected = bytes.fromhex(color) * 32
            path = keep / (name + ".ppm")
            while time.monotonic() < start + timeout:
                frame = Image.open(BytesIO(mouse.capture(path))).convert("RGB")
                if frame.tobytes().count(expected) > 550:
                    return time.monotonic() - start
                time.sleep(0.08)
            raise RuntimeError("No rendered " + name + " at " + str(path))

        def terminal_prompt():
            try:
                prompt(mouse, terminal, timeout=3)
            except RuntimeError:
                key("ctrl-alt-shift-t")
                prompt(mouse, terminal, timeout=40)

        def shell(text, marker):
            off = len(m.log())
            type_text(text + "; echo " + marker + " | logger\n")
            require("user: " + marker, off, 30)
            return m.log()[off:]

        def focused_tab(number):
            key("alt-tab")
            key("ctrl-" + str(number))

        require("desktop ready (installed)")
        terminal_prompt()
        initial = shell("top | logger", "R_BASELINE")
        off = len(m.log())
        type_text("native run netsurf " + url + "/front | logger\n")
        require("NETSURF_READY", off)
        swatch("278759", "foreground")
        key("ctrl-t")
        key("ctrl-l")
        type_text(url + "/slow\n")
        if not slow_started.wait(30):
            raise RuntimeError("Second tab did not start its document")
        if baseline:
            # The single-process browser is allowed to finish a blocking read.
            # Observe whether it can already switch and paint before that.
            timer = threading.Timer(6, release.set)
            timer.start()
            stack.callback(timer.cancel)
        started = time.monotonic()
        key("ctrl-1")
        swatch("278759", "first-tab-back")
        key("pgdn")
        swatch("965173", "foreground-scroll")
        elapsed = time.monotonic() - started
        overlap = not release.is_set()
        if not overlap and not baseline:
            raise RuntimeError("Held response already released")
        print(
            f"Foreground tab switch and Page Down paint in {elapsed:.3f}s; response still held={overlap}",
            flush=True,
        )
        terminal_prompt()
        processes = shell("ps | logger", "R_PROCESS_LIST")
        pids = sorted(
            {
                int(pid)
                for pid in re.findall(
                    r"(\d+) 0 (?:waiting|running|starting) - netsurf(?:\s|$)", processes
                )
            }
        )
        if len(pids) != (1 if baseline else 3):
            raise RuntimeError(
                "Unexpected active browser PID count; see " + str(m.serial)
            )
        stats = shell("ps --cpu | logger; top | logger", "R_METRICS")
        print("PASS protected browser PIDs", pids, flush=True)
        if baseline:
            release.set()
            focused_tab(1)
        else:
            # A new signed browser was launched in this disposable guest, then its
            # first and second renderers in that order. Cancel the held worker only.
            shell("kill " + str(pids[-1]), "R_CANCEL")
            release.set()
            focused_tab(1)
            key("home")
            swatch("278759", "surviving-tab")
            key("ctrl-2")
            key("ctrl-r")
            swatch("194f7a", "reloaded-tab")
            print("PASS tab retirement, independent survivor and reload", flush=True)
        key("ctrl-q")
        terminal_prompt()
        type_text("poweroff\n")
        require("all filesystems unmounted")
        if m.process.wait(timeout=30) != 0:
            raise RuntimeError("Guest shutdown failed")
        (keep / "results.json").write_text(
            json.dumps(
                {
                    "four_vcpus": True,
                    "baseline": baseline,
                    "pids": pids,
                    "paint_before_response": overlap,
                    "switch_and_scroll_seconds": round(elapsed, 4),
                    "requests": requests,
                    "memory_cpu_samples": [
                        line.strip()
                        for msg in (initial, stats)
                        for line in msg.splitlines()
                        if "MiB used" in line
                        or "in use of" in line
                        or " netsurf" in line
                    ],
                },
                indent=2,
            )
            + "\n"
        )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("evidence", type=Path)
    parser.add_argument("--disk", type=Path, required=True)
    parser.add_argument("--elf", type=Path, required=True)
    parser.add_argument(
        "--baseline",
        action="store_true",
        help="Measure the earlier single-process signed browser",
    )
    args = parser.parse_args()
    test(
        args.evidence.resolve(), args.disk.resolve(), args.elf.resolve(), args.baseline
    )
