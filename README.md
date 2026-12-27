# አክሱም (AKSUM 3.0.1) — Native Systems Programming Language, Bare-Metal OS Toolchain & Workbench

AKSUM is an independent Ge'ez-first and bilingual (Ge'ez / English) compiled systems programming language and ecosystem featuring:

1. **Standalone C11 Native Compiler, Linker & ABI (`c-compiler/`):**
   - Full UTF-8 + NFC Unicode + Ethiopic numeral frontend, generics monomorphization, traits/impls, lexical borrow/move & `unsafe` checking, RAII `Drop`, `async`/`await`, and `-O0`..`-O3`/`-Os`/`-Oz` optimization passes.
   - Built-in **x86-64 encoder** (`x86_64_enc.c`), **linear-scan register allocator** (`codegen_elf64.c`), **ELF64 writer** (`elf64.c`, `elf_obj.c`), and **independent native linker** (`linker.c`) emitting static/dynamic `ET_EXEC`, `ET_REL` `.o`, `.a` archives, `ET_DYN` `.so` shared libraries (`--emit-header`), `--target=x86_64-none-elf` / `--freestanding` / `--no-stdlib` higher-half kernels, `aarch64-linux-gnu`, `wasm32-wasi`, and standalone `wasm32`.
   - Bare-metal & OS development primitives: custom linker scripts (`-T` / `--linker-script`), custom entry symbol (`-e` / `--entry`), configurable stack size (`--stack-size`), assembly source linking (`.s` + `asm_sources`), `@packed` / `@repr(C)` / `@align(N)` / `@section(...)`, `volatile_read{8,16,32,64}` / `volatile_write{8,16,32,64}`, `atomic_{load,store,add,cas,xchg}64`, `inb`/`outb`/`inl`/`outl`, `asm(...)`, and `-> never`.
   - Pure Linux x86-64 syscall runtime (`rt_x86_64.c`) for hosted executables — zero external `libc` required for pure AKSUM programs, with seamless bidirectional `extern "C"` / `@export` C FFI when linking external `.o`/`.a`/`.so` libraries.
2. **AKSUM OS — Bare-Metal x86-64 Kernel & `aksum os` CLI (`os/`):**
   - Higher-half ELF64 kernel (`os/target/aksum-kernel.elf`, entry `0xffffffff80000000`) with Limine boot protocol tags in `.limine_requests`, COM1 serial + 32bpp framebuffer console, GDT/TSS/IDT/PIC/PIT/LAPIC/CPUID, physical bitmap PMM, 4-level paging VMM with W^X & HHDM, coalescing heap (`kmalloc`/`kfree`), `SpinLock`/`Mutex`/preemptive round-robin scheduler, PCI + PS/2 + VirtIO drivers, VFS/RAMFS + FAT32 parser, zero-Linux TCP/IP/ICMP/DNS/Firewall stack, syscall ABI + Ring-3 ELF64 loader (`os/userspace/hello_ring3.ak`), and framebuffer GUI compositor/shell.
   - CLI workflow: `aksum os <init|check|build|image|run|debug|test|clean|info>` (emits ECMA-119 ISO-9660 images at `target/aksum-os.iso`; live QEMU/OVMF boot requires external `qemu-system-x86_64` and `ovmf`, which are absent in this host environment).
3. **24-Module Pure AKSUM Standard Library (`lib/std/`):**
   - Core: `core`, `str`, `collections`, `math`, `io`, `fs`, `time`, `sync` (including `RwLock`, `WaitGroup`, channels, thread pool), `crypto`, `json`, `csv`, `net`, `test`.
   - AKSUM 2.0–3.0: `arena`, `bytes`, `rand`, `log`, `compress`, `process`, `cli`, `http`, `db`, `gui`, `async`.
4. **Hardened Developer Toolchain (`aksum` CLI):**
   - `new`, `init`, `build` (workspaces + `cache_v=2` SHA-256 cache), `run`, `link`, `ar`, `test`, `clean`, `check`, `fmt`, `doc`, `debug` (`ptrace`), `prof`, `lsp` (JSON-RPC 2.0), `dap`, `pkg` (`.akpkg` with Ed25519 signing, `audit --json`, `graph`, symlink/archive-bomb defenses), `os`, `target`, and `doctor`.
5. **Deterministic Self-Hosting Compiler, Benchmarks & Showcase Apps:**
   - Verified `Stage 2 == Stage 3` self-hosting fixpoint (`tools/aksum_selfhost/`), GCC parity benchmarks with regression gates (`benchmarks/`), 11 verified applications (`apps/01..11`), 5 release demos (`demos/demo_a..e`), unified CI verification (`scripts/ci_verify.sh`), and preserved Vite/React Browser Workbench (`src-web/`).

## Quick Start (Native & Bare-Metal OS)

```sh
# Build the standalone native compiler & run all 46 C compiler tests (+ ASan/UBSan)
make -C c-compiler
make -C c-compiler test
make -C c-compiler test-san

# Build & verify AKSUM OS kernel ELF, ISO image, and host unit test suites
./c-compiler/build/aksum os check --dir os
./c-compiler/build/aksum os build --dir os
./c-compiler/build/aksum os image --dir os
./c-compiler/build/aksum os test --dir os
./c-compiler/build/aksum os info --dir os

# Run full AKSUM 3.0.1 CI verification
bash scripts/ci_verify.sh
```

## Distributable Offline Installer

```sh
bash scripts/build_dist.sh
./dist/AKSUM/install.sh --prefix "$HOME/.local"
export PATH="$HOME/.local/bin:$PATH"
aksum doctor
```

## Official Book

- [The AKSUM Programming Language — The Complete Official Book](book/README.md) — getting started, language guide, compiler internals, toolchain, exercises, and release-by-release documentation maintenance.

## Documentation

- [AKSUM 2.1 Audit](AKSUM_21_AUDIT.md) | [Architecture](AKSUM_21_ARCHITECTURE.md) | [Security Review](AKSUM_21_SECURITY_REVIEW.md) | [Compatibility](AKSUM_21_COMPATIBILITY.md) | [Reproducibility](AKSUM_21_REPRODUCIBILITY.md)
- [Language Spec](docs/LANGUAGE_SPEC.md) | [Type System](docs/TYPE_SYSTEM.md) | [ABI Spec](docs/ABI_SPECIFICATION.md) | [Bootstrap](docs/BOOTSTRAP.md)
- [Object Format](docs/OBJECT_FORMAT.md) | [Linker Design](docs/LINKER_DESIGN.md) | [Build System](docs/BUILD_SYSTEM.md) | [Package Security](docs/PACKAGE_SECURITY.md)
- [Standard Library](docs/STANDARD_LIBRARY.md) | [CLI Reference](docs/CLI_REFERENCE.md) | [Installation](docs/INSTALLATION.md)
- [Debugger](docs/DEBUGGER.md) | [Profiler](docs/PROFILER.md) | [LSP](docs/LSP.md) | [Release Process](docs/RELEASE_PROCESS.md)
- [Known Limitations](docs/KNOWN_LIMITATIONS.md) | [Security Architecture](docs/SECURITY.md) | [Changelog](docs/CHANGELOG.md)
