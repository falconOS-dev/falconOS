# falconOS build
#
# Host tools: clang/clang++, ld.lld, GNU make, Python 3.
# Target: x86_64 UEFI (COFF/PE32+), no host runtime.

CXX      := clang++
LD       := ld.lld
PYTHON   ?= python
BUILD    := build

UEFI_CXXFLAGS := \
	--target=x86_64-unknown-windows-gnu \
	-std=c++20 \
	-O2 \
	-ffreestanding \
	-fno-exceptions \
	-fno-rtti \
	-fno-stack-protector \
	-fno-builtin \
	-fshort-wchar \
	-mno-red-zone \
	-mno-mmx \
	-mno-sse \
	-mno-sse2 \
	-mno-stack-arg-probe \
	-Wall -Wextra -Werror \
	-Iboot/uefi

UEFI_LDFLAGS := \
	-m i386pep \
	--subsystem=efi_application \
	--entry=efi_main \
	--image-base=0x10000000 \
	--enable-reloc-section \
	--dynamicbase

UEFI_OBJS := \
	$(BUILD)/boot/uefi/main.o \
	$(BUILD)/boot/uefi/serial.o \
	$(BUILD)/boot/uefi/runtime.o

QEMU ?= qemu-system-x86_64
OVMF ?= D:/qemu/share/edk2-x86_64-code.fd
OVMF_VARS ?= D:/qemu/share/edk2-i386-vars.fd

.PHONY: all iso run test clean

all: iso

iso: $(BUILD)/falcon.iso

$(BUILD):
	$(PYTHON) -c "import os; os.makedirs(r'$(BUILD)', exist_ok=True)"

$(BUILD)/boot/uefi/%.o: boot/uefi/%.cpp | $(BUILD)
	$(PYTHON) -c "import os; os.makedirs(r'$(BUILD)/boot/uefi', exist_ok=True)"
	$(CXX) $(UEFI_CXXFLAGS) -c $< -o $@

$(BUILD)/BOOTX64.EFI: $(UEFI_OBJS)
	$(LD) $(UEFI_LDFLAGS) -o $@ $(UEFI_OBJS)

$(BUILD)/esp.img: $(BUILD)/BOOTX64.EFI tools/mkfat.py
	$(PYTHON) tools/mkfat.py $@ $(BUILD)/BOOTX64.EFI

$(BUILD)/falcon.iso: $(BUILD)/esp.img tools/mkiso.py
	$(PYTHON) tools/mkiso.py $@ $(BUILD)/esp.img

$(BUILD)/ovmf.fd: $(OVMF) tools/mkfirmware.py | $(BUILD)
	$(PYTHON) tools/mkfirmware.py $@ $(OVMF) $(OVMF_VARS)

run: iso $(BUILD)/ovmf.fd
	$(QEMU) -machine q35 -m 512 -smp 1 \
		-drive if=pflash,format=raw,file=$(BUILD)/ovmf.fd \
		-cdrom $(BUILD)/falcon.iso -boot d -nic none \
		-serial stdio -display none -no-reboot

test: iso
	$(PYTHON) tools/test_iso.py

clean:
	$(PYTHON) -c "import shutil; shutil.rmtree(r'$(BUILD)', ignore_errors=True)"
