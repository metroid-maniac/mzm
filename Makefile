# Metroid: Zero Mission — Nintendo DS Port Makefile (devkitARM + libnds)

DEVKITPRO ?= /opt/devkitpro
DEVKITARM ?= $(DEVKITPRO)/devkitARM
LIBNDS    ?= $(DEVKITPRO)/libnds

PREFIX  := $(DEVKITARM)/bin/arm-none-eabi-
CC      := $(PREFIX)gcc
AS      := $(PREFIX)as
OBJCOPY := $(PREFIX)objcopy
SIZE    := $(PREFIX)size
NDSTOOL := $(DEVKITPRO)/tools/bin/ndstool

TARGET     := mzm_nds
BUILD      := build
NITRO_DIR  := nitrofiles
UPSTREAM   := upstream/mzm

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

# Common flags
INCLUDES := -Iport/include -I$(UPSTREAM)/include -I$(LIBNDS)/include
DEFINES  := -DARM9 -DNDS -DNDS_HIRES_AUDIO=$(NDS_HIRES_AUDIO) -DNDS_ORIGINAL_CHANNELS=$(NDS_ORIGINAL_CHANNELS) -DREGION_EU -DNON_MATCHING -DBUGFIX $(EXTRA_DEFINES)

CFLAGS_COMMON := -O2 -ffunction-sections $(INCLUDES) $(DEFINES)
CFLAGS_PORT   := $(ARCH_ARM) $(CFLAGS_COMMON) -fdata-sections -Wall -Wextra -Wno-unused-parameter
# Upstream MZM was written for agbcc (C89/GNU89); relax warnings for clean compilation.
# Force-include our NDS HAL headers first so their include guards always supersede upstream/mzm/include/*.h.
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
ALL_MZM_SRCS := $(shell find $(UPSTREAM)/src -name '*.c' | sort)
EXCLUDED_MZM := \
	$(UPSTREAM)/src/dma.c \
	$(UPSTREAM)/src/sram/sram.c \
	$(UPSTREAM)/src/cable_link.c \
	$(UPSTREAM)/src/link.c \
	$(UPSTREAM)/src/multiboot.c \
	$(UPSTREAM)/src/transfer.c \
	$(UPSTREAM)/src/data/nes_metroid.c \
	$(UPSTREAM)/src/data/cable_link_data.c \
	$(UPSTREAM)/src/data/io_transfer_data.c

MZM_SRCS := $(filter-out $(EXCLUDED_MZM),$(ALL_MZM_SRCS))

MZM_ASM_SRCS := \
	$(UPSTREAM)/asm/audio_internal.s \
	$(UPSTREAM)/sound/direct_sound_data.s \
	$(UPSTREAM)/sound/programmable_wave_data.s \
	$(UPSTREAM)/sound/sound_entries.s \
	$(UPSTREAM)/sound/track_data.s \
	$(UPSTREAM)/sound/tracks/track_0.s \
	$(UPSTREAM)/sound/voice_groups.s

PORT_OBJS    := $(patsubst port/src/%.c,$(BUILD)/port/%.o,$(PORT_SRCS))
MZM_OBJS     := $(patsubst $(UPSTREAM)/src/%.c,$(BUILD)/mzm/%.o,$(MZM_SRCS))
MZM_ASM_OBJS := $(patsubst $(UPSTREAM)/%.s,$(BUILD)/mzm/%.o,$(MZM_ASM_SRCS))
ALL_OBJS     := $(PORT_OBJS) $(MZM_OBJS) $(MZM_ASM_OBJS)

.PHONY: all clean stats

all: $(TARGET).nds

$(BUILD)/port/%.o: port/src/%.c
	@mkdir -p $(dir $@)
	@echo "[CC PORT] $<"
	@$(CC) $(CFLAGS_PORT) -c $< -o $@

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

$(BUILD)/mzm/data/text_data.o: $(UPSTREAM)/src/data/text_data.c $(UPSTREAM)/charmap.txt
	@mkdir -p $(dir $@)
	@echo "[PREPROC+CC] $<"
	@python3 $(UPSTREAM)/tools/preproc.py $< $(UPSTREAM)/charmap.txt > $(BUILD)/mzm/data/text_data.preproc.c
	@$(CC) $(MZM_ARCH) $(CFLAGS_MZM) -c $(BUILD)/mzm/data/text_data.preproc.c -o $@

$(BUILD)/mzm/%.o: $(UPSTREAM)/src/%.c
	@mkdir -p $(dir $@)
	@$(CC) $(MZM_ARCH) $(CFLAGS_MZM) -c $< -o $@

$(BUILD)/mzm/%.o: $(UPSTREAM)/%.s
	@mkdir -p $(dir $@)
	@echo "[AS] $<"
	@$(AS) -mcpu=arm946e-s -mthumb-interwork -I $(UPSTREAM) --defsym REGION_EU=1 --defsym NDS=1 $< -o $@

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

$(TARGET).nds: $(BUILD)/$(TARGET)_arm9.elf $(NITRO_DIR)/mzm_vrom.bin
	@echo "[NDSTOOL] $@"
	@$(NDSTOOL) -c $@ \
		-9 $(BUILD)/$(TARGET)_arm9.elf \
		-g AMHP 01 "METROID ZM" \
		-b $(LIBNDS)/icon.bmp "Metroid: Zero Mission;NDS Port;devkitARM + libnds" \
		-d $(NITRO_DIR)
	@python3 -c 'b=bytearray(open("$@","rb").read()); b[0x12]=0x00; open("$@","wb").write(b)'
	@$(NDSTOOL) -f $@
	@ls -lh $@

clean:
	rm -rf $(BUILD) $(NITRO_DIR) $(TARGET).nds
