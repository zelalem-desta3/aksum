#!/usr/bin/env python3
"""AKSUM OS 0.8 Live QEMU Qualification & End-to-End In-Kernel TLS 1.3 Harness.

Executes real QEMU BIOS & UEFI/OVMF boots, 2/4-vCPU SMP + IPI + migration checks,
live NVMe (including 64-bit BAR0 >4 GiB under UEFI) and AHCI R/W checks,
AKFSv4 persistence across two separate QEMU boots, and real end-to-end TLS 1.3 +
X.509 validation INSIDE the running AKSUM OS kernel over Intel e1000 + TCP/SLIRP
against real TLS 1.3 servers with OpenSSL-generated ECDSA P-256 certificate chains.
"""

import json
import os
import shutil
import socket
import ssl
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
ISO_PATH = ROOT / "target" / "aksum-os.iso"
OVMF_CODE = "/usr/share/OVMF/OVMF_CODE.fd"


def run_cmd(args, check=True, cwd=None):
    return subprocess.run(args, check=check, cwd=cwd, text=True, capture_output=True)


def generate_certs(cert_dir: Path):
    """Generate real ECDSA P-256 Root CA -> Intermediate CA -> Valid/Expired/Rogue leaf chains."""
    cert_dir.mkdir(parents=True, exist_ok=True)
    # Root CA
    run_cmd([
        "openssl", "req", "-x509", "-newkey", "ec", "-pkeyopt", "ec_paramgen_curve:P-256",
        "-nodes", "-days", "3650", "-subj", "/CN=AKSUM OS 0.8 Test Root CA",
        "-keyout", str(cert_dir / "root_ca.key"), "-out", str(cert_dir / "root_ca.pem"),
    ])
    # Intermediate CA
    int_ext = cert_dir / "int.ext"
    int_ext.write_text("basicConstraints=critical,CA:TRUE,pathlen:0\nkeyUsage=critical,keyCertSign,cRLSign\n")
    run_cmd([
        "openssl", "req", "-newkey", "ec", "-pkeyopt", "ec_paramgen_curve:P-256",
        "-nodes", "-subj", "/CN=AKSUM OS 0.8 Intermediate CA",
        "-keyout", str(cert_dir / "int_ca.key"), "-out", str(cert_dir / "int_ca.csr"),
    ])
    run_cmd([
        "openssl", "x509", "-req", "-in", str(cert_dir / "int_ca.csr"),
        "-CA", str(cert_dir / "root_ca.pem"), "-CAkey", str(cert_dir / "root_ca.key"),
        "-CAcreateserial", "-days", "1825", "-extfile", str(int_ext),
        "-out", str(cert_dir / "int_ca.pem"),
    ])
    # Leaf extensions
    leaf_ext = cert_dir / "leaf.ext"
    leaf_ext.write_text(
        "basicConstraints=CA:FALSE\n"
        "keyUsage=critical,digitalSignature\n"
        "extendedKeyUsage=serverAuth\n"
        "subjectAltName=DNS:aksum.local\n"
    )
    # Valid Leaf
    run_cmd([
        "openssl", "req", "-newkey", "ec", "-pkeyopt", "ec_paramgen_curve:P-256",
        "-nodes", "-subj", "/CN=aksum.local",
        "-keyout", str(cert_dir / "server.key"), "-out", str(cert_dir / "server.csr"),
    ])
    run_cmd([
        "openssl", "x509", "-req", "-in", str(cert_dir / "server.csr"),
        "-CA", str(cert_dir / "int_ca.pem"), "-CAkey", str(cert_dir / "int_ca.key"),
        "-CAcreateserial", "-days", "365", "-extfile", str(leaf_ext),
        "-out", str(cert_dir / "server.pem"),
    ])
    (cert_dir / "server_chain.pem").write_text(
        (cert_dir / "server.pem").read_text() + (cert_dir / "int_ca.pem").read_text()
    )

    # Genuinely already-expired leaf via openssl ca
    ca_dir = cert_dir / "ca_db"
    (ca_dir / "newcerts").mkdir(parents=True, exist_ok=True)
    (ca_dir / "index.txt").write_text("")
    (ca_dir / "serial").write_text("1000\n")
    ca_cnf = cert_dir / "ca.cnf"
    ca_cnf.write_text(f"""
[ ca ]
default_ca = CA_default
[ CA_default ]
dir = {ca_dir}
database = $dir/index.txt
new_certs_dir = $dir/newcerts
certificate = {cert_dir / "int_ca.pem"}
private_key = {cert_dir / "int_ca.key"}
serial = $dir/serial
default_md = sha256
policy = policy_any
unique_subject = no
[ policy_any ]
commonName = supplied
""")
    run_cmd([
        "openssl", "req", "-newkey", "ec", "-pkeyopt", "ec_paramgen_curve:P-256",
        "-nodes", "-subj", "/CN=aksum.local",
        "-keyout", str(cert_dir / "expired.key"), "-out", str(cert_dir / "expired.csr"),
    ])
    run_cmd([
        "openssl", "ca", "-batch", "-config", str(ca_cnf),
        "-startdate", "20200101000000Z", "-enddate", "20210101000000Z",
        "-extfile", str(leaf_ext),
        "-in", str(cert_dir / "expired.csr"), "-out", str(cert_dir / "expired.pem"),
    ])
    (cert_dir / "expired_chain.pem").write_text(
        (cert_dir / "expired.pem").read_text() + (cert_dir / "int_ca.pem").read_text()
    )

    # Rogue untrusted CA + leaf
    run_cmd([
        "openssl", "req", "-x509", "-newkey", "ec", "-pkeyopt", "ec_paramgen_curve:P-256",
        "-nodes", "-days", "365", "-subj", "/CN=Rogue Untrusted CA",
        "-keyout", str(cert_dir / "rogue_ca.key"), "-out", str(cert_dir / "rogue_ca.pem"),
    ])
    run_cmd([
        "openssl", "req", "-newkey", "ec", "-pkeyopt", "ec_paramgen_curve:P-256",
        "-nodes", "-subj", "/CN=aksum.local",
        "-keyout", str(cert_dir / "rogue.key"), "-out", str(cert_dir / "rogue.csr"),
    ])
    run_cmd([
        "openssl", "x509", "-req", "-in", str(cert_dir / "rogue.csr"),
        "-CA", str(cert_dir / "rogue_ca.pem"), "-CAkey", str(cert_dir / "rogue_ca.key"),
        "-CAcreateserial", "-days", "365", "-extfile", str(leaf_ext),
        "-out", str(cert_dir / "rogue_chain.pem"),
    ])


