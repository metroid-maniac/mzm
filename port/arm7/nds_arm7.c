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

#define STREAM_FIFO_CH      FIFO_USER_01
#define STREAM_CMD_START    1u
#define STREAM_CMD_STOP     2u

struct NdsStreamCmd {
    u32 cmd;
    u32 bufR;
    u32 bufL;
    u32 lenWords;
    u32 framePtr;
    u16 timerTicks;
    u16 spf;
    u8  format;
    u8  pad[3];
};

static volatile bool sExitFlag = false;
static int sStreamChR = -1;
static int sStreamChL = -1;
static volatile u32 *sStreamFramePtr = NULL;

static void stream_timer3_isr(void)
{
    volatile u32 *p = sStreamFramePtr;
    if (p)
        *p = *p + 1u;
}

static int find_free_sound_channel(void)
{
    int i;
    for (i = 0; i < 16; i++)
    {
        if ((SCHANNEL_CR(i) & SCHANNEL_ENABLE) == 0)
            return i;
    }
    return -1;
}

static void stream_stop_hw(void)
{
    int ime = enterCriticalSection();
    TIMER3_CR = 0;
    if (sStreamChR >= 0)
    {
        SCHANNEL_CR(sStreamChR) = 0;
        sStreamChR = -1;
    }
    if (sStreamChL >= 0)
    {
        SCHANNEL_CR(sStreamChL) = 0;
        sStreamChL = -1;
    }
    sStreamFramePtr = NULL;
    leaveCriticalSection(ime);
}

static void stream_fifo_handler(int bytes, void *userdata)
{
    struct NdsStreamCmd cmd;
    (void)userdata;

    if (bytes != (int)sizeof(cmd))
    {
        fifoGetDatamsg(STREAM_FIFO_CH, bytes, NULL);
        fifoSendValue32(STREAM_FIFO_CH, 0xFFFFFFFFu);
        return;
    }

    fifoGetDatamsg(STREAM_FIFO_CH, bytes, (u8 *)&cmd);

    if (cmd.cmd == STREAM_CMD_STOP)
    {
        stream_stop_hw();
        fifoSendValue32(STREAM_FIFO_CH, 0u);
        return;
    }

    if (cmd.cmd == STREAM_CMD_START)
    {
        int chR, chL;
        u16 tmrVal;
        u32 fmtBits;
        u32 crR, crL;
        int ime;

        stream_stop_hw();

        if (cmd.lenWords == 0 || cmd.timerTicks == 0 || cmd.spf == 0)
        {
            fifoSendValue32(STREAM_FIFO_CH, 0xFFFFFFFFu);
            return;
        }

        chR = find_free_sound_channel();
        if (chR < 0)
        {
            fifoSendValue32(STREAM_FIFO_CH, 0xFFFFFFFFu);
            return;
        }
        /* Temporarily reserve chR while searching for chL */
        SCHANNEL_CR(chR) = SCHANNEL_ENABLE;
        chL = find_free_sound_channel();
        SCHANNEL_CR(chR) = 0;
        if (chL < 0)
        {
            fifoSendValue32(STREAM_FIFO_CH, 0xFFFFFFFFu);
            return;
        }

        tmrVal  = (u16)(0u - (u32)cmd.timerTicks);
        fmtBits = ((u32)(cmd.format & 3u)) << 29;
        crR     = SCHANNEL_ENABLE | fmtBits | SOUND_REPEAT | SOUND_PAN(127) | SOUND_VOL(127);
        crL     = SCHANNEL_ENABLE | fmtBits | SOUND_REPEAT | SOUND_PAN(0)   | SOUND_VOL(127);

        SCHANNEL_SOURCE(chR)       = cmd.bufR;
        SCHANNEL_TIMER(chR)        = tmrVal;
        SCHANNEL_REPEAT_POINT(chR) = 0;
        SCHANNEL_LENGTH(chR)       = cmd.lenWords;

        SCHANNEL_SOURCE(chL)       = cmd.bufL;
        SCHANNEL_TIMER(chL)        = tmrVal;
        SCHANNEL_REPEAT_POINT(chL) = 0;
        SCHANNEL_LENGTH(chL)       = cmd.lenWords;

        sStreamFramePtr = (volatile u32 *)(cmd.framePtr & 0x023FFFFFu);
        if (sStreamFramePtr)
            *sStreamFramePtr = 0u;

        /* Single non-cascaded TIMER3 @ DIV_64: (timerTicks * 2 * spf) / 64.
         * For spf=448, timerTicks=625 (and spf=224, timerTicks=1250), this is
         * 560,000 / 64 = 8,750 exact ticks/frame (zero remainder, no cascade). */
        u32 tmr3Ticks = ((u32)cmd.timerTicks * 2u * (u32)cmd.spf + 32u) >> 6;
        TIMER3_CR   = 0;
        TIMER3_DATA = (u16)(0u - tmr3Ticks);

        ime = enterCriticalSection();
        SCHANNEL_CR(chR) = crR;
        SCHANNEL_CR(chL) = crL;
        TIMER3_CR        = TIMER_DIV_64 | TIMER_IRQ_REQ | TIMER_ENABLE;
        sStreamChR       = chR;
        sStreamChL       = chL;
        leaveCriticalSection(ime);

        fifoSendValue32(STREAM_FIFO_CH, (u32)((chR & 0xFF) | ((chL & 0xFF) << 8)));
        return;
    }

    fifoSendValue32(STREAM_FIFO_CH, 0xFFFFFFFFu);
}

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
    fifoSetDatamsgHandler(STREAM_FIFO_CH, stream_fifo_handler, NULL);

    irqSet(IRQ_VBLANK, vblank_handler);
    irqSet(IRQ_TIMER3, stream_timer3_isr);
    irqEnable(IRQ_VBLANK | IRQ_VCOUNT | IRQ_NETWORK | IRQ_TIMER3);

    setPowerButtonCB(power_button_cb);

    while (!sExitFlag)
    {
        swiWaitForVBlank();
    }

    return 0;
}
