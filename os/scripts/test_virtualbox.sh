#!/usr/bin/env bash
# AKSUM OS 1.0 RC — Reproducible Oracle VirtualBox Compatibility Harness
# Covers: BIOS boot, EFI boot, 2-vCPU, 4-vCPU, SATA/AHCI, NVMe, NAT networking,
# and persistent storage across shutdown and restart.
#
# SAFETY:
# - Never modifies host disks.
# - Attaches the installation ISO AT MOST ONCE per VM (0 times on VDI disk-boot VMs).
# - Idempotent creation: skips creating VMs that already exist outside --cleanup.
# - --cleanup only unregisters VMs created inside OUT_DIR matching VM_PREFIX.
# - Exits with code 2 (BLOCKED) if VBoxManage is absent (use --dry-run to inspect commands).

set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")/../.." && pwd)"
OS_DIR="${ROOT_DIR}/os"
DEFAULT_ISO="${OS_DIR}/target/aksum-os.iso"
if [[ ! -f "${DEFAULT_ISO}" && -f "${ROOT_DIR}/dist/os-release/aksum-os.iso" ]]; then
    DEFAULT_ISO="${ROOT_DIR}/dist/os-release/aksum-os.iso"
fi
DEFAULT_DISK="${OS_DIR}/target/aksum-os-disk.img"
if [[ ! -f "${DEFAULT_DISK}" && -f "${ROOT_DIR}/dist/os-release/aksum-os-disk.img" ]]; then
    DEFAULT_DISK="${ROOT_DIR}/dist/os-release/aksum-os-disk.img"
fi

ISO="${DEFAULT_ISO}"
RAW_DISK="${DEFAULT_DISK}"
OUT_DIR="${AKSUM_VBOX_DIR:-/tmp/aksum-os-10-vbox}"
VM_PREFIX="${AKSUM_VM_PREFIX:-aksum10}"
RAM_MB="${AKSUM_VM_RAM_MB:-2048}"
DRY_RUN=0
DO_CLEANUP=0

usage() {
    cat <<EOF
Usage: $0 [--dry-run] [--cleanup] [--iso PATH] [--disk PATH] [--out DIR] [--vm-prefix PREFIX] [--ram-mb MB]

Profiles prepared / executed (when VBoxManage is installed):
  1. <prefix>-bios-2vcpu-sata : BIOS firmware, 2 vCPUs, SATA/AHCI, NAT (e1000), single ISO
  2. <prefix>-bios-4vcpu-sata : BIOS firmware, 4 vCPUs, SATA/AHCI, NAT (e1000), single ISO
  3. <prefix>-efi-2vcpu-nvme  : EFI firmware,  2 vCPUs, NVMe,      NAT (e1000), single ISO
  4. <prefix>-efi-4vcpu-nvme  : EFI firmware,  4 vCPUs, NVMe,      NAT (e1000), single ISO
  5. <prefix>-bios-disk-boot  : BIOS firmware, 2 vCPUs, SATA/AHCI, installed VDI (no ISO)
  6. <prefix>-efi-disk-boot   : EFI firmware,  2 vCPUs, NVMe,      installed VDI (no ISO)
  7. <prefix>-persist-ata     : BIOS firmware, 2 vCPUs, IDE ATA HDD + single IDE ISO
EOF
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        --dry-run) DRY_RUN=1; shift ;;
        --cleanup) DO_CLEANUP=1; shift ;;
        --iso) ISO="$2"; shift 2 ;;
        --disk) RAW_DISK="$2"; shift 2 ;;
        --out) OUT_DIR="$2"; shift 2 ;;
        --vm-prefix) VM_PREFIX="$2"; shift 2 ;;
        --ram-mb) RAM_MB="$2"; shift 2 ;;
        -h|--help) usage; exit 0 ;;
        *) echo "Unknown option: $1" >&2; usage; exit 1 ;;
    esac
done

echo "[VBOX] ISO    : ${ISO}"
echo "[VBOX] DISK   : ${RAW_DISK}"
echo "[VBOX] OUT    : ${OUT_DIR}"
echo "[VBOX] PREFIX : ${VM_PREFIX}"
echo "[VBOX] RAM_MB : ${RAM_MB}"

if [[ "${DRY_RUN}" -eq 0 ]]; then
    if ! command -v VBoxManage >/dev/null 2>&1; then
        echo "[VBOX] BLOCKED: VBoxManage is not installed on this host."
        echo "[VBOX] Install Oracle VirtualBox 7.x on a host with hardware virtualization (VT-x/AMD-V)"
        echo "[VBOX] and re-run this script. Use --dry-run to inspect the exact VBoxManage commands."
        exit 2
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

