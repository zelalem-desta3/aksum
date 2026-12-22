#!/usr/bin/env python3
"""AKSUM OS 0.9 — Safe Virtual-Disk Installer.

Installs AKSUM OS onto a dedicated virtual disk image (.img) with:
  - Storage target detection & inspection (model/type, capacity, partitions)
  - Clear distinction between boot media (ISO) and target virtual disk
  - Hard safety guards: refuses /dev/* block devices unless explicitly allowed,
    refuses boot ISO / mounted targets, never auto-overwrites without exact
    confirmation token: "INSTALL AKSUM ON <target_filename>"
  - GPT partitioning (sgdisk), FAT32 EFI System Partition (AKSUMESP), optional
    second data partition (AKSUM_DATA)
  - Hybrid BIOS + UEFI Limine installation, kernel, limine.conf, release metadata,
    SHA-256 manifest, and canonical .ኣክ developer examples
  - Atomic staging with failure recovery / rollback (never leaves a corrupted target)
  - Full post-install verification: sgdisk -v, fsck.fat -n, and byte-for-byte
    SHA-256 read-back of every installed file.
"""

import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
from datetime import datetime, timezone
from pathlib import Path

ROOT_DIR = Path(__file__).resolve().parents[2]
OS_DIR = ROOT_DIR / "os"
DEFAULT_KERNEL = OS_DIR / "target" / "aksum-kernel.elf"
DEFAULT_ISO = OS_DIR / "target" / "aksum-os.iso"
DEFAULT_LIMINE_CONF = OS_DIR / "limine.conf"
DEFAULT_LIMINE_DIR = Path(os.environ.get("LIMINE_DIR", "/opt/limine"))
DEFAULT_EXAMPLES_DIR = OS_DIR / "examples"

SECTOR_SIZE = 512
BYTES_PER_MIB = 1024 * 1024
ESP_START_SECTOR = 2048  # 1 MiB offset (1048576 bytes)
GPT_TAIL_RESERVE_SECTORS = 2048  # >= 1 MiB tail for backup GPT + alignment
MIN_SIZE_MB = {"bios": 16, "uefi": 24, "hybrid": 32}
MAX_SIZE_MB = 4096
HARD_MAX_SIZE_MB = 65536  # 64 GiB explicit cap with --allow-large-disk
MAX_LBA48_SECTORS = (1 << 48) - 1
MIN_FAT16_ESP_MB = 14
MAX_ESP_MB = 512

SYSTEM_DIR_PREFIXES = (
    "/boot", "/etc", "/usr", "/bin", "/sbin", "/lib", "/lib64",
    "/proc", "/sys", "/dev", "/var", "/run",
)
WINDOWS_DRIVE_RE = re.compile(r"^[a-zA-Z]:([\\/]|$)")
WINDOWS_DEVICE_RE = re.compile(r"^(\\\\|//)[.?]([\\/]|$)|physicaldrive|harddisk\d+partition", re.IGNORECASE)
WSL_MOUNT_RE = re.compile(r"^/(mnt|cygdrive)/[a-zA-Z](/|$)")


def is_forbidden_host_path(raw_target: str) -> str | None:
    """Return a refusal reason if raw_target resembles a Windows/host physical disk or OS directory."""
    stripped = raw_target.strip()
    if not stripped or "\x00" in stripped:
        return "empty or null-containing target path"
    if WINDOWS_DEVICE_RE.search(stripped):
        return "Windows physical device / volume path is strictly forbidden"
    if WINDOWS_DRIVE_RE.match(stripped):
        return "Windows drive-letter root/path is not allowed (use a dedicated .img file path)"
    if stripped.startswith("\\\\") or stripped.startswith("//"):
        return "UNC / network device path is strictly forbidden"
    if WSL_MOUNT_RE.match(stripped):
        return "WSL/Cygwin host drive mount path is forbidden (use a dedicated .img file in a Linux directory)"
    if stripped.startswith("/dev/"):
        return "host block device under /dev/ is strictly forbidden"
    return None


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        while True:
            chunk = f.read(65536)
            if not chunk:
                break
            h.update(chunk)
    return h.hexdigest()


