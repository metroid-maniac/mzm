/* Custom ARM9 linker script for Metroid: Zero Mission NDS port.
 * Based on devkitARM ds_arm9.ld with an added .vrom section at 0x08000000
 * for NitroFS-streamed bulk read-only assets.
 */
OUTPUT_FORMAT("elf32-littlearm", "elf32-bigarm", "elf32-littlearm")
OUTPUT_ARCH(arm)
ENTRY(_start)

MEMORY {
	vrom    : ORIGIN = 0x08000000, LENGTH = 8M
}

__ewram_end  = ORIGIN(ewram) + LENGTH(ewram);
__eheap_end  = ORIGIN(ewram) + LENGTH(ewram);

__dtcm_top   = ORIGIN(dtcm) + LENGTH(dtcm);
__irq_flags  = __dtcm_top - 0x08;
__irq_vector = __dtcm_top - 0x04;

__sp_svc     = __dtcm_top - 0x100;
__sp_irq     = __sp_svc - 0x100;
__sp_usr     = __sp_irq - 0x100;

PHDRS {
	main    PT_LOAD FLAGS(7);
	dtcm    PT_LOAD FLAGS(7);
	itcm    PT_LOAD FLAGS(7);
	vectors PT_LOAD FLAGS(7);
	twl     PT_LOAD FLAGS(0x100007);
	vrom    PT_LOAD FLAGS(4);
}