PROFILES=(
    "${VM_PREFIX}-bios-2vcpu-sata"
    "${VM_PREFIX}-bios-4vcpu-sata"
    "${VM_PREFIX}-efi-2vcpu-nvme"
    "${VM_PREFIX}-efi-4vcpu-nvme"
    "${VM_PREFIX}-bios-disk-boot"
    "${VM_PREFIX}-efi-disk-boot"
    "${VM_PREFIX}-persist-ata"
)

if [[ "${DO_CLEANUP}" -eq 1 ]]; then
    echo "[VBOX] === Safe Scoped Cleanup (only ${VM_PREFIX}-* inside ${OUT_DIR}) ==="
    for name in "${PROFILES[@]}"; do
        if [[ "${DRY_RUN}" -eq 1 ]]; then
            echo "  # If ${name} exists and its CfgFile resides under ${OUT_DIR}:"
            run_vbox VBoxManage unregistervm "${name}" --delete
        elif VBoxManage showvminfo "${name}" --machinereadable >/dev/null 2>&1; then
            cfg_file="$(VBoxManage showvminfo "${name}" --machinereadable | sed -n 's/^CfgFile="\(.*\)"$/\1/p')"
            if [[ -n "${cfg_file}" && "${cfg_file}" == "${OUT_DIR}/"* ]]; then
                run_vbox VBoxManage unregistervm "${name}" --delete
            else
                echo "[VBOX] SKIP: '${name}' resides outside ${OUT_DIR} (${cfg_file:-unknown}); refusing to delete."
            fi
        else
            echo "[VBOX] OK: '${name}' not registered."
        fi
    done
    exit 0
fi

if [[ "${DRY_RUN}" -eq 0 && ! -f "${ISO}" ]]; then
    echo "[VBOX] ERROR: ISO not found at ${ISO}" >&2
    exit 1
fi

mkdir -p "${OUT_DIR}"

