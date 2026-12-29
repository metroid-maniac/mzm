# Metroid: Zero Mission — GBA / Nintendo DS / Dual-Mode Makefile (devkitARM + libnds)
# Primary targets:
#   make / make gba    -> mzm_gba.gba  (Pure 8 MB GBA ROM)
#   make nds           -> mzm_nds.nds  (Standalone Slot-1 Nintendo DS ROM)
#   make dual          -> mzm_dual.gba (Dual-Mode 8 MB GBA + PassMe NDS ROM)
#   make extract       -> Extract base EU ROM + build all 256x192 NDS/Dual asset overrides
#   make clean         -> Remove build outputs (add DATA=1 to also remove extracted data)

DEVKITPRO ?= /opt/devkitpro
DEVKITARM ?= $(DEVKITPRO)/devkitARM
LIBNDS    ?= $(DEVKITPRO)/libnds

PREFIX  := $(DEVKITARM)/bin/arm-none-eabi-
CC      := $(PREFIX)gcc
AS      := $(PREFIX)as
OBJCOPY := $(PREFIX)objcopy
SIZE    := $(PREFIX)size
NDSTOOL := $(DEVKITPRO)/tools/bin/ndstool
GBAFIX  := $(DEVKITPRO)/tools/bin/gbafix

TARGET     := mzm_nds
BUILD      := build
NITRO_DIR  := nitrofiles

ARCH_ARM   := -marm -mthumb-interwork -march=armv5te -mtune=arm946e-s
ARCH_THUMB := -mthumb -mthumb-interwork -march=armv5te -mtune=arm946e-s

# Audio resolution:
#   1 (default) = High-res software mixer (26,758 Hz, 16-bit stereo PCM, GBA linear interp + reverb)
#   0           = Original GBA resolution  (13,379 Hz,  8-bit stereo PCM, GBA linear interp + reverb)
NDS_HIRES_AUDIO ?= 1
# DirectSound voice count:
#   0 (default) = 12 DirectSound voices + 4 PSG
#   1           = Original GBA 7 DirectSound voices + 4 PSG
NDS_ORIGINAL_CHANNELS ?= 0
NDS_FORCE_IN_GAME_THUMB ?= 0
NDS_TEST_TEXT_PAD ?= 0
NDS_TEST_DATA_PAD ?= 0

# Common flags
INCLUDES := -Iport/include -Iinclude -I$(LIBNDS)/include
DEFINES  := -DARM9 -DNDS -DNDS_HIRES_AUDIO=$(NDS_HIRES_AUDIO) -DNDS_ORIGINAL_CHANNELS=$(NDS_ORIGINAL_CHANNELS) -DNDS_TEST_TEXT_PAD=$(NDS_TEST_TEXT_PAD) -DNDS_TEST_DATA_PAD=$(NDS_TEST_DATA_PAD) -DREGION_EU -DNON_MATCHING -DBUGFIX $(EXTRA_DEFINES)

CFLAGS_COMMON := -O2 -ffunction-sections -MMD -MP $(INCLUDES) $(DEFINES)
CFLAGS_PORT   := $(ARCH_ARM) $(CFLAGS_COMMON) -fdata-sections -Wall -Wextra -Wno-unused-parameter
# Upstream MZM was written for agbcc (C89/GNU89); relax warnings for clean compilation.
# Force-include our NDS HAL headers first so their include guards always supersede include/*.h.
# Keep -fdata-sections OFF globally for MZM so adjacent data arrays preserve exact GBA ROM order
# (e.g. sCommonTilesPal+sDoorTransitionPal, sSamusCloseUpEyesGfx_1/2/3). Enable it only on VROM bulk data.
MZM_HAL_INCLUDES := \
	-include port/include/io.h \
	-include port/include/gba/memory.h \
	-include port/include/gba/dma.h \
	-include port/include/syscalls.h
MZM_ARCH      := $(ARCH_THUMB)
CFLAGS_MZM    := $(CFLAGS_COMMON) $(MZM_HAL_INCLUDES) -std=gnu89 -w -funsigned-char -fno-strict-aliasing -fno-toplevel-reorder

LDFLAGS := $(ARCH_ARM) -specs=port/linker/nds_arm9.specs -Wl,-Map,$(BUILD)/$(TARGET).map
LIBS    := -L$(LIBNDS)/lib -lfat -lnds9 -lm

