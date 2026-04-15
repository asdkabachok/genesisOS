# ============================================================
#  genesisOS v6 — Makefile
#  Исправлено: добавлен VMM, убраны дублирующиеся модули,
#  правильная 32/64-bit архитектура
# ============================================================

CC     := gcc
LD     := ld
ASM    := nasm
GRUB   := grub-mkrescue
QEMU32 := qemu-system-i386
QEMU64 := qemu-system-x86_64

SRC_DIR  := kernel
BUILD32  := build/32
BUILD64  := build/64
ISO_DIR  := build/iso

# ── 32-bit флаги ────────────────────────────────────────────
CFLAGS32 := -m32 \
            -std=gnu11 \
            -ffreestanding \
            -fno-stack-protector \
            -fno-pic -fno-pie \
            -fno-omit-frame-pointer \
            -Wall -Wextra \
            -Wno-unused-parameter \
            -Iinclude \
            -O2

ASFLAGS32 := -f elf32

LDFLAGS32 := -m elf_i386 \
             -T $(SRC_DIR)/linker.ld \
             --oformat elf32-i386

# ── 64-bit флаги ────────────────────────────────────────────
CFLAGS64 := -m64 \
            -march=x86-64 \
            -std=gnu11 \
            -ffreestanding \
            -fno-stack-protector \
            -fno-pic -fno-pie \
            -fno-omit-frame-pointer \
            -mno-red-zone \
            -mno-mmx -mno-sse -mno-sse2 \
            -Wall -Wextra \
            -Wno-unused-parameter \
            -Iinclude \
            -O2

ASFLAGS64 := -f elf64

LDFLAGS64 := -m elf_x86_64 \
             -T $(SRC_DIR)/linker64.ld \
             --oformat elf64-x86-64

# ── Исходники ────────────────────────────────────────────────
# BUG-001: proc/process.c добавлен — все функции процессов вынесены в этот модуль.
# Дублирующие реализации удалены из kernel.c.
# FIX (Claude/Opus): drivers/keyboard.c removed from build - duplicate of impl in kernel.c
KERNEL_C := \
    $(SRC_DIR)/kernel.c \
    $(SRC_DIR)/stubs.c \
    $(SRC_DIR)/string_impl.c \
    $(SRC_DIR)/hw_detect.c \
    $(SRC_DIR)/perf.c \
    $(SRC_DIR)/mm/vmm.c \
    $(SRC_DIR)/drivers/serial.c \
    $(SRC_DIR)/drivers/pci.c \
    $(SRC_DIR)/drivers/pic.c \
    $(SRC_DIR)/drivers/pit.c \
    $(SRC_DIR)/drivers/ata.c \
    $(SRC_DIR)/drivers/nvme.c \
    $(SRC_DIR)/drivers/vga.c \
    $(SRC_DIR)/drivers/vesa.c \
    $(SRC_DIR)/drivers/mouse.c \
    $(SRC_DIR)/drivers/tty.c \
    $(SRC_DIR)/drivers/acpi.c \
    $(SRC_DIR)/drivers/nic_universal.c \
    $(SRC_DIR)/fs/initrd.c \
    $(SRC_DIR)/fs/ext2.c \
    $(SRC_DIR)/link_stubs.c \
    $(SRC_DIR)/net/nal.c \
    $(SRC_DIR)/net/tcpip.c \
    $(SRC_DIR)/net/dhcp.c \
    $(SRC_DIR)/net/socket.c \
    $(SRC_DIR)/proc/process.c \
    $(SRC_DIR)/proc/process_create64_stub.c \
    $(SRC_DIR)/proc/fork_exec.c \
    $(SRC_DIR)/proc/scheduler.c \
    $(SRC_DIR)/proc/syscall.c \
    $(SRC_DIR)/elf/elf_loader.c

# Сетевые драйверы: только один универсальный + e1000 + virtio_net
# (rtl8139/rtl8169/igc исключены — их функции в nic_universal.c)
# virtio_net оставляем: требуется для virtio_net_get_mac в nal.c
# FIX: rtl8139/rtl8169/igc re-enabled - their .c files exist with full implementation
# FIX: previously excluded but their functions are called from nal.c (undefined refs)
NET_DRIVERS := \
    $(SRC_DIR)/drivers/e1000.c \
    $(SRC_DIR)/drivers/virtio_net.c \
    $(SRC_DIR)/drivers/rtl8139.c \
    $(SRC_DIR)/drivers/rtl8169.c \
    $(SRC_DIR)/drivers/igc.c

KERNEL_C += $(NET_DRIVERS)

ASM_BOOT64      := $(SRC_DIR)/boot/boot64.asm
ASM_ISR_STUBS64 := $(SRC_DIR)/boot/isr_stubs.asm
ASM_BOOT64_UEFI := $(SRC_DIR)/boot/boot_uefi_simple.asm

OBJ32     := $(patsubst $(SRC_DIR)/%.c, $(BUILD32)/%.o, $(KERNEL_C))
OBJ64     := $(patsubst $(SRC_DIR)/%.c, $(BUILD64)/%.o, $(KERNEL_C))
OBJ64_ASM := $(patsubst $(SRC_DIR)/%.asm, $(BUILD64)/%.asm.o, $(ASM_BOOT64)) \
             $(patsubst $(SRC_DIR)/%.asm, $(BUILD64)/%.asm.o, $(ASM_ISR_STUBS64))
