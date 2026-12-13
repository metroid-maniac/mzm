/*
 * Dual-mode GBA + PassMe NDS Linker Script for Metroid: Zero Mission
 *
 * Memory Map:
 *   0x00000000 - 0x00007FFF : NDS ITCM (32 KB, 1-cycle; NDS-only hot code)
 *   0x02000000 - 0x0203FFFF : Shared GBA EWRAM / NDS Main RAM first 256 KB
 *   0x02040000 - 0x023FEFFF : NDS-only Main RAM (audio buffers, sub-map, NDS BSS/data)
 *   0x03000000 - 0x03003FFF : Cold & GBA-only IWRAM (GBA IWRAM / NDS Shared WRAM)
 *   0x03004000 - 0x03007FFF : Hot IWRAM globals + stacks + IRQ vector (GBA IWRAM / NDS 1-cycle DTCM)
 *   0x08000000 - 0x087FFFFF : 8 MB GBA ROM / NDS Slot-2 XIP ROM (I+D cached on NDS)
 */
OUTPUT_FORMAT("elf32-littlearm", "elf32-bigarm", "elf32-littlearm")
OUTPUT_ARCH(arm)
ENTRY(_dual_rom_entry)

MEMORY {
    itcm     (rwx) : ORIGIN = 0x01000000, LENGTH = 32K
    ewram    (rwx) : ORIGIN = 0x02000000, LENGTH = 256K
    nds_ram  (rwx) : ORIGIN = 0x02040000, LENGTH = 3836K
    iwram_lo (rwx) : ORIGIN = 0x03000000, LENGTH = 16K
    iwram_hi (rwx) : ORIGIN = 0x03004000, LENGTH = 16K
    rom      (rx)  : ORIGIN = 0x08000000, LENGTH = 8M
}

/* MZM audio engine constants from upstream/mzm/linker.ld */
gNumMusicPlayers    = 9;
gUnk_Audio0x64      = 0x64;
gUnk_Audio0x194F700 = 0x194F700;
gUnk_Audio0x50      = 0x50;

