#!/usr/bin/env python3
"""Test two signed renderer children on an installed disposable four-CPU guest."""
import argparse
from contextlib import ExitStack
import hashlib
from pathlib import Path
import socket
import subprocess

import boot_image
import guest_cpu_frame
from tls_fixture import certificates, context
from importlib.util import module_from_spec, spec_from_file_location

ROOT = Path(__file__).resolve().parents[1]


def load(name, path):
    spec = spec_from_file_location(name, ROOT / path)
    module = module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("evidence", type=Path)
    parser.add_argument("--disk", type=Path, required=True)
    parser.add_argument("--elf", type=Path, required=True)
    args = parser.parse_args()
    keep = args.evidence.resolve()
    keep.mkdir(parents=True, exist_ok=False)
    boot_image.verify(args.disk, args.elf)
    ns = load("browser_smoke", "tools/netsurf-smoke.py")
    headless = load("renderer_vm", "tools/headless-smoke.py")
    login = load("renderer_login", "tools/login-session-smoke.py")
    inputs = load("renderer_input", "deploy/distributor/validation-input.py")
    terminal = load("renderer_terminal", "deploy/distributor/validation-terminal.py")
    load("renderer_accel", "deploy/distributor/validation-accelerator.py").install(headless)
    inputs.install(headless.Machine)
    source = ROOT / "userland/sunbeam"
    payload = keep / "payload"
    base = payload / "usr/share/zenith"
    image = base / "native/renderer-probe.elf"
    image.parent.mkdir(parents=True)
    assets = base / "renderer-probe"
    assets.mkdir()
    (assets / "test.txt").write_text("Asset")
    subprocess.run(["gcc", "-nostdlib", "-static", "-fno-pie", "-no-pie", "-mno-red-zone",
                    "-ffreestanding", "-fno-builtin", "-fno-stack-protector", "-Os", "-Wall", "-Werror",
                    "-I", ROOT / "userland/include", "-Wl,-T," + str(source / "link.ld"), "-Wl,--build-id=none",
                    source / "start.s", ROOT / "tools/fixtures/renderer-probe.c", "-o", image], check=True)
    project = ROOT / "tools/Zenith.PackageTool"
    subprocess.run(["dotnet", "build", project, "-c", "Release", "--nologo"], check=True)
    tool = ["dotnet", project / "bin/Release/net10.0/Zenith.PackageTool.dll"]
    bundle, keys, served = keep / "bundle", keep / "keys", keep / "served"
    served.mkdir()
    subprocess.run([*tool, "keygen", keys], check=True)
    subprocess.run([*tool, "build-native", "renderer-probe", "0.1.0", payload, bundle], check=True)
    manifest = bundle / "manifest.tsv"
    content = manifest.read_text()
    with manifest.open("w") as out:
        out.write(content.replace("requires\tzenith-base\t0.1\n", "requires\tzenith-base\t0.1\n"
            "requires\tzenith-native-graphics-abi\t1.0\nrequires\tzenith-native-interactive-abi\t1.0\n"
            "requires\tzenith-native-renderer-abi\t1.0\nrequires\tzenith-native-large-abi\t1.0\n"
            "requires\tzenith-native-network-abi\t1.0\nrequires\tzenith-native-parallel-web-abi\t1.0\n"))
    subprocess.run([*tool, "seal", bundle, keys / "private.pem", served / "probe.zpk"], check=True)
    key = (keys / "public.pem").read_bytes()
    (served / "key").write_bytes(key)
    ca, fingerprint = certificates(keep / "tls")
    (served / "test-ca.pem").write_bytes(ca)
    net = ["-netdev", "user,id=net0", "-device", "e1000e,netdev=net0"]
    with ExitStack() as stack:
        peer = stack.enter_context(socket.socket())
        peer.bind(("127.0.0.1", 0))
        peer.listen(1)
        peer.settimeout(60)
        (served / "s").write_text(f"native run renderer-probe {peer.getsockname()[1]} | logger; echo R_STATUS=$? | logger\n")
        origin = ns.start_server(stack, served, [])
        setup = headless.Machine(keep / "setup", disk=args.disk, argument="session=headless", network=net)
        with ExitStack() as running:
            running.callback(setup.stop)
            if not setup.wait("headless ready") or not setup.wait("network: online address=10.0.2.15"):
                raise RuntimeError("headless fixture did not start")
            commands = [f"recovery fetch --kernel --replace {origin}/{f} /root/{f}" for f in ("key", "probe.zpk", "s", "test-ca.pem")]
            commands.extend(["pkg trust /root/key " + hashlib.sha256(key).hexdigest(), "pkg install /root/probe.zpk",
                             "tls trust /root/test-ca.pem " + fingerprint, "echo 10.0.2.2 mirror.home >> /etc/hosts",
                             "echo Document > /root/renderer-document"])
            for index, command in enumerate(commands):
                offset = len(setup.log())
                label = "R_SETUP" + str(index)
                setup.send(command + "; echo " + label + "=$? | logger\r")
                if not setup.wait("user: " + label + "=0", offset):
                    raise RuntimeError(label + " failed; see " + str(setup.serial))
            setup.send("poweroff\r")
            if not setup.wait("all filesystems unmounted") or setup.process.wait(timeout=30):
                raise RuntimeError("setup shutdown")
        monitor = keep / "monitor.sock"
        guest = headless.Machine(keep / "desktop", disk=setup.disk, argument="session=de smp=native", cpus=4,
                                 network=net + ["-device", "virtio-gpu-pci", "-device", "virtio-keyboard-pci"], monitor=monitor)
        stack.callback(guest.stop)
        if not guest.wait("desktop ready (installed)"):
            raise RuntimeError("desktop failed to start")
        mouse = inputs.RenderedMouse(monitor, inputs.monitor_text)
        try:
            guest_cpu_frame.prompt(mouse, terminal, timeout=4)
        except RuntimeError:
            inputs.monitor_text(monitor, "sendkey ctrl-alt-shift-t 50")
            guest_cpu_frame.prompt(mouse, terminal)
        offset = len(guest.log())
        login.monitor_type(monitor, "sh /root/s\n")
        raw, _ = peer.accept()
        with raw:
            raw.settimeout(15)
            if raw.recv(1, socket.MSG_PEEK) != b"\x16":
                raise RuntimeError("expected renderer TLS ClientHello")
            # The peer holds its first TLS response until the coordinator completes
            # fresh filesystem reads. A fast pre-handshake read cannot qualify it.
            for _ in range(3):
                if not guest.wait("user: RENDERER_VFS_READY", len(guest.log()), 10):
                    raise RuntimeError("pending TLS handshake blocked another process's filesystem service")
            with context(keep / "tls").wrap_socket(raw, server_side=True):
                pass
        if not guest.wait("user: R_STATUS=", offset, 180):
            raise RuntimeError("renderer probe timed out; see " + str(guest.serial))
        if not guest.wait("user: RENDERER_GUEST_PASS", offset, 1) or not guest.wait("user: R_STATUS=0", offset, 1):
            raise RuntimeError("renderer probe failed; see " + str(guest.serial))
        guest_cpu_frame.prompt(mouse, terminal)
        login.monitor_type(monitor, "poweroff\n")
        if not guest.wait("all filesystems unmounted") or guest.process.wait(timeout=30):
            raise RuntimeError("renderer desktop shutdown")
        print("PASS two independent child PIDs, private heap growth, FIFO, signed resources, document grant/revocation, "
              "GUI restrictions, child exit, concurrent file service and verified TLS")


if __name__ == "__main__":
    main()