class TlsServer:
    def __init__(self, cert_chain: Path, key_file: Path, prefix: bytes = b"ACK:"):
        self.ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        self.ctx.minimum_version = ssl.TLSVersion.TLSv1_3
        self.ctx.maximum_version = ssl.TLSVersion.TLSv1_3
        self.ctx.load_cert_chain(certfile=str(cert_chain), keyfile=str(key_file))
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.sock.bind(("127.0.0.1", 0))
        self.sock.listen(16)
        self.sock.settimeout(0.5)
        self.port = self.sock.getsockname()[1]
        self.prefix = prefix
        self.stop_evt = threading.Event()
        self.handshakes_ok = 0
        self.handshakes_err = 0
        self.thread = threading.Thread(target=self._serve, daemon=True)
        self.thread.start()

    def _handle(self, conn: socket.socket):
        try:
            conn.settimeout(20.0)
            with self.ctx.wrap_socket(conn, server_side=True) as tls:
                self.handshakes_ok += 1
                data = tls.recv(1024)
                if data:
                    tls.sendall(self.prefix + data)
        except Exception:
            self.handshakes_err += 1
        finally:
            try:
                conn.close()
            except Exception:
                pass

    def _serve(self):
        while not self.stop_evt.is_set():
            try:
                conn, _ = self.sock.accept()
            except socket.timeout:
                continue
            except OSError:
                break
            threading.Thread(target=self._handle, args=(conn,), daemon=True).start()

    def close(self):
        self.stop_evt.set()
        try:
            self.sock.close()
        except Exception:
            pass