def run_cmd(args, check=True):
    return subprocess.run(args, check=check, text=True, capture_output=True)


def parse_partitions_sgdisk(target: Path):
    if not target.exists() or target.stat().st_size < 65536:
        return []
    if shutil.which("sgdisk") is None:
        return []
    r = run_cmd(["sgdisk", "-p", str(target)], check=False)
    if r.returncode != 0:
        return []
    parts = []
    in_table = False
    for line in r.stdout.splitlines():
        if line.strip().startswith("Number"):
            in_table = True
            continue
        if in_table and line.strip():
            m = re.match(r"\s*(\d+)\s+(\d+)\s+(\d+)\s+([\d.]+\s+\w+)\s+(\w+)\s*(.*)", line)
            if m:
                parts.append({
                    "number": int(m.group(1)),
                    "start_sector": int(m.group(2)),
                    "end_sector": int(m.group(3)),
                    "size": m.group(4),
                    "code": m.group(5),
                    "name": m.group(6).strip(),
                })
    return parts


def inspect_target(path: Path, boot_iso: Path):
    raw_str = str(path)
    host_reason = is_forbidden_host_path(raw_str)
    is_block = bool(host_reason) or (path.exists() and not path.is_symlink() and path.is_block_device())
    resolved = path.resolve() if host_reason is None else path
    is_iso = (host_reason is None and resolved == boot_iso.resolve()) or path.suffix.lower() == ".iso"
    exists = path.exists() if host_reason is None else False
    size_bytes = path.stat().st_size if exists and not is_block else 0
    role = "BOOT_MEDIA_DO_NOT_OVERWRITE" if is_iso else ("HOST_BLOCK_DEVICE_BLOCKED" if is_block else "VIRTUAL_DISK_TARGET")
    model = "Optical/ISO Boot Media" if is_iso else ("Host/Windows Disk (Blocked)" if is_block else "Virtual Disk Image (.img)")
    parts = parse_partitions_sgdisk(path) if exists and not is_block and not is_iso else []
    return {
        "path": raw_str,
        "name": path.name,
        "role": role,
        "model": model,
        "exists": exists,
        "is_block_device": is_block,
        "is_boot_media": is_iso,
        "size_bytes": size_bytes,
        "size_mib": round(size_bytes / (1024 * 1024), 2) if size_bytes else 0.0,
        "sectors": size_bytes // SECTOR_SIZE if size_bytes else 0,
        "partitions": parts,
    }


def list_devices(search_dirs, boot_iso: Path):
    results = []
    if boot_iso.exists():
        results.append(inspect_target(boot_iso, boot_iso))
    seen = {str(boot_iso.resolve())} if boot_iso.exists() else set()
    for d in search_dirs:
        dp = Path(d)
        if not dp.is_dir():
            continue
        for p in sorted(dp.iterdir()):
            if p.suffix.lower() in (".img", ".raw", ".iso") and str(p.resolve()) not in seen:
                seen.add(str(p.resolve()))
                results.append(inspect_target(p, boot_iso))
    return results


def is_path_mounted(target_str: str) -> bool:
    mounts_file = Path("/proc/mounts")
    if not mounts_file.exists():
        return False
    norm = os.path.realpath(target_str)
    for line in mounts_file.read_text(errors="replace").splitlines():
        fields = line.split()
        if not fields:
            continue
        src_dev, mnt_pt = fields[0], fields[1] if len(fields) > 1 else ""
        if src_dev == target_str or src_dev == norm or src_dev.startswith(norm + "/"):
            return True
        if mnt_pt == norm:
            return True
    return False


