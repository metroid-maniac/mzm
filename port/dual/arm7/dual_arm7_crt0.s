/*
 * Minimal Custom ARM7 Startup for Dual-Mode Metroid: Zero Mission
 * Runs exclusively in ARM7 private 64 KB IWRAM (0x03800000 - 0x0380FFFF),
 * leaving all 32 KB of Shared WRAM (0x03000000) free for ARM9.
 */
    .section .crt0, "ax", %progbits
    .arm
    .align 2
    .global _arm7_start
_arm7_start:
    /* Disable interrupts */
    mov     r0, #0x04000000
    mov     r1, #0
    str     r1, [r0, #0x208]        /* REG_IME = 0 */
    str     r1, [r0, #0x210]        /* REG_IE  = 0 */
    mvn     r1, #0
    str     r1, [r0, #0x214]        /* REG_IF  = 0xFFFFFFFF */

    /* Setup IRQ stack (0x0380FF00), SVC stack (0x0380FFE0), and SYS stack (0x0380FC00) */
    msr     cpsr_c, #0xD2           /* IRQ mode, IRQ/FIQ disabled */
    ldr     sp, =0x0380FF00
    msr     cpsr_c, #0xD3           /* SVC mode, IRQ/FIQ disabled */
    ldr     sp, =0x0380FFE0
    msr     cpsr_c, #0xDF           /* SYS mode, IRQ/FIQ disabled */
    ldr     sp, =0x0380FC00

    /* Zero BSS */
    ldr     r0, =__bss_start
    ldr     r1, =__bss_end
    mov     r2, #0
1:
    cmp     r0, r1
    strlo   r2, [r0], #4
    blo     1b

    /* Install minimal ARM7 IRQ handler at BIOS vector 0x0380FFFC */
    ldr     r0, =0x0380FFFC
    ldr     r1, =_arm7_irq_handler
    str     r1, [r0]

    /* Enable CPU IRQs (REG_IME is still 0 until dual_arm7_main enables it) and jump to C main */
    msr     cpsr_c, #0x1F
    ldr     r0, =dual_arm7_main
    bx      r0

    .align 2
_arm7_irq_handler:
    mov     r0, #0x04000000
    ldr     r1, [r0, #0x210]        /* REG_IE */
    ldr     r2, [r0, #0x214]        /* REG_IF */
    and     r1, r1, r2
    str     r1, [r0, #0x214]        /* Acknowledge IF */
    ldr     r2, =0x0380FFF8
    ldr     r3, [r2]
    orr     r3, r3, r1
    str     r3, [r2]                /* Update BIOS IRQ check flags */
    tst     r1, #(1 << 6)           /* IRQ_TIMER3 */
    bxeq    lr
    stmfd   sp!, {r0-r3, r12, lr}
    bl      dual_arm7_timer3_isr
    ldmfd   sp!, {r0-r3, r12, pc}
