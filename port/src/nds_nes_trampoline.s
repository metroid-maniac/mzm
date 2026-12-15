/*
 * ARM9 Trampoline for launching Nintendo's ported GBA NES Metroid Emulator on NDS.
 *
 * Signature:
 *   void nds_nes_enter_asm(u32 entry_addr, u32 blob_plus_4,
 *                          const void *iwram_src, u32 iwram_size,
 *                          u32 is_dual_mode);
 *
 * Uses VRAM Bank F (0x06890800, LCDC) as a safe uncached save area for host SP
 * and registers while DTCM is temporarily moved to 0x0B000000 in dual mode.
 * Uses VRAM Bank C (0x06840000, LCDC) to back up 32 KB of 0x03000000..0x03007FFF
 * in dual mode.
 */
    .syntax unified
    .arm
    .section .text.nds_nes_enter_asm, "ax", %progbits
    .align 2
    .global nds_nes_enter_asm
    .type nds_nes_enter_asm, %function

/* Save slot in VRAM Bank F (LCDC, 0x06890800) */
.set SAVE_BASE,       0x06890800
.set SAVE_HOST_SP,    0x00
.set SAVE_IS_DUAL,    0x04
.set SAVE_WRAMCNT,    0x08
.set SAVE_IRQ_VEC,    0x0C
.set SAVE_SP_IRQ,     0x10
.set SAVE_SP_SVC,     0x14
.set SAVE_IE,         0x18
.set SAVE_DTCM,       0x1C
.set SAVE_MPU_R2,     0x20
.set SAVE_ICACHE,     0x24

.set BANK_C_BACKUP,   0x06840000