def compute_gpt_layout(size_mb: int, mode: str, with_data_part: bool, allow_large_disk: bool = False) -> dict:
    """Validate disk size, 64-bit byte/sector arithmetic, GPT boundaries, and ESP capacity."""
    if not isinstance(size_mb, int) or isinstance(size_mb, bool):
        raise RuntimeError(f"SAFETY REFUSAL: Invalid target size type: {size_mb!r}.")
    min_mb = MIN_SIZE_MB[mode]
    effective_max = HARD_MAX_SIZE_MB if allow_large_disk else MAX_SIZE_MB
    if size_mb < min_mb or size_mb > effective_max:
        hint = (
            f" (pass --allow-large-disk for dedicated virtual disks up to {HARD_MAX_SIZE_MB} MiB)"
            if (not allow_large_disk and MAX_SIZE_MB < size_mb <= HARD_MAX_SIZE_MB)
            else ""
        )
        raise RuntimeError(
            f"Target size {size_mb} MiB out of safe bounds ({min_mb}..{effective_max} MiB) for mode='{mode}'{hint}."
        )

    total_bytes = size_mb * BYTES_PER_MIB
    if total_bytes // BYTES_PER_MIB != size_mb or total_bytes % SECTOR_SIZE != 0:
        raise RuntimeError(f"Integer overflow or unaligned size for {size_mb} MiB.")
    total_sectors = total_bytes // SECTOR_SIZE
    if total_sectors <= ESP_START_SECTOR + GPT_TAIL_RESERVE_SECTORS or total_sectors > MAX_LBA48_SECTORS:
        raise RuntimeError(f"Sector count {total_sectors} outside safe 48-bit LBA GPT bounds.")

    max_usable_end = total_sectors - GPT_TAIL_RESERVE_SECTORS
    if with_data_part and size_mb >= 64:
        esp_mb = min(48, size_mb - 16)
        if esp_mb < MIN_FAT16_ESP_MB or esp_mb > MAX_ESP_MB:
            raise RuntimeError(f"Computed ESP size {esp_mb} MiB outside safe FAT bounds ({MIN_FAT16_ESP_MB}..{MAX_ESP_MB} MiB).")
        esp_sectors = esp_mb * BYTES_PER_MIB // SECTOR_SIZE
        esp_end_sector = ESP_START_SECTOR + esp_sectors - 1
        data_start_sector = esp_end_sector + 1
        data_end_sector = max_usable_end
        if not (ESP_START_SECTOR < esp_end_sector < data_start_sector < data_end_sector <= max_usable_end):
            raise RuntimeError("Insufficient sectors for valid non-overlapping AKSUM_EFI + AKSUM_DATA GPT layout.")
        data_sectors = data_end_sector - data_start_sector + 1
    else:
        esp_end_sector = max_usable_end
        esp_sectors = esp_end_sector - ESP_START_SECTOR + 1
        esp_mb = esp_sectors * SECTOR_SIZE // BYTES_PER_MIB
        if esp_mb < MIN_FAT16_ESP_MB or esp_mb > MAX_ESP_MB:
            raise RuntimeError(f"Single-partition ESP size {esp_mb} MiB outside safe FAT bounds ({MIN_FAT16_ESP_MB}..{MAX_ESP_MB} MiB); omit --no-data-part for large disks.")
        data_start_sector = None
        data_end_sector = None
        data_sectors = 0

    esp_bytes = esp_sectors * SECTOR_SIZE
    esp_offset = ESP_START_SECTOR * SECTOR_SIZE
    if esp_offset + esp_bytes > total_bytes:
        raise RuntimeError("ESP extends beyond end of target virtual disk image.")

    return {
        "size_mb": size_mb,
        "total_bytes": total_bytes,
        "total_sectors": total_sectors,
        "esp_start_sector": ESP_START_SECTOR,
        "esp_end_sector": esp_end_sector,
        "esp_sectors": esp_sectors,
        "esp_bytes": esp_bytes,
        "esp_offset": esp_offset,
        "data_start_sector": data_start_sector,
        "data_end_sector": data_end_sector,
        "data_sectors": data_sectors,
        "fat_type": 16 if esp_bytes < 34 * BYTES_PER_MIB else 32,
    }


