# AKSUM Test Results

## Latest Verification Run (2026-12-16 — AKSUM 3.0.1 + Bare-Metal OS Enablement)

### 1. Native C11 Compiler, Linker, Safety, Bare-Metal & WASM Backends (`c-compiler/`)
- **`make -C c-compiler clean && make -C c-compiler`** (`-std=c11 -Wall -Wextra -Werror -O2`): **PASS (0 warnings)**
- **`make -C c-compiler test`**: **PASS (46 / 46 suites)**
- **`make -C c-compiler test-san`** (`-fsanitize=address,undefined -fno-omit-frame-pointer`): **PASS (46 / 46 suites, 0 leaks, 0 UB)**
- **Bare-metal & OS compiler suites (`test_v303_*`)**: `x86_64-none-elf`, `--freestanding`, `--no-stdlib`, `--emit=obj/elf`, `-T`, `-e`, `--stack-size`, `.s` assembly linking, `@packed`/`@repr(C)`/`@align`/`@section`, `volatile_read/write{8,16,32,64}`, `atomic_*64`, `never`, and `aksum os <init|check|build|image|run|test|info|clean>`.

### 2. AKSUM OS Kernel, ISO Image, Userland Sample & Host Unit Tests (`os/`)
- **`./c-compiler/build/aksum os check --dir os`**: **PASS** (`src/main.ak`, `target=x86_64-none-elf`, `freestanding=true`, `no_stdlib=true`)
- **`./c-compiler/build/aksum os build --dir os`**: **PASS** (`os/target/aksum-kernel.elf`, 120,912 bytes, `ET_EXEC`, `EM_X86_64`, `entry=0xffffffff80000000`, 3 W^X `PT_LOAD` segments `R E`/`R`/`RW`, `.limine_requests` 0x108 bytes, 9 sections verified via `readelf -h -l -S`)
- **`./c-compiler/build/aksum os image --dir os`**: **PASS** (`os/target/aksum-os.iso`, 176,128 bytes ECMA-119 ISO-9660 with `/boot/aksum-kernel.elf` and `/boot/limine/limine.conf`)
- **Ring-3 sample ELF**: `./c-compiler/build/aksum build --target=x86_64-none-elf --freestanding --no-stdlib --emit=elf -O2 os/userspace/hello_ring3.ak -o os/target/hello_ring3.elf` **PASS** (`ET_EXEC`, `EM_X86_64`, `entry=0x401000`)
- **`./c-compiler/build/aksum os test --dir os`**: **PASS (4 / 4 suites)**
  - `os/tests/mm_test.ak` (PMM, 4-level VMM, coalescing heap)
  - `os/tests/arch_sched_test.ak` (GDT/IDT/TSS encoding, SpinLock/Mutex, priority round-robin scheduler)
  - `os/tests/drivers_fs_test.ak` (PCI ECAM/CFG, PS/2 scancode ring, VirtIO split virtqueue, VFS/RAMFS, FAT32 BPB/FAT/8.3)
  - `os/tests/net_sys_gui_test.ak` (ARP/IPv4/RFC1071/ICMP/TCP FSM/DNS/Firewall, syscall user-pointer validation/IPC, Ring-3 ELF64 loader W^X enforcement, framebuffer compositor + shell)

### 3. WebAssembly, Self-Hosting, CI & Web Workbench
- **`node --test tests/wasm_e2e.test.mjs`**: **PASS (9 / 9 suites)** (`wasm32-wasi` & standalone `wasm32`)
- **`node --test tests/lsp_e2e.test.mjs` & `tests/test_studio_e2e.mjs`**: **PASS (3 / 3 each)**
- **`bash scripts/ci_verify.sh`**: **PASS (all 9 gates including Stage 2 == Stage 3 bootstrap fixpoint, apps `01..11`, demos `demo_a..e`, benchmarks, reproducibility tarball + SBOM, tooling, `npm run lint`, `npm test`)**

### 4. Environment Tooling Constraints
- **Available and verified**: `gcc`, `as` (binutils), `readelf`, `objdump`, `node` v22 (`WebAssembly` + `node:wasi`), `npm`, `tsx`, `openssl`.
- **Unavailable on host (NOT executed natively via these external tools)**: `qemu-system-x86_64`, `ovmf`, `xorriso`, `limine`, `gdb`, `nasm`, `clang`, `llc`, `qemu-aarch64`, `wasmtime`, `wasmer`, `wabt`, `Xvfb`. Because `qemu-system-x86_64` and `ovmf` are absent on this host, live QEMU/UEFI booting of `aksum-os.iso` was verified only up to `--dry-run` QEMU command generation and structural ELF/ISO verification (`readelf`), not live virtual-machine execution.