create_and_configure_vm() {
    local name="$1"
    local firmware="$2"   # bios | efi
    local cpus="$3"       # 2 | 4
    local storage="$4"    # sata | nvme | ide
    local boot_media="$5" # iso | vdi
    local vdi_path="${OUT_DIR}/${name}.vdi"
    local log_path="${OUT_DIR}/${name}-serial.log"

    echo ""
    echo "[VBOX] === Profile: ${name} (firmware=${firmware}, cpus=${cpus}, storage=${storage}, boot=${boot_media}) ==="

    if [[ "${DRY_RUN}" -eq 0 ]] && VBoxManage showvminfo "${name}" --machinereadable >/dev/null 2>&1; then
        echo "[VBOX] SKIP: VM '${name}' already exists (idempotent; pass --cleanup to remove scoped VMs)."
        return 0
    fi

    run_vbox VBoxManage createvm --name "${name}" --ostype "Other_64" --register --basefolder "${OUT_DIR}"

    if [[ "${boot_media}" == "iso" ]]; then
        run_vbox VBoxManage modifyvm "${name}" \
            --memory "${RAM_MB}" \
            --vram 16 \
            --cpus "${cpus}" \
            --firmware "${firmware}" \
            --chipset ich9 \
            --ioapic on \
            --rtcuseutc on \
            --graphicscontroller vmsvga \
            --mouse ps2 \
            --keyboard ps2 \
            --boot1 dvd --boot2 disk --boot3 none --boot4 none \
            --nic1 nat \
            --nictype1 82540EM \
            --uart1 0x3F8 4 \
            --uartmode1 file "${log_path}"
    else
        run_vbox VBoxManage modifyvm "${name}" \
            --memory "${RAM_MB}" \
            --vram 16 \
            --cpus "${cpus}" \
            --firmware "${firmware}" \
            --chipset ich9 \
            --ioapic on \
            --rtcuseutc on \
            --graphicscontroller vmsvga \
            --mouse ps2 \
            --keyboard ps2 \
            --boot1 disk --boot2 none --boot3 none --boot4 none \
            --nic1 nat \
            --nictype1 82540EM \
            --uart1 0x3F8 4 \
            --uartmode1 file "${log_path}"
    fi

    # Storage controller (ISO attached AT MOST ONCE per VM)
    if [[ "${storage}" == "nvme" ]]; then
        run_vbox VBoxManage storagectl "${name}" --name "NVMe" --add pcie --controller NVMe --portcount 1 --bootable on
        if [[ "${boot_media}" == "vdi" ]]; then
            run_vbox VBoxManage convertfromraw "${RAW_DISK}" "${vdi_path}" --format VDI
            run_vbox VBoxManage storageattach "${name}" --storagectl "NVMe" --port 0 --device 0 --type hdd --medium "${vdi_path}"
        else
            run_vbox VBoxManage createmedium disk --filename "${vdi_path}" --size 1024 --format VDI
            run_vbox VBoxManage storageattach "${name}" --storagectl "NVMe" --port 0 --device 0 --type hdd --medium "${vdi_path}"
            run_vbox VBoxManage storagectl "${name}" --name "IDE" --add ide --controller PIIX4
            run_vbox VBoxManage storageattach "${name}" --storagectl "IDE" --port 0 --device 0 --type dvddrive --medium "${ISO}"
        fi
    elif [[ "${storage}" == "ide" ]]; then
        # Dedicated legacy ATA persistence test: exactly ONE IDE HDD + ONE IDE DVD ISO
        local ata_vdi="${OUT_DIR}/${name}-akfs.vdi"
        run_vbox VBoxManage storagectl "${name}" --name "IDE" --add ide --controller PIIX4 --bootable on
        run_vbox VBoxManage createmedium disk --filename "${ata_vdi}" --size 64 --format VDI
        run_vbox VBoxManage storageattach "${name}" --storagectl "IDE" --port 0 --device 0 --type hdd --medium "${ata_vdi}"
        run_vbox VBoxManage storageattach "${name}" --storagectl "IDE" --port 1 --device 0 --type dvddrive --medium "${ISO}"
    else
        run_vbox VBoxManage storagectl "${name}" --name "SATA" --add sata --controller IntelAhci --portcount 2 --bootable on
        if [[ "${boot_media}" == "vdi" ]]; then
            run_vbox VBoxManage convertfromraw "${RAW_DISK}" "${vdi_path}" --format VDI
            run_vbox VBoxManage storageattach "${name}" --storagectl "SATA" --port 0 --device 0 --type hdd --medium "${vdi_path}"
        else
            run_vbox VBoxManage createmedium disk --filename "${vdi_path}" --size 1024 --format VDI
            run_vbox VBoxManage storageattach "${name}" --storagectl "SATA" --port 0 --device 0 --type hdd --medium "${vdi_path}"
            run_vbox VBoxManage storageattach "${name}" --storagectl "SATA" --port 1 --device 0 --type dvddrive --medium "${ISO}"
        fi
    fi

    echo "[VBOX] Start command (headless, inspect serial log at ${log_path}):"
    echo "  VBoxManage startvm ${name} --type headless"
    echo "  # Inside shell, verify: welcome, whoami, sysinfo, lsblk, smp_test, storage05, dhcp, sectest, sec05"
    echo "  # Power off cleanly: poweroff (or VBoxManage controlvm ${name} acpipowerbutton)"
}

create_and_configure_vm "${VM_PREFIX}-bios-2vcpu-sata" "bios" 2 "sata" "iso"
create_and_configure_vm "${VM_PREFIX}-bios-4vcpu-sata" "bios" 4 "sata" "iso"
create_and_configure_vm "${VM_PREFIX}-efi-2vcpu-nvme"  "efi"  2 "nvme" "iso"
create_and_configure_vm "${VM_PREFIX}-efi-4vcpu-nvme"  "efi"  4 "nvme" "iso"
create_and_configure_vm "${VM_PREFIX}-bios-disk-boot"  "bios" 2 "sata" "vdi"
create_and_configure_vm "${VM_PREFIX}-efi-disk-boot"   "efi"  2 "nvme" "vdi"
create_and_configure_vm "${VM_PREFIX}-persist-ata"     "bios" 2 "ide"  "iso"

echo ""
echo "[VBOX] NOTE: Persistent shutdown/restart verification steps for '${VM_PREFIX}-persist-ata':"
echo "  1. Boot VM once -> run 'setup dev aksum-vbox', 'echo VBOX-PERSIST-10 > /vbox.txt', 'sync', 'poweroff'."
echo "  2. Start VM a second time -> confirm welcome banner shows 'dev@aksum-vbox', 'cat /vbox.txt' prints VBOX-PERSIST-10, 'fsck' reports repaired=0."
echo "[VBOX] Scoped cleanup command: $0 --cleanup --out ${OUT_DIR} --vm-prefix ${VM_PREFIX}"

if [[ "${DRY_RUN}" -eq 1 ]]; then
    echo "[VBOX] DRY-RUN complete (no VMs created; live VirtualBox execution NOT performed)."
fi
