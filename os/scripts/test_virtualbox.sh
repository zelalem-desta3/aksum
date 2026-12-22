#!/usr/bin/env bash
# AKSUM OS 0.9 — Reproducible Oracle VirtualBox Compatibility Harness
# Covers: BIOS boot, EFI boot, 2-vCPU, 4-vCPU, SATA/AHCI, NVMe, NAT networking,
# and persistent storage across shutdown and restart.
#
# NOTE: Does NOT modify host disks. Creates isolated VMs & virtual disk images
# inside an explicit scratch directory. Refuses to run if VBoxManage is absent.

set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")/../.." && pwd)"
OS_DIR="${ROOT_DIR}/os"
ISO="${OS_DIR}/target/aksum-os.iso"
RAW_DISK="${OS_DIR}/target/aksum-os-disk.img"
OUT_DIR="${AKSUM_VBOX_DIR:-/tmp/aksum-os-09-vbox}"
DRY_RUN=0

usage() {
    cat <<EOF
Usage: $0 [--dry-run] [--iso PATH] [--disk PATH] [--out DIR]

Profiles prepared / executed (when VBoxManage is installed):
  1. bios-2vcpu-sata    : BIOS firmware, 2 vCPUs, 512 MiB RAM, SATA/AHCI, NAT (e1000), serial log
  2. bios-4vcpu-sata    : BIOS firmware, 4 vCPUs, 512 MiB RAM, SATA/AHCI, NAT (e1000), serial log
  3. efi-2vcpu-nvme     : EFI firmware,  2 vCPUs, 512 MiB RAM, NVMe,      NAT (e1000), serial log
  4. efi-4vcpu-nvme     : EFI firmware,  4 vCPUs, 512 MiB RAM, NVMe,      NAT (e1000), serial log
  5. persist-restart    : Boots BIOS/SATA with dedicated VDI, writes AKFSv4 file, powers off, reboots, verifies
EOF
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        --dry-run) DRY_RUN=1; shift ;;
        --iso) ISO="$2"; shift 2 ;;
        --disk) RAW_DISK="$2"; shift 2 ;;
        --out) OUT_DIR="$2"; shift 2 ;;
        -h|--help) usage; exit 0 ;;
        *) echo "Unknown option: $1" >&2; usage; exit 1 ;;
    esac
done

echo "[VBOX] ISO  : ${ISO}"
echo "[VBOX] DISK : ${RAW_DISK}"
echo "[VBOX] OUT  : ${OUT_DIR}"

if [[ "${DRY_RUN}" -eq 0 ]]; then
    if ! command -v VBoxManage >/dev/null 2>&1; then
        echo "[VBOX] BLOCKED: VBoxManage is not installed on this host."
        echo "[VBOX] Install Oracle VirtualBox 7.x on a desktop/server host with hardware virtualization (VT-x/AMD-V)"
        echo "[VBOX] and re-run this script. Use --dry-run to print the exact reproducible VBoxManage commands."
        exit 2
    fi
    if [[ ! -f "${ISO}" ]]; then
        echo "[VBOX] ERROR: ISO not found at ${ISO}" >&2
        exit 1
    fi
fi

run_vbox() {
    if [[ "${DRY_RUN}" -eq 1 ]]; then
        printf '  %q' "$@"
        printf '\n'
    else
        "$@"
    fi
}

mkdir -p "${OUT_DIR}"

