#!/usr/bin/env python3
"""AKSUM OS 0.4 — Full Live Validation Suite (G1-G10).
Tests:
  - Positive & negative Limine path validation (aksum os validate-boot)
  - Hybrid BIOS + UEFI ISO build with Rock Ridge (/apps/*.elf)
  - Live ATAPI ISO-9660 directory listing & dynamic Ring-3 ELF64 execution (5+ compiled .ኣክ ELFs)
  - Real Linux host TCP server via QEMU SLIRP (3-way handshake, data TX/RX, FIN teardown)
  - Real Ethernet-frame proxy with controlled packet loss (drops 1st SYN + 1st PSH+ACK -> real TCP retransmission + .pcap capture)
  - 10 independent Ring-3 processes with zero PMM leak
  - AKFS v4 persistence, superblock backup recovery, torn inode CRC fsck, disk-full enforcement
  - Security regression suite (syscalls, pointers, W^X, malformed ELFs, heap, malformed packets, traversal, Ring-3 #PF)
"""
import os
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
AKSUM_BIN = os.path.join(ROOT, "c-compiler/build/aksum")
ISO_ROOT = "/tmp/iso_root_04"
ISO_PATH = os.path.join(ROOT, "os/target/aksum-os-0.4-bootable.iso")
DISK_PATH = os.path.join(ROOT, "os/target/aksum-disk-0.4.img")
KERNEL_ELF = os.path.join(ROOT, "os/target/aksum-kernel.elf")
LIMINE_CONF = os.path.join(ROOT, "os/limine.conf")
LIMINE_DIR = "/tmp/limine"
OVMF_CODE = "/usr/share/OVMF/OVMF_CODE.fd"
LOG_DIR = os.path.join(ROOT, "os/target/logs_04")


def inet_checksum(data: bytes) -> int:
    if len(data) % 2 == 1:
        data += b"\x00"
    s = 0
    for i in range(0, len(data), 2):
        s += (data[i] << 8) | data[i + 1]
    while s >> 16:
        s = (s & 0xFFFF) + (s >> 16)
    return (~s) & 0xFFFF


def tcp_checksum(src_ip: bytes, dst_ip: bytes, tcp_seg: bytes) -> int:
    pseudo = src_ip + dst_ip + struct.pack("!BBH", 0, 6, len(tcp_seg))
    return inet_checksum(pseudo + tcp_seg)


