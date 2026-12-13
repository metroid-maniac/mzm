/*
 * Linker script for Nintendo's GBA NES Metroid Emulator ported to NDS.
 *
 * Output is linked as a flat overlay image with 5 loadable segments
 * unpacked by port/src/nds_nes_emu.c into VRAM Bank A, Shared WRAM, and Main RAM:
 *   .vram_text_1 : 0x06006000 (part1.o)
 *   .iwram_text  : 0x03000000 (part2/*.o + part2_handwritten.o)
 *   .vram_text_2 : 0x0600B000 (part3.o)
 *   .vram_text_3 : 0x0600C000 (part4.o)
 *   .vram_text_4 : 0x0600E000 (part5.o)
 *   .ewram_text  : 0x022A2000 (part6.o + sram.o)
 */
OUTPUT_FORMAT("elf32-littlearm", "elf32-bigarm", "elf32-littlearm")
OUTPUT_ARCH(arm)

MEMORY {
    ewram (rwx) : ORIGIN = 0x022A2000, LENGTH = 24K
    iwram (rwx) : ORIGIN = 0x03000000, LENGTH = 32K
    vram  (rwx) : ORIGIN = 0x06000000, LENGTH = 128K
    rom   (rx)  : ORIGIN = 0x08000000, LENGTH = 128K
}