SECTIONS
{
	/* Virtual ROM section (dumped to nitrofiles/mzm_vrom.bin, excluded from .arm9) */
	.vrom :
	{
		__vrom_start = ABSOLUTE(.);
		*direct_sound_data.o(.rodata)
		*samus_graphics.o(.rodata.sSamusGfx_*)
		*tilesets_set*.o(.rodata.sTileset_*_Gfx .rodata.sTileset_*_Bg_Gfx .rodata.sTileset_*_Tilemap)
		*cutscenes/*.o(.rodata.*Gfx .rodata.*Gfx_* .rodata.*TileTable .rodata.*TileTable_*)
		*fusion_gallery_data.o(.rodata.*Gfx .rodata.*Gfx_* .rodata.*TileTable .rodata.*TileTable_*)
		*ending_and_gallery_data.o(.rodata.*Gfx .rodata.*Gfx_* .rodata.*TileTable .rodata.*TileTable_*)
		*tourian_escape_data.o(.rodata.*Gfx .rodata.*Gfx_* .rodata.*TileTable .rodata.*TileTable_*)
		*intro_data.o(.rodata.*Gfx .rodata.*Gfx_* .rodata.*TileTable .rodata.*TileTable_*)
		*chozodia_escape_data.o(.rodata.*Gfx .rodata.*Gfx_* .rodata.*TileTable .rodata.*TileTable_*)
		*sprites/*.o(.rodata.*Gfx .rodata.*Gfx_*)
		*rooms/*/*.o(.rodata.*_Bg3 .rodata.*_Bg2)
		*nds_nes_metroid_vrom.o(.vrom .vrom.*)
		*(.vrom .vrom.*)
		. = ALIGN(4);
	} >vrom :vrom = 0xff
	__vrom_end = ADDR(.vrom) + SIZEOF(.vrom);

	.secure : { *(.secure) } >ewram :main = 0

	.crt0 :
	{
		__text_start = . ;
		KEEP (*(.crt0))
		. = ALIGN(4);
	} >ewram :main = 0x00

	.plt : { *(.plt) } >ewram :main = 0xff

	.init :
	{
		KEEP (*(SORT_NONE(.init)))
	} >ewram :main

	.text :
	{
		KEEP(*(.text.nds_test_text_pad))
		*(EXCLUDE_FILE(*.itcm* *.vectors* *.twl* *nds_dma.o *nds_syscalls.o *nds_audio.o *nds_audio_bridge.o *in_game.o *sprite.o *scroll.o *clipdata.o *complex_oam.o *callbacks.o *oam_id.o *fixed_point.o) .text)
		*(EXCLUDE_FILE(*.itcm* *.vectors* *.twl* *nds_dma.o *nds_syscalls.o *nds_audio.o *nds_audio_bridge.o *in_game.o *sprite.o *scroll.o *clipdata.o *complex_oam.o *callbacks.o *oam_id.o *fixed_point.o) .stub)
		*(EXCLUDE_FILE(*.itcm* *.vectors* *.twl* *nds_dma.o *nds_syscalls.o *nds_audio.o *nds_audio_bridge.o *in_game.o *sprite.o *scroll.o *clipdata.o *complex_oam.o *callbacks.o *oam_id.o *fixed_point.o) .text.*)
		*(EXCLUDE_FILE(*.twl*) .gnu.warning)
		*(EXCLUDE_FILE(*.twl*) .gnu.linkonce.t*)
		*(.glue_7)
		*(.glue_7t)
		. = ALIGN(4);
	} >ewram :main = 0xff

	.fini :
	{
		KEEP (*(.fini))
	} >ewram :main = 0xff

	__text_end = . ;

	.rodata :
	{
		*(EXCLUDE_FILE(*.twl*) .rodata)
		*all.rodata*(*)
		*(EXCLUDE_FILE(*.twl*) .roda)
		*(EXCLUDE_FILE(*.twl*) .rodata.*)
		*(EXCLUDE_FILE(*.twl*) .gnu.linkonce.r*)
		SORT(CONSTRUCTORS)
		. = ALIGN(4);
	} >ewram :main = 0xff

	.ARM.extab : { *(.ARM.extab* .gnu.linkonce.armextab.*) } >ewram :main
	__exidx_start = .;
	ARM.exidx  : { *(.ARM.exidx* .gnu.linkonce.armexidx.*) } >ewram :main
	__exidx_end = .;

	. = ALIGN(4);

	PROVIDE (__preinit_array_start = .);
	.preinit_array : { KEEP (*(.preinit_array)) } >ewram :main = 0xff
	PROVIDE (__preinit_array_end = .);
	PROVIDE (__init_array_start = .);
	.init_array :
	{
		KEEP (*(SORT(.init_array.*)))
		KEEP (*(.init_array))
	} >ewram :main = 0xff
	PROVIDE (__init_array_end = .);
	PROVIDE (__fini_array_start = .);
	.fini_array :
	{
		KEEP (*(.fini_array))
		KEEP (*(SORT(.fini_array.*)))
	} >ewram :main = 0xff
	PROVIDE (__fini_array_end = .);

	.ctors :
	{
		KEEP (*crtbegin.o(.ctors))
		KEEP (*(EXCLUDE_FILE (*crtend.o) .ctors))
		KEEP (*(SORT(.ctors.*)))
		KEEP (*(.ctors))
		. = ALIGN(4);
	} >ewram :main = 0xff

	.dtors :
	{
		KEEP (*crtbegin.o(.dtors))
		KEEP (*(EXCLUDE_FILE (*crtend.o) .dtors))
		KEEP (*(SORT(.dtors.*)))
		KEEP (*(.dtors))
		. = ALIGN(4);
	} >ewram :main = 0xff

	.eh_frame :
	{
		KEEP (*(.eh_frame))
		. = ALIGN(4);
	} >ewram :main = 0xff

	.gcc_except_table :
	{
		*(.gcc_except_table)
		. = ALIGN(4);
	} >ewram :main = 0xff
	.jcr : { KEEP (*(.jcr)) } >ewram :main = 0
	.got : { *(.got.plt) *(.got) *(.rel.got) } >ewram :main = 0

	.ewram ALIGN(4) :
	{
		__ewram_start = ABSOLUTE(.);
		*(.ewram)
		*ewram.*(.text)
		. = ALIGN(4);
	} >ewram :main = 0xff

	.data ALIGN(4) :
	{
		__data_start = ABSOLUTE(.);
		KEEP(*(.data.nds_test_data_pad))
		*(EXCLUDE_FILE(*.twl*) .data)
		*(EXCLUDE_FILE(*.twl*) .data.*)
		*(EXCLUDE_FILE(*.twl*) .gnu.linkonce.d*)
		CONSTRUCTORS
		. = ALIGN(4);
		__data_end = ABSOLUTE(.);
	} >ewram :main = 0xff

	__bss_vma = . ;

	.dtcm :
	{
		__dtcm_lma = LOADADDR(.dtcm);
		__dtcm_start = ABSOLUTE(.);
		*(.dtcm)
		*(.dtcm.*)
		. = ALIGN(4);
		__dtcm_end = ABSOLUTE(.);
	} >dtcm AT>ewram :dtcm = 0xff

	.itcm :
	{
		__itcm_lma = LOADADDR(.itcm);
		__itcm_start = ABSOLUTE(.);
		*(.itcm)
		*(.itcm.*)
		*.itcm*(.text .stub .text.*)
		*nds_dma.o(.text .stub .text.*)
		*nds_syscalls.o(.text .stub .text.*)
		*nds_audio.o(.text .stub .text.*)
		*nds_audio_bridge.o(.text .stub .text.*)
		*in_game.o(.text .stub .text.*)
		*sprite.o(.text .stub .text.*)
		*scroll.o(.text .stub .text.*)
		*clipdata.o(.text .stub .text.*)
		*complex_oam.o(.text .stub .text.*)
		*callbacks.o(.text .stub .text.*)
		*oam_id.o(.text .stub .text.*)
		*fixed_point.o(.text .stub .text.*)
		. = ALIGN(4);
		__itcm_end = ABSOLUTE(.);
	} >itcm AT>ewram :itcm = 0xff

	.vectors :
	{
		__vectors_lma = LOADADDR(.vectors);
		__vectors_start = ABSOLUTE(.);
		KEEP(*(.vectors .vectors.*))
		. = ALIGN(4);
		__vectors_end = ABSOLUTE(.);
	} >vectors AT>ewram :vectors = 0xff

	.sbss __dtcm_end (NOLOAD):
	{
		__sbss_start = ABSOLUTE(.);
		__sbss_start__ = ABSOLUTE(.);
		*(.sbss)
		*(.sbss.*)
		. = ALIGN(4);
		__mzm_dtcm_start = ABSOLUTE(.);
		KEEP(*(.mzm_dtcm))
		KEEP(*(.mzm_dtcm.*))
		. = ALIGN(4);
		__mzm_dtcm_end = ABSOLUTE(.);
		__sbss_end = ABSOLUTE(.);
	} >dtcm :NONE

	.mzm_iwram __bss_vma (NOLOAD):
	{
		gNdsIwram = ABSOLUTE(.);
		KEEP(*(iwram_data))
		. = 0x8000;
	} >ewram :NONE

	.bss ALIGN(4) (NOLOAD):
	{
		__bss_start = ABSOLUTE(.);
		__bss_start__ = ABSOLUTE(.);
		*(EXCLUDE_FILE(*.twl*) .dynbss)
		*(EXCLUDE_FILE(*.twl*) .gnu.linkonce.b*)
		*(EXCLUDE_FILE(*.twl*) .bss*)
		*(EXCLUDE_FILE(*.twl*) COMMON)
		. = ALIGN(4);
		__bss_end__ = ABSOLUTE(.);
		__end__ = ABSOLUTE(.);
	} >ewram :NONE

	/* Exact GBA EWRAM & IWRAM symbol aliases from linker.ld */
	gClipdataCollisionTypes          = gNdsEwram + 0x00002000;
	gClipdataCollisionTypes_Tilemap  = gNdsEwram + 0x00002400;
	gClipdataBehaviorTypes           = gNdsEwram + 0x00003000;
	gClipdataBehaviorTypes_Tilemap   = gNdsEwram + 0x00003800;
	gTilemap                         = gNdsEwram + 0x00004000;
	gCommonTilemap                   = gNdsEwram + 0x00006000;
	gDecompBg3Map                    = gNdsEwram + 0x00007000;
	gHazeValues                      = gNdsEwram + 0x00026300;
	gPreviousHazeValues              = gNdsEwram + 0x00026d00;
	gCurrentCharacterGfx             = gNdsEwram + 0x00027700;
	gMakeSolidBlocks                 = gNdsEwram + 0x00027780;
	gDecompClipdataMap               = gNdsEwram + 0x00027800;
	gDecompBg0Map                    = gNdsEwram + 0x0002a800;
	gDecompBg1Map                    = gNdsEwram + 0x0002d800;
	gDecompBg2Map                    = gNdsEwram + 0x00030800;
	gMinimapTilesWithObtainedItems   = gNdsEwram + 0x00033800;
	gDecompressedMinimapVisitedTiles = gNdsEwram + 0x00034000;
	gDecompressedMinimapData         = gNdsEwram + 0x00034800;
	gUnk_02035400                    = gNdsEwram + 0x00035400;
	gNeverReformBlocks               = gNdsEwram + 0x00035c00;
	gItemsCollected                  = gNdsEwram + 0x00036c00;
	gVisitedMinimapTiles             = gNdsEwram + 0x00037400;
	gEventsTriggered                 = gNdsEwram + 0x00037e00;
	gMinimapTilesGfx                 = gNdsEwram + 0x00037e20;
	gSram                            = gNdsEwram + 0x00038000;
	gSramDemoInputData               = gNdsEwram + 0x0003f080;
	gSramDemoInputDuration           = gNdsEwram + 0x0003f280;

	gInterruptCheckFlag              = gNdsIwram + 0x00007ff8;
	gIntrCodePointer                 = gNdsIwram + 0x00007ffc;
	gIntrVector                      = gNdsIwram + 0x00007ffc;

	/* MZM audio engine constants from linker.ld */
	gNumMusicPlayers                 = 9;
	gUnk_Audio0x64                   = 0x64;
	gUnk_Audio0x194F700              = 0x194F700;
	gUnk_Audio0x50                   = 0x50;

	.twl __end__ : AT(MAX(0x2400000,MAX(__end__,LOADADDR(.vectors)+SIZEOF(.vectors))))
	{
		__arm9i_lma__ = LOADADDR(.twl);
		__arm9i_start__ = ABSOLUTE(.);
		*(.twl)
		*.twl*(.text .stub .text.* .gnu.linkonce.t.*)
		*.twl*(.rodata)
		*.twl*(.roda)
		*.twl*(.rodata.*)
		*.twl*(.data)
		*.twl*(.data.*)
		*.twl*(.gnu.linkonce.d*)
		__arm9i_end__ = ABSOLUTE(.);
	} :twl

	.twl_bss __arm9i_end__ (NOLOAD):
	{
		__twl_bss_start__ = ABSOLUTE(.);
		*(.twl_bss)
		*.twl*(.dynbss)
		*.twl*(.gnu.linkonce.b*)
		*.twl*(.bss*)
		*.twl*(COMMON)
		. = ALIGN(4);
		__twl_bss_end__ = ABSOLUTE(.);
		__twl_end__ = ABSOLUTE(.);
	} :NONE

	.stab 0 : { *(.stab) }
	.stabstr 0 : { *(.stabstr) }
	.debug_aranges  0 : { *(.debug_aranges) }
	.debug_pubnames 0 : { *(.debug_pubnames) }
	.debug_info     0 : { *(.debug_info) }
	.debug_abbrev   0 : { *(.debug_abbrev) }
	.debug_line     0 : { *(.debug_line) }
	.debug_frame    0 : { *(.debug_frame) }
	.debug_str      0 : { *(.debug_str) }
	.debug_loc      0 : { *(.debug_loc) }
	.debug_macinfo  0 : { *(.debug_macinfo) }
	/DISCARD/ : { *(.note.GNU-stack) }
}
