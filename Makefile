# falconOS build
#
# Host tools: clang/clang++, ld.lld, GNU make, Python 3.
# Target: x86_64 UEFI (COFF/PE32+), no host runtime.

CXX      := clang++
LD       := ld.lld
PYTHON   ?= E:/falconOS-tools/python/python.exe
BUILD    ?= E:/falconOS-build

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
	-Icommon -Iboot/uefi

KERNEL_CXXFLAGS := \
	--target=x86_64-unknown-elf \
	-std=c++20 \
	-O2 \
	-ffreestanding \
	-fno-exceptions \
	-fno-rtti \
	-fno-stack-protector \
	-fno-builtin \
	-fno-pic \
	-fno-pie \
	-mno-red-zone \
	-mno-mmx \
	-mno-sse \
	-mno-sse2 \
	-Wall -Wextra -Werror \
	-Icommon -Ikernel

KERNEL_ASFLAGS := \
	--target=x86_64-unknown-elf \
	-mno-red-zone

KERNEL_LDFLAGS := \
	-m elf_x86_64 \
	-T kernel/link.ld \
	--build-id=none \
	-z max-page-size=0x1000 \
	-nostdlib \
	-static

UEFI_LDFLAGS := \
	-m i386pep \
	--subsystem=efi_application \
	--entry=efi_main \
	--image-base=0x10000000 \
	--enable-reloc-section \
	--dynamicbase

UEFI_OBJS := \
	$(BUILD)/boot/uefi/main.o \
	$(BUILD)/boot/uefi/elf.o \
	$(BUILD)/boot/uefi/file.o \
	$(BUILD)/boot/uefi/serial.o \
	$(BUILD)/boot/uefi/runtime.o \
	$(BUILD)/boot/uefi/util.o \
	$(BUILD)/boot/uefi/menu.o

KERNEL_OBJS := \
	$(BUILD)/kernel/entry.o \
	$(BUILD)/kernel/cpu.o \
	$(BUILD)/kernel/ap_trampoline.o \
	$(BUILD)/kernel/isr.o \
	$(BUILD)/kernel/switch.o \
	$(BUILD)/kernel/main.o \
	$(BUILD)/kernel/bootmode.o \
	$(BUILD)/kernel/console.o \
	$(BUILD)/kernel/font8x8.o \
	$(BUILD)/kernel/keyboard.o \
	$(BUILD)/kernel/acpi.o \
	$(BUILD)/kernel/gdt.o \
	$(BUILD)/kernel/idt.o \
	$(BUILD)/kernel/interrupts.o \
	$(BUILD)/kernel/ioapic.o \
	$(BUILD)/kernel/lapic.o \
	$(BUILD)/kernel/pic.o \
	$(BUILD)/kernel/timer.o \
	$(BUILD)/kernel/paging.o \
	$(BUILD)/kernel/pmm.o \
	$(BUILD)/kernel/heap.o \
	$(BUILD)/kernel/pci.o \
	$(BUILD)/kernel/e1000.o \
	$(BUILD)/kernel/net.o \
	$(BUILD)/kernel/dhcp.o \
	$(BUILD)/kernel/dns.o \
	$(BUILD)/kernel/tcp.o \
	$(BUILD)/kernel/net_selftest.o \
	$(BUILD)/kernel/sched.o \
	$(BUILD)/kernel/selftest.o \
	$(BUILD)/kernel/smp.o \
	$(BUILD)/kernel/usermode.o \
	$(BUILD)/kernel/syscalls.o \
	$(BUILD)/kernel/sockets.o \
	$(BUILD)/kernel/user_init_elf_data.o \
	$(BUILD)/kernel/block.o \
	$(BUILD)/kernel/vfs.o \
	$(BUILD)/kernel/fat32.o \
	$(BUILD)/kernel/m7_installer.o \
	$(BUILD)/kernel/nvme.o \
	$(BUILD)/kernel/ahci.o \
	$(BUILD)/kernel/m6_selftest.o \
	$(BUILD)/kernel/m7_selftest.o \
	$(BUILD)/kernel/crypto.o \
	$(BUILD)/kernel/tls.o \
	$(BUILD)/kernel/m8_package.o \
	$(BUILD)/kernel/m8_selftest.o \
	$(BUILD)/kernel/xhci.o \
	$(BUILD)/kernel/devinfo.o \
	$(BUILD)/kernel/rtw89.o \
	$(BUILD)/kernel/rtw89_power.o \
	$(BUILD)/kernel/rtw89_dma.o \
	$(BUILD)/kernel/rtw89_fw.o \
	$(BUILD)/kernel/tsc.o \
	$(BUILD)/kernel/panic.o \
	$(BUILD)/kernel/serial.o \
	$(BUILD)/kernel/runtime.o

# Realtek RTL8852B Wi-Fi firmware (not in the repository; fetch it with
# tools/fetch_rtw89_fw.py).  When present it is added to the live image.
RTW89_FW ?= E:/falconOS-fw/rtw8852b_fw-2.bin
RTW89_FW_PRESENT := $(wildcard $(RTW89_FW))