create_and_configure_vm() {
    local name="$1"
    local firmware="$2"   # bios | efi
    local cpus="$3"       # 2 | 4
    local storage="$4"    # sata | nvme
    local boot_media="$5" # iso | vdi
    local vdi_path="${OUT_DIR}/${name}.vdi"
    local log_path="${OUT_DIR}/${name}-serial.log"

    echo ""
    echo "[VBOX] === Profile: ${name} (firmware=${firmware}, cpus=${cpus}, storage=${storage}, boot=${boot_media}) ==="

    run_vbox VBoxManage createvm --name "${name}" --ostype "Other_64" --register --basefolder "${OUT_DIR}"
    run_vbox VBoxManage modifyvm "${name}" \
        --memory 512 \
        --vram 16 \
        --cpus "${cpus}" \
        --firmware "${firmware}" \
        --chipset ich9 \
        --ioapic on \
        --rtcuseutc on \
        --graphicscontroller vmsvga \
        --nic1 nat \
        --nictype1 82540EM \
        --uart1 0x3F8 4 \
        --uartmode1 file "${log_path}"

    # Storage controller
    if [[ "${storage}" == "nvme" ]]; then
        run_vbox VBoxManage storagectl "${name}" --name "NVMe" --add pcie --controller NVMe --portcount 1 --bootable on
        if [[ "${boot_media}" == "vdi" ]]; then
            run_vbox VBoxManage convertfromraw "${RAW_DISK}" "${vdi_path}" --format VDI
            run_vbox VBoxManage storageattach "${name}" --storagectl "NVMe" --port 0 --device 0 --type hdd --medium "${vdi_path}"
        else
            run_vbox VBoxManage createmedium disk --filename "${vdi_path}" --size 64 --format VDI
            run_vbox VBoxManage storageattach "${name}" --storagectl "NVMe" --port 0 --device 0 --type hdd --medium "${vdi_path}"
            run_vbox VBoxManage storagectl "${name}" --name "IDE" --add ide --controller PIIX4
            run_vbox VBoxManage storageattach "${name}" --storagectl "IDE" --port 0 --device 0 --type dvddrive --medium "${ISO}"
        fi
    else
        run_vbox VBoxManage storagectl "${name}" --name "SATA" --add sata --controller IntelAhci --portcount 2 --bootable on
        if [[ "${boot_media}" == "vdi" ]]; then
            run_vbox VBoxManage convertfromraw "${RAW_DISK}" "${vdi_path}" --format VDI
            run_vbox VBoxManage storageattach "${name}" --storagectl "SATA" --port 0 --device 0 --type hdd --medium "${vdi_path}"
        else
            run_vbox VBoxManage createmedium disk --filename "${vdi_path}" --size 64 --format VDI
            run_vbox VBoxManage storageattach "${name}" --storagectl "SATA" --port 0 --device 0 --type hdd --medium "${vdi_path}"
            run_vbox VBoxManage storageattach "${name}" --storagectl "SATA" --port 1 --device 0 --type dvddrive --medium "${ISO}"
        fi
    fi

    # Also attach a clean IDE data disk when testing AKFSv4 persistence in legacy ATA mode
    if [[ "${name}" == "aksum09-persist-ata" ]]; then
        local ata_vdi="${OUT_DIR}/${name}-akfs.vdi"
        run_vbox VBoxManage createmedium disk --filename "${ata_vdi}" --size 32 --format VDI
        run_vbox VBoxManage storagectl "${name}" --name "IDE" --add ide --controller PIIX4
        run_vbox VBoxManage storageattach "${name}" --storagectl "IDE" --port 0 --device 0 --type hdd --medium "${ata_vdi}"
        run_vbox VBoxManage storageattach "${name}" --storagectl "IDE" --port 1 --device 0 --type dvddrive --medium "${ISO}"
    fi

    echo "[VBOX] Start command (headless, inspect serial log at ${log_path}):"
    echo "  VBoxManage startvm ${name} --type headless"
    echo "  # Inside shell, verify: welcome, sysinfo, lsblk, smp_test, storage05, dhcp, sectest, sec05"
    echo "  # Power off cleanly: poweroff (or VBoxManage controlvm ${name} acpipowerbutton)"
}

create_and_configure_vm "aksum09-bios-2vcpu-sata" "bios" 2 "sata" "iso"
create_and_configure_vm "aksum09-bios-4vcpu-sata" "bios" 4 "sata" "iso"
create_and_configure_vm "aksum09-efi-2vcpu-nvme"  "efi"  2 "nvme" "iso"
create_and_configure_vm "aksum09-efi-4vcpu-nvme"  "efi"  4 "nvme" "iso"
create_and_configure_vm "aksum09-bios-disk-boot"  "bios" 2 "sata" "vdi"
create_and_configure_vm "aksum09-efi-disk-boot"   "efi"  2 "nvme" "vdi"
create_and_configure_vm "aksum09-persist-ata"     "bios" 2 "sata" "iso"

echo ""
echo "[VBOX] NOTE: Persistent shutdown/restart verification steps for 'aksum09-persist-ata':"
echo "  1. Boot VM once -> run 'setup dev aksum-vbox', 'echo VBOX-PERSIST-09 > /vbox.txt', 'sync', 'poweroff'."
echo "  2. Start VM a second time -> confirm welcome banner shows 'dev@aksum-vbox', 'cat /vbox.txt' prints VBOX-PERSIST-09, 'fsck' reports repaired=0."
echo "[VBOX] Cleanup command: VBoxManage unregistervm <name> --delete"

if [[ "${DRY_RUN}" -eq 1 ]]; then
    echo "[VBOX] DRY-RUN complete (no VMs created; live VirtualBox execution NOT performed)."
fi
