/*
 * Custom libnds ARM7 binary for standalone mzm_nds.nds.
 *
 * Identical to devkitPro's default_arm7 except linked exclusively into ARM7's
 * private 64 KB IWRAM (0x03800000..0x0380FFFF) instead of Shared WRAM
 * (0x037F8000..0x037FFFFF). This allows ARM9 to claim all 32 KB of Shared WRAM
 * (WRAMCNT = 0) while running the NES Metroid emulator without unmapping ARM7's
 * code, data, or stacks on real NDS hardware.
 */
#include <nds.h>

static volatile bool sExitFlag = false;

static void vblank_handler(void)
{
    inputGetAndSend();
}

static void power_button_cb(void)
{
    sExitFlag = true;
}

int main(void)
{
    readUserSettings();
    ledBlink(0);

    irqInit();
    initClockIRQ();
    fifoInit();
    touchInit();

    SetYtrigger(80);

    installSoundFIFO();
    installSystemFIFO();

    irqSet(IRQ_VBLANK, vblank_handler);
    irqEnable(IRQ_VBLANK | IRQ_VCOUNT | IRQ_NETWORK);

    setPowerButtonCB(power_button_cb);

    while (!sExitFlag)
    {
        swiWaitForVBlank();
    }

    return 0;
}