SECTIONS {
    . = ORIGIN(rom);
    __rom_cursor = .;

    .vram_text_1 0x06006000 : AT(__rom_cursor) {
        __vram1_start = .;
        *part1.o(.text .text.* .rodata .rodata.*);
        . = ALIGN(4);
        __vram1_end = .;
    } > vram
    __vram1_lma = LOADADDR(.vram_text_1);
    __rom_cursor += SIZEOF(.vram_text_1);

    .iwram_text 0x03000000 : AT(__rom_cursor) {
        __iwram_start = .;
        *part2.o(.text .text.* .rodata .rodata.* .data .data.*);
        *part2_2.o(.text .text.* .rodata .rodata.* .data .data.*);
        *part2_3.o(.text .text.* .rodata .rodata.* .data .data.*);
        *part2_4.o(.text .text.* .rodata .rodata.* .data .data.*);
        *part2_5.o(.text .text.* .rodata .rodata.* .data .data.*);
        *libgcc.a:*(.text .text.*);
        *part2_handwritten.o(.data .data.*);
        *part2_handwritten.o(.text .text.*);
        *(.glue_7);
        *(.glue_7t);
        . = ALIGN(4);
        __iwram_end = .;
    } > iwram
    __iwram_lma = LOADADDR(.iwram_text);
    __rom_cursor += SIZEOF(.iwram_text);

    .iwram_data 0x03000000 (NOLOAD) : {
        . = 0x00005A50; gEmuAudio_OutputBuffer0Ptr = .;
        . = 0x00005A54; gEmuAudio_OutputBuffer1Ptr = .;
        . = 0x00005A58; gEmuAudio_OutputBuffer2Ptr = .;
        . = 0x00005A5C; gEmuAudio_EnableOutput = .;
        . = 0x00005A5D; gEmuAudio_NumExtraOutputBuffers = .;
        . = 0x00005A5E; gEmuAudio_CurrentOutputBuffer = .;
        . = 0x00005A60; gEmuAudio_Timer0Reload = .;
        . = 0x00005A64; gEmuAudio_ProcessApuAndMixBuffersFunc = .;
        . = 0x00005A68; gEmuAudio_ActiveChannels = .;
        . = 0x00005A7A; gEmuAudio_SndChn = .;
        . = 0x00005A7C; gEmuAudio_FrameCtr = .;
        . = 0x00005A80; gEmuAudio_Pulse1_BufferPtr = .;
        . = 0x00005A84; gEmuAudio_Pulse2_BufferPtr = .;
        . = 0x00005A88; gEmuAudio_Triangle_BufferPtr = .;
        . = 0x00005A8C; gEmuAudio_Noise_BufferPtr = .;
        . = 0x00005A90; gUnk_03005A90 = .;
        . = 0x00005A94; gUnk_03005A94 = .;
        . = 0x00005A96; gUnk_03005A96 = .;
        . = 0x00005A98; gEmuAudio_Pulse1_Vol = .;
        . = 0x00005A9A; gEmuAudio_Pulse1_Sweep = .;
        . = 0x00005A9C; gEmuAudio_Pulse1_Lo = .;
        . = 0x00005A9E; gEmuAudio_Pulse1_Hi = .;
        . = 0x00005AA0; gEmuAudio_Pulse1_Timer = .;
        . = 0x00005AA2; gUnk_03005AA2 = .;
        . = 0x00005AA4; gUnk_03005AA4 = .;
        . = 0x00005AA6; gUnk_03005AA6 = .;
        . = 0x00005AA8; gEmuAudio_Pulse1_LengthCounter = .;
        . = 0x00005AAA; gUnk_03005AAA = .;
        . = 0x00005AAC; gUnk_03005AAC = .;
        . = 0x00005AAD; gUnk_03005AAD = .;
        . = 0x00005AB0; gUnk_03005AB0 = .;
        . = 0x00005AB4; gUnk_03005AB4 = .;
        . = 0x00005AB6; gUnk_03005AB6 = .;
        . = 0x00005AB8; gEmuAudio_Pulse2_Vol = .;
        . = 0x00005ABA; gEmuAudio_Pulse2_Sweep = .;
        . = 0x00005ABC; gEmuAudio_Pulse2_Lo = .;
        . = 0x00005ABE; gEmuAudio_Pulse2_Hi = .;
        . = 0x00005AC0; gEmuAudio_Pulse2_Timer = .;
        . = 0x00005AC2; gUnk_03005AC2 = .;
        . = 0x00005AC4; gUnk_03005AC4 = .;
        . = 0x00005AC6; gUnk_03005AC6 = .;
        . = 0x00005AC8; gEmuAudio_Pulse2_LengthCounter = .;
        . = 0x00005ACA; gUnk_03005ACA = .;
        . = 0x00005ACC; gUnk_03005ACC = .;
        . = 0x00005ACD; gUnk_03005ACD = .;
        . = 0x00005AD0; gUnk_03005AD0 = .;
        . = 0x00005AD4; gEmuAudio_Triangle_LengthCounter = .;
        . = 0x00005AD6; gUnk_03005AD6 = .;
        . = 0x00005AD8; gUnk_03005AD8 = .;
        . = 0x00005ADA; gUnk_03005ADA = .;
        . = 0x00005ADC; gUnk_03005ADC = .;
        . = 0x00005ADE; gEmuAudio_Triangle_Linear = .;
        . = 0x00005AE0; gEmuAudio_Triangle_Lo = .;
        . = 0x00005AE2; gEmuAudio_Triangle_Hi = .;
        . = 0x00005AE4; gUnk_03005AE4 = .;
        . = 0x00005AE8; gUnk_03005AE8 = .;
        . = 0x00005AEC; gUnk_03005AEC = .;
        . = 0x00005AF0; gUnk_03005AF0 = .;
        . = 0x00005AF4; gUnk_03005AF4 = .;
        . = 0x00005AF6; gUnk_03005AF6 = .;
        . = 0x00005AF8; gUnk_03005AF8 = .;
        . = 0x00005AFA; gEmuAudio_Noise_LengthCounter = .;
        . = 0x00005AFC; gUnk_03005AFC = .;
        . = 0x00005AFE; gUnk_03005AFE = .;
        . = 0x00005B00; gEmuAudio_Noise_Vol = .;
        . = 0x00005B02; gUnk_03005B02 = .;
        . = 0x00005B04; gEmuAudio_Noise_Lo = .;
        . = 0x00005B06; gEmuAudio_Noise_Hi = .;
        . = 0x00005B08; gUnk_03005B08 = .;
        . = 0x00005B10; gUnk_03005B10 = .;
        . = 0x00005B50; gEmuAudio_Pulse1_Buffer = .;
        . = 0x00005BF0; gEmuAudio_Pulse2_Buffer = .;
        . = 0x00005C90; gEmuAudio_Triangle_Buffer = .;
        . = 0x00005D30; gEmuAudio_Noise_Buffer = .;
        . = 0x00005DD0; gEmuAudio_OutputBuffer0 = .;
        . = 0x00005E70; gEmuAudio_OutputBuffer1 = .;
        . = 0x00005F10; gEmuAudio_OutputBuffer2 = .;
        . = 0x00005FB0; gEmuAudio_Triangle_Enable = .;
        . = 0x00005FB4; gUnk_03005FB4 = .;
        . = 0x00005FB8; gUnk_03005FB8 = .;
        . = 0x00005FBC; gEmuAudio_Timer1Reload = .;
        . = 0x00005FC0; gEmuAudio_Noise_Enable = .;
        . = 0x00005FC4; gEmuAudio_Pulse2_Frequency = .;
        . = 0x00005FC8; gUnk_03005FC8 = .;
        . = 0x00005FCC; gEmuAudio_Pulse1_Enable = .;
        . = 0x00005FD0; gEmuAudio_Pulse1_Frequency = .;
        . = 0x00005FD4; gUnk_03005FD4 = .;
        . = 0x00005FD8; gEmuAudio_Pulse2_Enable = .;
        . = 0x00005FDC; gUnk_03005FDC = .;
    } > iwram

    .vram_text_2 0x0600B000 : AT(__rom_cursor) {
        __vram2_start = .;
        *part3.o(.text .text.*);
        . = ALIGN(4);
        __vram2_end = .;
    } > vram
    __vram2_lma = LOADADDR(.vram_text_2);
    __rom_cursor += SIZEOF(.vram_text_2);

    .vram_text_3 0x0600C000 : AT(__rom_cursor) {
        __vram3_start = .;
        *part4.o(.text .text.*);
        . = ALIGN(4);
        __vram3_end = .;
    } > vram
    __vram3_lma = LOADADDR(.vram_text_3);
    __rom_cursor += SIZEOF(.vram_text_3);

    .vram_text_4 0x0600E000 : AT(__rom_cursor) {
        __vram4_start = .;
        *part5.o(.rodata .rodata.*);
        *part5.o(.text .text.*);
        . = ALIGN(4);
        __vram4_end = .;
    } > vram
    __vram4_lma = LOADADDR(.vram_text_4);
    __rom_cursor += SIZEOF(.vram_text_4);

    .ewram_text 0x022A2000 : AT(__rom_cursor) {
        __ewram_start = .;
        *part6.o(.text .text.* .rodata .rodata.* .data .data.*);
        *sram.o(.text .text.* .rodata .rodata.* .data .data.*);
        . = ALIGN(4);
        __ewram_end = .;
    } > ewram
    __ewram_lma = LOADADDR(.ewram_text);
    __rom_cursor += SIZEOF(.ewram_text);

    /DISCARD/ : {
        *(.note.GNU-stack);
        *(.comment);
        *(.ARM.attributes);
        *(.ARM.exidx*);
        *(.ARM.extab*);
    }
}
