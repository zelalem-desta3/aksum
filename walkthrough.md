# Security Summary

**Reviewed Files**: 6 (`os/scripts/install_aksum_os.py`, `os/scripts/test_installer.py`, `os/scripts/build_dist_09.sh`, `os/scripts/clean_repro_build.sh`, `.github/workflows/os-release.yml`, `.gitignore`) + `bun.lock` dependency audit
**Issues Resolved**: 5

### Issues Resolved
| Area | File | Line | What Was Happening | Impact | Status | How It Was Fixed |
|---|---|---|---|---|---|---|
| Host block-device bypass flag | `os/scripts/install_aksum_os.py` | 537 | A hidden `--allow-block-device` option allowed overriding the host block-device refusal check. | High | Fixed | Removed the flag and parameter completely so the installer strictly accepts dedicated `.img`/`.raw` virtual disk image files. |
| Windows & WSL host disk paths not blocked | `os/scripts/install_aksum_os.py` | 48 | Paths such as `\\.\PhysicalDrive0`, `C:\...`, UNC paths, and `/mnt/c/...` were not explicitly rejected on all platforms. | High | Fixed | Added `is_forbidden_host_path()` to unconditionally reject Windows device paths, drive letters, UNC paths, WSL/Cygwin host mounts, and `/dev/*`. |
| Symlinks & protected system directories | `os/scripts/install_aksum_os.py` | 150 | Symlink targets and paths inside `/boot`, `/etc`, `/usr`, etc. were not explicitly blocked before staging. | Medium | Fixed | Added symlink refusal, protected system-directory checks, size upper bounds (`4096 MiB`), and free-space verification (`>= 2.2x`). |
| Mounted-path prefix collision | `os/scripts/install_aksum_os.py` | 133 | `startswith(norm)` could falsely match sibling paths sharing the same prefix. | Low | Fixed | Switched to exact match or trailing-slash (`norm + "/"`) and mount-point comparison. |
| Bundled payload path safety | `os/scripts/install_aksum_os.py` | 290 | Copying from `examples_dir` did not explicitly skip symlinks, dotfiles, or traversal names. | Low | Fixed | Added symlink, dotfile, null-byte, separator, and `..` rejection before staging example files. |

### Safeguards Verified
| Area | File | How It's Protected |
|---|---|---|
| Confirmation & overwrite guards | `os/scripts/install_aksum_os.py` | Requires `--overwrite` plus exact token `"INSTALL AKSUM ON <filename>"` and refuses `.iso` boot media. |
| Atomic rollback & verification | `os/scripts/install_aksum_os.py` | Stages writes on a temp file, validates GPT (`sgdisk -v`), FAT (`fsck.fat -n`), and SHA-256 read-back, and restores any pre-existing image intact on failure. |
| Supply-chain pinning | `os/scripts/fetch_mbedtls.sh` | Verifies Mbed TLS v3.6.2 archive against pinned SHA-256 before extraction. |
| Package dependencies | `bun.lock` | `bun audit` checked 235 packages with 0 vulnerabilities. |

## PoC Verification

### Host / Windows Disk Targeting & Bypass Prevention

#### Summary
| Field | Value |
|---|---|
| Issue Type | Unintended destructive host/Windows disk overwrite |
| Impact | High |
| Affected File | `os/scripts/install_aksum_os.py:48-190` |
| Test Scenario | Pass `\\.\PhysicalDrive0`, `//./PhysicalDrive1`, `C:\Windows\System32\disk.img`, `\\server\share\disk.img`, `/mnt/c/Users/dev/disk.img`, `/boot/aksum-test.img`, symlink target, and `/dev/sda --allow-block-device` |

#### How It Was Fixed
Removed the `--allow-block-device` option completely and added unconditional pre-flight checks rejecting Windows physical/volume/drive/UNC/WSL paths, symlinks, `/dev/*`, protected system directories, and out-of-bounds image sizes before any file is opened for writing.

#### Step-by-Step Trace
| Step | What Happens in the Code | Outcome |
|---|---|---|
| 1 | Test command enters `main()` in `os/scripts/install_aksum_os.py` | `--allow-block-device` is rejected as an unrecognized argument |
| 2 | Validated flags pass into `validate_safety()` calling `is_forbidden_host_path()` | Windows, UNC, WSL, and `/dev/*` paths raise `SAFETY REFUSAL` |
| 3 | Symlink, system-directory, mount, ISO, confirmation, size, and space checks run | Refused before any staging file or `sgdisk` invocation occurs |

#### Conclusion
**Fix Verified** - Verified by `python3 os/scripts/test_installer.py` (`23/23 PASS`); no installer invocation can target a host Linux or Windows disk.
