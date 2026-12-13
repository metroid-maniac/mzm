/*
 * Minimal Slot-1 PassMe Stub (ARM7) for testing Slot-2 PassMe boot in melonDS.
 * Waits for ARM9 IPC_SYNC == 7, disables IRQs, and jumps to 0x080000C0.
 */
#include <nds.h>

int main(void)
{
    REG_IME = 0;
    REG_IE = 0;
    REG_IF = 0xFFFFFFFFu;

    /* Wait for ARM9 to hand over Slot-2 and signal sync == 7 */
    while (IPC_GetSync() != 7)
        ;

    /* Jump directly to Slot-2 PassMe ARM7 entrypoint (0x080000C0) */
    ((void (*)(void))0x080000C0u)();
    return 0;
}