# Port HAL sources
PORT_SRCS := $(wildcard port/src/*.c)

# Upstream MZM C sources (excluding GBA-specific / stubbed modules)
ALL_MZM_SRCS := $(shell find src -name '*.c' | sort)
EXCLUDED_MZM := \
	src/dma.c \
	src/sram/sram.c \
	src/cable_link.c \
	src/link.c \
	src/multiboot.c \
	src/transfer.c \
	src/data/nes_metroid.c \
	src/data/cable_link_data.c \
	src/data/io_transfer_data.c

MZM_SRCS := $(filter-out $(EXCLUDED_MZM),$(ALL_MZM_SRCS))

MZM_ASM_SRCS := \
	asm/audio_internal.s \
	sound/direct_sound_data.s \
	sound/programmable_wave_data.s \
	sound/sound_entries.s \
	sound/track_data.s \
	sound/tracks/track_0.s \
	sound/voice_groups.s

PORT_ASM_OBJS := \
	$(BUILD)/port/nds_nes_trampoline.o \
	$(BUILD)/port/nds_nes_overlay_data.o \
	$(BUILD)/port/nds_nes_metroid_vrom.o

PORT_OBJS    := $(patsubst port/src/%.c,$(BUILD)/port/%.o,$(PORT_SRCS)) $(PORT_ASM_OBJS)
MZM_OBJS     := $(patsubst src/%.c,$(BUILD)/mzm/%.o,$(MZM_SRCS))
MZM_ASM_OBJS := $(patsubst %.s,$(BUILD)/mzm/%.o,$(MZM_ASM_SRCS))
ALL_OBJS     := $(PORT_OBJS) $(MZM_OBJS) $(MZM_ASM_OBJS)

# ===== Ported Nintendo GBA NES Metroid Emulator Overlay (shared by NDS & Dual builds) =====
NES_EMU_BUILD := build/nes_emu
NES_EMU_BIN   := $(NES_EMU_BUILD)/nes_emu_nds.bin
NES_EMU_ELF   := $(NES_EMU_BUILD)/nes_emu_nds.elf
NES_EMU_ASFLAGS := -mcpu=arm946e-s -mthumb-interwork -Iport/nes_emu --defsym REGION_EU=1
NES_EMU_CFLAGS  := -mthumb -mthumb-interwork -march=armv5te -mtune=arm946e-s -Os -std=gnu89 -w -funsigned-char -fno-strict-aliasing -Iport/nes_emu/include -DREGION_EU

NES_EMU_OBJS := \
	$(NES_EMU_BUILD)/part1.o \
	$(NES_EMU_BUILD)/part2.o \
	$(NES_EMU_BUILD)/part2_2.o \
	$(NES_EMU_BUILD)/part2_3.o \
	$(NES_EMU_BUILD)/part2_4.o \
	$(NES_EMU_BUILD)/part2_5.o \
	$(NES_EMU_BUILD)/part2_handwritten.o \
	$(NES_EMU_BUILD)/part3.o \
	$(NES_EMU_BUILD)/part4.o \
	$(NES_EMU_BUILD)/part5.o \
	$(NES_EMU_BUILD)/part6.o \
	$(NES_EMU_BUILD)/sram.o

$(NES_EMU_BUILD)/part1.o: port/nes_emu/asm/part1.s
	@mkdir -p $(dir $@)
	@$(AS) $(NES_EMU_ASFLAGS) $< -o $@

$(NES_EMU_BUILD)/part3.o: port/nes_emu/asm/part3.s
	@mkdir -p $(dir $@)
	@$(AS) $(NES_EMU_ASFLAGS) $< -o $@

$(NES_EMU_BUILD)/part4.o: port/nes_emu/asm/part4.s
	@mkdir -p $(dir $@)
	@$(AS) $(NES_EMU_ASFLAGS) $< -o $@

$(NES_EMU_BUILD)/part5.o: port/nes_emu/asm/part5.s
	@mkdir -p $(dir $@)
	@$(AS) $(NES_EMU_ASFLAGS) $< -o $@

$(NES_EMU_BUILD)/part2_%.o: port/nes_emu/asm/part2/part2_%.s
	@mkdir -p $(dir $@)
	@$(AS) $(NES_EMU_ASFLAGS) $< -o $@

$(NES_EMU_BUILD)/part2.o: port/nes_emu/src/part2/part2.c port/nes_emu/include/nds_nes_bridge.h
	@mkdir -p $(dir $@)
	@$(CC) $(NES_EMU_CFLAGS) -c $< -o $@

$(NES_EMU_BUILD)/part6.o: port/nes_emu/src/part6.c
	@mkdir -p $(dir $@)
	@$(CC) $(NES_EMU_CFLAGS) -c $< -o $@

$(NES_EMU_BUILD)/sram.o: port/nes_emu/src/sram/sram.c port/nes_emu/include/nds_nes_bridge.h
	@mkdir -p $(dir $@)
	@$(CC) $(NES_EMU_CFLAGS) -c $< -o $@

$(NES_EMU_ELF): $(NES_EMU_OBJS) port/nes_emu/linker.ld
	@echo "[LD NES_EMU] $@"
	@$(CC) $(ARCH_ARM) -nostdlib -Wl,--no-warn-rwx-segments -T port/nes_emu/linker.ld $(NES_EMU_OBJS) -lgcc -o $@

$(NES_EMU_BIN): $(NES_EMU_ELF) port/tools/pack_nes_overlay.py
	@echo "[PACK NES_EMU] $@"
	@python3 port/tools/pack_nes_overlay.py $(PREFIX) $< $@

.DEFAULT_GOAL := gba

PORT_EXTRACT_STAMP := port/include/extracted/.stamp

.PHONY: all gba nds dual extract clean stats passme_stub test_thumb test_shift test_data_shift

all: gba
nds: $(TARGET).nds

# Extract base EU GBA ROM data and generate all NDS/Dual 256x192 border overrides.
# Also runs automatically via $(PORT_EXTRACT_STAMP) when building from a freshly cloned/cleaned repo.
$(PORT_EXTRACT_STAMP):
	@if [ ! -d include/extracted ] || [ ! -d data ] || [ ! -d sound/direct_sound_samples ]; then \
		echo "[EXTRACT] Base GBA ROM (mzm_eu_baserom.gba)"; \
		python3 tools/extractor.py -r eu -q; \
	fi
	@echo "[EXTRACT] NDS & Dual-Mode 256x192 port assets"
	@python3 port/tools/build_port_assets.py
	@touch $@

extract:
	@echo "[EXTRACT] Base GBA ROM (mzm_eu_baserom.gba)"
	@python3 tools/extractor.py -r eu -q
	@echo "[EXTRACT] NDS & Dual-Mode 256x192 port assets"
	@python3 port/tools/build_port_assets.py
	@touch $(PORT_EXTRACT_STAMP)

# Isolation builds: Thumb-only and layout-only.
test_thumb:
	@$(MAKE) -B TARGET=mzm_test_thumb BUILD=build_test_thumb NITRO_DIR=nitrofiles_test_thumb NDS_FORCE_IN_GAME_THUMB=1 nds

test_shift:
	@$(MAKE) -B TARGET=mzm_test_shift BUILD=build_test_shift NITRO_DIR=nitrofiles_test_shift NDS_TEST_TEXT_PAD=29268 nds

# Shift virtual GBA RAM without changing code or read-only data addresses.
test_data_shift:
	@$(MAKE) -B TARGET=mzm_test_data_shift BUILD=build_test_data_shift NITRO_DIR=nitrofiles_test_data_shift NDS_TEST_DATA_PAD=30048 nds

$(BUILD)/port/%.o: port/src/%.c
	@mkdir -p $(dir $@)
	@echo "[CC PORT] $<"
	@$(CC) $(CFLAGS_PORT) -c $< -o $@

$(BUILD)/port/nds_nes_trampoline.o: port/src/nds_nes_trampoline.s
	@mkdir -p $(dir $@)
	@echo "[AS PORT] $<"
	@$(AS) -mcpu=arm946e-s -mthumb-interwork $< -o $@

$(BUILD)/port/nds_nes_overlay_data.o: port/src/nds_nes_overlay_data.s $(NES_EMU_BIN)
	@mkdir -p $(dir $@)
	@echo "[AS PORT] $<"
	@$(AS) -mcpu=arm946e-s $< -o $@

$(BUILD)/port/nds_nes_metroid_vrom.o: port/src/nds_nes_metroid_vrom.s
	@mkdir -p $(dir $@)
	@echo "[AS PORT] $<"
	@$(AS) -mcpu=arm946e-s $< -o $@

# Hot MZM per-frame modules placed in ITCM: compile as 32-bit ARM for maximum speed
ITCM_MZM_OBJS := \
	$(BUILD)/mzm/in_game.o \
	$(BUILD)/mzm/sprite.o \
	$(BUILD)/mzm/scroll.o \
	$(BUILD)/mzm/clipdata.o \
	$(BUILD)/mzm/display.o \
	$(BUILD)/mzm/complex_oam.o \
	$(BUILD)/mzm/callbacks.o \
	$(BUILD)/mzm/oam_id.o \
	$(BUILD)/mzm/fixed_point.o

$(ITCM_MZM_OBJS): MZM_ARCH := $(ARCH_ARM)

# Keep in_game.o in Thumb code when requested so the fixed 32 KB ITCM allocation remains within budget.
ifneq ($(NDS_FORCE_IN_GAME_THUMB),0)
$(BUILD)/mzm/in_game.o: MZM_ARCH := $(ARCH_THUMB)
endif

# Enable -fdata-sections only on bulk asset files that split symbols into .vrom (NitroFS)
VROM_DATA_OBJS := \
	$(filter $(BUILD)/mzm/data/tilesets/%.o,$(MZM_OBJS)) \
	$(filter $(BUILD)/mzm/data/cutscenes/%.o,$(MZM_OBJS)) \
	$(filter $(BUILD)/mzm/data/sprites/%.o,$(MZM_OBJS)) \
	$(filter $(BUILD)/mzm/data/rooms/%.o,$(MZM_OBJS)) \
	$(BUILD)/mzm/data/samus/samus_graphics.o \
	$(BUILD)/mzm/data/fusion_gallery_data.o \
	$(BUILD)/mzm/data/ending_and_gallery_data.o \
	$(BUILD)/mzm/data/tourian_escape_data.o \
	$(BUILD)/mzm/data/intro_data.o \
	$(BUILD)/mzm/data/chozodia_escape_data.o

$(VROM_DATA_OBJS): CFLAGS_MZM += -fdata-sections

$(BUILD)/mzm/data/text_data.o: src/data/text_data.c charmap.txt
	@mkdir -p $(dir $@)
	@echo "[PREPROC+CC] $<"
	@python3 tools/preproc.py $< charmap.txt > $(BUILD)/mzm/data/text_data.preproc.c
	@$(CC) $(MZM_ARCH) $(CFLAGS_MZM) -c $(BUILD)/mzm/data/text_data.preproc.c -o $@

$(BUILD)/mzm/%.o: src/%.c
	@mkdir -p $(dir $@)
	@$(CC) $(MZM_ARCH) $(CFLAGS_MZM) -c $< -o $@

$(BUILD)/mzm/%.o: %.s
	@mkdir -p $(dir $@)
	@echo "[AS] $<"
	@$(AS) -mcpu=arm946e-s -mthumb-interwork -I . --defsym REGION_EU=1 --defsym NDS=1 $< -o $@

$(BUILD)/$(TARGET).elf: $(ALL_OBJS) port/linker/nds_arm9.ld
	@echo "[LD] $@"
	@$(CC) $(LDFLAGS) $(ALL_OBJS) $(LIBS) -o $@
	@$(SIZE) $@

$(BUILD)/$(TARGET)_arm9.elf: $(BUILD)/$(TARGET).elf
	@echo "[STRIP VROM ELF] $@"
	@$(OBJCOPY) -R .vrom $< $@

$(NITRO_DIR)/mzm_vrom.bin: $(BUILD)/$(TARGET).elf
	@mkdir -p $(NITRO_DIR)
	@echo "[OBJCOPY VROM] $@"
	@$(OBJCOPY) -O binary -j .vrom $< $@
	@ls -lh $@

$(BUILD)/$(TARGET)_arm7.elf: port/arm7/nds_arm7.c port/linker/nds_arm7.ld port/linker/nds_arm7.specs
	@mkdir -p $(dir $@)
	@echo "[CC+LD ARM7] $@"
	@$(CC) -marm -mthumb-interwork -mcpu=arm7tdmi -Os -DARM7 -I$(LIBNDS)/include \
		-specs=port/linker/nds_arm7.specs \
		port/arm7/nds_arm7.c -L$(LIBNDS)/lib -lnds7 -o $@

# ROM header game/maker code (standard homebrew ####/00 with 0x4000 NTR header so YSMenu/TTDS,
# DSPico, and other flashcarts auto-DLDI-patch properly while melonDS/DeSmuME/DraStic still save).
# Override if needed: make nds NDS_GAMECODE=AMCP NDS_MAKERCODE=01
NDS_HASH        := \#
NDS_GAMECODE    ?= $(NDS_HASH)$(NDS_HASH)$(NDS_HASH)$(NDS_HASH)
NDS_MAKERCODE   ?= 00
NDS_HEADER_SIZE ?= 0x4000

$(TARGET).nds: $(BUILD)/$(TARGET)_arm9.elf $(BUILD)/$(TARGET)_arm7.elf $(NITRO_DIR)/mzm_vrom.bin port/assets/icon.bmp
	@echo "[NDSTOOL] $@"
	@$(NDSTOOL) -c $@ \
		-h $(NDS_HEADER_SIZE) \
		-9 $(BUILD)/$(TARGET)_arm9.elf \
		-7 $(BUILD)/$(TARGET)_arm7.elf \
		-g "$(NDS_GAMECODE)" $(NDS_MAKERCODE) "METROID ZM" \
		-b port/assets/icon.bmp "Metroid: Zero Mission;Nintendo" \
		-d $(NITRO_DIR)
	@python3 -c 'import struct; \
		b=bytearray(open("$@","rb").read()); \
		app_end,hdr_sz=struct.unpack_from("<II",b,0x80); \
		b[0x12]=0x00; \
		zlen=min(hdr_sz,0x1000)-0x180; \
		b[0x180:0x180+zlen]=bytes(zlen) if zlen>0 else b""; \
		crc=0xFFFF; \
		exec("for x in b[:0x15E]:\n crc^=x\n for _ in range(8): crc=(crc>>1)^0xA001 if (crc&1) else crc>>1"); \
		struct.pack_into("<H",b,0x15E,crc); \
		trim=(app_end+0x1FF)&~0x1FF; \
		b=b[:trim] if len(b)>trim else b; \
		open("$@","wb").write(b)'
	@ls -lh $@

clean:
	rm -rf $(BUILD) $(NITRO_DIR) $(TARGET).nds build_dual mzm_dual.gba build_gba mzm_gba.gba passme_stub.nds
ifeq ($(DATA),1)
	rm -rf data sound/direct_sound_samples include/extracted port/include/extracted port/include/nds_*_data.inc port/tools/__pycache__ port/tools/.review_cache
endif

# =============================================================================
# Dual-Mode 8 MB GBA + PassMe NDS Target (`make dual` -> mzm_dual.gba)
#   - Boots natively on GBA (0x08000000) as a standard 8 MB GBA cartridge
#   - Boots in NDS mode via PassMe/FlashMe/NoPass (0x080000C0) with full NDS features
#   - Override game code for FlashMe auto-boot: `make dual PASSME_GAMECODE=PASS`
# =============================================================================
PASSME_GAMECODE ?= BMXP
DUAL_TARGET     := mzm_dual
DUAL_BUILD      := build_dual

DUAL_ARCH_ARM   := -marm -mthumb-interwork -march=armv4t
DUAL_ARCH_THUMB := -mthumb -mthumb-interwork -march=armv4t
DUAL_ARCH_NDS9  := -marm -mthumb-interwork -march=armv5te -mtune=arm946e-s

DUAL_INCLUDES   := -Iport/dual/include -Iport/include -Iinclude -I$(LIBNDS)/include
DUAL_DEFINES    := -DARM9 -DDUAL_MODE -DNDS_HIRES_AUDIO=$(NDS_HIRES_AUDIO) -DNDS_ORIGINAL_CHANNELS=$(NDS_ORIGINAL_CHANNELS) -DREGION_EU -DNON_MATCHING -DBUGFIX $(EXTRA_DEFINES)

DUAL_CFLAGS_COMMON := -O2 -ffunction-sections -MMD -MP $(DUAL_INCLUDES) $(DUAL_DEFINES)
DUAL_HAL_INCLUDES  := \
	-include port/dual/include/dual_mode.h \
	-include port/dual/include/io.h \
	-include port/dual/include/gba/memory.h \
	-include port/dual/include/gba/dma.h \
	-include port/dual/include/syscalls.h

DUAL_CFLAGS_MZM  := $(DUAL_ARCH_THUMB) $(DUAL_CFLAGS_COMMON) $(DUAL_HAL_INCLUDES) -std=gnu89 -w -funsigned-char -fno-strict-aliasing -fno-toplevel-reorder
DUAL_CFLAGS_PORT := $(DUAL_ARCH_NDS9) $(DUAL_CFLAGS_COMMON) -fdata-sections -Wall -Wextra -Wno-unused-parameter
DUAL_CFLAGS_DISP := $(DUAL_ARCH_THUMB) $(DUAL_CFLAGS_COMMON) -fdata-sections -Wall -Wextra -Wno-unused-parameter

DUAL_ASFLAGS_CRT0 := -mcpu=arm946e-s -mthumb-interwork -I . --defsym REGION_EU=1 --defsym DUAL_MODE=1
ifeq ($(PASSME_GAMECODE),PASS)
DUAL_ASFLAGS_CRT0 += --defsym PASSME_GAMECODE_PASS=1
endif

# Shared MZM C sources (include GBA-only modules except sram.c and nes_metroid.c which are handled by dual_dispatch.c and dual_nes_metroid.s)
DUAL_EXCLUDED_MZM := \
	src/sram/sram.c \
	src/data/nes_metroid.c
DUAL_MZM_SRCS := $(filter-out $(DUAL_EXCLUDED_MZM),$(ALL_MZM_SRCS))

DUAL_MZM_ASM_SRCS := \
	asm/audio_internal.s \
	asm/soundcode.s \
	sound/direct_sound_data.s \
	sound/programmable_wave_data.s \
	sound/sound_entries.s \
	sound/track_data.s \
	sound/tracks/track_0.s \
	sound/voice_groups.s

# NDS HAL sources (no main.c, no nds_vrom.c, no nds_sram.c, no nds_stubs.c)
DUAL_PORT_SRCS := \
	port/src/nds_hal.c \
	port/src/nds_dma.c \
	port/src/nds_syscalls.c \
	port/src/nds_audio.c \
	port/src/nds_audio_bridge.c \
	port/src/nds_audio_psg.c \
	port/src/nds_sub_map.c \
	port/src/nds_title_bg.c \
	port/src/nds_nes_emu.c \
	port/dual/src/dual_nds_runtime.c

DUAL_MZM_OBJS     := $(patsubst src/%.c,$(DUAL_BUILD)/mzm/%.o,$(DUAL_MZM_SRCS))
DUAL_MZM_ASM_OBJS := $(patsubst %.s,$(DUAL_BUILD)/mzm/%.o,$(DUAL_MZM_ASM_SRCS))
DUAL_PORT_OBJS    := $(patsubst %.c,$(DUAL_BUILD)/port/%.o,$(notdir $(DUAL_PORT_SRCS)))
DUAL_DISP_OBJS    := \
	$(DUAL_BUILD)/dual/dual_crt0.o \
	$(DUAL_BUILD)/dual/dual_gba_syscalls.o \
	$(DUAL_BUILD)/dual/dual_nes_metroid.o \
	$(DUAL_BUILD)/dual/dual_dispatch.o \
	$(DUAL_BUILD)/port/nds_nes_trampoline.o \
	$(DUAL_BUILD)/port/nds_nes_overlay_data.o
DUAL_ALL_OBJS     := $(DUAL_DISP_OBJS) $(DUAL_PORT_OBJS) $(DUAL_MZM_OBJS) $(DUAL_MZM_ASM_OBJS)

dual: $(DUAL_TARGET).gba

# Custom minimal ARM7 firmware (~1.6 KB, runs in ARM7 private IWRAM 0x03800000)
$(DUAL_BUILD)/arm7/dual_arm7.bin: port/dual/arm7/dual_arm7_crt0.s port/dual/arm7/dual_arm7.c port/dual/arm7/dual_arm7.ld port/dual/include/dual_ipc.h
	@mkdir -p $(dir $@)
	@echo "[ARM7] $@"
	@$(AS) -mcpu=arm7tdmi port/dual/arm7/dual_arm7_crt0.s -o $(DUAL_BUILD)/arm7/crt0.o
	@$(CC) -marm -mcpu=arm7tdmi -Os -Wall -Wextra -Iport/dual/include -c port/dual/arm7/dual_arm7.c -o $(DUAL_BUILD)/arm7/dual_arm7.o
	@$(CC) -marm -mcpu=arm7tdmi -nostdlib -T port/dual/arm7/dual_arm7.ld $(DUAL_BUILD)/arm7/crt0.o $(DUAL_BUILD)/arm7/dual_arm7.o -lgcc -o $(DUAL_BUILD)/arm7/dual_arm7.elf
	@$(OBJCOPY) -O binary $(DUAL_BUILD)/arm7/dual_arm7.elf $@

$(DUAL_BUILD)/dual/dual_crt0.o: port/dual/src/dual_crt0.s $(DUAL_BUILD)/arm7/dual_arm7.bin
	@mkdir -p $(dir $@)
	@echo "[AS DUAL] $<"
	@$(AS) $(DUAL_ASFLAGS_CRT0) $< -o $@

$(DUAL_BUILD)/dual/dual_gba_syscalls.o: port/dual/src/dual_gba_syscalls.s
	@mkdir -p $(dir $@)
	@echo "[AS DUAL] $<"
	@$(AS) -mcpu=arm7tdmi -mthumb-interwork -I . $< -o $@

$(DUAL_BUILD)/dual/dual_nes_metroid.o: port/dual/src/dual_nes_metroid.s
	@mkdir -p $(dir $@)
	@echo "[AS DUAL] $<"
	@$(AS) -mcpu=arm7tdmi $< -o $@

$(DUAL_BUILD)/dual/dual_dispatch.o: port/dual/src/dual_dispatch.c
	@mkdir -p $(dir $@)
	@echo "[CC DUAL] $<"
	@$(CC) $(DUAL_CFLAGS_DISP) -c $< -o $@

$(DUAL_BUILD)/port/dual_nds_runtime.o: port/dual/src/dual_nds_runtime.c
	@mkdir -p $(dir $@)
	@echo "[CC DUAL NDS] $<"
	@$(CC) $(DUAL_CFLAGS_PORT) -c $< -o $@

$(DUAL_BUILD)/port/%.o: port/src/%.c
	@mkdir -p $(dir $@)
	@echo "[CC DUAL NDS] $<"
	@$(CC) $(DUAL_CFLAGS_PORT) -c $< -o $@

$(DUAL_BUILD)/port/nds_nes_trampoline.o: port/src/nds_nes_trampoline.s
	@mkdir -p $(dir $@)
	@echo "[AS DUAL NDS] $<"
	@$(AS) -mcpu=arm946e-s -mthumb-interwork $< -o $@

$(DUAL_BUILD)/port/nds_nes_overlay_data.o: port/src/nds_nes_overlay_data.s $(NES_EMU_BIN)
	@mkdir -p $(dir $@)
	@echo "[AS DUAL NDS] $<"
	@$(AS) -mcpu=arm946e-s $< -o $@

# Rename upstream dma.c functions to gba_DmaTransfer / gba_BitFill so dual_dispatch.c can dispatch
$(DUAL_BUILD)/mzm/dma.o: src/dma.c
	@mkdir -p $(dir $@)
	@$(CC) $(DUAL_CFLAGS_MZM) -DDmaTransfer=gba_DmaTransfer -DBitFill=gba_BitFill -c $< -o $@

$(DUAL_BUILD)/mzm/data/text_data.o: src/data/text_data.c charmap.txt
	@mkdir -p $(dir $@)
	@echo "[PREPROC+CC DUAL] $<"
	@python3 tools/preproc.py $< charmap.txt > $(DUAL_BUILD)/mzm/data/text_data.preproc.c
	@$(CC) $(DUAL_CFLAGS_MZM) -c $(DUAL_BUILD)/mzm/data/text_data.preproc.c -o $@

$(DUAL_BUILD)/mzm/%.o: src/%.c
	@mkdir -p $(dir $@)
	@$(CC) $(DUAL_CFLAGS_MZM) -c $< -o $@

$(DUAL_BUILD)/mzm/%.o: %.s
	@mkdir -p $(dir $@)
	@echo "[AS DUAL] $<"
	@$(AS) -mcpu=arm7tdmi -mthumb-interwork -I . --defsym REGION_EU=1 --defsym DUAL_MODE=1 $< -o $@

$(DUAL_BUILD)/$(DUAL_TARGET).elf: $(DUAL_ALL_OBJS) port/dual/linker/dual.ld
	@echo "[LD DUAL] $@"
	@$(CC) $(DUAL_ARCH_ARM) -nostartfiles -T port/dual/linker/dual.ld -Wl,-Map,$(DUAL_BUILD)/$(DUAL_TARGET).map -Wl,--gc-sections $(DUAL_ALL_OBJS) -lgcc -lc -o $@
	@$(SIZE) -A $@ | grep -E "^(\.romheader|\.text|\.rodata|\.dual_arm7|\.itcm|\.iwram_|\.nds_ram|\.nes_metroid)"

$(DUAL_TARGET).gba: $(DUAL_BUILD)/$(DUAL_TARGET).elf
	@echo "[OBJCOPY+GBAFIX] $@"
	@$(OBJCOPY) -O binary --gap-fill=0xFF --pad-to=0x08800000 $< $@
	@$(GBAFIX) $@ >/dev/null
	@ls -lh $@

# Minimal Slot-1 PassMe stub for testing mzm_dual.gba in melonDS
passme_stub: passme_stub.nds

passme_stub.nds: port/dual/passme_stub/arm9.c port/dual/passme_stub/arm7.c
	@mkdir -p $(DUAL_BUILD)/passme_stub
	@echo "[PASSME STUB] $@"
	@$(CC) -marm -mthumb-interwork -march=armv5te -mtune=arm946e-s -Os -DARM9 -I$(LIBNDS)/include -specs=ds_arm9.specs port/dual/passme_stub/arm9.c -L$(LIBNDS)/lib -lnds9 -o $(DUAL_BUILD)/passme_stub/arm9.elf
	@$(CC) -marm -mthumb-interwork -mcpu=arm7tdmi -Os -DARM7 -I$(LIBNDS)/include -specs=ds_arm7.specs port/dual/passme_stub/arm7.c -L$(LIBNDS)/lib -lnds7 -o $(DUAL_BUILD)/passme_stub/arm7.elf
	@$(NDSTOOL) -c $@ -9 $(DUAL_BUILD)/passme_stub/arm9.elf -7 $(DUAL_BUILD)/passme_stub/arm7.elf -g PASS 01 "PASSME STUB"
	@ls -lh $@

# =============================================================================
# Pure GBA 8 MB Target (`make gba` -> mzm_gba.gba)
#   - Standard 8 MB GBA cartridge ROM (no NDS or Dual-Mode runtime overhead)
# =============================================================================
GBA_TARGET     := mzm_gba
GBA_BUILD      := build_gba

GBA_ARCH_ARM   := -marm -mthumb-interwork -march=armv4t
GBA_ARCH_THUMB := -mthumb -mthumb-interwork -march=armv4t

GBA_INCLUDES   := -Iinclude
GBA_DEFINES    := -DREGION_EU -DNON_MATCHING -DBUGFIX $(EXTRA_DEFINES)
GBA_CFLAGS_MZM := $(GBA_ARCH_THUMB) -O2 -ffunction-sections -MMD -MP $(GBA_INCLUDES) $(GBA_DEFINES) -std=gnu89 -w -funsigned-char -fno-strict-aliasing -fno-toplevel-reorder

GBA_EXCLUDED_MZM := \
	src/data/nes_metroid.c
GBA_MZM_SRCS := $(filter-out $(GBA_EXCLUDED_MZM),$(ALL_MZM_SRCS))

GBA_MZM_ASM_SRCS := \
	asm/romheader.s \
	asm/crt0.s \
	asm/syscalls.s \
	asm/audio_internal.s \
	asm/soundcode.s \
	sound/direct_sound_data.s \
	sound/programmable_wave_data.s \
	sound/sound_entries.s \
	sound/track_data.s \
	sound/tracks/track_0.s \
	sound/voice_groups.s

GBA_MZM_OBJS     := $(patsubst src/%.c,$(GBA_BUILD)/mzm/%.o,$(GBA_MZM_SRCS))
GBA_MZM_ASM_OBJS := $(patsubst %.s,$(GBA_BUILD)/mzm/%.o,$(GBA_MZM_ASM_SRCS))
GBA_ALL_OBJS     := $(GBA_MZM_ASM_OBJS) $(GBA_MZM_OBJS) $(GBA_BUILD)/gba/nes_metroid.o

gba: $(GBA_TARGET).gba

$(GBA_BUILD)/gba/nes_metroid.o: port/dual/src/dual_nes_metroid.s
	@mkdir -p $(dir $@)
	@echo "[AS GBA] $<"
	@$(AS) -mcpu=arm7tdmi $< -o $@

# Keep SRAM helper functions contiguous so SramWriteUnchecked/SramCheck can copy them to stack
$(GBA_BUILD)/mzm/sram/sram.o: src/sram/sram.c
	@mkdir -p $(dir $@)
	@$(CC) $(GBA_CFLAGS_MZM) -fno-function-sections -c $< -o $@

$(GBA_BUILD)/mzm/data/text_data.o: src/data/text_data.c charmap.txt
	@mkdir -p $(dir $@)
	@echo "[PREPROC+CC GBA] $<"
	@python3 tools/preproc.py $< charmap.txt > $(GBA_BUILD)/mzm/data/text_data.preproc.c
	@$(CC) $(GBA_CFLAGS_MZM) -c $(GBA_BUILD)/mzm/data/text_data.preproc.c -o $@

$(GBA_BUILD)/mzm/%.o: src/%.c
	@mkdir -p $(dir $@)
	@$(CC) $(GBA_CFLAGS_MZM) -c $< -o $@

$(GBA_BUILD)/mzm/%.o: %.s
	@mkdir -p $(dir $@)
	@echo "[AS GBA] $<"
	@$(AS) -mcpu=arm7tdmi -mthumb-interwork -I . --defsym REGION_EU=1 $< -o $@

$(GBA_BUILD)/$(GBA_TARGET).elf: $(GBA_ALL_OBJS) port/gba/linker/gba.ld
	@echo "[LD GBA] $@"
	@$(CC) $(GBA_ARCH_ARM) -nostartfiles -T port/gba/linker/gba.ld -Wl,--no-warn-rwx-segments -Wl,-Map,$(GBA_BUILD)/$(GBA_TARGET).map -Wl,--gc-sections $(GBA_ALL_OBJS) -lgcc -lc -o $@
	@$(SIZE) -A $@ | grep -E "^(\.romheader|\.text|\.rodata|\.iwram|\.nes_metroid)"

$(GBA_TARGET).gba: $(GBA_BUILD)/$(GBA_TARGET).elf
	@echo "[OBJCOPY+GBAFIX] $@"
	@$(OBJCOPY) -O binary --gap-fill=0xFF --pad-to=0x08800000 $< $@
	@$(GBAFIX) $@ -tZEROMISSIONP -cBMXP -m01 -r00 >/dev/null
	@ls -lh $@

$(ALL_OBJS) $(NES_EMU_OBJS) $(DUAL_ALL_OBJS) $(GBA_ALL_OBJS): | $(PORT_EXTRACT_STAMP)

-include $(PORT_OBJS:.o=.d) $(MZM_OBJS:.o=.d) $(DUAL_PORT_OBJS:.o=.d) $(DUAL_MZM_OBJS:.o=.d) $(GBA_MZM_OBJS:.o=.d)