nds_nes_enter_asm:
    /* Preserve host callee-saved regs + lr on host stack */
    push    {r4-r11, lr}
    /* r4 = 5th argument (is_dual_mode) from stack (9 regs * 4 = 36) */
    ldr     r4, [sp, #36]

    /* Disable IRQs during environment switch */
    ldr     r5, =0x04000208
    mov     r6, #0
    str     r6, [r5]                /* REG_IME = 0 */

    /* Save host state to VRAM Bank F LCDC */
    ldr     r5, =SAVE_BASE
    str     sp, [r5, #SAVE_HOST_SP]
    str     r4, [r5, #SAVE_IS_DUAL]

    ldr     r6, =0x04000247
    ldrb    r7, [r6]
    str     r7, [r5, #SAVE_WRAMCNT]

    ldr     r6, =0x04000210
    ldr     r7, [r6]
    str     r7, [r5, #SAVE_IE]

    /* Save IRQ and SVC stacks */
    mrs     r8, cpsr
    bic     r9, r8, #0x1F
    orr     r10, r9, #0x12          /* IRQ mode */
    msr     cpsr_c, r10
    str     sp, [r5, #SAVE_SP_IRQ]
    orr     r10, r9, #0x13          /* SVC mode */
    msr     cpsr_c, r10
    str     sp, [r5, #SAVE_SP_SVC]
    msr     cpsr_c, r8              /* Back to SYS mode */

    /* Save current DTCM config, MPU Region 2, and I-cacheable region mask */
    mrc     p15, 0, r6, c9, c1, 0
    str     r6, [r5, #SAVE_DTCM]
    mrc     p15, 0, r6, c6, c2, 0
    str     r6, [r5, #SAVE_MPU_R2]
    mrc     p15, 0, r6, c2, c0, 1
    str     r6, [r5, #SAVE_ICACHE]

    /* Drain write buffer before changing MPU / moving DTCM */
    mov     r6, #0
    mcr     p15, 0, r6, c7, c10, 4

    /* Dual mode vs standalone NDS setup:
     * - Dual mode: back up 32 KB at 0x03000000..0x03007FFF to Bank C (MPU Region 6
     *   already maps 0x03000000..0x03FFFFFF in dual_crt0.s) and enable I-cache on
     *   Region 5 (VRAM) & Region 6 (Shared WRAM) so the 6502 core & VRAM code run at
     *   full 67 MHz without VRAM bus contention on real hardware.
     * - Standalone NDS: libnds DS-mode MPU leaves 0x03000000..0x03FFFFFF unmapped,
     *   while Region 2 is just an unused 4 KB region at 0x00000000 (RW/RX, uncached).
     *   Repurpose Region 2 to map 0x03000000..0x03FFFFFF (16 MB, 0x0300002F) and
     *   enable I-cache (NOT D-cache) on Region 0 (VRAM) & Region 2 (Shared WRAM).
     *   Bank C already holds MZM Main RAM backup. */
    cmp     r4, #0
    beq     10f

    /* Copy 32 KB (0x03000000..0x03007FFF) -> 0x06840000 */
    ldr     r6, =0x03000000
    ldr     r7, =BANK_C_BACKUP
    add     r9, r6, #0x8000
2:
    ldmia   r6!, {r10, r11}
    stmia   r7!, {r10, r11}
    cmp     r6, r9
    blo     2b

    /* Dual mode: enable I-cache (NOT D-cache) on Region 6 (Shared WRAM) only */
    ldr     r6, [r5, #SAVE_ICACHE]
    orr     r6, r6, #0x40
    mcr     p15, 0, r6, c2, c0, 1
    b       11f

10:
    /* Standalone NDS: map 0x03000000..0x03FFFFFF (16 MB, RW/RX) in MPU Region 2 */
    ldr     r6, =0x0300002F
    mcr     p15, 0, r6, c6, c2, 0

    /* Standalone NDS: enable I-cache (NOT D-cache) on Region 2 (Shared WRAM) only;
     * keep Region 0 (I/O + VRAM) uncached to avoid VRAM burst-fetch issues on DS Fat. */
    ldr     r6, [r5, #SAVE_ICACHE]
    orr     r6, r6, #0x04
    mcr     p15, 0, r6, c2, c0, 1

11:
    /* Relocate DTCM to 0x0B000000 (size 16 KB -> encoding 0x0A) for both modes,
     * since the NES emulator hardcodes DTCM IRQ vector/flags at 0x0B003FF8/0x0B003FFC. */
    ldr     r6, =0x0B00000A
    mcr     p15, 0, r6, c9, c1, 0

    /* Set IRQ/SVC stacks in relocated DTCM (0x0B003F00 / 0x0B003FA0) */
    mrs     r8, cpsr
    bic     r9, r8, #0x1F
    orr     r10, r9, #0x12
    msr     cpsr_c, r10
    ldr     sp, =0x0B003F00
    orr     r10, r9, #0x13
    msr     cpsr_c, r10
    ldr     sp, =0x0B003FA0
    msr     cpsr_c, r8

    /* Save old DTCM IRQ vector (0x0B003FFC) */
    ldr     r6, =0x0B003FFC
    ldr     r7, [r6]
    str     r7, [r5, #SAVE_IRQ_VEC]

    /* Map all 32 KB Shared WRAM to ARM9 (WRAMCNT = 0) */
    ldr     r6, =0x04000247
    mov     r7, #0
    strb    r7, [r6]

    /* Copy .iwram_text (r2 = iwram_src, r3 = iwram_size) -> 0x03000000 */
    ldr     r6, =0x03000000
    add     r7, r6, r3
3:
    cmp     r6, r7
    ldrlo   r9, [r2], #4
    strlo   r9, [r6], #4
    blo     3b

    /* Zero remainder of 32 KB Shared WRAM (0x03000000 + iwram_size .. 0x03007FFF) */
    ldr     r7, =0x03008000
    mov     r9, #0
4:
    cmp     r6, r7
    strlo   r9, [r6], #4
    blo     4b

    /* Clean/drain D-cache and invalidate entire I-cache so ARM9 sees fresh overlay code */
    mov     r6, #0
    mcr     p15, 0, r6, c7, c10, 4  /* Drain write buffer */
    mcr     p15, 0, r6, c7, c5, 0   /* Invalidate entire I-cache */

    /* Set up emulator's GBA stack at 0x03007EF8 with return trampoline on top */
    ldr     sp, =0x03007EF8
    adr     r6, _nds_nes_return
    push    {r6}                    /* [0x03007EF4] = _nds_nes_return; wait: SP_920 = SP on entry */
    /* Note: part1.s saves SP into SP_920, and part5.s does:
     *   ldr sp, [sp, #SP_920]
     *   ldm sp!, {pc}
     * So [sp] on entry MUST be _nds_nes_return! */

    /* part1.s executes: sub lr, lr, #4; str lr, [sp, #SP_924] */
    mov     lr, r1
    /* Jump to sub_06006558 (r0) */
    bx      r0

    .align 2
_nds_nes_return:
    /* Disable IRQs and HBlank DMAs immediately */
    ldr     r0, =0x04000000
    mov     r1, #0
    str     r1, [r0, #0x208]        /* REG_IME = 0 */
    str     r1, [r0, #0x210]        /* REG_IE = 0 */
    str     r1, [r0, #0xB8]         /* DMA0CNT = 0 */
    str     r1, [r0, #0xD0]         /* DMA2CNT = 0 */
    str     r1, [r0, #0xDC]         /* DMA3CNT = 0 */

    ldr     r5, =SAVE_BASE

    /* Restore DTCM IRQ vector (0x0B003FFC) */
    ldr     r6, [r5, #SAVE_IRQ_VEC]
    ldr     r7, =0x0B003FFC
    str     r6, [r7]

    /* Restore WRAMCNT */
    ldr     r6, [r5, #SAVE_WRAMCNT]
    ldr     r7, =0x04000247
    strb    r6, [r7]

    /* Restore I-cacheable region mask and invalidate I-cache */
    ldr     r6, [r5, #SAVE_ICACHE]
    mcr     p15, 0, r6, c2, c0, 1
    mov     r6, #0
    mcr     p15, 0, r6, c7, c5, 0

    /* Restore DTCM back to its original address (0x02FF0000 standalone / 0x03004000 dual) */
    ldr     r6, [r5, #SAVE_DTCM]
    mcr     p15, 0, r6, c9, c1, 0

    /* Dual mode: restore 32 KB from Bank C; Standalone NDS: restore MPU Region 0 */
    ldr     r4, [r5, #SAVE_IS_DUAL]
    cmp     r4, #0
    beq     7f

    ldr     r6, =BANK_C_BACKUP
    ldr     r7, =0x03000000
    add     r9, r7, #0x8000
6:
    ldmia   r6!, {r10, r11}
    stmia   r7!, {r10, r11}
    cmp     r7, r9
    blo     6b
    b       5f

7:
    ldr     r6, [r5, #SAVE_MPU_R2]
    mcr     p15, 0, r6, c6, c2, 0
5:
    /* Restore IRQ and SVC stacks */
    mrs     r8, cpsr
    bic     r9, r8, #0x1F
    orr     r10, r9, #0x12
    msr     cpsr_c, r10
    ldr     sp, [r5, #SAVE_SP_IRQ]
    orr     r10, r9, #0x13
    msr     cpsr_c, r10
    ldr     sp, [r5, #SAVE_SP_SVC]
    msr     cpsr_c, r8

    /* Restore REG_IE (keep REG_IME = 0; C wrapper restores display & re-enables IME) */
    ldr     r6, [r5, #SAVE_IE]
    ldr     r7, =0x04000210
    str     r6, [r7]

    /* Restore host SP and return to C */
    ldr     sp, [r5, #SAVE_HOST_SP]
    pop     {r4-r11, pc}

    .ltorg
