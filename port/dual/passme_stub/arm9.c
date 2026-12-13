/*
 * Minimal Slot-1 PassMe Stub (ARM9) for testing Slot-2 PassMe boot in melonDS.
 * Faithfully replicates hardware PassMe / FlashMe / NoPass handoff:
 *   - Hands Slot-2 bus ownership to ARM7
 *   - Clears [0x027FFE24] and signals ARM7 via IPC_SYNC
 *   - Disables interrupts/caches and polls [0x027FFE24] until ARM7 writes the ARM9 entry
 */
#include <nds.h>

static void __attribute__((naked, noinline)) passme_arm9_spin_and_jump(void)
{
    __asm__ volatile (
        /* Disable MPU, I-cache, D-cache, TCM (keep high vectors 0xFFFF0000) */
        "ldr r0, =0x00002078\n"
        "mcr p15, 0, r0, c1, c0, 0\n"
        "mov r0, #0\n"
        "mcr p15, 0, r0, c7, c5, 0\n"
        "mcr p15, 0, r0, c7, c6, 0\n"
        "mcr p15, 0, r0, c7, c10, 4\n"
        /* Poll [0x027FFE24] until ARM7 writes the ARM9 trampoline address */
        "ldr r1, =0x027FFE24\n"
        "1:\n"
        "ldr r0, [r1]\n"
        "cmp r0, #0\n"
        "beq 1b\n"
        "bx r0\n"
    );
}

int main(void)
{
    REG_IME = 0;
    REG_IE = 0;
    REG_IF = 0xFFFFFFFFu;

    /* Give Slot-2 ownership to ARM7 so ARM7 can execute from 0x080000C0 */
    sysSetCartOwner(BUS_OWNER_ARM7);

    /* Clear ARM9 boot entry slot in uncached Main RAM */
    *(vu32 *)0x027FFE24u = 0u;

    /* Signal ARM7 to jump to 0x080000C0 */
    IPC_SendSync(7);

    passme_arm9_spin_and_jump();
    return 0;
}
