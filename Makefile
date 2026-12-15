# PoternX - PotLoader + PoternX Kernel
#
# Build (inside WSL/Debian):
#   make          -> build/poternx.img
#   make run      -> boot it in QEMU (serial on stdio)
#   make clean
#
# Requires: nasm, clang, ld.lld, objcopy, python3, qemu-system-x86_64

BUILD    := build
CC       := clang
NASM     := nasm
LD       := ld.lld
OBJCOPY  := objcopy

CFLAGS   := -std=gnu11 -O2 -g -Wall -Wextra -Wno-unused-parameter \
            -ffreestanding -fno-builtin -fno-stack-protector \
            -fno-pic -fno-pie -mno-red-zone -mgeneral-regs-only \
            -mcmodel=small -mno-sse -mno-mmx -mno-avx \
            -fno-asynchronous-unwind-tables -fno-unwind-tables \
            -I PoternX_Kernel/include
CFLAGS   += -I$(BUILD)
ASFLAGS  := -f elf64 -g -F dwarf
LDFLAGS  := -T PoternX_Kernel/linker.ld -nostdlib -z max-page-size=4096

CSRC     := $(wildcard PoternX_Kernel/src/*.c)
ASMSRC   := $(wildcard PoternX_Kernel/src/*.asm)
OBJS     := $(patsubst PoternX_Kernel/src/%.c,$(BUILD)/obj/%.o,$(CSRC)) \
            $(patsubst PoternX_Kernel/src/%.asm,$(BUILD)/obj/%.o,$(ASMSRC))

QEMU     := qemu-system-x86_64
# virtio-vga gives the guest both a VBE mode (boot console font and a
# fallback) and the virtio-gpu 2D device the kernel actually scans out.
# There is deliberately no -no-reboot here: the desktop Installer and the
# shell's "reboot" command reset the machine, and with -no-reboot QEMU
# freezes at that point instead of booting the image again.
QFLAGS   := -machine pc -m 256M -device virtio-vga \
            -netdev user,id=n0 -device virtio-net-pci,netdev=n0 \
            -device isa-debug-exit,iobase=0xf4,iosize=0x04
IMG      := $(BUILD)/poternx.img

USER_LD        := tools/userland/user.ld
USER_ELF_HELLO := $(BUILD)/hello.elf
USER_ELF_INFO  := $(BUILD)/info.elf
USER_ELF_HEAP  := $(BUILD)/uheap.elf
USER_ELF_CAT   := $(BUILD)/ucat.elf
USER_ELF_LS    := $(BUILD)/uls.elf
USER_ELF_WRITE := $(BUILD)/uwritefile.elf
USER_ELF_STAT  := $(BUILD)/ustat.elf
USER_ELF_RM    := $(BUILD)/urm.elf
USER_ELF_DIR   := $(BUILD)/udir.elf
USER_ELF_DNS   := $(BUILD)/udns.elf
USER_ELF_HTTP  := $(BUILD)/uhttp.elf
USER_ELF_ABI   := $(BUILD)/uabi.elf
USER_ELF_PROC  := $(BUILD)/uproc.elf
USER_HDR_H     := $(BUILD)/hello_elf.h
USER_HDR_I     := $(BUILD)/info_elf.h
USER_HDR_HEAP  := $(BUILD)/uheap_elf.h
USER_HDR_CAT   := $(BUILD)/cat_elf.h
USER_HDR_LS    := $(BUILD)/ls_elf.h
USER_HDR_WRITE := $(BUILD)/writefile_elf.h
USER_HDR_STAT  := $(BUILD)/ustat_elf.h
USER_HDR_RM    := $(BUILD)/urm_elf.h
USER_HDR_DIR   := $(BUILD)/udir_elf.h
USER_HDR_DNS   := $(BUILD)/udns_elf.h
USER_HDR_HTTP  := $(BUILD)/uhttp_elf.h
USER_HDR_ABI   := $(BUILD)/abi_elf.h
USER_HDR_PROC  := $(BUILD)/proc_elf.h
USERFS_SRC     := tools/userland/fs
USERFS_HDR     := $(BUILD)/userfs.h
USER_HDRS      := $(USER_HDR_H) $(USER_HDR_I) $(USER_HDR_HEAP) \
                  $(USER_HDR_CAT) $(USER_HDR_LS) $(USER_HDR_WRITE) $(USER_HDR_STAT) $(USER_HDR_RM) $(USER_HDR_DIR) \
                  $(USER_HDR_DNS) $(USER_HDR_HTTP) $(USER_HDR_ABI) $(USER_HDR_PROC) $(USERFS_HDR)

.DEFAULT_GOAL := all
.PHONY: all run run-uefi uefi test screenshot font logo verify clean

# Regenerate the embedded Noto Sans bitmap from the installed TTF.  The
# generated header is checked in, so normal builds do not need Pillow.
font:
	@python3 tools/mkfont.py /usr/share/fonts/truetype/noto/NotoSans-Regular.ttf \
	    PoternX_Kernel/include/notofont.h

# Regenerate the boot splash logo bitmap from logo.png. The header is
# checked in and this uses only Python's standard library, so normal
# builds never need the tool (and never need Pillow).
logo:
	@python3 tools/genlogo.py logo.png PoternX_Kernel/include/logo_rle.h

all: $(IMG)

$(BUILD)/obj/%.o: PoternX_Kernel/src/%.c
	@mkdir -p $(dir $@)
	@echo "  CC    $<"
	@$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/obj/%.o: PoternX_Kernel/src/%.asm
	@mkdir -p $(dir $@)
	@echo "  NASM  $<"
	@$(NASM) $(ASFLAGS) $< -o $@

$(BUILD)/obj/hello.o: tools/userland/hello.S
	@mkdir -p $(dir $@)
	@echo "  CC    $<"
	@$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/obj/info.o: tools/userland/info.c
	@mkdir -p $(dir $@)
	@echo "  CC    $<"
	@$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/obj/uheap.o: tools/userland/uheap.c
	@mkdir -p $(dir $@)
	@echo "  CC    $<"
	@$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/obj/ucat.o: tools/userland/ucat.c tools/userland/ulib.h
	@mkdir -p $(dir $@)
	@echo "  CC    $<"
	@$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/obj/uls.o: tools/userland/uls.c tools/userland/ulib.h
	@mkdir -p $(dir $@)
	@echo "  CC    $<"
	@$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/obj/uwritefile.o: tools/userland/uwritefile.c tools/userland/ulib.h
	@mkdir -p $(dir $@)
	@echo "  CC    $<"
	@$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/obj/ustat.o: tools/userland/ustat.c tools/userland/ulib.h
	@mkdir -p $(dir $@)
	@echo "  CC    $<"
	@$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/obj/urm.o: tools/userland/urm.c tools/userland/ulib.h
	@mkdir -p $(dir $@)
	@echo "  CC    $<"
	@$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/obj/udir.o: tools/userland/udir.c tools/userland/ulib.h
	@mkdir -p $(dir $@)
	@echo "  CC    $<"
	@$(CC) $(CFLAGS) -c $< -o $@

$(USER_ELF_HELLO): $(BUILD)/obj/hello.o $(USER_LD)
	@echo "  LD    $@"
	@$(LD) -nostdlib -static -T $(USER_LD) -o $@ $<

$(USER_ELF_INFO): $(BUILD)/obj/info.o $(USER_LD)
	@echo "  LD    $@"
	@$(LD) -nostdlib -static -T $(USER_LD) -o $@ $<

$(USER_ELF_HEAP): $(BUILD)/obj/uheap.o $(USER_LD)
	@echo "  LD    $@"
	@$(LD) -nostdlib -static -T $(USER_LD) -o $@ $<

$(USER_ELF_CAT): $(BUILD)/obj/ucat.o $(USER_LD)
	@echo "  LD    $@"
	@$(LD) -nostdlib -static -T $(USER_LD) -o $@ $<

$(USER_ELF_LS): $(BUILD)/obj/uls.o $(USER_LD)
	@echo "  LD    $@"
	@$(LD) -nostdlib -static -T $(USER_LD) -o $@ $<

$(USER_ELF_WRITE): $(BUILD)/obj/uwritefile.o $(USER_LD)
	@echo "  LD    $@"
	@$(LD) -nostdlib -static -T $(USER_LD) -o $@ $<

$(USER_ELF_STAT): $(BUILD)/obj/ustat.o $(USER_LD)
	@echo "  LD    $@"
	@$(LD) -nostdlib -static -T $(USER_LD) -o $@ $<

$(USER_ELF_RM): $(BUILD)/obj/urm.o $(USER_LD)
	@echo "  LD    $@"
	@$(LD) -nostdlib -static -T $(USER_LD) -o $@ $<

$(USER_ELF_DIR): $(BUILD)/obj/udir.o $(USER_LD)
	@echo "  LD    $@"
	@$(LD) -nostdlib -static -T $(USER_LD) -o $@ $<

$(BUILD)/obj/udns.o: tools/userland/udns.c tools/userland/ulib.h
	@mkdir -p $(dir $@)
	@echo "  CC    $@"
	@$(CC) $(CFLAGS) -c $< -o $@

$(USER_ELF_DNS): $(BUILD)/obj/udns.o $(USER_LD)
	@echo "  LD    $@"
	@$(LD) -nostdlib -static -T $(USER_LD) -o $@ $<

$(BUILD)/obj/uhttp.o: tools/userland/uhttp.c tools/userland/ulib.h
	@mkdir -p $(dir $@)
	@echo "  CC    $@"
	@$(CC) $(CFLAGS) -c $< -o $@

$(USER_ELF_HTTP): $(BUILD)/obj/uhttp.o $(USER_LD)
	@echo "  LD    $@"
	@$(LD) -nostdlib -static -T $(USER_LD) -o $@ $<

$(BUILD)/obj/uabi.o: tools/userland/uabi.c tools/userland/ulib.h
	@mkdir -p $(dir $@)
	@echo "  CC    $<"
	@$(CC) $(CFLAGS) -c $< -o $@

$(USER_ELF_ABI): $(BUILD)/obj/uabi.o $(USER_LD)
	@echo "  LD    $@"
	@$(LD) -nostdlib -static -T $(USER_LD) -o $@ $<

$(BUILD)/obj/uproc.o: tools/userland/uproc.c tools/userland/ulib.h
	@mkdir -p $(dir $@)
	@echo "  CC    $<"
	@$(CC) $(CFLAGS) -c $< -o $@

$(USER_ELF_PROC): $(BUILD)/obj/uproc.o $(USER_LD)
	@echo "  LD    $@"
	@$(LD) -nostdlib -static -T $(USER_LD) -o $@ $<

$(USER_HDR_H): $(USER_ELF_HELLO) tools/mkheader.py
	@echo "  ELFH  $@"
	@python3 tools/mkheader.py $< $@ hello_elf

$(USER_HDR_I): $(USER_ELF_INFO) tools/mkheader.py
	@echo "  ELFH  $@"
	@python3 tools/mkheader.py $< $@ info_elf

$(USER_HDR_HEAP): $(USER_ELF_HEAP) tools/mkheader.py
	@echo "  ELFH  $@"
	@python3 tools/mkheader.py $< $@ uheap_elf

$(USER_HDR_CAT): $(USER_ELF_CAT) tools/mkheader.py
	@echo "  ELFH  $@"
	@python3 tools/mkheader.py $< $@ cat_elf

$(USER_HDR_LS): $(USER_ELF_LS) tools/mkheader.py
	@echo "  ELFH  $@"
	@python3 tools/mkheader.py $< $@ ls_elf

$(USER_HDR_WRITE): $(USER_ELF_WRITE) tools/mkheader.py
	@echo "  ELFH  $@"
	@python3 tools/mkheader.py $< $@ writefile_elf

$(USER_HDR_STAT): $(USER_ELF_STAT) tools/mkheader.py
	@echo "  ELFH  $@"
	@python3 tools/mkheader.py $< $@ ustat_elf

$(USER_HDR_RM): $(USER_ELF_RM) tools/mkheader.py
	@echo "  ELFH  $@"
	@python3 tools/mkheader.py $< $@ urm_elf

$(USER_HDR_DIR): $(USER_ELF_DIR) tools/mkheader.py
	@echo "  ELFH  $@"
	@python3 tools/mkheader.py $< $@ udir_elf

$(USER_HDR_DNS): $(USER_ELF_DNS) tools/mkheader.py
	@echo "  ELFH  $@"
	@python3 tools/mkheader.py $< $@ udns_elf

$(USER_HDR_HTTP): $(USER_ELF_HTTP) tools/mkheader.py
	@echo "  ELFH  $@"
	@python3 tools/mkheader.py $< $@ uhttp_elf

$(USER_HDR_ABI): $(USER_ELF_ABI) tools/mkheader.py
	@echo "  ELFH  $@"
	@python3 tools/mkheader.py $< $@ abi_elf

$(USER_HDR_PROC): $(USER_ELF_PROC) tools/mkheader.py
	@echo "  ELFH  $@"
	@python3 tools/mkheader.py $< $@ proc_elf

$(USERFS_HDR): $(wildcard $(USERFS_SRC)/*) tools/mkfs.py
	@mkdir -p $(dir $@)
	@echo "  FS    $@"
	@python3 tools/mkfs.py $(USERFS_SRC) $@

$(BUILD)/obj/userland.o: $(USER_HDRS)

# SMP trampoline: flat real/protected/long-mode stub embedded as bytes.
$(BUILD)/smp_tramp.bin: PoternX_Kernel/smp_tramp.asm
	@mkdir -p $(dir $@)
	@echo "  NASM  $<"
	@$(NASM) -f bin $< -o $@

$(BUILD)/smp_tramp.h: $(BUILD)/smp_tramp.bin tools/mkheader.py
	@echo "  TRAMP $@"
	@python3 tools/mkheader.py $< $@ smp_trampoline_bin

$(BUILD)/obj/smp.o: $(BUILD)/smp_tramp.h

$(BUILD)/PoternX_Kernel.elf: $(OBJS) PoternX_Kernel/linker.ld
	@echo "  LD    $@"
	@$(LD) $(LDFLAGS) -o $@ $(OBJS)
	@$(OBJCOPY) --strip-debug $@

$(BUILD)/kernel.bin: $(BUILD)/PoternX_Kernel.elf
	@echo "  BIN   $@"
	@$(OBJCOPY) -O binary $< $@

$(BUILD)/boot.bin: PotLoader/boot.asm
	@mkdir -p $(BUILD)
	@echo "  NASM  $<"
	@$(NASM) -f bin $< -o $@

$(BUILD)/stage2.bin: PotLoader/stage2.asm $(BUILD)/kernel.bin $(BUILD)/PoternX_Kernel.elf
	@echo "  NASM  $<"
	@ks=$$(( ($$(stat -c%s $(BUILD)/kernel.bin) + 511) / 512 )); \
	ke=$$(nm $(BUILD)/PoternX_Kernel.elf | awk '$$3 == "__kernel_end" { print $$1 }'); \
	ksz=$$(( 0x$$ke - 0x100000 )); \
	echo "        kernel: $$ks sectors loaded, $$ksz bytes reserved"; \
	$(NASM) -f bin -D KERNEL_SECTORS=$$ks -D KERNEL_SIZE=$$ksz $< -o $@

$(IMG): $(BUILD)/boot.bin $(BUILD)/stage2.bin $(BUILD)/kernel.bin tools/mkimage.py tools/mkfat.py tools/mkext2.py
	@python3 tools/mkimage.py $(BUILD)/boot.bin $(BUILD)/stage2.bin $(BUILD)/kernel.bin $@

# --- UEFI boot: PotLoader/efi_main.c embeds the kernel, hands off via
# ExitBootServices, and jumps to the kernel at 0x100000. The ESP image
# is a GPT disk with a FAT16 EFI system partition (tools/mkesp.py).
EFI_APP    := $(BUILD)/BOOTX64.EFI
EFI_IMG    := $(BUILD)/poternx-uefi.img
EFI_EMBED  := $(BUILD)/kernel_embed.h
OVMF_CODE  ?= /usr/share/OVMF/OVMF_CODE_4M.fd
OVMF_VARS  ?= /usr/share/OVMF/OVMF_VARS_4M.fd

$(EFI_EMBED): $(BUILD)/kernel.bin $(BUILD)/PoternX_Kernel.elf tools/mkheader.py
	@echo "  EFIBIN $@"
	@python3 tools/mkheader.py $(BUILD)/kernel.bin $@ poternx_kernel_bin
	@ke=$$(nm $(BUILD)/PoternX_Kernel.elf | awk '$$3 == "__kernel_end" { print $$1 }'); \
	 echo "#define POTERNX_KERNEL_RESERVED $$((0x$$ke - 0x100000))u" >> $@

$(BUILD)/obj/efi_main.o: PotLoader/efi_main.c $(EFI_EMBED)
	@mkdir -p $(dir $@)
	@echo "  CC    $< (UEFI)"
	@$(CC) --target=x86_64-windows -O2 -g -Wall -Wextra -Wno-unused-parameter \
	    -ffreestanding -fno-builtin -fno-stack-protector -nostdlib \
	    -I PoternX_Kernel/include -I$(BUILD) -c $< -o $@

$(EFI_APP): $(BUILD)/obj/efi_main.o
	@echo "  LD    $@"
	@$(CC) --target=x86_64-windows -fuse-ld=lld -nostdlib \
	    -Wl,-entry:efi_main -Wl,-subsystem:efi_application -o $@ $^

$(EFI_IMG): $(EFI_APP) tools/mkesp.py
	@python3 tools/mkesp.py $(EFI_APP) $@

uefi: $(EFI_IMG)

# UEFI run needs OVMF firmware (Debian: apt install ovmf) and a writable
# copy of the variables store. The ESP disk boots the kernel; the BIOS
# image rides along as the userfs snapshot disk (its LBA 4096 slots sit
# outside every GPT partition here because the snapshot path uses the
# second disk, never the ESP disk).
run-uefi: $(IMG) $(EFI_IMG)
	@cp $(OVMF_VARS) $(BUILD)/ovmf_vars.fd
	$(QEMU) -machine q35 -m 256M -device virtio-vga \
	    -drive if=pflash,format=raw,readonly=on,file=$(OVMF_CODE) \
	    -drive if=pflash,format=raw,file=$(BUILD)/ovmf_vars.fd \
	    -drive file=$(EFI_IMG),format=raw,if=virtio \
	    -drive file=$(IMG),format=raw,if=ide -boot order=c -serial stdio

run: $(IMG)
	$(QEMU) $(QFLAGS) -drive file=$(IMG),format=raw,if=ide -boot c -serial stdio

test: $(IMG) $(EFI_IMG)
	@bash tools/check.sh

# Full offline verification: rebuild, regression, deploy and visible GUI/HTTP.
verify:
	@bash tools/offline_verify.sh

# Drive the shell over the QEMU monitor and save screenshots to build/.
screenshot: $(IMG)
	@bash tools/shelltest.sh

clean:
	rm -rf $(BUILD)