def validate_safety(target: Path, boot_iso: Path, size_mb: int, mode: str,
                    confirm: str | None, allow_overwrite: bool,
                    allow_large_disk: bool = False, with_data_part: bool = True):
    target_str = str(target)
    host_reason = is_forbidden_host_path(target_str)
    if host_reason:
        raise RuntimeError(f"SAFETY REFUSAL: '{target_str}' rejected — {host_reason}.")
    if target.is_symlink():
        raise RuntimeError(
            f"SAFETY REFUSAL: '{target_str}' is a symlink. Pass a direct virtual disk image path (.img)."
        )
    if target.exists() and target.is_block_device():
        raise RuntimeError(
            f"SAFETY REFUSAL: '{target_str}' is a host block device. "
            "This installer operates strictly on dedicated virtual disk image files (.img)."
        )
    resolved = target.resolve()
    resolved_str = str(resolved)
    if resolved == Path("/") or any(resolved_str == p or resolved_str.startswith(p + "/") for p in SYSTEM_DIR_PREFIXES):
        raise RuntimeError(
            f"SAFETY REFUSAL: '{resolved_str}' is inside a protected system directory."
        )
    if is_path_mounted(resolved_str):
        raise RuntimeError(f"SAFETY REFUSAL: '{target_str}' is currently mounted.")
    if resolved == boot_iso.resolve() or target.suffix.lower() == ".iso":
        raise RuntimeError(
            f"SAFETY REFUSAL: '{target_str}' is boot/ISO media and cannot be overwritten as an installation target."
        )
    if target.suffix.lower() not in (".img", ".raw"):
        raise RuntimeError(
            f"SAFETY REFUSAL: Target '{target_str}' must be a dedicated virtual disk image (.img or .raw)."
        )

    layout = compute_gpt_layout(size_mb, mode, with_data_part=with_data_part, allow_large_disk=allow_large_disk)

    expected_confirm = f"INSTALL AKSUM ON {target.name}"
    if target.exists() and not allow_overwrite:
        raise RuntimeError(
            f"SAFETY REFUSAL: Target '{target}' already exists. Pass --overwrite and "
            f'--confirm "{expected_confirm}" to replace it safely (with atomic backup/rollback).'
        )
    if confirm != expected_confirm:
        raise RuntimeError(
            f'SAFETY REFUSAL: Missing or mismatched confirmation token. Pass --confirm "{expected_confirm}".'
        )

    parent_dir = target.parent if target.parent.exists() else Path(".")
    free_bytes = shutil.disk_usage(parent_dir).free
    if size_mb <= MAX_SIZE_MB:
        required_bytes = int(layout["total_bytes"] * 2.2)
    else:
        # Large virtual disks (>4096 MiB) are created sparsely; ensure space for ESP staging,
        # metadata, overhead (512 MiB), and backup copy if replacing an existing target.
        existing_bytes = target.stat().st_size if target.exists() else 0
        required_bytes = existing_bytes + (512 * BYTES_PER_MIB)
    if free_bytes < required_bytes:
        raise RuntimeError(
            f"Insufficient free space in '{parent_dir}': need >= {required_bytes // BYTES_PER_MIB} MiB "
            f"for atomic staging and backup, have {free_bytes // BYTES_PER_MIB} MiB."
        )
    return layout


def check_required_tools(mode: str):
    needed = ["sgdisk", "mkfs.fat", "mmd", "mcopy", "mdir", "fsck.fat"]
    if mode in ("bios", "hybrid"):
        needed.append("limine")
    missing = [t for t in needed if shutil.which(t) is None]
    if missing:
        raise RuntimeError(f"Missing required host tools: {', '.join(missing)}")


