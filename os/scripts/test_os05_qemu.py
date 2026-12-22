#!/usr/bin/env python3
"""AKSUM OS 0.5 — Full Multicore, Storage, Network & Regression Validation Suite (G1-G10).
Tests:
  - Hybrid BIOS + UEFI ISO build with Rock Ridge (/apps/*.elf)
  - Limine path validation (positive + negative cases)
  - Boot A (-smp 2, BIOS, AHCI SATA + NVMe PCIe, SLIRP w/ hostfwd=18082->8080):
      G1 2-vCPU boot, G3 AP init/LAPIC timer, G4 sync/barrier/lock-order,
      G5 cross-core migration 0->1 with IPI_VEC_RESCHED,
      G6 AHCI SATA + NVMe PCIe sector read/write + bounds guard,
      G7 DHCP lease acquisition via SLIRP,
      G8 TCP server with 3 simultaneous concurrent clients + FIN teardown,
      G9 honest TLS 1.3 status check,
      G10 sec05 + bench05 + OS 0.4 regressions (ISO-ELF64 x5, proc10, fstest, sectest, tcp, arp, ping, udp, persist).
  - Boot B (-smp 4, BIOS, AHCI + NVMe):
      G2 4-vCPU boot, G3/G4/G5 cross-core migration 0->1->2->3, storage05, persist check, bench05.
  - Boot C (-smp 2, UEFI/OVMF, AHCI + NVMe):
      UEFI SMP boot, persistence check, dynamic selam_demo.elf execution.
  - Boot D (BIOS, -netdev socket Ethernet wire proxy):
      G7 RFC-1035 UDP DNS query/response with compression pointer (0xC00C),
      OS 0.4 G4 TCP packet-loss retransmission proof + Wireshark-readable tcp_loss.pcap.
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
ISO_ROOT = "/tmp/iso_root_05"
ISO_PATH = os.path.join(ROOT, "os/target/aksum-os-0.5-bootable.iso")
ATA_DISK = os.path.join(ROOT, "os/target/aksum-disk-0.5-ata.img")
AHCI_DISK = os.path.join(ROOT, "os/target/aksum-disk-0.5-ahci.img")
NVME_DISK = os.path.join(ROOT, "os/target/aksum-disk-0.5-nvme.img")
KERNEL_ELF = os.path.join(ROOT, "os/target/aksum-kernel.elf")
LIMINE_CONF = os.path.join(ROOT, "os/limine.conf")
LIMINE_DIR = "/tmp/limine"
OVMF_CODE = "/usr/share/OVMF/OVMF_CODE.fd"
LOG_DIR = os.path.join(ROOT, "os/target/logs_05")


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


def create_raw_disk(path: str, size_bytes: int = 2 * 1024 * 1024):
    if os.path.exists(path):
        os.remove(path)
    with open(path, "wb") as f:
        f.truncate(size_bytes)


def run_limine_validation_tests():
    env = os.environ.copy()
    env["LIMINE_DIR"] = LIMINE_DIR
    results = {}

    p = subprocess.run([AKSUM_BIN, "os", "validate-boot", "--dir", "os", "--iso", ISO_PATH],
                       cwd=ROOT, env=env, capture_output=True, text=True)
    results["pos_valid_os_and_iso"] = (p.returncode == 0 and "PASS" in p.stdout)

    with tempfile.TemporaryDirectory(prefix="limine_neg05_") as tmp:
        def make_base():
            os.makedirs(f"{tmp}/target", exist_ok=True)
            shutil.copy2(KERNEL_ELF, f"{tmp}/target/aksum-kernel.elf")
            shutil.copy2(LIMINE_CONF, f"{tmp}/limine.conf")

        make_base()
        os.remove(f"{tmp}/limine.conf")
        r = subprocess.run([AKSUM_BIN, "os", "validate-boot", "--dir", tmp], cwd=ROOT, env=env, capture_output=True, text=True)
        results["neg_missing_conf"] = (r.returncode != 0 and "Missing Limine boot configuration" in r.stderr)

        make_base()
        with open(f"{tmp}/limine.conf", "w") as f:
            f.write("protocol: limine\npath: boot():/../evil.elf\n")
        r = subprocess.run([AKSUM_BIN, "os", "validate-boot", "--dir", tmp], cwd=ROOT, env=env, capture_output=True, text=True)
        results["neg_traversal_path"] = (r.returncode != 0 and "traversal" in r.stderr)

        make_base()
        with open(f"{tmp}/limine.conf", "w") as f:
            f.write("protocol: multiboot\npath: boot():/boot/aksum-kernel.elf\n")
        r = subprocess.run([AKSUM_BIN, "os", "validate-boot", "--dir", tmp], cwd=ROOT, env=env, capture_output=True, text=True)
        results["neg_bad_protocol"] = (r.returncode != 0 and "Unsupported Limine boot protocol" in r.stderr)

        make_base()
        bad_iso = f"{tmp}/trunc.iso"
        with open(bad_iso, "wb") as f:
            f.write(b"\x00" * 4096)
        r = subprocess.run([AKSUM_BIN, "os", "validate-boot", "--dir", tmp, "--iso", bad_iso], cwd=ROOT, env=env, capture_output=True, text=True)
        results["neg_truncated_iso"] = (r.returncode != 0 and "truncated" in r.stderr)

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
                conn, _ = srv.accept()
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


def run_concurrent_tcp_clients(host_port: int, results_out: list, start_event: threading.Event):
    """Spawns 3 simultaneous TCP clients against the guest kernel TCP server via SLIRP hostfwd."""
    if not start_event.wait(timeout=35):
        return
    # Wait briefly for kernel to enter tcp_live_listen loop
    time.sleep(0.35)
    lock = threading.Lock()

    def client_worker(idx: int):
        payload = f"CLIENT-{idx}".encode("ascii")
        expected = b"AKSUM05-SRV:" + payload
        entry = {"idx": idx, "ok": False, "reply": b"", "err": ""}
        for attempt in range(4):
            try:
                s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
                s.settimeout(4.0)
                s.connect(("127.0.0.1", host_port))
                s.sendall(payload)
                data = b""
                deadline = time.time() + 4.0
                while time.time() < deadline and len(data) < len(expected):
                    chunk = s.recv(256)
                    if not chunk:
                        break
                    data += chunk
                s.close()
                entry["reply"] = data
                if expected in data:
                    entry["ok"] = True
                    break
            except Exception as e:
                entry["err"] = str(e)
                time.sleep(0.3)
        with lock:
            results_out.append(entry)

    threads = [threading.Thread(target=client_worker, args=(i,), daemon=True) for i in range(3)]
    for t in threads:
        t.start()
    for t in threads:
        t.join(timeout=12)


class WireProxyServer05:
    """Real Ethernet-frame peer for QEMU -netdev socket,listen=...
    1) Answers ARP requests for 10.0.2.2
    2) Answers RFC-1035 UDP DNS queries on port 5353 with compression pointer 0xC00C -> 10.0.2.42
    3) Intentionally drops 1st TCP SYN and 1st TCP PSH+ACK data segment to prove real TCP retransmission
    Saves a Wireshark-readable .pcap file and human-readable trace log.
    """
    GW_MAC = b"\x52\x55\x0a\x00\x02\x02"
    GW_IP = socket.inet_aton("10.0.2.2")
    GUEST_IP = socket.inet_aton("10.0.2.15")
    DNS_ANSWER_IP = socket.inet_aton("10.0.2.42")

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
        self.dns_queries = 0
        self.dns_answered = 0
        self.dropped_syn = False
        self.dropped_data = False
        self.retx_syn_seen = False
        self.retx_data_seen = False
        self.handshake_done = False
        self.data_received = b""
        self.fin_done = False
        self.trace_lines = []
        self.pcap_fp = open(pcap_path, "wb")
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
        self.trace_lines.append(f"[{direction}] len={len(frame)} {note}")

    def _send_frame(self, conn, frame: bytes, note: str):
        if len(frame) < 60:
            frame = frame + b"\x00" * (60 - len(frame))
        self._log_pkt("TX->GUEST", frame, note)
        conn.sendall(struct.pack("!I", len(frame)) + frame)

    def _build_eth_ip_udp(self, src_port, dst_port, payload):
        udp_len = 8 + len(payload)
        udp_hdr = struct.pack("!HHHH", src_port, dst_port, udp_len, 0)
        ip_tot = 20 + udp_len
        ip_hdr = struct.pack("!BBHHHBBH4s4s", 0x45, 0, ip_tot, 2, 0x4000, 64, 17, 0, self.GW_IP, self.GUEST_IP)
        ip_csum = inet_checksum(ip_hdr)
        ip_hdr = struct.pack("!BBHHHBBH4s4s", 0x45, 0, ip_tot, 2, 0x4000, 64, 17, ip_csum, self.GW_IP, self.GUEST_IP)
        eth = self.guest_mac + self.GW_MAC + struct.pack("!H", 0x0800)
        return eth + ip_hdr + udp_hdr + payload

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
        if etype != 0x0800 or len(frame) < 42:
            return
        proto = frame[23]
        ihl = (frame[14] & 0x0F) * 4
        ip_tot = struct.unpack("!H", frame[16:18])[0]
        t = 14 + ihl

        if proto == 17:  # UDP (DNS on port 5353)
            if len(frame) < t + 8:
                return
            src_port, dst_port, ulen, _ = struct.unpack("!HHHH", frame[t:t + 8])
            if dst_port == 5353 and ulen >= 20:
                dns_q = frame[t + 8: t + ulen]
                txid = struct.unpack("!H", dns_q[0:2])[0]
                # Find end of QNAME + QTYPE(2) + QCLASS(2)
                idx = 12
                labels = []
                while idx < len(dns_q) and dns_q[idx] != 0:
                    ln = dns_q[idx]
                    labels.append(dns_q[idx + 1: idx + 1 + ln].decode("ascii", errors="replace"))
                    idx += 1 + ln
                q_end = idx + 1 + 4
                q_sec = dns_q[12:q_end]
                self.dns_queries += 1
                self._log_pkt("RX<-GUEST", frame, f"DNS Query txid={txid:#x} name={'.'.join(labels)}")
                # RFC-1035 response with compression pointer 0xC00C pointing to offset 12
                dns_hdr = struct.pack("!HHHHHH", txid, 0x8180, 1, 1, 0, 0)
                ans = struct.pack("!HHHIH", 0xC00C, 1, 1, 60, 4) + self.DNS_ANSWER_IP
                dns_rep = dns_hdr + q_sec + ans
                self.dns_answered += 1
                resp_frame = self._build_eth_ip_udp(5353, src_port, dns_rep)
                self._send_frame(conn, resp_frame, f"DNS Reply {'.'.join(labels)} -> 10.0.2.42 (ptr 0xC00C)")
            return

        if proto != 6 or len(frame) < 54:
            return
        src_port, dst_port, seq, ack, doff_b, flags, _ = struct.unpack("!HHIIBBH", frame[t:t + 16])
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
            ack_pkt = self._build_eth_ip_tcp(dst_port, src_port, self.server_seq, self.expected_guest_seq, 0x10)
            self._send_frame(conn, ack_pkt, f"TCP ACK ack={self.expected_guest_seq}")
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


def run_qemu_session(
    name,
    commands,
    smp=2,
    uefi=False,
    attach_ahci_nvme=True,
    net_mode="slirp",
    hostfwd_tcp_srv=False,
    socket_port=0,
    on_cmd_sent=None,
    timeout_s=40,
):
    cmd = [
        "qemu-system-x86_64",
        "-machine", "pc",
        "-cpu", "qemu64",
        "-smp", str(smp),
        "-m", "256M",
        "-cdrom", ISO_PATH,
        "-drive", f"file={ATA_DISK},format=raw,if=ide,index=0,media=disk",
    ]
    if attach_ahci_nvme:
        cmd += [
            "-device", "ich9-ahci,id=ahci0",
            "-drive", f"id=satadisk,file={AHCI_DISK},if=none,format=raw",
            "-device", "ide-hd,drive=satadisk,bus=ahci0.0",
            "-drive", f"id=nvmedisk,file={NVME_DISK},if=none,format=raw",
            "-device", "nvme,serial=AKSUM05NVME,drive=nvmedisk",
        ]
    if net_mode == "slirp":
        nd = "user,id=n0"
        if hostfwd_tcp_srv:
            nd += ",hostfwd=tcp:127.0.0.1:18082-:8080"
        cmd += ["-netdev", nd, "-device", "e1000,netdev=n0"]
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
    wait_for_trigger = False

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

        if wait_for_trigger and "[TCP-SRV] accepted=" in text:
            wait_for_trigger = False
            last_send = time.time() - 0.4

        if prompt_seen and not wait_for_trigger and cmd_idx < len(commands) and (time.time() - last_send) >= 0.65:
            cmd_str = commands[cmd_idx]
            try:
                proc.stdin.write((cmd_str + "\n").encode("utf-8"))
                proc.stdin.flush()
            except BrokenPipeError:
                break
            if on_cmd_sent:
                on_cmd_sent(cmd_str)
            if cmd_str == "tcp_srv":
                wait_for_trigger = True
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
    print(f"\n=== {name.upper()} (smp={smp}, rc={proc.returncode}, bytes={len(output)}) ===")
    print(output)
    return output


def main():
    build_hybrid_iso()
    limine_ok = run_limine_validation_tests()

    create_raw_disk(ATA_DISK, 2 * 1024 * 1024)
    create_raw_disk(AHCI_DISK, 2 * 1024 * 1024)
    create_raw_disk(NVME_DISK, 2 * 1024 * 1024)

    # Start host echo server for OS 0.4 TCP client regression (127.0.0.1:18080)
    host_tcp_state, host_tcp_th = start_host_tcp_echo_server(18080)

    # Prepare 3 concurrent TCP clients triggered when guest runs 'tcp_srv'
    tcp_srv_event = threading.Event()
    tcp_srv_results = []
    tcp_srv_thread = threading.Thread(
        target=run_concurrent_tcp_clients,
        args=(18082, tcp_srv_results, tcp_srv_event),
        daemon=True,
    )
    tcp_srv_thread.start()

    def on_boot_a_cmd(c):
        if c == "tcp_srv":
            tcp_srv_event.set()

    # Boot A: -smp 2, BIOS, AHCI+NVMe, SLIRP + hostfwd=18082->8080
    boot_a = run_qemu_session(
        "boot_a_smp2_bios",
        [
            "version",
            "smp_test",
            "storage05",
            "dhcp",
            "tcp_srv",
            "sec05",
            "tls_status",
            "bench05",
            "lsiso",
            "exec selam_demo.elf",
            "exec system_info.elf",
            "exec memory_test.elf",
            "exec process_test.elf",
            "exec file_test.elf",
            "proc10",
            "fstest",
            "sectest",
            "echo PERSIST05-BOOT-A > /p05.txt",
            "tcp",
            "arp",
            "ping",
            "udp",
            "sync",
            "exit",
        ],
        smp=2,
        uefi=False,
        attach_ahci_nvme=True,
        net_mode="slirp",
        hostfwd_tcp_srv=True,
        on_cmd_sent=on_boot_a_cmd,
        timeout_s=60,
    )

    tcp_srv_thread.join(timeout=5)
    host_tcp_state["stop"] = True
    host_tcp_th.join(timeout=2)

    print("\n=== TCP SERVER 3-CLIENT RESULTS ===")
    for r in sorted(tcp_srv_results, key=lambda x: x["idx"]):
        print(f"  client[{r['idx']}]: ok={r['ok']} reply={r['reply']!r} err={r['err']!r}")

    # Boot B: -smp 4, BIOS, AHCI+NVMe
    boot_b = run_qemu_session(
        "boot_b_smp4_bios",
        [
            "version",
            "smp_test",
            "storage05",
            "cat /p05.txt",
            "bench05",
            "exit",
        ],
        smp=4,
        uefi=False,
        attach_ahci_nvme=True,
        net_mode="slirp",
        timeout_s=35,
    )

    # Boot C: -smp 2, UEFI/OVMF, AHCI+NVMe
    boot_c = run_qemu_session(
        "boot_c_smp2_uefi",
        [
            "version",
            "smp_test",
            "cat /p05.txt",
            "exec selam_demo.elf",
            "exit",
        ],
        smp=2,
        uefi=True,
        attach_ahci_nvme=True,
        net_mode="slirp",
        timeout_s=35,
    )

    # Boot D: BIOS, -netdev socket Ethernet wire proxy (DNS RFC-1035 + TCP packet-loss retransmit + PCAP)
    pcap_path = os.path.join(LOG_DIR, "tcp_loss.pcap")
    trace_path = os.path.join(LOG_DIR, "wire_trace.log")
    proxy = WireProxyServer05(19085, pcap_path, trace_path)
    proxy.start()
    boot_d = run_qemu_session(
        "boot_d_wire_proxy",
        [
            "dns_test",
            "tcp_loss",
            "exit",
        ],
        smp=2,
        uefi=False,
        attach_ahci_nvme=False,
        net_mode="socket",
        socket_port=19085,
        timeout_s=32,
    )
    proxy.close()

    print("\n=== WIRE PROXY TRACE (DNS + TCP LOSS) ===")
    for ln in proxy.trace_lines:
        print(" ", ln)

    clients_ok = len(tcp_srv_results) == 3 and all(r["ok"] for r in tcp_srv_results)

    checks = {
        "G1_Two_vCPU_Boot_BIOS_and_UEFI": (
            "[AKSUM OS 0.5.0] READY" in boot_a
            and "cpus_online=2" in boot_a
            and "[AKSUM OS 0.5.0] READY" in boot_c
            and "cpus_online=2" in boot_c
        ),
        "G2_Four_vCPU_Boot": (
            "[AKSUM OS 0.5.0] READY" in boot_b
            and "cpus_online=4" in boot_b
        ),
        "G3_Real_AP_Init_GDT_TSS_LAPIC_Timer": (
            "[SMP-TEST] [PASS] cpus=2" in boot_a
            and "[SMP-TEST] [PASS] cpus=4" in boot_b
        ),
        "G4_CrossCore_Sync_Barrier_Deadlock": (
            "[LOCK-ORDER] inversion_caught=1 violations=1" in boot_a
            and "[LOCK-ORDER] inversion_caught=1 violations=1" in boot_b
        ),
        "G5_CrossCore_Migration_IPI": (
            "[MIGRATE] trace=0->1 [PASS]" in boot_a
            and "[MIGRATE] trace=0->1->2->3 [PASS]" in boot_b
        ),
        "G6_Storage_AHCI_and_NVMe": (
            "[AHCI] present=1" in boot_a
            and "[NVME] present=1" in boot_a
            and "[STORAGE05] 2/2 [PASS]" in boot_a
        ),
        "G7_DHCP_and_DNS": (
            "[DHCP] LEASE ip=" in boot_a
            and "[PASS]" in boot_a
            and "[DNS] RESOLVED aksum.local -> 10.0.2.42 [PASS]" in boot_d
            and proxy.dns_answered >= 1
        ),
        "G8_TCP_Server_3_Concurrent_Clients": (
            clients_ok
            and "[TCP-SRV] accepted=3 echoed=3 closed=3 [PASS]" in boot_a
        ),
        "G9_TLS_Honesty_Check": (
            "NOT IMPLEMENTED" in boot_a or "PARTIAL" in boot_a
        ),
        "G10_Security05_and_OS04_Regression": (
            "[SEC05] 6/6 [PASS]" in boot_a
            and "[SECTEST] 8/8 [PASS]" in boot_a
            and "[FSTEST] 7/7 [PASS]" in boot_a
            and "[PROC10] passed=10/10 leak_pages=0 [PASS]" in boot_a
            and "PERSIST05-BOOT-A" in boot_b
            and "PERSIST05-BOOT-A" in boot_c
            and "[ELF] Loaded /apps/selam_demo.elf" in boot_a
            and "[ELF] Loaded /apps/file_test.elf" in boot_a
            and "HOST-TCP-ECHO:HELLO-FROM-AKSUM-OS-0.4" in boot_a
            and proxy.dropped_syn
            and proxy.retx_syn_seen
            and proxy.dropped_data
            and proxy.retx_data_seen
            and proxy.fin_done
            and "LOSS-PROXY-ECHO:AKSUM04-RETX-PROOF" in boot_d
            and limine_ok
        ),
    }

    print("\n=== AKSUM OS 0.5 LIVE VM GATE SUMMARY ===")
    failed = 0
    for k, ok in checks.items():
        print(f"  {k}: {'PASS' if ok else 'FAIL'}")
        if not ok:
            failed += 1
    sys.exit(failed)


if __name__ == "__main__":
    main()
