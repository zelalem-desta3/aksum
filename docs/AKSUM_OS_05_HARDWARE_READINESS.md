# AKSUM OS 0.5 — Hardware Readiness & Deployment Notes

**Status summary:** Virtualized x86-64 validation in QEMU (`pc` / `qemu64` TCG, BIOS & UEFI/OVMF, `-smp 2` and `-smp 4`) is **PASS**. **Physical bare-metal hardware boot is `NOT IMPLEMENTED` / untested** in this environment because no physical x86-64 target machine is attached.

---

## 1. Tested Virtual Platform Inventory

| Subsystem | Virtual Hardware (QEMU) | Driver / Module | Status |
|---|---|---|---|
| CPU Architecture | x86-64 (`qemu64`, APIC, SSE2, LM, NX; RDRAND=0 under TCG) | `os/src/arch/x86_64/cpu.ak`, `ctx.s` | `PASS` (QEMU) |
| SMP & Interrupts | ACPI MADT (`lapics=2/4`, `ioapics=1`, `0xFEE00000`), Limine v8 SMP AP bring-up, per-core GDT/TSS/IST1/IDT, LAPIC periodic timer (`0xEF`), `IPI_VEC_RESCHED` (`0xF0`) | `os/src/arch/x86_64/smp.ak`, `acpi.ak`, `apic.ak`, `main.ak` | `PASS` (QEMU) |
| Boot Firmware | SeaBIOS (El-Torito hybrid) & OVMF UEFI (`BOOTX64.EFI`) via Limine 8.7.0 | `os/src/boot/limine.ak`, `os/limine.conf` | `PASS` (QEMU) |
| Primary Storage | ATA PIO primary master (AKFSv4 persistent disk, backup superblock, CRC) | `os/src/drivers/ata.ak`, `os/src/fs/akfs.ak` | `PASS` (QEMU) |
| Optical Media | ATAPI ISO-9660 Rock Ridge (`/apps/*.elf` dynamic ELF64 loader) | `os/src/drivers/atapi.ak`, `os/src/fs/iso9660.ak` | `PASS` (QEMU) |
| SATA HBA | Intel ICH9 AHCI (`0x8086:0x2922`, BAR5 ABAR, port 0, `IDENTIFY`, `READ/WRITE DMA EXT`, TFES/bounds guard) | `os/src/drivers/ahci.ak` | `PASS` (BIOS & UEFI) |
| NVMe PCIe | QEMU NVMe 1.4 (`0x1B36:0x0010`, BAR0/BAR1 MMIO, Admin SQ/CQ, I/O QID=1, `READ/WRITE`, bounds guard) | `os/src/drivers/nvme.ak` | `PASS` (BIOS); `PARTIAL` (UEFI OVMF reports `stage=1`, graceful fallback) |
| Networking | Intel e1000 (`0x8086:0x100E`, RX/TX rings, ARP, ICMP, UDP, DHCP RFC-2131, DNS RFC-1035, TCP client/retransmit, TCP server 3 concurrent clients) | `os/src/drivers/e1000.ak`, `os/src/net/tcp_live.ak`, `dhcp_dns.ak` | `PASS` (QEMU SLIRP & socket proxy) |
| Security & Crypto | W^X enforcement, device caps (`CAP_DEV_DISK`, `CAP_NET_BIND_LOW`, `CAP_PROC_MIGRATE`), resource limits, lock-order detector, ChaCha20 CSPRNG (`RDRAND`-seeded when present) | `os/src/sys/security.ak`, `os/src/sched/sync.ak` | `PASS` (QEMU) |
| TLS 1.3 / X.509 | No custom TLS implemented | `tls_status` shell command | `NOT IMPLEMENTED` / `PARTIAL` |
| Physical Hardware Boot | Real motherboard UEFI/BIOS, physical AHCI/NVMe, physical Intel NIC, IOMMU/DMAR | — | `NOT IMPLEMENTED` (no physical target available) |

---

## 2. Verified Artifacts & Digests

- `os/target/aksum-kernel.elf` — `598,016` bytes — SHA-256: `8341d62841a3800b14e718289ba4d70577ecaae4015f3c03a94aa7974149f300`
- `os/target/aksum-os-0.5-bootable.iso` — `4,593,664` bytes — SHA-256: `a58444f9e19cde151450e0625f9f079aab0860e0cd5726a7001c3f6d10b5c321`
- `os/target/logs_05/tcp_loss.pcap` — `1,413` bytes — SHA-256: `3e5afab989d8b4e168492a69a9aaafb8538d6d84e4d6537e441f50ae003fabab`

W^X audit (`readelf -lW`):
- `os/target/aksum-kernel.elf`: `0` RWX (`RWE`) segments
- `os/userspace/build/*.elf` (21 binaries): `0` RWX (`RWE`) segments

---

## 3. Non-Destructive Testing & Recovery Procedure (Future Bare-Metal Target)

1. **Validate ISO before writing media:**
   ```bash
   LIMINE_DIR=/tmp/limine ./c-compiler/build/aksum os validate-boot --dir os --iso os/target/aksum-os-0.5-bootable.iso
   ```
2. **Use a dedicated disposable USB stick only (never an OS disk):** verify device path carefully, flash the hybrid BIOS+UEFI ISO, and boot with serial console (`COM1`, 115200 8N1) attached.
3. **BIOS/UEFI firmware settings:** disable Secure Boot (unsigned Limine image) and enable ACPI/APIC + AHCI mode.
4. **Known bare-metal gaps to address before daily-driver use:**
   - Replace `limine_smp` polling loop + single global `g_mig_*` slot with full per-core runqueues and lock-free work stealing.
   - Diagnose why OVMF UEFI returns `stage=1` on QEMU NVMe (likely PCIe BAR0/BAR1 placement or PCI subclass/prog_if enumeration under OVMF).
   - Add x2APIC support for systems with >255 APIC IDs, IOMMU/VT-d DMA isolation, MSI/MSI-X interrupts, real-world NIC drivers beyond `e1000`, and link a reviewed external TLS 1.3 library.
   - Verify hardware `RDRAND`/`RDSEED` seeding on a real CPU (under QEMU TCG `-cpu qemu64`, `rdrand=0`).
   - Run AKFSv4 recovery (`fsck`) and backup superblock restore on power-loss hardware tests before storing important data.
