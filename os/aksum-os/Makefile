SHELL := /usr/bin/env bash

ROOT := ../..
BUILD := build
AKSUM_BIN ?= $(ROOT)/c-compiler/build/aksum
AS ?= as
LD ?= ld
QEMU ?= qemu-system-x86_64
LIMINE_DIR ?= $(ROOT)/.tools/limine
ISO_ROOT := $(BUILD)/iso_root
KERNEL := $(BUILD)/aksum-kernel.elf
ISO := $(BUILD)/aksum-os.iso

.PHONY: all compiler kernel check-elf limine image run test clean fetch-limine

all: kernel

compiler:
	$(MAKE) -C $(ROOT)/c-compiler

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/kernel.o: src/kernel.ak | $(BUILD)
	test -x "$(AKSUM_BIN)" || { echo "AKSUM compiler not found: $(AKSUM_BIN)" >&2; exit 1; }
	"$(AKSUM_BIN)" build --freestanding --emit-obj --target x86_64-linux src/kernel.ak -o $@

$(BUILD)/entry.o: arch/x86_64/entry.S | $(BUILD)
	$(AS) --64 -o $@ $<

$(KERNEL): $(BUILD)/kernel.o $(BUILD)/entry.o linker.ld
	$(LD) -nostdlib -static -z max-page-size=0x1000 -T linker.ld -o $@ $(BUILD)/entry.o $(BUILD)/kernel.o
	$(MAKE) check-elf

kernel: $(KERNEL)

check-elf: $(KERNEL)
	bash scripts/check-kernel-elf.sh $(KERNEL)

limine:
	test -x "$(LIMINE_DIR)/limine"

fetch-limine:
	bash $(ROOT)/scripts/fetch_limine.sh

image: $(KERNEL)
	test -x "$(LIMINE_DIR)/limine"
	test -f "$(LIMINE_DIR)/limine-bios.sys"
	test -f "$(LIMINE_DIR)/limine-bios-cd.bin"
	test -f "$(LIMINE_DIR)/limine-uefi-cd.bin"
	test -f "$(LIMINE_DIR)/BOOTX64.EFI"
	mkdir -p $(ISO_ROOT)/boot/limine $(ISO_ROOT)/EFI/BOOT
	cp $(KERNEL) $(ISO_ROOT)/boot/aksum-kernel.elf
	cp limine.conf $(ISO_ROOT)/boot/limine/limine.conf
	cp $(LIMINE_DIR)/limine-bios.sys $(LIMINE_DIR)/limine-bios-cd.bin $(LIMINE_DIR)/limine-uefi-cd.bin $(ISO_ROOT)/boot/limine/
	cp $(LIMINE_DIR)/BOOTX64.EFI $(ISO_ROOT)/EFI/BOOT/BOOTX64.EFI
	xorriso -as mkisofs -R -r -J \
		-b boot/limine/limine-bios-cd.bin -no-emul-boot -boot-load-size 4 -boot-info-table \
		--efi-boot boot/limine/limine-uefi-cd.bin -efi-boot-part --efi-boot-image \
		--protective-msdos-label $(ISO_ROOT) -o $(ISO)
	$(LIMINE_DIR)/limine bios-install $(ISO)

run: image
	$(QEMU) -M q35 -m 256M -cdrom $(ISO) -serial stdio -display none -no-reboot

test: image
	bash scripts/qemu-smoke-test.sh $(ISO)

clean:
	rm -rf $(BUILD)
