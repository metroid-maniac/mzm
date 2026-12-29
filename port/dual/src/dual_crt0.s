/*
 * Dual-Mode GBA + PassMe NDS ROM Header, GBA crt0, PassMe ARM7 Loader & NDS ARM9 Startup
 *
 * Entry points:
 *   0x08000000 : GBA BIOS entry -> branches to _gba_start
 *   0x080000C0 : PassMe / FlashMe / NoPass ARM7 entry -> branches to _nds_passme_arm7_entry
 */
    .syntax unified
    .include "asm/constants.inc"

/* ===== 0x08000000: GBA ROM Header (192 bytes) ===== */
    .section .romheader, "ax", %progbits
    .arm
    .global _dual_rom_entry
_dual_rom_entry:
    b       _gba_start                          /* 0x00: GBA entry point */
    .incbin "mzm_eu_baserom.gba", 0x04, 0x9C   /* 0x04..0x9F: Nintendo logo */
    .ascii  "ZEROMISSIONP"                      /* 0xA0..0xAB: Game title (12 bytes) */
    .global game_code
game_code:
.ifdef PASSME_GAMECODE_PASS
    .ascii  "PASS"                              /* 0xAC..0xAF: FlashMe auto-boot code */
.else
    .ascii  "BMXP"                              /* 0xAC..0xAF: Original EU game code */
.endif
    .ascii  "01"                                /* 0xB0..0xB1: Maker code */
    .byte   0x96                                /* 0xB2: Fixed value */
    .byte   0x00                                /* 0xB3: Main unit code */
    .byte   0x00                                /* 0xB4: Device type */
    .space  7, 0x00                             /* 0xB5..0xBB: Reserved */
    .global game_version
game_version:
    .byte   0x00                                /* 0xBC: Software version */
    .byte   0x00                                /* 0xBD: Complement check (fixed by gbafix) */
    .hword  0x0000                              /* 0xBE..0xBF: Reserved */

/* ===== 0x080000C0: PassMe ARM7 Entry Point ===== */
    .section .passme_entry, "ax", %progbits
    .arm
    .global _passme_entry
_passme_entry:
    b       _nds_passme_arm7_entry              /* 0xC0: PassMe/FlashMe/NoPass ARM7 entry */

/* ===== Embedded custom ARM7 binary (built separately into build_dual/arm7/dual_arm7.bin) ===== */
    .section .dual_arm7, "a", %progbits
    .align 2
    .incbin "build_dual/arm7/dual_arm7.bin"

/* ===== GBA + NDS Startup Code ===== */
    .section .dual_crt0, "ax", %progbits
    .arm
    .align 2

/* -------------------------------------------------------------------------
 * GBA Startup (_gba_start)
 * ------------------------------------------------------------------------- */
    .global _gba_start
_gba_start:
    /* Set IRQ and SYS stacks */
    mov     r0, #PSR_IRQ_MODE
    msr     cpsr_fc, r0
    ldr     sp, =0x03007FA0
    mov     r0, #PSR_SYS_MODE
    msr     cpsr_fc, r0
    ldr     sp, =0x03007E60

    /* Copy initialized .iwram_hi_data from ROM to 0x03004000 */
    ldr     r0, =__iwram_hi_data_lma
    ldr     r1, =__iwram_hi_data_start
    ldr     r2, =__iwram_hi_data_end
1:
    cmp     r1, r2
    ldrlo   r3, [r0], #4
    strlo   r3, [r1], #4
    blo     1b

    /* Zero .iwram_hi_bss and .iwram_lo */
    mov     r3, #0
    ldr     r1, =__iwram_hi_bss_start
    ldr     r2, =__iwram_hi_bss_end
2:
    cmp     r1, r2
    strlo   r3, [r1], #4
    blo     2b

    ldr     r1, =__iwram_lo_start
    ldr     r2, =__iwram_lo_end
3:
    cmp     r1, r2
    strlo   r3, [r1], #4
    blo     3b

    /* Set GBA runtime state: gIsNds = 0, viewport = 240x160 */
    ldr     r0, =gIsNds
    mov     r1, #0
    strb    r1, [r0]
    ldr     r0, =gDualViewportSizeX
    mov     r1, #240
    strh    r1, [r0]
    ldr     r0, =gDualViewportSizeY
    mov     r1, #160
    strh    r1, [r0]

    /* Install GBA IntrMain at 0x03007FFC */
    ldr     r1, =gIntrVector
    ldr     r0, =IntrMain
    str     r0, [r1]

    /* Call agbmain() */
    ldr     r1, =agbmain
    mov     lr, pc
    bx      r1
    b       _gba_start
    .ltorg