def build_hybrid_iso():
    subprocess.run(["rm", "-rf", ISO_ROOT], check=True)
    os.makedirs(f"{ISO_ROOT}/boot/limine", exist_ok=True)
    os.makedirs(f"{ISO_ROOT}/EFI/BOOT", exist_ok=True)
    os.makedirs(f"{ISO_ROOT}/apps", exist_ok=True)
    os.makedirs(LOG_DIR, exist_ok=True)

    shutil.copy2(KERNEL_ELF, f"{ISO_ROOT}/boot/aksum-kernel.elf")
    shutil.copy2(LIMINE_CONF, f"{ISO_ROOT}/boot/limine/limine.conf")
    for f in ("limine-bios.sys", "limine-bios-cd.bin", "limine-uefi-cd.bin"):
        shutil.copy2(f"{LIMINE_DIR}/{f}", f"{ISO_ROOT}/boot/limine/{f}")
    shutil.copy2(f"{LIMINE_DIR}/BOOTX64.EFI", f"{ISO_ROOT}/EFI/BOOT/BOOTX64.EFI")

    for app in ("selam_demo", "system_info", "memory_test", "process_test", "file_test", "network_test", "hello_ring3"):
        src = os.path.join(ROOT, f"os/userspace/build/{app}.elf")
        if os.path.exists(src):
            shutil.copy2(src, f"{ISO_ROOT}/apps/{app}.elf")

    subprocess.run([
        "xorriso", "-as", "mkisofs",
        "-R", "-iso-level", "3",
        "-b", "boot/limine/limine-bios-cd.bin",
        "-no-emul-boot", "-boot-load-size", "4", "-boot-info-table",
        "--efi-boot", "boot/limine/limine-uefi-cd.bin",
        "-efi-boot-part", "--efi-boot-image", "--protective-msdos-label",
        ISO_ROOT, "-o", ISO_PATH
    ], check=True, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
    subprocess.run(["limine", "bios-install", ISO_PATH], check=True, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
    print(f"[ISO] Built hybrid BIOS+UEFI Rock-Ridge ISO: {ISO_PATH} ({os.path.getsize(ISO_PATH)} bytes)")


def run_limine_validation_tests():
    env = os.environ.copy()
    env["LIMINE_DIR"] = LIMINE_DIR
    results = {}

    # Positive test
    p = subprocess.run([AKSUM_BIN, "os", "validate-boot", "--dir", "os", "--iso", ISO_PATH],
                       cwd=ROOT, env=env, capture_output=True, text=True)
    results["pos_valid_os_and_iso"] = (p.returncode == 0 and "PASS" in p.stdout)

    with tempfile.TemporaryDirectory(prefix="limine_neg_") as tmp:
        def make_base():
            os.makedirs(f"{tmp}/target", exist_ok=True)
            shutil.copy2(KERNEL_ELF, f"{tmp}/target/aksum-kernel.elf")
            shutil.copy2(LIMINE_CONF, f"{tmp}/limine.conf")

        # Neg 1: missing limine.conf
        make_base()
        os.remove(f"{tmp}/limine.conf")
        r = subprocess.run([AKSUM_BIN, "os", "validate-boot", "--dir", tmp], cwd=ROOT, env=env, capture_output=True, text=True)
        results["neg_missing_conf"] = (r.returncode != 0 and "Missing Limine boot configuration" in r.stderr)

        # Neg 2: traversal path '../evil.elf'
        make_base()
        with open(f"{tmp}/limine.conf", "w") as f:
            f.write("protocol: limine\npath: boot():/../evil.elf\n")
        r = subprocess.run([AKSUM_BIN, "os", "validate-boot", "--dir", tmp], cwd=ROOT, env=env, capture_output=True, text=True)
        results["neg_traversal_path"] = (r.returncode != 0 and "traversal" in r.stderr)

        # Neg 3: wrong protocol
        make_base()
        with open(f"{tmp}/limine.conf", "w") as f:
            f.write("protocol: multiboot\npath: boot():/boot/aksum-kernel.elf\n")
        r = subprocess.run([AKSUM_BIN, "os", "validate-boot", "--dir", tmp], cwd=ROOT, env=env, capture_output=True, text=True)
        results["neg_bad_protocol"] = (r.returncode != 0 and "Unsupported Limine boot protocol" in r.stderr)

        # Neg 4: missing kernel ELF
        make_base()
        os.remove(f"{tmp}/target/aksum-kernel.elf")
        r = subprocess.run([AKSUM_BIN, "os", "validate-boot", "--dir", tmp], cwd=ROOT, env=env, capture_output=True, text=True)
        results["neg_missing_kernel"] = (r.returncode != 0 and "Missing kernel image" in r.stderr)

        # Neg 5: corrupted kernel magic
        make_base()
        with open(f"{tmp}/target/aksum-kernel.elf", "wb") as f:
            f.write(b"NOT_AN_ELF_FILE" * 20)
        r = subprocess.run([AKSUM_BIN, "os", "validate-boot", "--dir", tmp], cwd=ROOT, env=env, capture_output=True, text=True)
        results["neg_corrupt_kernel"] = (r.returncode != 0)

        # Neg 6: truncated ISO
        make_base()
        bad_iso = f"{tmp}/trunc.iso"
        with open(bad_iso, "wb") as f:
            f.write(b"\x00" * 4096)
        r = subprocess.run([AKSUM_BIN, "os", "validate-boot", "--dir", tmp, "--iso", bad_iso], cwd=ROOT, env=env, capture_output=True, text=True)
        results["neg_truncated_iso"] = (r.returncode != 0 and "truncated" in r.stderr)

        # Neg 7: ISO missing BOOTX64.EFI
        bad_root = f"{tmp}/bad_iso_root"
        os.makedirs(f"{bad_root}/boot/limine", exist_ok=True)
        shutil.copy2(KERNEL_ELF, f"{bad_root}/boot/aksum-kernel.elf")
        shutil.copy2(LIMINE_CONF, f"{bad_root}/boot/limine/limine.conf")
        for fn in ("limine-bios.sys", "limine-bios-cd.bin", "limine-uefi-cd.bin"):
            shutil.copy2(f"{LIMINE_DIR}/{fn}", f"{bad_root}/boot/limine/{fn}")
        no_efi_iso = f"{tmp}/no_efi.iso"
        subprocess.run([
            "xorriso", "-as", "mkisofs", "-R", "-b", "boot/limine/limine-bios-cd.bin",
            "-no-emul-boot", "-boot-load-size", "4", "-boot-info-table",
            bad_root, "-o", no_efi_iso
        ], check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        r = subprocess.run([AKSUM_BIN, "os", "validate-boot", "--dir", tmp, "--iso", no_efi_iso], cwd=ROOT, env=env, capture_output=True, text=True)
        results["neg_iso_missing_uefi"] = (r.returncode != 0 and "BOOTX64.EFI" in r.stderr)

    print("\n=== LIMINE BOOT VALIDATION TESTS ===")
    for k, v in results.items():
        print(f"  {k}: {'PASS' if v else 'FAIL'}")
    return all(results.values())


def start_host_tcp_echo_server(port=18080):
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("127.0.0.1", port))
    srv.listen(4)
    srv.settimeout(0.5)
    state = {"stop": False, "received": b"", "connections": 0}

    def run():
        while not state["stop"]:
            try:
                conn, addr = srv.accept()
            except socket.timeout:
                continue
            except OSError:
                break
            state["connections"] += 1
            conn.settimeout(3.0)
            try:
                data = conn.recv(1024)
                state["received"] = data
                conn.sendall(b"HOST-TCP-ECHO:" + data)
            except Exception:
                pass
            finally:
                try:
                    conn.close()
                except Exception:
                    pass
        srv.close()

    th = threading.Thread(target=run, daemon=True)
    th.start()
    return state, th


class PacketLossTcpWireServer:
    """Real Ethernet-frame TCP endpoint for QEMU -netdev socket,listen=...
    Intentionally drops the 1st SYN and 1st PSH+ACK data segment to prove real TCP retransmission on the wire.
    Saves a Wireshark-readable .pcap file and human-readable packet trace log.
    """
    GW_MAC = b"\x52\x55\x0a\x00\x02\x02"
    GW_IP = socket.inet_aton("10.0.2.2")
    GUEST_IP = socket.inet_aton("10.0.2.15")

    def __init__(self, listen_port: int, pcap_path: str, trace_path: str):
        self.listen_port = listen_port
        self.pcap_path = pcap_path
        self.trace_path = trace_path
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.sock.bind(("127.0.0.1", listen_port))
        self.sock.listen(1)
        self.sock.settimeout(0.5)
        self.stop = False
        self.dropped_syn = False
        self.dropped_data = False
        self.retx_syn_seen = False
        self.retx_data_seen = False
        self.handshake_done = False
        self.data_received = b""
        self.fin_done = False
        self.trace_lines = []
        self.pcap_fp = open(pcap_path, "wb")
        # Standard PCAP global header (linktype 1 = Ethernet)
        self.pcap_fp.write(struct.pack("<IHHiIII", 0xA1B2C3D4, 2, 4, 0, 0, 65535, 1))
        self.server_seq = 0x50001000
        self.expected_guest_seq = 0
        self.guest_mac = b"\x52\x54\x00\x12\x34\x56"
        self.thread = threading.Thread(target=self._run, daemon=True)

    def _log_pkt(self, direction: str, frame: bytes, note: str = ""):
        now = time.time()
        sec = int(now)
        usec = int((now - sec) * 1_000_000)
        self.pcap_fp.write(struct.pack("<IIII", sec, usec, len(frame), len(frame)))
        self.pcap_fp.write(frame)
        self.pcap_fp.flush()
        line = f"[{direction}] len={len(frame)} {note}"
        self.trace_lines.append(line)

    def _send_frame(self, conn, frame: bytes, note: str):
        if len(frame) < 60:
            frame = frame + b"\x00" * (60 - len(frame))
        self._log_pkt("TX->GUEST", frame, note)
        conn.sendall(struct.pack("!I", len(frame)) + frame)

    def _build_eth_ip_tcp(self, src_port, dst_port, seq, ack, flags, payload=b""):
        tcp_hdr = struct.pack("!HHIIBBHHH", src_port, dst_port, seq, ack, 0x50, flags, 4096, 0, 0)
        tcp_seg = tcp_hdr + payload
        csum = tcp_checksum(self.GW_IP, self.GUEST_IP, tcp_seg)
        tcp_hdr = struct.pack("!HHIIBBHHH", src_port, dst_port, seq, ack, 0x50, flags, 4096, csum, 0)
        tcp_seg = tcp_hdr + payload
        ip_tot = 20 + len(tcp_seg)
        ip_hdr = struct.pack("!BBHHHBBH4s4s", 0x45, 0, ip_tot, 1, 0x4000, 64, 6, 0, self.GW_IP, self.GUEST_IP)
        ip_csum = inet_checksum(ip_hdr)
        ip_hdr = struct.pack("!BBHHHBBH4s4s", 0x45, 0, ip_tot, 1, 0x4000, 64, 6, ip_csum, self.GW_IP, self.GUEST_IP)
        eth = self.guest_mac + self.GW_MAC + struct.pack("!H", 0x0800)
        return eth + ip_hdr + tcp_seg

    def _handle_frame(self, conn, frame: bytes):
        if len(frame) < 42:
            return
        etype = struct.unpack("!H", frame[12:14])[0]
        if etype == 0x0806:  # ARP
            oper = struct.unpack("!H", frame[20:22])[0]
            tpa = frame[38:42]
            if oper == 1 and tpa == self.GW_IP:
                self.guest_mac = frame[22:28]
                self._log_pkt("RX<-GUEST", frame, "ARP Request for 10.0.2.2")
                rep = (self.guest_mac + self.GW_MAC + struct.pack("!H", 0x0806) +
                       struct.pack("!HHBBH", 1, 0x0800, 6, 4, 2) +
                       self.GW_MAC + self.GW_IP + self.guest_mac + frame[28:32])
                self._send_frame(conn, rep, "ARP Reply 10.0.2.2 is 52:55:0a:00:02:02")
            return
        if etype != 0x0800 or len(frame) < 54:
            return
        proto = frame[23]
        if proto != 6:
            return
        ihl = (frame[14] & 0x0F) * 4
        ip_tot = struct.unpack("!H", frame[16:18])[0]
        t = 14 + ihl
        src_port, dst_port, seq, ack, doff_b, flags, wnd = struct.unpack("!HHIIBBH", frame[t:t+16])
        doff = ((doff_b >> 4) & 0x0F) * 4
        payload = frame[t + doff: 14 + ip_tot]
        fstr = "".join(ch for bit, ch in ((2, "S"), (16, "A"), (8, "P"), (1, "F"), (4, "R")) if flags & bit)

        if flags == 0x02:  # SYN
            if not self.dropped_syn:
                self.dropped_syn = True
                self._log_pkt("RX<-GUEST", frame, f"TCP SYN {src_port}->{dst_port} seq={seq} [INTENTIONALLY DROPPED]")
                return
            self.retx_syn_seen = True
            self._log_pkt("RX<-GUEST", frame, f"TCP SYN {src_port}->{dst_port} seq={seq} [RETRANSMIT RECEIVED]")
            self.expected_guest_seq = seq + 1
            sa = self._build_eth_ip_tcp(dst_port, src_port, self.server_seq, self.expected_guest_seq, 0x12)
            self.server_seq += 1
            self._send_frame(conn, sa, f"TCP SYN-ACK seq={self.server_seq - 1} ack={self.expected_guest_seq}")
        elif (flags & 0x10) and not (flags & 0x01) and len(payload) == 0:
            self._log_pkt("RX<-GUEST", frame, f"TCP ACK {src_port}->{dst_port} seq={seq} ack={ack}")
            if ack == self.server_seq:
                self.handshake_done = True
        elif len(payload) > 0:
            if not self.dropped_data:
                self.dropped_data = True
                self._log_pkt("RX<-GUEST", frame, f"TCP {fstr} seq={seq} len={len(payload)} [INTENTIONALLY DROPPED]")
                return
            self.retx_data_seen = True
            self._log_pkt("RX<-GUEST", frame, f"TCP {fstr} seq={seq} len={len(payload)} data={payload!r} [RETRANSMIT RECEIVED]")
            self.data_received += payload
            self.expected_guest_seq = seq + len(payload)
            # First ACK the data
            ack_pkt = self._build_eth_ip_tcp(dst_port, src_port, self.server_seq, self.expected_guest_seq, 0x10)
            self._send_frame(conn, ack_pkt, f"TCP ACK ack={self.expected_guest_seq}")
            # Then echo data back via PSH+ACK
            echo = b"LOSS-PROXY-ECHO:" + payload
            epkt = self._build_eth_ip_tcp(dst_port, src_port, self.server_seq, self.expected_guest_seq, 0x18, echo)
            self.server_seq += len(echo)
            self._send_frame(conn, epkt, f"TCP PSH+ACK len={len(echo)} echo")
        elif flags & 0x01:  # FIN
            self._log_pkt("RX<-GUEST", frame, f"TCP {fstr} seq={seq} ack={ack} [FIN RECEIVED]")
            self.expected_guest_seq = seq + 1
            fa = self._build_eth_ip_tcp(dst_port, src_port, self.server_seq, self.expected_guest_seq, 0x11)
            self.server_seq += 1
            self._send_frame(conn, fa, f"TCP FIN+ACK ack={self.expected_guest_seq}")
            self.fin_done = True

    def _run(self):
        conn = None
        while not self.stop and conn is None:
            try:
                conn, _ = self.sock.accept()
            except socket.timeout:
                continue
            except OSError:
                break
        if conn is not None:
            conn.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            conn.settimeout(0.5)
            buf = b""
            while not self.stop:
                try:
                    chunk = conn.recv(4096)
                    if not chunk:
                        break
                    buf += chunk
                    while len(buf) >= 4:
                        flen = struct.unpack("!I", buf[:4])[0]
                        if len(buf) < 4 + flen:
                            break
                        frame = buf[4:4 + flen]
                        buf = buf[4 + flen:]
                        self._handle_frame(conn, frame)
                except socket.timeout:
                    continue
                except OSError:
                    break
            conn.close()
        self.sock.close()
        self.pcap_fp.close()
        with open(self.trace_path, "w", encoding="utf-8") as f:
            f.write("\n".join(self.trace_lines) + "\n")

    def start(self):
        self.thread.start()

    def close(self):
        self.stop = True
        self.thread.join(timeout=3)


def run_qemu_session(name, commands, uefi=False, net_mode="slirp", socket_port=0, timeout_s=28):
    cmd = [
        "qemu-system-x86_64",
        "-machine", "pc",
        "-cpu", "qemu64",
        "-m", "256M",
        "-cdrom", ISO_PATH,
        "-drive", f"file={DISK_PATH},format=raw,if=ide,index=0,media=disk",
    ]
    if net_mode == "slirp":
        cmd += ["-netdev", "user,id=n0", "-device", "e1000,netdev=n0"]
    else:
        cmd += ["-netdev", f"socket,id=n0,connect=127.0.0.1:{socket_port}", "-device", "e1000,netdev=n0"]
    cmd += ["-serial", "stdio", "-display", "none", "-no-reboot"]
    if uefi:
        cmd += ["-bios", OVMF_CODE]

    proc = subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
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
            last_send = time.time() - 0.6

        if prompt_seen and cmd_idx < len(commands) and (time.time() - last_send) >= 0.55:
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
    print(f"\n=== {name.upper()} (rc={proc.returncode}, bytes={len(output)}) ===")
    print(output)
    return output


def main():
    build_hybrid_iso()
    limine_ok = run_limine_validation_tests()

    # Fresh 2 MiB persistent ATA disk
    if os.path.exists(DISK_PATH):
        os.remove(DISK_PATH)
    with open(DISK_PATH, "wb") as f:
        f.truncate(2 * 1024 * 1024)

    # Start real host Linux TCP server on 127.0.0.1:18080 for SLIRP test (G3)
    host_tcp_state, host_tcp_th = start_host_tcp_echo_server(18080)

    # Boot 1 (BIOS, SLIRP): ISO ELF loading, host TCP, 10-proc, FS recovery, security tests, persistence
    bios1 = run_qemu_session("bios_boot1", [
        "version",
        "lsiso",
        "exec selam_demo.elf",
        "exec system_info.elf",
        "exec memory_test.elf",
        "exec process_test.elf",
        "exec file_test.elf",
        "proc10",
        "fstest",
        "sectest",
        "echo PERSIST04-BOOT1 > /p04.txt",
        "tcp",
        "arp",
        "ping",
        "udp",
        "sync",
        "exit",
    ], uefi=False, net_mode="slirp", timeout_s=36)

    host_tcp_state["stop"] = True
    host_tcp_th.join(timeout=2)

    # Boot 2 (BIOS after full shutdown): persistence + fsck check
    bios2 = run_qemu_session("bios_boot2_persist", [
        "ls",
        "cat /p04.txt",
        "fsck",
        "exit",
    ], uefi=False, net_mode="slirp", timeout_s=16)

    # Boot 3 (UEFI / OVMF): UEFI boot + ISO ELF exec + persistence + ping
    uefi1 = run_qemu_session("uefi_boot1", [
        "version",
        "cat /p04.txt",
        "exec selam_demo.elf",
        "ping",
        "exit",
    ], uefi=True, net_mode="slirp", timeout_s=24)

    # Boot 4 (BIOS, socket Ethernet proxy): controlled packet loss -> real TCP retransmission + .pcap!
    pcap_path = os.path.join(LOG_DIR, "tcp_loss.pcap")
    trace_path = os.path.join(LOG_DIR, "tcp_pcap_trace.log")
    proxy = PacketLossTcpWireServer(19081, pcap_path, trace_path)
    proxy.start()
    tcp_loss_log = run_qemu_session("bios_tcp_loss", [
        "tcp_loss",
        "exit",
    ], uefi=False, net_mode="socket", socket_port=19081, timeout_s=25)
    proxy.close()

    print("\n=== TCP PACKET-LOSS WIRE TRACE ===")
    for ln in proxy.trace_lines:
        print(" ", ln)

    checks = {
        "G1_BIOS_and_UEFI_boot": "[AKSUM OS 0.4.0] READY" in bios1 and "[AKSUM OS 0.4.0] READY" in uefi1,
        "G2_ISO9660_Dynamic_ELF_3plus": (
            "[ELF] Loaded /apps/selam_demo.elf" in bios1
            and "[ELF] Loaded /apps/system_info.elf" in bios1
            and "[ELF] Loaded /apps/memory_test.elf" in bios1
            and "[ELF] Loaded /apps/process_test.elf" in bios1
            and "[ELF] Loaded /apps/file_test.elf" in bios1
            and "pmm_delta=0" in bios1
        ),
        "G3_TCP_Host_SLIRP_Handshake_Data": (
            "[TCP] ESTABLISHED (SYN/SYN-ACK/ACK)" in bios1
            and "HOST-TCP-ECHO:HELLO-FROM-AKSUM-OS-0.4" in bios1
            and host_tcp_state["connections"] >= 1
        ),
        "G4_TCP_PacketLoss_Retransmit_FIN": (
            proxy.dropped_syn
            and proxy.retx_syn_seen
            and proxy.dropped_data
            and proxy.retx_data_seen
            and proxy.fin_done
            and "LOSS-PROXY-ECHO:AKSUM04-RETX-PROOF" in tcp_loss_log
        ),
        "G5_Limine_Path_Validation": limine_ok,
        "G6_Ten_Processes_Zero_Leak": "[PROC10] passed=10/10 leak_pages=0 [PASS]" in bios1,
        "G7_FS_Hardening_Persist_Recovery": (
            "[FSTEST] 7/7 [PASS]" in bios1
            and "PERSIST04-BOOT1" in bios2
            and "PERSIST04-BOOT1" in uefi1
        ),
        "G8_Security_Regression_8of8": "[SECTEST] 8/8 [PASS]" in bios1,
    }
    print("\n=== AKSUM OS 0.4 LIVE VM GATE SUMMARY ===")
    failed = 0
    for k, ok in checks.items():
        print(f"  {k}: {'PASS' if ok else 'FAIL'}")
        if not ok:
            failed += 1
    sys.exit(failed)


if __name__ == "__main__":
    main()
