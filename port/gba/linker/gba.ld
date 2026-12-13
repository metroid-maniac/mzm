/*
 * Pure GBA Linker Script for Metroid: Zero Mission (devkitARM GCC)
 *
 * Memory Map:
 *   0x02000000 - 0x0203FFFF : GBA EWRAM (256 KB)
 *   0x03000000 - 0x03007FFF : GBA IWRAM (32 KB)
 *   0x08000000 - 0x087FFFFF : 8 MB GBA ROM
 */
OUTPUT_FORMAT("elf32-littlearm", "elf32-bigarm", "elf32-littlearm")
OUTPUT_ARCH(arm)
ENTRY(start_code)

MEMORY {
    ewram (rwx) : ORIGIN = 0x02000000, LENGTH = 256K
    iwram (rwx) : ORIGIN = 0x03000000, LENGTH = 32K
    rom   (rx)  : ORIGIN = 0x08000000, LENGTH = 8M
}

/* MZM audio engine constants from upstream/mzm/linker.ld */
gNumMusicPlayers    = 9;
gUnk_Audio0x64      = 0x64;
gUnk_Audio0x194F700 = 0x194F700;
gUnk_Audio0x50      = 0x50;

SECTIONS {
    /* Fixed GBA ROM header (0x08000000..0x080000BF) + crt0 (0x080000C0) */
    .romheader 0x08000000 : {
        KEEP(*romheader.o(.text .text.*))
        KEEP(*crt0.o(.text .text.*))
        . = ALIGN(4);
    } >rom

    /* GBA ARMv4T Thumb/ARM code */
    .text : ALIGN(4) {
        *(.text)
        *(.text.*)
        *(.gnu.linkonce.t.*)
        *(.glue_7)
        *(.glue_7t)
        . = ALIGN(4);
    } >rom

    /* Read-only data + upstream MZM .data ROM tables */
    .rodata : ALIGN(4) {
        KEEP(*sram.o(.rodata .rodata.*))
        *(.rodata)
        *(.rodata.*)
        *io_transfer_data.o(.rodata*)
        sTransferRom_After = .;
        *(.gnu.linkonce.r.*)
        */mzm/*(.data .data.*)
        */mzm/*/*(.data .data.*)
        */mzm/*/*/*(.data .data.*)
        . = ALIGN(4);
    } >rom

    .ARM.extab : { *(.ARM.extab* .gnu.linkonce.armextab.*) } >rom
    .ARM.exidx : { *(.ARM.exidx* .gnu.linkonce.armexidx.*) } >rom

    /* GBA IWRAM globals (32 KB at 0x03000000; stacks at top 0x03007E60/0x03007FA0) */
    .iwram (NOLOAD) : ALIGN(4) {
        __iwram_start = .;
        KEEP(*(iwram_data))
        *(.bss)
        *(.bss.*)
        *(COMMON)
        . = ALIGN(4);
        __iwram_end = .;
    } >iwram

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

    /* Exact GBA IWRAM IRQ flags/vector */
    gInterruptCheckFlag              = 0x03007ff8;
    gIntrCodePointer                 = 0x03007ffc;
    gIntrVector                      = 0x03007ffc;

    /DISCARD/ : {
        *(.note.GNU-stack)
        *(.comment)
        *(.ARM.attributes)
    }
}