/* -------------------------------------------------------------------------
 * GBA IntrMain (verbatim from asm/crt0.s)
 * ------------------------------------------------------------------------- */
    .global IntrMain
IntrMain:
    mov     r3, #REG_BASE
    add     r3, r3, #REG_IE_OFFSET
    ldr     r2, [r3]
    ldrh    r1, [r3, #(REG_IME_OFFSET - REG_IE_OFFSET)]
    mrs     r0, spsr
    push    {r0-r3, lr}
    mov     r0, #1
    strh    r0, [r3, #(REG_IME_OFFSET - REG_IE_OFFSET)]
    and     r1, r2, r2, lsr #16
    mov     ip, #0
    ands    r0, r1, #INTR_FLAG_GAMEPAK
    strbne  r0, [r3, #(REG_SOUNDCNT_X_OFFSET - REG_IE_OFFSET)]
    bne     .
    mov     ip, #0
    ands    r0, r1, #INTR_FLAG_DMA2
    bne     .Lintr_found
    add     ip, ip, #4
    ands    r0, r1, #INTR_FLAG_SERIAL
    bne     .Lintr_found
    add     ip, ip, #4
    ands    r0, r1, #INTR_FLAG_TIMER3
    bne     .Lintr_found
    add     ip, ip, #4
    ands    r0, r1, #INTR_FLAG_VBLANK
    bne     .Lintr_found
    add     ip, ip, #4
    ands    r0, r1, #INTR_FLAG_HBLANK
    bne     .Lintr_found
    add     ip, ip, #4
    ands    r0, r1, #INTR_FLAG_VCOUNT
    bne     .Lintr_found
    add     ip, ip, #4
    ands    r0, r1, #INTR_FLAG_DMA0
    bne     .Lintr_found
    add     ip, ip, #4
    ands    r0, r1, #INTR_FLAG_DMA1
    bne     .Lintr_found
    add     ip, ip, #4
    ands    r0, r1, #INTR_FLAG_DMA3
    bne     .Lintr_found
    add     ip, ip, #4
    ands    r0, r1, #INTR_FLAG_KEYPAD
    bne     .Lintr_found
    add     ip, ip, #4
    ands    r0, r1, #INTR_FLAG_TIMER0
    bne     .Lintr_found
    add     ip, ip, #4
    ands    r0, r1, #INTR_FLAG_TIMER1
    bne     .Lintr_found
    add     ip, ip, #4
    ands    r0, r1, #INTR_FLAG_TIMER2
    bne     .Lintr_found
.Lintr_found:
    strh    r0, [r3, #2]
    ldr     r1, =(INTR_FLAG_GAMEPAK | INTR_FLAG_DMA2 | INTR_FLAG_SERIAL | INTR_FLAG_TIMER3)
    bic     r2, r2, r0
    and     r1, r1, r2
    strh    r1, [r3]
    mrs     r3, cpsr
    bic     r3, r3, #(PSR_I_BIT | PSR_F_BIT | PSR_MODE_MASK)
    orr     r3, r3, #PSR_SYS_MODE
    msr     cpsr_fc, r3
    ldr     r1, =sIntrTable
    add     r1, r1, ip
    ldr     r0, [r1]
    push    {lr}
    adr     lr, .Lintr_ret
    bx      r0
.Lintr_ret:
    pop     {lr}
    mrs     r3, cpsr
    bic     r3, r3, #(PSR_I_BIT | PSR_F_BIT | PSR_MODE_MASK)
    orr     r3, r3, #(PSR_I_BIT | PSR_IRQ_MODE)
    msr     cpsr_fc, r3
    pop     {r0-r3, lr}
    strh    r2, [r3]
    strh    r1, [r3, #(REG_IME_OFFSET - REG_IE_OFFSET)]
    msr     spsr_fc, r0
    bx      lr
    .ltorg

/* -------------------------------------------------------------------------
 * PassMe ARM7 Loader (_nds_passme_arm7_entry)
 * Entered on NDS ARM7 at 0x080000C0 with ARM7 owning Slot-2.
 * ARM9 is trapped in Main RAM polling [0x027FFE24].
 * ------------------------------------------------------------------------- */
    .align 2
_nds_passme_arm7_entry:
    /* Disable ARM7 interrupts */
    mov     r0, #0x04000000
    mov     r1, #0
    str     r1, [r0, #0x208]                    /* REG_IME = 0 */
    str     r1, [r0, #0x210]                    /* REG_IE  = 0 */

    /* Copy custom ARM7 binary from ROM to 0x03800000 */
    ldr     r0, =__dual_arm7_lma
    ldr     r1, =0x03800000
    ldr     r2, =__dual_arm7_end
4:
    cmp     r0, r2
    ldrlo   r3, [r0], #4
    strlo   r3, [r1], #4
    blo     4b

    /* Copy ARM9 Main RAM trampoline to 0x023FE000 (high Main RAM, safe from BSS) */
    adr     r0, _nds_arm9_ram_trampoline
    ldr     r1, =0x023FE000
    adr     r2, _nds_arm9_ram_trampoline_end
5:
    cmp     r0, r2
    ldrlo   r3, [r0], #4
    strlo   r3, [r1], #4
    blo     5b

    /* Clear DualIpc->arm7_ready before releasing ARM9 */
    ldr     r0, =0x027FF000
    mov     r1, #0
    str     r1, [r0]

    /* Release ARM9 by writing trampoline address to 0x027FFE24 */
    ldr     r0, =0x027FFE24
    ldr     r1, =0x023FE000
    str     r1, [r0]

    /* Jump ARM7 to custom ARM7 firmware at 0x03800000 */
    ldr     r0, =0x03800000
    bx      r0

/* Tiny ARM9 trampoline copied to Main RAM (0x023FE000) so ARM9 can claim Slot-2
 * ownership before jumping into Slot-2 XIP ROM (_nds_arm9_start). */
    .align 2
_nds_arm9_ram_trampoline:
    /* Disable ARM9 interrupts */
    mov     r0, #0x04000000
    mov     r1, #0
    str     r1, [r0, #0x208]                    /* REG_IME = 0 */
    str     r1, [r0, #0x210]                    /* REG_IE  = 0 */
    /* Claim Slot-2 & Slot-1 for ARM9, conservative timing:
     * bits 0-1 = 3 (SRAM 18c), bits 2-3 = 1 (ROM N=8c), bit 4 = 1 (ROM S=4c),
     * bit 7 = 0 (ARM9 owns Slot-2), bit 11 = 0 (ARM9 owns Slot-1),
     * bit 14 = 1 (Main RAM sync), bit 15 = 1 (ARM7 Main RAM priority, prevents SPU FIFO starvation) */
    mov     r1, #0xC000
    orr     r1, r1, #0x17
    add     r2, r0, #0x200
    strh    r1, [r2, #0x04]                     /* REG_EXMEMCNT */
    /* Give all 32 KB Shared WRAM (0x03000000..0x03007FFF) to ARM9 */
    mov     r1, #0
    strb    r1, [r2, #0x47]                     /* REG_WRAMCNT = 0 */
    /* Jump to _nds_arm9_start in Slot-2 ROM */
    ldr     pc, [pc, #-4]
    .4byte  _nds_arm9_start
_nds_arm9_ram_trampoline_end:

/* -------------------------------------------------------------------------
 * NDS ARM9 Startup (_nds_arm9_start)
 * Configures CP15 MPU + ITCM (32 KB @ 0x00000000) + DTCM (16 KB @ 0x03004000),
 * copies ITCM & DTCM data, zeros RAM, and enters nds_dual_main().
 * ------------------------------------------------------------------------- */
    .align 2
_nds_arm9_start:
    /* Disable MPU, caches, and TCMs cleanly before reconfiguring */
    ldr     r0, =0x00002078                     /* High vectors (0xFFFF0000), MPU/caches/TCM off */
    mcr     p15, 0, r0, c1, c0, 0
    mov     r0, #0
    mcr     p15, 0, r0, c7, c5, 0               /* Invalidate I-cache */
    mcr     p15, 0, r0, c7, c6, 0               /* Invalidate D-cache */
    mcr     p15, 0, r0, c7, c10, 4              /* Drain write buffer */

    /* Configure TCM regions:
     *   ITCM = 0x00000000, 32 MB virtual (0x00000020, matches libnds; linked at 0x01000000)
     *   DTCM = 0x03004000, 16 KB (N=5 -> 0x0A) */
    mov     r0, #0x20
    mcr     p15, 0, r0, c9, c1, 1               /* ITCM Region Register */
    ldr     r0, =0x0300400A
    mcr     p15, 0, r0, c9, c1, 0               /* DTCM Region Register */

    /* Configure 8 MPU Protection Regions (higher overrides lower):
     *   R0: 0x00000000, 32 MB  (0x31) - ITCM window (0x00000000-0x01FFFFFF, uncached)
     *   R1: 0x02000000, 4 MB   (0x2B) - Main RAM (I+D cached, write-back)
     *   R2: 0x02400000, 4 MB   (0x2B) - Main RAM uncached mirror (IPC/DMA)
     *   R3: 0x08000000, 8 MB   (0x2D) - Slot-2 GBA ROM (I+D cached, unbuffered)
     *   R4: 0x0A000000, 64 KB  (0x1F) - Slot-2 SRAM (uncached)
     *   R5: 0x04000000, 64 MB  (0x33) - I/O, PalRAM, VRAM, OAM (uncached)
     *   R6: 0x03000000, 16 MB  (0x2F) - Shared WRAM (uncached; DTCM overlays 0x03004000)
     *   R7: 0xFFFF0000, 32 KB  (0x1D) - ARM9 BIOS (I+D cached) */
    mov     r0, #0x31
    mcr     p15, 0, r0, c6, c0, 0
    ldr     r0, =0x0200002B
    mcr     p15, 0, r0, c6, c1, 0
    ldr     r0, =0x0240002B
    mcr     p15, 0, r0, c6, c2, 0
    ldr     r0, =0x0800002D
    mcr     p15, 0, r0, c6, c3, 0
    ldr     r0, =0x0A00001F
    mcr     p15, 0, r0, c6, c4, 0
    ldr     r0, =0x04000033
    mcr     p15, 0, r0, c6, c5, 0
    ldr     r0, =0x0300002F
    mcr     p15, 0, r0, c6, c6, 0
    ldr     r0, =0xFFFF001D
    mcr     p15, 0, r0, c6, c7, 0

    /* Cacheability & bufferability: R1, R3, R7 cached; R1 write-buffered */
    mov     r0, #0x8A                           /* (1<<1)|(1<<3)|(1<<7) */
    mcr     p15, 0, r0, c2, c0, 0               /* D-cacheable */
    mcr     p15, 0, r0, c2, c0, 1               /* I-cacheable */
    mov     r0, #0x02                           /* (1<<1) */
    mcr     p15, 0, r0, c3, c0, 0               /* Write-bufferable */

    /* Full R/W/X permissions for all 8 regions */
    ldr     r0, =0x33333333
    mcr     p15, 0, r0, c5, c0, 2               /* Data access permissions */
    mcr     p15, 0, r0, c5, c0, 3               /* Instruction access permissions */

    /* Enable MPU, D-cache, I-cache, High vectors, DTCM, ITCM (matches libnds 0x0005307D) */
    ldr     r0, =0x0005307D
    mcr     p15, 0, r0, c1, c0, 0

    /* Set ARM9 stacks in 1-cycle DTCM (IRQ: 0x03007D00..0x03007FA0, SYS: ..0x03007D00) */
    msr     cpsr_c, #0xD2                       /* IRQ mode */
    ldr     sp, =0x03007FA0
    msr     cpsr_c, #0xD3                       /* SVC mode */
    ldr     sp, =0x03007FE0
    msr     cpsr_c, #0xDF                       /* SYS mode */
    ldr     sp, =0x03007D00

    /* Copy NDS-only hot code into 32 KB ITCM (0x00000000) */
    ldr     r0, =__itcm_lma
    ldr     r1, =__itcm_start
    ldr     r2, =__itcm_end
6:
    cmp     r1, r2
    ldrlo   r3, [r0], #4
    strlo   r3, [r1], #4
    blo     6b

    /* Copy initialized .iwram_hi_data into 1-cycle DTCM (0x03004000) */
    ldr     r0, =__iwram_hi_data_lma
    ldr     r1, =__iwram_hi_data_start
    ldr     r2, =__iwram_hi_data_end
7:
    cmp     r1, r2
    ldrlo   r3, [r0], #4
    strlo   r3, [r1], #4
    blo     7b

    /* Zero .iwram_hi_bss (DTCM), .iwram_lo (Shared WRAM), and .nds_ram_bss (Main RAM) */
    mov     r3, #0
    ldr     r1, =__iwram_hi_bss_start
    ldr     r2, =__iwram_hi_bss_end
8:
    cmp     r1, r2
    strlo   r3, [r1], #4
    blo     8b

    ldr     r1, =__iwram_lo_start
    ldr     r2, =__iwram_lo_end
9:
    cmp     r1, r2
    strlo   r3, [r1], #4
    blo     9b

    ldr     r1, =__nds_bss_start
    ldr     r2, =__nds_bss_end
10:
    cmp     r1, r2
    strlo   r3, [r1], #4
    blo     10b

    /* Set NDS runtime state: gIsNds = 1, viewport = 256x192 */
    ldr     r0, =gIsNds
    mov     r1, #1
    strb    r1, [r0]
    ldr     r0, =gDualViewportSizeX
    mov     r1, #256
    strh    r1, [r0]
    ldr     r0, =gDualViewportSizeY
    mov     r1, #192
    strh    r1, [r0]

    /* Enable CPU IRQs (REG_IME is still 0 until dual_nds_irq_init) and enter nds_dual_main */
    msr     cpsr_c, #0x1F
    ldr     r0, =nds_dual_main
    bx      r0