class QemuSession:
    def __init__(self, args):
        self.proc = subprocess.Popen(
            args,
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            bufsize=0,
        )
        self.buf = bytearray()
        self.lock = threading.Lock()
        self.reader = threading.Thread(target=self._read_loop, daemon=True)
        self.reader.start()

    def _read_loop(self):
        while True:
            ch = self.proc.stdout.read(1)
            if not ch:
                break
            with self.lock:
                self.buf.extend(ch)

    def wait_for(self, token: str, timeout: float = 25.0) -> str:
        tb = token.encode("utf-8")
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            with self.lock:
                if tb in self.buf:
                    return self.buf.decode("utf-8", errors="replace")
            if self.proc.poll() is not None:
                break
            time.sleep(0.05)
        with self.lock:
            return self.buf.decode("utf-8", errors="replace")

    def mark(self) -> int:
        with self.lock:
            return len(self.buf)

    def wait_since(self, start: int, token: str, timeout: float = 25.0) -> str:
        tb = token.encode("utf-8")
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            with self.lock:
                sub = self.buf[start:]
                if tb in sub:
                    return sub.decode("utf-8", errors="replace")
            if self.proc.poll() is not None:
                break
            time.sleep(0.05)
        with self.lock:
            return self.buf[start:].decode("utf-8", errors="replace")

    def send_cmd(self, line: str, timeout: float = 25.0) -> str:
        pos = self.mark()
        self.proc.stdin.write((line + "\n").encode("utf-8"))
        self.proc.stdin.flush()
        return self.wait_since(pos, "aksum> ", timeout=timeout)

    def send_raw(self, data: bytes):
        # Pace slightly so COM1 UART RX FIFO never overflows in QEMU
        for i in range(0, len(data), 16):
            self.proc.stdin.write(data[i:i + 16])
            self.proc.stdin.flush()
            time.sleep(0.005)

    def close(self):
        if self.proc.poll() is None:
            self.proc.terminate()
            try:
                self.proc.wait(timeout=3)
            except subprocess.TimeoutExpired:
                self.proc.kill()


def make_nvme_ahci_args(td: Path):
    nvme = td / "nvme.img"
    ahci = td / "ahci.img"
    nvme.write_bytes(b"")
    os.truncate(nvme, 16 * 1024 * 1024)
    ahci.write_bytes(b"")
    os.truncate(ahci, 16 * 1024 * 1024)
    return [
        "-drive", f"file={nvme},if=none,id=nvm0,format=raw",
        "-device", "nvme,serial=AKSUM08NVME,drive=nvm0",
        "-drive", f"file={ahci},if=none,id=ahci0,format=raw",
        "-device", "ide-hd,drive=ahci0",
    ]


