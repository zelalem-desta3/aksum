#!/usr/bin/env python3
"""AKSUM OS 0.3 — Live QEMU BIOS + UEFI + Persistence + Multitasking + e1000 + Ring-3 Verification."""
import os
import subprocess
import sys
import time

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
ISO_ROOT = "/tmp/iso_root_03"
ISO_PATH = os.path.join(ROOT, "os/target/aksum-os-0.3-bootable.iso")
DISK_PATH = os.path.join(ROOT, "os/target/aksum-disk-0.3.img")
KERNEL_ELF = os.path.join(ROOT, "os/target/aksum-kernel.elf")
LIMINE_CONF = os.path.join(ROOT, "os/limine.conf")
LIMINE_DIR = "/tmp/limine"
OVMF_CODE = "/usr/share/OVMF/OVMF_CODE.fd"
LOG_DIR = os.path.join(ROOT, "os/target/logs_03")


def build_hybrid_iso():
    subprocess.run(["rm", "-rf", ISO_ROOT], check=True)
    os.makedirs(f"{ISO_ROOT}/boot/limine", exist_ok=True)
    os.makedirs(f"{ISO_ROOT}/EFI/BOOT", exist_ok=True)
    os.makedirs(f"{ISO_ROOT}/apps", exist_ok=True)
    os.makedirs(LOG_DIR, exist_ok=True)

    subprocess.run(["cp", KERNEL_ELF, f"{ISO_ROOT}/boot/"], check=True)
    subprocess.run(["cp", LIMINE_CONF, f"{ISO_ROOT}/boot/limine/"], check=True)
    for f in ("limine-bios.sys", "limine-bios-cd.bin", "limine-uefi-cd.bin"):
        subprocess.run(["cp", f"{LIMINE_DIR}/{f}", f"{ISO_ROOT}/boot/limine/"], check=True)
    subprocess.run(["cp", f"{LIMINE_DIR}/BOOTX64.EFI", f"{ISO_ROOT}/EFI/BOOT/"], check=True)
    for app in ("selam_demo", "system_info", "memory_test", "process_test", "file_test", "network_test"):
        src = os.path.join(ROOT, f"os/userspace/build/{app}.elf")
        if os.path.exists(src):
            subprocess.run(["cp", src, f"{ISO_ROOT}/apps/"], check=True)

    subprocess.run([
        "xorriso", "-as", "mkisofs",
        "-b", "boot/limine/limine-bios-cd.bin",
        "-no-emul-boot", "-boot-load-size", "4", "-boot-info-table",
        "--efi-boot", "boot/limine/limine-uefi-cd.bin",
        "-efi-boot-part", "--efi-boot-image", "--protective-msdos-label",
        ISO_ROOT, "-o", ISO_PATH
    ], check=True, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
    subprocess.run(["limine", "bios-install", ISO_PATH], check=True, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
    print(f"[ISO] Built bootable hybrid BIOS+UEFI ISO: {ISO_PATH} ({os.path.getsize(ISO_PATH)} bytes)")


def run_qemu_session(name, commands, uefi=False, timeout_s=18):
    cmd = [
        "qemu-system-x86_64",
        "-machine", "pc",
        "-cpu", "qemu64",
        "-m", "256M",
        "-cdrom", ISO_PATH,
        "-drive", f"file={DISK_PATH},format=raw,if=ide,index=0,media=disk",
        "-netdev", "user,id=n0",
        "-device", "e1000,netdev=n0",
        "-serial", "stdio",
        "-display", "none",
        "-no-reboot",
    ]
    if uefi:
        cmd += ["-bios", OVMF_CODE]

    proc = subprocess.Popen(
        cmd,
        stdin=subprocess.PIPE,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
    )
    os.set_blocking(proc.stdout.fileno(), False)
    buf = bytearray()
    start = time.time()
    prompt_seen = False
    cmd_idx = 0
    last_send = 0.0

    while time.time() - start < timeout_s:
        try:
            chunk = proc.stdout.read(4096)
            if chunk:
                buf.extend(chunk)
        except BlockingIOError:
            pass

        text = buf.decode("utf-8", errors="replace")
        if not prompt_seen and "aksum> " in text:
            prompt_seen = True
            last_send = time.time() - 0.5

        if prompt_seen and cmd_idx < len(commands) and (time.time() - last_send) >= 0.45:
            line = commands[cmd_idx] + "\n"
            try:
                proc.stdin.write(line.encode("utf-8"))
                proc.stdin.flush()
            except BrokenPipeError:
                break
            cmd_idx += 1
            last_send = time.time()

        if proc.poll() is not None:
            try:
                rest = proc.stdout.read()
                if rest:
                    buf.extend(rest)
            except Exception:
                pass
            break
        time.sleep(0.05)

    if proc.poll() is None:
        proc.terminate()
        try:
            proc.wait(timeout=3)
        except subprocess.TimeoutExpired:
            proc.kill()

    output = buf.decode("utf-8", errors="replace")
    log_path = os.path.join(LOG_DIR, f"{name}.log")
    with open(log_path, "w", encoding="utf-8") as f:
        f.write(output)
    print(f"\n=== {name.upper()} (rc={proc.returncode}, bytes={len(output)}, log={log_path}) ===")
    print(output)
    return output


def main():
    build_hybrid_iso()
    # Create fresh 2 MiB raw persistent ATA disk image
    if os.path.exists(DISK_PATH):
        os.remove(DISK_PATH)
    with open(DISK_PATH, "wb") as f:
        f.truncate(2 * 1024 * 1024)

    # Boot 1 (BIOS): full interactive feature test + write persistent file + poweroff
    bios1 = run_qemu_session("bios_boot1", [
        "help",
        "version",
        "mem",
        "pci",
        "net",
        "pwd",
        "run process_test",
        "proc",
        "run system_info",
        "run memory_test",
        "run file_test",
        "run selam_demo",
        "run ring3_test",
        "run fault_test",
        "echo PERSISTED-FROM-BOOT1 > /persist.txt",
        "ls",
        "cat /persist.txt",
        "arp",
        "ping",
        "udp",
        "sync",
        "exit",
    ], uefi=False, timeout_s=22)

    # Boot 2 (BIOS after full shutdown): verify /persist.txt survived VM restart!
    bios2 = run_qemu_session("bios_boot2_persist", [
        "ls",
        "cat /persist.txt",
        "exit",
    ], uefi=False, timeout_s=12)

    # Boot 3 (UEFI / OVMF): verify UEFI boot + persistence + shell + multitasking!
    uefi1 = run_qemu_session("uefi_boot1", [
        "version",
        "cat /persist.txt",
        "run process_test",
        "ping",
        "exit",
    ], uefi=True, timeout_s=20)

    checks = {
        "G1_BIOS_boot": "[AKSUM OS 0.3.0] READY" in bios1,
        "G2_UEFI_boot": "[AKSUM OS 0.3.0] READY" in uefi1,
        "G3_Interactive_shell": "aksum> " in bios1 and "Commands:" in bios1,
        "G4_Preemptive_3procs": "process_test delta:" in bios1 and "[PASS]" in bios1.split("process_test delta:")[1][:120],
        "G5_Ring3_fault_isolation": "[RING3-ISOLATED] Exception vec=14" in bios1 and "[ISOLATION]" in bios1 and "[PASS]" in bios1.split("[ISOLATION]")[1][:120],
        "G6_Ring3_valid_exec": "R3OK" in bios1 and "exit_code=42 [PASS]" in bios1,
        "G7_FS_rw": "[PASS] file_test: VFS R/W + AKFS disk flush OK" in bios1,
        "G8_Persist_across_restart": "PERSISTED-FROM-BOOT1" in bios2 and "PERSISTED-FROM-BOOT1" in uefi1,
        "G9_Shell_commands": "AKSUM OS 0.3.0" in bios1 and "PMM free=" in bios1 and "Heap used=" in bios1,
        "G10_Net_ARP_ICMP_UDP": "ARP 10.0.2.2 is at" in bios1 and "icmp_seq=1 [PASS]" in bios1 and "UDP datagram sent" in bios1,
    }
    print("\n=== AKSUM OS 0.3 LIVE VM GATE SUMMARY ===")
    failed = 0
    for k, ok in checks.items():
        print(f"  {k}: {'PASS' if ok else 'FAIL'}")
        if not ok:
            failed += 1
    sys.exit(failed)


if __name__ == "__main__":
    main()