OBJ64_ASM_UEFI := $(patsubst $(SRC_DIR)/%.asm, $(BUILD64)/%.asm.o, $(ASM_BOOT64_UEFI)) \
                  $(patsubst $(SRC_DIR)/%.asm, $(BUILD64)/%.asm.o, $(ASM_ISR_STUBS64))

.PHONY: all kernel32 kernel64 kernel64-uefi iso iso-uefi run32 run64 run64-uefi debug64 clean dirs help

all: kernel64 iso

dirs:
	@mkdir -p $(BUILD32)/drivers $(BUILD32)/fs $(BUILD32)/net \
	           $(BUILD32)/proc   $(BUILD32)/elf $(BUILD32)/boot $(BUILD32)/mm
	@mkdir -p $(BUILD64)/drivers $(BUILD64)/fs $(BUILD64)/net \
	           $(BUILD64)/proc   $(BUILD64)/elf $(BUILD64)/boot $(BUILD64)/mm
	@mkdir -p $(ISO_DIR)/boot/grub

# ── 32-bit ──────────────────────────────────────────────────
kernel32: dirs $(OBJ32)
	@echo "[LD32]  genesis32.elf"
	$(LD) $(LDFLAGS32) -o build/genesis32.elf $(OBJ32)
	@echo "[OK]    build/genesis32.elf"

$(BUILD32)/%.o: $(SRC_DIR)/%.c
	@mkdir -p $(@D)
	@echo "[CC32]  $<"
	$(CC) $(CFLAGS32) -c $< -o $@

# ── 64-bit ──────────────────────────────────────────────────
kernel64: dirs $(OBJ64_ASM) $(OBJ64)
	@echo "[LD64]  genesis64.elf"
	$(LD) $(LDFLAGS64) -o build/genesis64.elf $(OBJ64_ASM) $(OBJ64)
	@echo "[OK]    build/genesis64.elf"

$(BUILD64)/%.asm.o: $(SRC_DIR)/%.asm
	@mkdir -p $(@D)
	@echo "[ASM64] $<"
	$(ASM) $(ASFLAGS64) $< -o $@

$(BUILD64)/%.o: $(SRC_DIR)/%.c
	@mkdir -p $(@D)
	@echo "[CC64]  $<"
	$(CC) $(CFLAGS64) -c $< -o $@

# ── ISO ─────────────────────────────────────────────────────
iso: kernel64
	@cp build/genesis64.elf $(ISO_DIR)/boot/genesis.elf
	@cp grub/grub.cfg       $(ISO_DIR)/boot/grub/grub.cfg
	@echo "[ISO]   Создание genesis.iso ..."
	$(GRUB) -o build/genesis.iso $(ISO_DIR)
	@echo "[OK]    build/genesis.iso"

# ── UEFI 64-bit ──────────────────────────────────────────────
kernel64-uefi: dirs $(OBJ64_ASM_UEFI) $(OBJ64)
	@echo "[LD64-UEFI]  genesis64-uefi.elf"
	$(LD) $(LDFLAGS64) -o build/genesis64-uefi.elf $(OBJ64_ASM_UEFI) $(OBJ64)
	@echo "[OK]    build/genesis64-uefi.elf"

iso-uefi: kernel64-uefi
	@cp build/genesis64-uefi.elf $(ISO_DIR)/boot/genesis.elf
	@cp grub/grub.cfg           $(ISO_DIR)/boot/grub/grub.cfg
	@echo "[UEFI]  Создание genesis-uefi.iso ..."
	$(GRUB) -o build/genesis-uefi.iso $(ISO_DIR)
	@echo "[OK]    build/genesis-uefi.iso"

# ── QEMU ────────────────────────────────────────────────────
run32: kernel32
	$(QEMU32) -kernel build/genesis32.elf -m 256M \
	  -serial stdio -vga std -no-reboot -no-shutdown

run64: iso
	$(QEMU64) -cdrom build/genesis.iso -m 512M \
	  -serial stdio -vga std -no-reboot -no-shutdown \
	  -device rtl8139,netdev=net0 -netdev user,id=net0

run64-uefi: iso
	$(QEMU64) -cdrom build/genesis.iso -m 512M \
	  -bios /usr/share/ovmf/OVMF.fd \
	  -serial stdio -vga std -no-reboot -no-shutdown \
	  -device rtl8139,netdev=net0 -netdev user,id=net0

debug64: iso
	$(QEMU64) -cdrom build/genesis.iso -m 512M -s -S \
	  -serial stdio -vga std -no-reboot -no-shutdown &
	@echo "GDB: target remote :1234"
	@echo "GDB: symbol-file build/genesis64.elf"

clean:
	@rm -rf build/
	@echo "[CLEAN] done"

help:
	@echo ""
	@echo "  genesisOS v6 Makefile"
	@echo "  make              — 64-bit + ISO"
	@echo "  make kernel32     — 32-bit ELF"
	@echo "  make kernel64     — 64-bit ELF"
	@echo "  make run64        — QEMU BIOS"
	@echo "  make run64-uefi   — QEMU UEFI/OVMF"
	@echo "  make debug64      — QEMU + GDB :1234"
	@echo "  make clean"
	@echo ""
