# AKSUM OS — Bare-Metal Foundation

This directory contains the first executable bare-metal target for AKSUM.

## Implemented in this milestone

- Kernel logic written in AKSUM at src/kernel.ak.
- The AKSUM native compiler emits a freestanding x86-64 ELF relocatable object.
- An x86-64 entry shim establishes a private stack and calls AKSUM-generated code using the System V AMD64 calling convention.
- Limine boot protocol request markers for the base revision, memory map, and framebuffer.
- A high-half ELF linker script with separate RX, R, and RW load segments.
- ELF validation for architecture, executable type, entry point, required symbols, and absence of a dynamic interpreter.
- A QEMU serial smoke test that proves execution reached the AKSUM function and validates its return value.

The entry shim is architecture-specific assembly. The kernel logic is compiled from AKSUM source. This is a mixed-language bring-up stage, not a claim that every boot and hardware subsystem is already written in AKSUM.

## Prerequisites

Linux x86-64 build host, GCC/binutils (as, ld, nm, readelf), make, git, xorriso, QEMU x86-64, and Limine v8.7.0 build artifacts.

Build the compiler and fetch the pinned bootloader:

    make -C c-compiler
    make -C os/aksum-os fetch-limine

## Build and verify

    make -C os/aksum-os kernel
    make -C os/aksum-os check-elf
    make -C os/aksum-os image
    make -C os/aksum-os test

Run interactively:

    make -C os/aksum-os run

The QEMU smoke test expects these serial lines:

    AKSUM OS: booted via Limine
    AKSUM compiler: native freestanding object linked
    AKSUM kernel entry: PASS

QEMU exits through the isa-debug-exit device only after the AKSUM-generated function returns the expected value.

## Current scope and limitations

This milestone is intended to prove that the toolchain can contribute native AKSUM machine code to a bootable x86-64 kernel image. It does not yet implement physical/virtual memory management, IDT/interrupt handling, scheduling, device drivers, VFS, user mode, networking, or a desktop. Limine memory-map and framebuffer requests are registered for the next initialization milestone; their response structures are not yet consumed.

The compiler target remains x86_64-linux for code-generation compatibility. The resulting object is freestanding and is linked into a Limine kernel by the external ELF linker. A dedicated x86_64-none-elf target and native linker-script integration remain compiler work; this project does not pretend those compiler features already exist.
