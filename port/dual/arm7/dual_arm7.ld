OUTPUT_FORMAT("elf32-littlearm", "elf32-bigarm", "elf32-littlearm")
OUTPUT_ARCH(arm)
ENTRY(_arm7_start)

MEMORY {
    iwram7 (rwx) : ORIGIN = 0x03800000, LENGTH = 60K
}

SECTIONS {
    .text 0x03800000 : {
        KEEP(*(.crt0))
        *(.text .text.*)
        *(.rodata .rodata.*)
        . = ALIGN(4);
    } >iwram7

    .data : ALIGN(4) {
        *(.data .data.*)
        . = ALIGN(4);
    } >iwram7

    .bss (NOLOAD) : ALIGN(4) {
        __bss_start = .;
        *(.bss .bss.* COMMON)
        . = ALIGN(4);
        __bss_end = .;
    } >iwram7

    /DISCARD/ : {
        *(.note.GNU-stack)
        *(.comment)
        *(.ARM.attributes)
    }
}