QEMU ?= E:/falconOS-tools/qemu/qemu-system-x86_64.exe
OVMF ?= E:/falconOS-tools/qemu/share/edk2-x86_64-code.fd
OVMF_VARS ?= E:/falconOS-tools/qemu/share/edk2-i386-vars.fd

.PHONY: all iso live run test test-xhci test-live test-menu test-wifi test-rtw89-host test-full test-fs-host test-m7b test-inos-installer test-m8 test-crypto-host test-tls-host clean

all: iso

iso: $(BUILD)/falcon.iso

live: $(BUILD)/falcon-live.iso

$(BUILD):
	$(PYTHON) -c "import os; os.makedirs(r'$(BUILD)', exist_ok=True)"

$(BUILD)/boot/uefi/%.o: boot/uefi/%.cpp | $(BUILD)
	$(PYTHON) -c "import os; os.makedirs(r'$(BUILD)/boot/uefi', exist_ok=True)"
	$(CXX) $(UEFI_CXXFLAGS) -c $< -o $@

$(BUILD)/boot/test/%.o: boot/test/%.cpp | $(BUILD)
	$(PYTHON) -c "import os; os.makedirs(r'$(BUILD)/boot/test', exist_ok=True)"
	$(CXX) $(UEFI_CXXFLAGS) -Iboot/uefi -c $< -o $@

$(BUILD)/kernel/%.o: kernel/%.cpp | $(BUILD)
	$(PYTHON) -c "import os; os.makedirs(r'$(BUILD)/kernel', exist_ok=True)"
	$(CXX) $(KERNEL_CXXFLAGS) -c $< -o $@

$(BUILD)/kernel/%.o: kernel/%.S | $(BUILD)
	$(PYTHON) -c "import os; os.makedirs(r'$(BUILD)/kernel', exist_ok=True)"
	$(CXX) $(KERNEL_ASFLAGS) -c $< -o $@

# ---- M5 userland -------------------------------------------------------

USERLAND_SRCS := \
	user/src/crt0.S \
	user/src/libc.c \
	user/src/shell.c \
	user/src/sockets.c \
	user/src/init.c \
	user/user.ld \
	user/include

$(BUILD)/user/init.elf: $(USERLAND_SRCS) tools/build_userland.py | $(BUILD)
	$(PYTHON) -c "import os; os.makedirs(r'$(BUILD)/user', exist_ok=True)"
	$(PYTHON) tools/build_userland.py $@

$(BUILD)/kernel/user_init_elf_data.cpp: $(BUILD)/user/init.elf tools/bin2cpp.py
	$(PYTHON) -c "import os; os.makedirs(r'$(BUILD)/kernel', exist_ok=True)"
	$(PYTHON) tools/bin2cpp.py $< $@ kUserInitElf

$(BUILD)/kernel/user_init_elf_data.o: $(BUILD)/kernel/user_init_elf_data.cpp
	$(PYTHON) -c "import os; os.makedirs(r'$(BUILD)/kernel', exist_ok=True)"
	$(CXX) $(KERNEL_CXXFLAGS) -c $< -o $@

$(BUILD)/BOOTX64.EFI: $(UEFI_OBJS)
	$(LD) $(UEFI_LDFLAGS) -o $@ $(UEFI_OBJS)

# Test-only stand-in for Windows' boot manager (see boot/test/fakewin.cpp).
$(BUILD)/FAKEWIN.EFI: $(BUILD)/boot/test/fakewin.o $(BUILD)/boot/uefi/serial.o $(BUILD)/boot/uefi/runtime.o
	$(LD) $(UEFI_LDFLAGS) -o $@ $^

$(BUILD)/esp-fakewin.img: $(BUILD)/FAKEWIN.EFI tools/mkfat.py
	$(PYTHON) tools/mkfat.py $@ \
		$(BUILD)/FAKEWIN.EFI EFI/Microsoft/Boot/bootmgfw.efi

$(BUILD)/FALCON/KERNEL.ELF: $(KERNEL_OBJS) kernel/link.ld
	$(PYTHON) -c "import os; os.makedirs(r'$(BUILD)/FALCON', exist_ok=True)"
	$(LD) $(KERNEL_LDFLAGS) -o $@ $(KERNEL_OBJS)

$(BUILD)/esp.img: $(BUILD)/BOOTX64.EFI $(BUILD)/FALCON/KERNEL.ELF tools/mkfat.py
	$(PYTHON) tools/mkfat.py $@ \
		$(BUILD)/BOOTX64.EFI EFI/BOOT/BOOTX64.EFI \
		$(BUILD)/FALCON/KERNEL.ELF FALCON/KERNEL.ELF

$(BUILD)/falcon.iso: $(BUILD)/esp.img tools/mkiso.py
	$(PYTHON) tools/mkiso.py $@ $(BUILD)/esp.img