def build_and_verify_image(
    stage_img: Path,
    size_mb: int,
    mode: str,
    kernel_path: Path,
    limine_conf: Path,
    limine_dir: Path,
    examples_dir: Path,
    with_data_part: bool,
    inject_fail_stage: str | None = None,
    allow_large_disk: bool = False,
):
    """Build complete GPT + ESP (+ optional data part) + Limine + files inside stage_img, then verify."""
    layout = compute_gpt_layout(size_mb, mode, with_data_part=with_data_part, allow_large_disk=allow_large_disk)
    total_bytes = layout["total_bytes"]

    with open(stage_img, "wb") as f:
        f.truncate(total_bytes)

    if stage_img.stat().st_size != total_bytes:
        raise RuntimeError(f"Staging image size mismatch: expected {total_bytes}, got {stage_img.stat().st_size}.")

    # 1. GPT partitioning
    if layout["data_start_sector"] is not None:
        sgdisk_args = [
            "sgdisk", "--clear",
            "-n", f"1:{layout['esp_start_sector']}:{layout['esp_end_sector']}", "-t", "1:EF00", "-c", "1:AKSUM_EFI",
            "-n", f"2:{layout['data_start_sector']}:{layout['data_end_sector']}", "-t", "2:8300", "-c", "2:AKSUM_DATA",
            str(stage_img),
        ]
    else:
        sgdisk_args = [
            "sgdisk", "--clear",
            "-n", f"1:{layout['esp_start_sector']}:{layout['esp_end_sector']}", "-t", "1:EF00", "-c", "1:AKSUM_EFI",
            str(stage_img),
        ]

    r = run_cmd(sgdisk_args, check=False)
    if r.returncode != 0:
        raise RuntimeError(f"sgdisk failed: {r.stderr or r.stdout}")

    if inject_fail_stage == "partition":
        raise RuntimeError("Injected failure after GPT partitioning stage.")

    # 2. Format FAT EFI System Partition in a temporary file, populate, verify, and splice into stage_img
    esp_bytes = layout["esp_bytes"]
    esp_offset = layout["esp_offset"]
    with tempfile.TemporaryDirectory(prefix="aksum_esp_") as td:
        td_path = Path(td)
        esp_img = td_path / "esp.fat"
        with open(esp_img, "wb") as f:
            f.truncate(esp_bytes)

        if esp_bytes < 34 * 1024 * 1024:
            fat_args = ["mkfs.fat", "-F", "16", "-n", "AKSUMESP", str(esp_img)]
        else:
            fat_args = ["mkfs.fat", "-F", "32", "-n", "AKSUMESP"]
            if esp_bytes < 48 * 1024 * 1024:
                fat_args.extend(["-s", "1"])
            fat_args.append(str(esp_img))
        r = run_cmd(fat_args, check=False)
        if r.returncode != 0:
            raise RuntimeError(f"mkfs.fat failed: {r.stderr or r.stdout}")

        # Prepare release metadata using SOURCE_DATE_EPOCH when supplied for reproducibility
        sde = os.environ.get("SOURCE_DATE_EPOCH")
        if sde and sde.isdigit():
            installed_at = datetime.fromtimestamp(int(sde), tz=timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
        else:
            installed_at = datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")

        release_file = td_path / "aksum-release"
        release_file.write_text(
            "NAME=AKSUM OS\n"
            "VERSION=0.9.0\n"
            f"BOOT_MODE={mode}\n"
            "ARCH=x86_64\n"
            "CANONICAL_EXT=.ኣክ\n"
            f"INSTALLED_AT={installed_at}\n"
        )

        # Create directories on FAT ESP
        for d in ["::/EFI", "::/EFI/BOOT", "::/boot", "::/boot/limine", "::/etc", "::/examples"]:
            r = run_cmd(["mmd", "-i", str(esp_img), d], check=False)
            if r.returncode != 0:
                raise RuntimeError(f"mmd {d} failed: {r.stderr or r.stdout}")

        payloads: list[tuple[Path, str]] = [
            (kernel_path, "/boot/aksum-kernel.elf"),
            (limine_conf, "/boot/limine/limine.conf"),
            (release_file, "/etc/aksum-release"),
        ]
        if mode in ("uefi", "hybrid"):
            efi_bin = limine_dir / "BOOTX64.EFI"
            if not efi_bin.exists():
                raise RuntimeError(f"Missing UEFI bootloader: {efi_bin}")
            payloads.append((efi_bin, "/EFI/BOOT/BOOTX64.EFI"))
        if mode in ("bios", "hybrid"):
            bios_sys = limine_dir / "limine-bios.sys"
            if not bios_sys.exists():
                raise RuntimeError(f"Missing BIOS stage: {bios_sys}")
            payloads.append((bios_sys, "/boot/limine/limine-bios.sys"))

        if examples_dir.is_dir():
            for ep in sorted(examples_dir.iterdir()):
                if ep.is_symlink() or not ep.is_file():
                    continue
                if ".." in ep.name or "/" in ep.name or "\\" in ep.name or "\x00" in ep.name or ep.name.startswith("."):
                    continue
                if ep.name.endswith(".ኣክ") or ep.name.endswith(".md") or ep.name.endswith(".ak"):
                    payloads.append((ep, f"/examples/{ep.name}"))

        manifest_lines = []
        for src, dst in payloads:
            if not src.exists():
                raise RuntimeError(f"Missing payload file: {src}")
            manifest_lines.append(f"{sha256_file(src)}  {dst}")

        manifest_file = td_path / "MANIFEST.SHA256"
        manifest_file.write_text("\n".join(manifest_lines) + "\n")
        payloads.append((manifest_file, "/etc/MANIFEST.SHA256"))

        for src, dst in payloads:
            r = run_cmd(["mcopy", "-i", str(esp_img), str(src), f"::{dst}"], check=False)
            if r.returncode != 0:
                raise RuntimeError(f"mcopy {src} -> {dst} failed: {r.stderr or r.stdout}")

        if inject_fail_stage == "copy":
            raise RuntimeError("Injected failure after file copy stage.")

        # Verify FAT32 integrity before splicing
        r = run_cmd(["fsck.fat", "-n", str(esp_img)], check=False)
        if r.returncode != 0:
            raise RuntimeError(f"fsck.fat failed: {r.stderr or r.stdout}")

        # Splice ESP into GPT image at sector 2048
        with open(stage_img, "r+b") as dst_f, open(esp_img, "rb") as src_f:
            dst_f.seek(esp_offset)
            while True:
                buf = src_f.read(65536)
                if not buf:
                    break
                dst_f.write(buf)

        # 3. Install Limine BIOS bootloader stages if bios/hybrid
        if mode in ("bios", "hybrid"):
            r = run_cmd(["limine", "bios-install", str(stage_img)], check=False)
            if r.returncode != 0:
                raise RuntimeError(f"limine bios-install failed: {r.stderr or r.stdout}")

        if inject_fail_stage == "bios":
            raise RuntimeError("Injected failure after BIOS bootloader install stage.")

        # 4. Post-install verification: GPT structure, FAT32 fsck, and full SHA-256 read-back
        r = run_cmd(["sgdisk", "-v", str(stage_img)], check=False)
        if r.returncode != 0 or "No problems found" not in r.stdout:
            raise RuntimeError(f"GPT verification failed: {r.stdout} {r.stderr}")

        verify_esp = td_path / "verify_esp.fat"
        with open(stage_img, "rb") as sf, open(verify_esp, "wb") as vf:
            sf.seek(esp_offset)
            rem = esp_bytes
            while rem > 0:
                chunk = sf.read(min(65536, rem))
                if not chunk:
                    break
                vf.write(chunk)
                rem -= len(chunk)

        r = run_cmd(["fsck.fat", "-n", str(verify_esp)], check=False)
        if r.returncode != 0:
            raise RuntimeError(f"Post-install fsck.fat failed: {r.stdout} {r.stderr}")

        verified_files = []
        for src, dst in payloads:
            out_path = td_path / f"rb_{len(verified_files)}"
            r = run_cmd(["mcopy", "-i", str(verify_esp), f"::{dst}", str(out_path)], check=False)
            if r.returncode != 0:
                raise RuntimeError(f"Read-back failed for {dst}: {r.stderr or r.stdout}")
            expected_h = sha256_file(src)
            actual_h = sha256_file(out_path)
            if actual_h != expected_h:
                raise RuntimeError(f"SHA-256 mismatch on {dst}: expected {expected_h}, got {actual_h}")
            verified_files.append({"path": dst, "bytes": out_path.stat().st_size, "sha256": actual_h})

        if inject_fail_stage == "verify":
            raise RuntimeError("Injected failure during verification stage.")

        return {
            "partitions": parse_partitions_sgdisk(stage_img),
            "verified_files": verified_files,
            "esp_offset_bytes": esp_offset,
            "esp_size_bytes": esp_bytes,
            "gpt_verified": True,
            "fat32_verified": True,
        }


def install_os(args):
    target = Path(args.target)
    boot_iso = Path(args.iso)
    kernel_path = Path(args.kernel)
    limine_conf = Path(args.limine_conf)
    limine_dir = Path(args.limine_dir)
    examples_dir = Path(args.examples_dir)

    # ALWAYS enforce target safety and geometry checks BEFORE checking host tools
    # or touching any file on disk.
    validate_safety(
        target=target,
        boot_iso=boot_iso,
        size_mb=args.size_mb,
        mode=args.mode,
        confirm=args.confirm,
        allow_overwrite=args.overwrite,
        allow_large_disk=args.allow_large_disk,
        with_data_part=not args.no_data_part,
    )
    check_required_tools(args.mode)

    if not kernel_path.exists():
        raise RuntimeError(f"Kernel ELF not found: {kernel_path}")
    if not limine_conf.exists():
        raise RuntimeError(f"Limine config not found: {limine_conf}")

    target.parent.mkdir(parents=True, exist_ok=True)
    stage_img = target.parent / f".{target.name}.staging.{os.getpid()}.tmp"
    backup_img = target.parent / f".{target.name}.backup.{os.getpid()}.bak"
    had_existing = target.exists()

    if had_existing:
        shutil.copy2(target, backup_img)

    try:
        report = build_and_verify_image(
            stage_img=stage_img,
            size_mb=args.size_mb,
            mode=args.mode,
            kernel_path=kernel_path,
            limine_conf=limine_conf,
            limine_dir=limine_dir,
            examples_dir=examples_dir,
            with_data_part=not args.no_data_part,
            inject_fail_stage=args.inject_fail_stage,
            allow_large_disk=args.allow_large_disk,
        )
        os.replace(stage_img, target)
        if backup_img.exists():
            backup_img.unlink()
    except Exception:
        # Failure recovery: remove partial staging file; restore original target intact
        if stage_img.exists():
            stage_img.unlink()
        if had_existing and backup_img.exists():
            os.replace(backup_img, target)
        raise

    result = {
        "status": "PASS",
        "target": str(target),
        "mode": args.mode,
        "size_mb": args.size_mb,
        "size_bytes": target.stat().st_size,
        "sha256": sha256_file(target),
        "rollback_protected": True,
        **report,
    }
    if args.json:
        print(json.dumps(result, indent=2, ensure_ascii=False))
    else:
        print(f"[INSTALL] PASS: {target} ({result['size_mb']} MiB, mode={args.mode})")
        print(f"[INSTALL] SHA-256: {result['sha256']}")
        print(f"[INSTALL] GPT partitions: {len(result['partitions'])} (verified={result['gpt_verified']}, fat32={result['fat32_verified']})")
        for pt in result["partitions"]:
            print(f"  p{pt['number']}: {pt['name']} ({pt['code']}) {pt['start_sector']}..{pt['end_sector']} [{pt['size']}]")
        print(f"[INSTALL] Verified files ({len(result['verified_files'])}):")
        for vf in result["verified_files"]:
            print(f"  {vf['path']} ({vf['bytes']} B) {vf['sha256'][:16]}...")
    return 0


def main():
    parser = argparse.ArgumentParser(description="AKSUM OS 0.9 Safe Virtual-Disk Installer")
    sub = parser.add_subparsers(dest="cmd", required=True)

    p_list = sub.add_parser("list", help="Detect and inspect virtual disk targets vs boot media")
    p_list.add_argument("--dir", action="append", default=[str(OS_DIR / "target")], help="Directory to scan")
    p_list.add_argument("--iso", default=str(DEFAULT_ISO), help="Boot ISO path")
    p_list.add_argument("--json", action="store_true")

    p_inst = sub.add_parser("install", help="Safely install AKSUM OS onto a dedicated virtual disk image")
    p_inst.add_argument("--target", required=True, help="Target virtual disk image (.img)")
    p_inst.add_argument("--size-mb", type=int, default=64, help="Disk size in MiB (default: 64)")
    p_inst.add_argument("--mode", choices=["bios", "uefi", "hybrid"], default="hybrid")
    p_inst.add_argument("--kernel", default=str(DEFAULT_KERNEL))
    p_inst.add_argument("--iso", default=str(DEFAULT_ISO))
    p_inst.add_argument("--limine-conf", default=str(DEFAULT_LIMINE_CONF))
    p_inst.add_argument("--limine-dir", default=str(DEFAULT_LIMINE_DIR))
    p_inst.add_argument("--examples-dir", default=str(DEFAULT_EXAMPLES_DIR))
    p_inst.add_argument("--no-data-part", action="store_true", help="Omit optional AKSUM_DATA partition")
    p_inst.add_argument("--allow-large-disk", action="store_true", help=f"Allow dedicated virtual disk images >{MAX_SIZE_MB} MiB up to {HARD_MAX_SIZE_MB} MiB (sparse, with GPT/ESP checks)")
    p_inst.add_argument("--overwrite", action="store_true", help="Allow replacing existing target image")
    p_inst.add_argument("--confirm", default=None, help='Exact token: "INSTALL AKSUM ON <filename>"')
    p_inst.add_argument("--inject-fail-stage", choices=["partition", "copy", "bios", "verify"], default=None, help=argparse.SUPPRESS)
    p_inst.add_argument("--json", action="store_true")

    args = parser.parse_args()
    try:
        if args.cmd == "list":
            devs = list_devices(args.dir, Path(args.iso))
            if args.json:
                print(json.dumps(devs, indent=2))
            else:
                print("=== AKSUM OS 0.9 Storage Target Inspection ===")
                for d in devs:
                    tag = "BOOT MEDIA" if d["is_boot_media"] else ("BLOCKED HOST DEV" if d["is_block_device"] else "VIRTUAL TARGET")
                    print(f"  [{tag}] {d['path']} — {d['model']}, {d['size_mib']} MiB ({d['sectors']} sectors)")
                    if d["partitions"]:
                        for pt in d["partitions"]:
                            print(f"      p{pt['number']}: {pt['name']} ({pt['code']}) {pt['size']}")
                    else:
                        print("      (no GPT partition table)")
            return 0
        return install_os(args)
    except Exception as exc:
        print(f"[INSTALL] ERROR: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
