#!/usr/bin/env python3
"""Live QEMU PS/2 keyboard, PS/2 mouse, and framebuffer pixel verification (BIOS + UEFI)."""

import hashlib
import os
import re
import socket
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
ISO = ROOT / "target" / "aksum-os.iso"
OVMF = "/usr/share/OVMF/OVMF_CODE.fd"


def sha256_file(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def hmp_cmd(sock_path: Path, cmd: str, wait_s: float = 0.08) -> str:
    with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as s:
        s.settimeout(5.0)
        s.connect(str(sock_path))
        try:
            s.recv(4096)
        except Exception:
            pass
        s.sendall((cmd + "\n").encode("ascii"))
        time.sleep(wait_s)
        data = b""
        s.settimeout(0.3)
        try:
            while True:
                chunk = s.recv(4096)
                if not chunk:
                    break
                data += chunk
        except Exception:
            pass
        return data.decode("utf-8", errors="replace")


def send_ps2_text(sock_path: Path, text: str):
    key_map = {
        " ": "spc",
        "\n": "ret",
        "-": "minus",
        "_": "shift-minus",
        ".": "dot",
        "/": "slash",
        ">": "shift-dot",
        "<": "shift-comma",
        "=": "equal",
        "\b": "backspace",
    }
    for ch in text:
        if ch in key_map:
            key = key_map[ch]
        elif "A" <= ch <= "Z":
            key = f"shift-{ch.lower()}"
        else:
            key = ch
        hmp_cmd(sock_path, f"sendkey {key}", wait_s=0.05)


def parse_input_line(text: str):
    # Match latest input diagnostic block emitted by `shell_print_input_status()`
    irq1 = re.findall(r"irq1=(\d+)", text)
    irq12 = re.findall(r"irq12=(\d+)", text)
    pkts = re.findall(r"pkts=(\d+)", text)
    cursor = re.findall(r"x=(\d+)\s+y=(\d+)", text)
    mouse_pres = re.findall(r"present=(\d+)", text)
    if not (irq1 and irq12 and pkts and cursor and mouse_pres):
        return None
    return {
        "irq1": int(irq1[-1]),
        "irq12": int(irq12[-1]),
        "pkts": int(pkts[-1]),
        "x": int(cursor[-1][0]),
        "y": int(cursor[-1][1]),
        "mouse_present": int(mouse_pres[-1]),
    }


def run_mode(mode: str, timeout_s: float = 45.0):
    with tempfile.TemporaryDirectory(prefix=f"aksum_input_{mode}_") as td:
        td_path = Path(td)
        sock_path = td_path / "mon.sock"
        ppm_before = td_path / "before.ppm"
        ppm_after = td_path / "after.ppm"
        ppm_typed = td_path / "typed.ppm"

        cmd = [
            "qemu-system-x86_64",
            "-m", "512M",
            "-smp", "2",
            "-display", "none",
            "-vga", "std",
            "-serial", "stdio",
            "-monitor", f"unix:{sock_path},server,nowait",
            "-no-reboot",
            "-cdrom", str(ISO),
        ]
        if mode == "uefi":
            cmd.extend(["-bios", OVMF])

        proc = subprocess.Popen(
            cmd,
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            bufsize=1,
        )
        chunks = []
        lock = threading.Lock()

        def reader():
            try:
                while True:
                    ch = proc.stdout.read(1)
                    if not ch:
                        break
                    with lock:
                        chunks.append(ch)
            except Exception:
                pass

        t = threading.Thread(target=reader, daemon=True)
        t.start()

        def get_out() -> str:
            with lock:
                return "".join(chunks)

        def wait_for(substr: str, start_idx: int, limit_s: float) -> bool:
            t0 = time.time()
            while time.time() - t0 < limit_s:
                if substr in get_out()[start_idx:]:
                    return True
                if proc.poll() is not None:
                    return False
                time.sleep(0.05)
            return False

        try:
            # Wait for monitor socket
            t0 = time.time()
            while not sock_path.exists() and time.time() - t0 < 10:
                time.sleep(0.05)
            if not sock_path.exists():
                return False, "monitor socket did not appear", get_out()

            # Wait for kernel shell prompt
            if not wait_for("aksum> ", 0, timeout_s):
                return False, "timed out waiting for aksum> prompt", get_out()

            out_boot = get_out()
            if "mouse_present=1" not in out_boot:
                return False, "PS/2 mouse not reported present at boot", out_boot
            if "[FB] GUI active" not in out_boot:
                return False, "Framebuffer GUI not reported active at boot", out_boot

            # Screenshot before any mouse/keyboard input
            hmp_cmd(sock_path, f"screendump {ppm_before}", wait_s=0.3)

            # Step 1: Inject real PS/2 keyboard command `input\n`
            idx1 = len(get_out())
            send_ps2_text(sock_path, "input\n")
            if not wait_for("aksum> ", idx1, 15):
                return False, "PS/2 keyboard `input` command did not return prompt", get_out()
            snap1 = parse_input_line(get_out()[idx1:])
            if not snap1:
                return False, f"could not parse first `input` output: {get_out()[idx1:]!r}", get_out()

            # Screenshot after typing `input`
            hmp_cmd(sock_path, f"screendump {ppm_typed}", wait_s=0.3)

            # Step 2: Inject real PS/2 mouse movement + left button press & release
            for _ in range(4):
                hmp_cmd(sock_path, "mouse_move 25 -15", wait_s=0.06)
            hmp_cmd(sock_path, "mouse_button 1", wait_s=0.08)
            hmp_cmd(sock_path, "mouse_button 0", wait_s=0.08)
            time.sleep(0.25)

            # Screenshot after mouse move/click
            hmp_cmd(sock_path, f"screendump {ppm_after}", wait_s=0.3)

            # Step 3: Query `input` again over PS/2 keyboard
            idx2 = len(get_out())
            send_ps2_text(sock_path, "input\n")
            if not wait_for("aksum> ", idx2, 15):
                return False, "second PS/2 keyboard `input` command did not return prompt", get_out()
            snap2 = parse_input_line(get_out()[idx2:])
            if not snap2:
                return False, f"could not parse second `input` output: {get_out()[idx2:]!r}", get_out()

            # Check assertions
            errors = []
            if snap1["irq1"] <= 0:
                errors.append(f"expected irq1 > 0 after sendkey, got {snap1['irq1']}")
            if snap2["irq12"] <= 0:
                errors.append(f"expected irq12 > 0 after mouse_move/click, got {snap2['irq12']}")
            if snap2["pkts"] <= 0:
                errors.append(f"expected pkts > 0 after mouse_move/click, got {snap2['pkts']}")
            if (snap2["x"], snap2["y"]) == (snap1["x"], snap1["y"]):
                errors.append(f"cursor did not move: stayed at ({snap2['x']},{snap2['y']})")
            if snap2["x"] <= snap1["x"] or snap2["y"] >= snap1["y"]:
                errors.append(
                    f"unexpected cursor direction: ({snap1['x']},{snap1['y']}) -> ({snap2['x']},{snap2['y']})"
                )

            fb_typed_changed = False
            fb_mouse_changed = False
            if ppm_before.exists() and ppm_typed.exists() and ppm_after.exists():
                h_before = sha256_file(ppm_before)
                h_typed = sha256_file(ppm_typed)
                h_after = sha256_file(ppm_after)
                fb_typed_changed = h_before != h_typed
                fb_mouse_changed = h_typed != h_after
                if not fb_typed_changed:
                    errors.append("framebuffer pixels did NOT change after PS/2 keyboard typing")
                if not fb_mouse_changed:
                    errors.append("framebuffer pixels did NOT change after PS/2 mouse movement")
            else:
                errors.append("missing QEMU screendump PPM files")

            # Clean shutdown via PS/2 keyboard `poweroff`
            send_ps2_text(sock_path, "poweroff\n")
            try:
                proc.wait(timeout=8)
            except Exception:
                proc.kill()
                proc.wait(timeout=3)

            detail = (
                f"before=({snap1['x']},{snap1['y']}) irq1={snap1['irq1']} "
                f"-> after=({snap2['x']},{snap2['y']}) irq1={snap2['irq1']} "
                f"irq12={snap2['irq12']} pkts={snap2['pkts']} "
                f"fb_typed={fb_typed_changed} fb_mouse={fb_mouse_changed}"
            )
            if errors:
                return False, detail + " | ERRORS: " + "; ".join(errors), get_out()
            return True, detail, get_out()
        finally:
            if proc.poll() is None:
                proc.kill()
                proc.wait(timeout=3)


def main():
    modes = sys.argv[1:] if len(sys.argv) > 1 else ["bios", "uefi"]
    if not ISO.exists():
        print(f"[FAIL] Missing ISO: {ISO}")
        return 1
    all_ok = True
    for m in modes:
        ok, detail, log = run_mode(m)
        status = "PASS" if ok else "FAIL"
        print(f"[{status}] QEMU live PS/2 input ({m.upper()}): {detail}")
        if not ok:
            all_ok = False
            tail = "\n".join(log.splitlines()[-35:])
            print(f"--- tail ({m}) ---\n{tail}\n--- end tail ---")
    return 0 if all_ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