# Live image: same loader/kernel, plus \FALCON\LIVE so the kernel skips the
# QEMU-only network and scratch-disk self-tests.  The ISO is also a hybrid
# USB image (the MBR points at the FAT ESP), so it can be dd'd to a stick.
$(BUILD)/FALCON/LIVE: | $(BUILD)
	$(PYTHON) -c "import os,pathlib; os.makedirs(r'$(BUILD)/FALCON', exist_ok=True); pathlib.Path(r'$@').write_text('falconOS live boot\n', encoding='ascii')"

$(BUILD)/esp-live.img: $(BUILD)/BOOTX64.EFI $(BUILD)/FALCON/KERNEL.ELF $(BUILD)/FALCON/LIVE $(RTW89_FW_PRESENT) tools/mkfat.py
	$(PYTHON) tools/mkfat.py $@ \
		$(BUILD)/BOOTX64.EFI EFI/BOOT/BOOTX64.EFI \
		$(BUILD)/FALCON/KERNEL.ELF FALCON/KERNEL.ELF \
		$(BUILD)/FALCON/LIVE FALCON/LIVE \
		$(if $(RTW89_FW_PRESENT),$(RTW89_FW) FALCON/RTW8852B.FW,)

$(BUILD)/falcon-live.iso: $(BUILD)/esp-live.img tools/mkiso.py
	$(PYTHON) tools/mkiso.py $@ $(BUILD)/esp-live.img

$(BUILD)/ovmf.fd: $(OVMF) tools/mkfirmware.py | $(BUILD)
	$(PYTHON) tools/mkfirmware.py $@ $(OVMF) $(OVMF_VARS)

run: iso $(BUILD)/ovmf.fd
	$(QEMU) -machine q35 -m 512 -smp 1 \
		-drive if=pflash,format=raw,file=$(BUILD)/ovmf.fd \
		-cdrom $(BUILD)/falcon.iso -boot d \
		-netdev user,id=net0 \
		-device e1000,netdev=net0,mac=52:54:00:12:34:56,romfile= \
		-serial stdio -display none -no-reboot

test: iso
	$(PYTHON) tools/test_iso.py

# M6 full test: storage + xHCI + keyboard/mouse; storage scratch tests are in
# test_iso; test_xhci injects real HID events via QEMU QMP.
test-full: test test-xhci test-live test-menu test-wifi test-rtw89-host test-fs-host test-m7b test-inos-installer test-crypto-host test-tls-host

test-xhci: iso
	$(PYTHON) tools/test_xhci.py

test-live: live
	$(PYTHON) tools/test_live.py
	$(PYTHON) tools/test_live_noserial.py

test-menu: live $(BUILD)/esp-fakewin.img
	$(PYTHON) tools/test_menu.py

test-wifi: live
	$(PYTHON) tools/test_wifi.py $(if $(RTW89_FW_PRESENT),--expect-fw,)

# Host-side check of the RTL8852B power sequencing against a simulated chip.
test-rtw89-host: | $(BUILD)
	$(CXX) -std=c++20 -O1 -Wall -Wextra -Werror -Icommon -Ikernel -Itests/host \
		tests/host/test_rtw89_power.cpp kernel/rtw89_power.cpp \
		-o $(BUILD)/test_rtw89_power.exe
	$(BUILD)/test_rtw89_power.exe
	$(CXX) -std=c++20 -O1 -Wall -Wextra -Werror -Icommon -Ikernel -Itests/host \
		tests/host/test_rtw89_dma.cpp kernel/rtw89_dma.cpp kernel/rtw89_power.cpp \
		-o $(BUILD)/test_rtw89_dma.exe
	$(BUILD)/test_rtw89_dma.exe
	$(CXX) -std=c++20 -O1 -Wall -Wextra -Werror -Icommon -Ikernel -Itests/host \
		tests/host/test_rtw89_rings.cpp kernel/rtw89_dma.cpp kernel/rtw89_power.cpp \
		-o $(BUILD)/test_rtw89_rings.exe
	$(BUILD)/test_rtw89_rings.exe
	$(CXX) -std=c++20 -O1 -Wall -Wextra -Werror -Icommon -Ikernel \
		tests/host/test_rtw89_fw.cpp kernel/rtw89_fw.cpp \
		-o $(BUILD)/test_rtw89_fw.exe
	$(BUILD)/test_rtw89_fw.exe $(RTW89_FW)

test-crypto-host:
	$(PYTHON) tools/test_crypto.py

test-tls-host:
	$(PYTHON) tools/test_tls.py

test-fs-host:
	$(PYTHON) tools/test_falconfs.py

test-m7b: iso
	$(PYTHON) tools/test_installer.py

test-inos-installer: iso
	$(PYTHON) tools/test_inos_installer.py

test-m8: iso
	$(PYTHON) tools/test_m8.py

clean:
	$(PYTHON) -c "import shutil; shutil.rmtree(r'$(BUILD)', ignore_errors=True)"