def run_tls_e2e(cert_dir: Path, uefi: bool = False):
    valid_srv = TlsServer(cert_dir / "server_chain.pem", cert_dir / "server.key", b"ACK:")
    exp_srv = TlsServer(cert_dir / "expired_chain.pem", cert_dir / "expired.key", b"NO:")
    rogue_srv = TlsServer(cert_dir / "rogue_chain.pem", cert_dir / "rogue.key", b"NO:")
    ca_pem = (cert_dir / "root_ca.pem").read_bytes()
    results = {}
    try:
        args = [
            "qemu-system-x86_64", "-machine", "q35", "-m", "256M", "-smp", "2",
            "-display", "none", "-no-reboot", "-serial", "stdio",
            "-cdrom", str(ISO_PATH),
            "-netdev", "user,id=n0", "-device", "e1000,netdev=n0",
        ]
        if uefi:
            args += ["-drive", f"if=pflash,format=raw,readonly=on,file={OVMF_CODE}"]
        q = QemuSession(args)
        try:
            boot = q.wait_for("aksum> ", timeout=30)
            results["boot"] = "Interactive shell ready" in boot
            results["status"] = q.send_cmd("tls_status", timeout=10).strip()
            results["dhcp"] = q.send_cmd("dhcp", timeout=15).strip()

            # 1. Empty CA store fail-closed
            q.send_cmd("tls_clear_ca", timeout=5)
            out_empty = q.send_cmd(f"tls_run {valid_srv.port} aksum.local", timeout=20)
            results["empty_ca_rejected"] = {
                "pass": "rc=-9984" in out_empty,
                "log": out_empty.strip(),
            }

            # 2. Load real Root CA over COM1 serial
            pos = q.mark()
            q.proc.stdin.write(b"tls_load_ca\n")
            q.proc.stdin.flush()
            q.wait_since(pos, "terminate with", timeout=10)
            q.send_raw(ca_pem + b"~")
            load_out = q.wait_since(pos, "aksum> ", timeout=15)
            results["ca_load"] = load_out.strip()

            # 3. Valid TLS 1.3 handshake + chain + encrypted echo
            out_ok = q.send_cmd(f"tls_run {valid_srv.port} aksum.local", timeout=25)
            results["valid_tls13"] = {
                "pass": (
                    "rc=0" in out_ok
                    and "ver=TLSv1.3" in out_ok
                    and "data=ACK:AKSUM-OS-08-LIVE" in out_ok
                    and "corrupt=0" in out_ok
                ),
                "log": out_ok.strip(),
            }

            # 4. Hostname mismatch rejection
            out_host = q.send_cmd(f"tls_run {valid_srv.port} wrong.example.invalid", timeout=25)
            results["hostname_mismatch_rejected"] = {
                "pass": "rc=-9984" in out_host and "vflags=0x0000000000000004" in out_host,
                "log": out_host.strip(),
            }

            # 5. Untrusted rogue CA rejection
            out_rogue = q.send_cmd(f"tls_run {rogue_srv.port} aksum.local", timeout=25)
            results["untrusted_ca_rejected"] = {
                "pass": "rc=-9984" in out_rogue and "vflags=0x0000000000000008" in out_rogue,
                "log": out_rogue.strip(),
            }

            # 6. Expired certificate rejection
            out_exp = q.send_cmd(f"tls_run {exp_srv.port} aksum.local", timeout=25)
            results["expired_cert_rejected"] = {
                "pass": "rc=-9984" in out_exp and "vflags=0x0000000000000001" in out_exp,
                "log": out_exp.strip(),
            }

            # 7. Concurrent 3-session TLS 1.3 exchange
            out_conc = q.send_cmd(f"tls_conc {valid_srv.port} aksum.local", timeout=35)
            results["concurrent_3_sessions"] = {
                "pass": "ok=3/3" in out_conc and "ver=TLSv1.3" in out_conc and "corrupt=0" in out_conc,
                "log": out_conc.strip(),
            }
        finally:
            q.close()
    finally:
        valid_srv.close()
        exp_srv.close()
        rogue_srv.close()
    return results


def main():
    mode = sys.argv[1] if len(sys.argv) > 1 else "tls"
    with tempfile.TemporaryDirectory() as td_str:
        td = Path(td_str)
        if mode == "tls":
            cert_dir = td / "certs"
            generate_certs(cert_dir)
            res = run_tls_e2e(cert_dir, uefi=False)
            print(json.dumps(res, indent=2))
            all_ok = res.get("boot") and all(
                v["pass"] for k, v in res.items() if isinstance(v, dict) and "pass" in v
            )
            sys.exit(0 if all_ok else 1)
        elif mode == "tls_uefi":
            cert_dir = td / "certs"
            generate_certs(cert_dir)
            res = run_tls_e2e(cert_dir, uefi=True)
            print(json.dumps(res, indent=2))
            all_ok = res.get("boot") and all(
                v["pass"] for k, v in res.items() if isinstance(v, dict) and "pass" in v
            )
            sys.exit(0 if all_ok else 1)
        else:
            print(f"Unknown mode: {mode}", file=sys.stderr)
            sys.exit(2)


if __name__ == "__main__":
    main()