SECTIONS {
    /* Fixed GBA ROM header (0x08000000..0x080000BF) + PassMe entry (0x080000C0) + GBA/NDS crt0 */
    .romheader 0x08000000 : {
        KEEP(*(.romheader))
        KEEP(*(.passme_entry))
        KEEP(*(.dual_crt0))
        . = ALIGN(4);
    } >rom

    /* Shared ARMv4T Thumb/ARM code + cold NDS code (XIP from Slot-2 on NDS) */
    .text : ALIGN(4) {
        *(EXCLUDE_FILE(*nds_hal.o *nds_dma.o *nds_syscalls.o *nds_audio.o *nds_audio_bridge.o *nds_audio_psg.o *nds_sub_map.o *dual_nds_hal.o) .text)
        *(EXCLUDE_FILE(*nds_hal.o *nds_dma.o *nds_syscalls.o *nds_audio.o *nds_audio_bridge.o *nds_audio_psg.o *nds_sub_map.o *dual_nds_hal.o) .text.*)
        *(.gnu.linkonce.t.*)
        *(.glue_7)
        *(.glue_7t)
        . = ALIGN(4);
    } >rom

    /* Shared read-only data + NDS-only read-only assets + upstream MZM .data ROM tables */
    .rodata : ALIGN(4) {
        *(.rodata)
        *(.rodata.*)
        *io_transfer_data.o(.rodata*)
        sTransferRom_After = .;
        *(.vrom)
        *(.vrom.*)
        *(.gnu.linkonce.r.*)
        build_dual/mzm/*(.data .data.*)
        build_dual/mzm/*/*(.data .data.*)
        build_dual/mzm/*/*/*(.data .data.*)
        . = ALIGN(4);
    } >rom

    .ARM.extab : { *(.ARM.extab* .gnu.linkonce.armextab.*) } >rom
    .ARM.exidx : { *(.ARM.exidx* .gnu.linkonce.armexidx.*) } >rom

    /* Embedded custom ARM7 binary (copied to 0x03800000 by PassMe loader) */
    .dual_arm7 : ALIGN(4) {
        __dual_arm7_lma = .;
        KEEP(*(.dual_arm7))
        . = ALIGN(4);
        __dual_arm7_end = .;
    } >rom

    /* NDS ITCM (32 KB at 0x00000000): NDS-only hot code (ARM/Thumb) */
    .itcm : ALIGN(4) {
        __itcm_lma = LOADADDR(.itcm);
        __itcm_start = .;
        *(.itcm)
        *(.itcm.*)
        *nds_hal.o(.text .text.*)
        *dual_nds_hal.o(.text .text.*)
        *nds_dma.o(.text .text.*)
        *nds_syscalls.o(.text .text.*)
        *nds_audio.o(.text .text.*)
        *nds_audio_bridge.o(.text .text.*)
        *nds_audio_psg.o(.text .text.*)
        *nds_sub_map.o(.text .text.*)
        . = ALIGN(4);
        __itcm_end = .;
    } >itcm AT>rom

    /* GBA/Shared initialized .data placed in iwram_hi (0x03004000, DTCM on NDS) */
    .iwram_hi_data : ALIGN(4) {
        __iwram_hi_data_lma = LOADADDR(.iwram_hi_data);
        __iwram_hi_data_start = .;
        *(.dtcm)
        *(.dtcm.*)
        *(.dual_iwram_hi)
        build_dual/port/*(.data .data.*)
        build_dual/dual/*(.data .data.*)
        . = ALIGN(4);
        __iwram_hi_data_end = .;
    } >iwram_hi AT>rom

    /* Hot per-frame MZM globals + NDS HAL .sbss in upper 16 KB IWRAM (1-cycle DTCM on NDS) */
    .iwram_hi_bss (NOLOAD) : ALIGN(4) {
        __iwram_hi_bss_start = .;
        __mzm_dtcm_start = .;
        KEEP(*(.mzm_dtcm))
        KEEP(*(.mzm_dtcm.*))
        . = ALIGN(4);
        __mzm_dtcm_end = .;
        *(.sbss)
        *(.sbss.*)
        . = ALIGN(4);
        __iwram_hi_bss_end = .;
    } >iwram_hi

    /* Cold & GBA-only IWRAM globals in lower 16 KB (GBA IWRAM / NDS Shared WRAM) */
    .iwram_lo (NOLOAD) : ALIGN(4) {
        __iwram_lo_start = .;
        KEEP(*(iwram_data))
        build_dual/mzm/*(.bss .bss.* COMMON)
        build_dual/mzm/*/*(.bss .bss.* COMMON)
        build_dual/mzm/*/*/*(.bss .bss.* COMMON)
        build_dual/dual/*(.bss .bss.* COMMON)
        . = ALIGN(4);
        __iwram_lo_end = .;
    } >iwram_lo

    /* NDS-only Main RAM (.nds_bss + standard .bss above 0x02040000; never touched on GBA) */
    .nds_ram_bss (NOLOAD) : ALIGN(4) {
        __nds_bss_start = .;
        *(.nds_bss)
        *(.nds_bss.*)
        *(.bss)
        *(.bss.*)
        *(COMMON)
        . = ALIGN(4);
        __nds_bss_end = .;
    } >nds_ram

    /* PocketNES / NES Metroid at its exact GBA ROM address 0x087D8000 */
    .nes_metroid 0x087D8000 : {
        KEEP(*(.nes_metroid))
    } >rom

    /* Exact GBA EWRAM symbol aliases (0x02000000..0x0203FFFF) */
    gClipdataCollisionTypes          = 0x02002000;
    gClipdataCollisionTypes_Tilemap  = 0x02002400;
    gClipdataBehaviorTypes           = 0x02003000;
    gClipdataBehaviorTypes_Tilemap   = 0x02003800;
    gTilemap                         = 0x02004000;
    gCommonTilemap                   = 0x02006000;
    gDecompBg3Map                    = 0x02007000;
    gHazeValues                      = 0x02026300;
    gPreviousHazeValues              = 0x02026d00;
    gCurrentCharacterGfx             = 0x02027700;
    gMakeSolidBlocks                 = 0x02027780;
    gDecompClipdataMap               = 0x02027800;
    gDecompBg0Map                    = 0x0202a800;
    gDecompBg1Map                    = 0x0202d800;
    gDecompBg2Map                    = 0x02030800;
    gMinimapTilesWithObtainedItems   = 0x02033800;
    gDecompressedMinimapVisitedTiles = 0x02034000;
    gDecompressedMinimapData         = 0x02034800;
    gUnk_02035400                    = 0x02035400;
    gNeverReformBlocks               = 0x02035c00;
    gItemsCollected                  = 0x02036c00;
    gVisitedMinimapTiles             = 0x02037400;
    gEventsTriggered                 = 0x02037e00;
    gMinimapTilesGfx                 = 0x02037e20;
    gSram                            = 0x02038000;
    gSramDemoInputData               = 0x0203f080;
    gSramDemoInputDuration           = 0x0203f280;

    /* Exact GBA & NDS DTCM IRQ flags/vector (DTCM base = 0x03004000 -> +0x3FF8/+0x3FFC) */
    gInterruptCheckFlag              = 0x03007ff8;
    gIntrCodePointer                 = 0x03007ffc;
    gIntrVector                      = 0x03007ffc;
    __irq_flags                      = 0x03007ff8;
    __irq_vector                     = 0x03007ffc;

    /DISCARD/ : {
        *(.note.GNU-stack)
        *(.comment)
        *(.ARM.attributes)
    }
}
