/*
 * Minimal Custom ARM7 Firmware (~1.2 KB) for Dual-Mode Metroid: Zero Mission
 * Lives 100% in ARM7 private IWRAM (0x03800000); never touches Shared WRAM.
 *
 * Responsibilities:
 *   1. Full 16-channel NDS hardware sound driver (PCM/PSG/Noise play, kill, freq, vol, pan).
 *   2. PMIC SPI control for bottom screen backlight (PM_BACKLIGHT_BOTTOM).
 *   3. Mirroring REG_EXTKEYIN (X/Y/lid) to DualIpc.
 */
#include <stdint.h>
#include "dual_ipc.h"

#define REG_DISPSTAT    (*(volatile uint16_t *)0x04000004)
#define REG_TM2CNT_L    (*(volatile uint16_t *)0x04000108)
#define REG_TM2CNT_H    (*(volatile uint16_t *)0x0400010A)
#define REG_TM3CNT_L    (*(volatile uint16_t *)0x0400010C)
#define REG_TM3CNT_H    (*(volatile uint16_t *)0x0400010E)
#define REG_EXTKEYIN    (*(volatile uint16_t *)0x04000136)
#define REG_IPC_SYNC    (*(volatile uint16_t *)0x04000180)
#define REG_SPICNT      (*(volatile uint16_t *)0x040001C0)
#define REG_SPIDATA     (*(volatile uint16_t *)0x040001C2)
#define REG_IME         (*(volatile uint32_t *)0x04000208)
#define REG_IE          (*(volatile uint32_t *)0x04000210)
#define REG_IF          (*(volatile uint32_t *)0x04000214)
#define REG_POWCNT2     (*(volatile uint16_t *)0x04000304)

#define SCHANNEL_CR(n)      (*(volatile uint32_t *)(0x04000400u + ((n) << 4)))
#define SCHANNEL_VOL(n)     (*(volatile uint8_t  *)(0x04000400u + ((n) << 4)))
#define SCHANNEL_PAN(n)     (*(volatile uint8_t  *)(0x04000402u + ((n) << 4)))
#define SCHANNEL_SOURCE(n)  (*(volatile uint32_t *)(0x04000404u + ((n) << 4)))
#define SCHANNEL_TIMER(n)   (*(volatile uint16_t *)(0x04000408u + ((n) << 4)))
#define SCHANNEL_REPEAT(n)  (*(volatile uint16_t *)(0x0400040Au + ((n) << 4)))
#define SCHANNEL_LENGTH(n)  (*(volatile uint32_t *)(0x0400040Cu + ((n) << 4)))

#define REG_SOUNDCNT    (*(volatile uint16_t *)0x04000500)
#define REG_SOUNDBIAS   (*(volatile uint16_t *)0x04000504)

#define SPI_ENABLE      (1u << 15)
#define SPI_CONTINUOUS  (1u << 11)
#define SPI_BUSY        (1u << 7)
#define SPI_BAUD_1MHZ   2u
#define SPI_DEV_PMIC    (0u << 8)

#define PMIC_REG_CONTROL        0u
#define PMIC_SOUND_AMP_ENABLE   (1u << 0)
#define PMIC_SOUND_AMP_MUTE     (1u << 1)
#define PMIC_BACKLIGHT_BOTTOM   (1u << 2)

#define IRQ_VBLANK      (1u << 0)
#define IRQ_TIMER3      (1u << 6)
#define IRQ_IPC_SYNC    (1u << 16)

#define TIMER_DIV_64    1u
#define TIMER_IRQ_REQ   (1u << 6)
#define TIMER_ENABLE    (1u << 7)

static int sStreamChR = -1;
static int sStreamChL = -1;

void dual_arm7_timer3_isr(void)
{
    DualIpc *ipc = DUAL_IPC;
    ipc->stream_frames = ipc->stream_frames + 1u;
}

static void stream_stop_hw(void)
{
    uint32_t old_ime = REG_IME;
    REG_IME = 0;
    REG_TM3CNT_H = 0;
    REG_IE &= ~IRQ_TIMER3;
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
    REG_IME = old_ime;
}

static void spi_wait_busy(void)
{
    while (REG_SPICNT & SPI_BUSY)
        ;
}

static uint8_t pmic_read(uint8_t reg)
{
    uint8_t val;
    uint32_t old_ime = REG_IME;
    REG_IME = 0;

    spi_wait_busy();
    REG_SPICNT = SPI_ENABLE | SPI_CONTINUOUS | SPI_DEV_PMIC | SPI_BAUD_1MHZ;
    REG_SPIDATA = (uint16_t)(reg | 0x80u);
    spi_wait_busy();

    REG_SPICNT = SPI_ENABLE | SPI_DEV_PMIC | SPI_BAUD_1MHZ;
    REG_SPIDATA = 0;
    spi_wait_busy();
    val = (uint8_t)(REG_SPIDATA & 0xFFu);

    REG_SPICNT = 0;
    REG_IME = old_ime;
    return val;
}

static void pmic_write(uint8_t reg, uint8_t val)
{
    uint32_t old_ime = REG_IME;
    REG_IME = 0;

    spi_wait_busy();
    REG_SPICNT = SPI_ENABLE | SPI_CONTINUOUS | SPI_DEV_PMIC | SPI_BAUD_1MHZ;
    REG_SPIDATA = (uint16_t)(reg & 0x7Fu);
    spi_wait_busy();

    REG_SPICNT = SPI_ENABLE | SPI_DEV_PMIC | SPI_BAUD_1MHZ;
    REG_SPIDATA = val;
    spi_wait_busy();

    REG_SPICNT = 0;
    REG_IME = old_ime;
}

static void sound_hw_enable(void)
{
    uint8_t ctrl;
    int i;
    REG_POWCNT2 |= 1u;
    REG_SOUNDBIAS = 0x0200u;
    REG_SOUNDCNT = 0x807Fu;
    for (i = 0; i < 16; i++)
        SCHANNEL_CR(i) = 0;

    ctrl = pmic_read(PMIC_REG_CONTROL);
    ctrl |= PMIC_SOUND_AMP_ENABLE;
    ctrl &= (uint8_t)~PMIC_SOUND_AMP_MUTE;
    pmic_write(PMIC_REG_CONTROL, ctrl);
}

static int find_free_channel(int first, int last)
{
    int i;
    for (i = first; i <= last; i++)
    {
        if ((SCHANNEL_CR(i) & (1u << 31)) == 0)
            return i;
    }
    return -1;
}

/* Matches libnds SOUND_FREQ(n): (-(0x1000000 / n)) */
static uint16_t calc_sound_timer(uint16_t freq)
{
    if (freq < 257u)
        freq = 257u;
    return (uint16_t)(0u - (0x1000000u / (uint32_t)freq));
}

static void handle_sound_cmd(DualIpc *ipc)
{
    uint32_t cmd = ipc->snd_cmd;
    int ch;

    switch (cmd)
    {
        case DUAL_SND_PLAY_SAMPLE:
            ch = find_free_channel(0, 15);
            if (ch >= 0)
            {
                uint32_t rep = ipc->snd_loop ? (1u << 27) : (2u << 27);
                SCHANNEL_CR(ch) = 0;
                SCHANNEL_SOURCE(ch) = ipc->snd_data;
                SCHANNEL_TIMER(ch) = calc_sound_timer(ipc->snd_freq);
                SCHANNEL_REPEAT(ch) = ipc->snd_loop_point;
                SCHANNEL_LENGTH(ch) = ipc->snd_len_words;
                SCHANNEL_CR(ch) = (1u << 31)
                                | ((uint32_t)(ipc->snd_fmt & 3u) << 29)
                                | rep
                                | ((uint32_t)(ipc->snd_pan & 127u) << 16)
                                | (uint32_t)(ipc->snd_vol & 127u);
            }
            ipc->snd_ret = ch;
            break;

        case DUAL_SND_PLAY_PSG:
            ch = find_free_channel(8, 13);
            if (ch >= 0)
            {
                SCHANNEL_CR(ch) = 0;
                SCHANNEL_TIMER(ch) = calc_sound_timer(ipc->snd_freq);
                SCHANNEL_CR(ch) = (1u << 31)
                                | (3u << 29)
                                | ((uint32_t)(ipc->snd_duty & 7u) << 24)
                                | ((uint32_t)(ipc->snd_pan & 127u) << 16)
                                | (uint32_t)(ipc->snd_vol & 127u);
            }
            ipc->snd_ret = ch;
            break;

        case DUAL_SND_PLAY_NOISE:
            ch = find_free_channel(14, 15);
            if (ch >= 0)
            {
                SCHANNEL_CR(ch) = 0;
                SCHANNEL_TIMER(ch) = calc_sound_timer(ipc->snd_freq);
                SCHANNEL_CR(ch) = (1u << 31)
                                | (3u << 29)
                                | ((uint32_t)(ipc->snd_pan & 127u) << 16)
                                | (uint32_t)(ipc->snd_vol & 127u);
            }
            ipc->snd_ret = ch;
            break;

        case DUAL_SND_KILL:
            if (ipc->snd_ch < 16u)
                SCHANNEL_CR(ipc->snd_ch) = 0;
            ipc->snd_ret = 0;
            break;

        case DUAL_SND_SET_FREQ:
            if (ipc->snd_ch < 16u)
                SCHANNEL_TIMER(ipc->snd_ch) = calc_sound_timer(ipc->snd_freq);
            ipc->snd_ret = 0;
            break;

        case DUAL_SND_SET_VOL:
            if (ipc->snd_ch < 16u)
                SCHANNEL_VOL(ipc->snd_ch) = (uint8_t)(ipc->snd_vol & 127u);
            ipc->snd_ret = 0;
            break;

        case DUAL_SND_SET_PAN:
            if (ipc->snd_ch < 16u)
                SCHANNEL_PAN(ipc->snd_ch) = (uint8_t)(ipc->snd_pan & 127u);
            ipc->snd_ret = 0;
            break;

        case DUAL_SND_STREAM_STOP:
            stream_stop_hw();
            ipc->snd_ret = 0;
            break;

        case DUAL_SND_STREAM_START:
        {
            int chR, chL;
            uint16_t tmrVal;
            uint32_t fmtBits, crR, crL, old_ime;

            stream_stop_hw();

            if (ipc->snd_len_words == 0 || ipc->snd_timer == 0 || ipc->snd_spf == 0)
            {
                ipc->snd_ret = -1;
                break;
            }

            chR = find_free_channel(0, 15);
            if (chR < 0)
            {
                ipc->snd_ret = -1;
                break;
            }
            SCHANNEL_CR(chR) = (1u << 31);
            chL = find_free_channel(0, 15);
            SCHANNEL_CR(chR) = 0;
            if (chL < 0)
            {
                ipc->snd_ret = -1;
                break;
            }

            tmrVal  = (uint16_t)(0u - (uint32_t)ipc->snd_timer);
            fmtBits = (uint32_t)(ipc->snd_fmt & 3u) << 29;
            crR     = (1u << 31) | fmtBits | (1u << 27) | (127u << 16) | 127u;
            crL     = (1u << 31) | fmtBits | (1u << 27) | (0u << 16)   | 127u;

            SCHANNEL_SOURCE(chR) = ipc->snd_data;
            SCHANNEL_TIMER(chR)  = tmrVal;
            SCHANNEL_REPEAT(chR) = 0;
            SCHANNEL_LENGTH(chR) = ipc->snd_len_words;

            SCHANNEL_SOURCE(chL) = ipc->snd_data2;
            SCHANNEL_TIMER(chL)  = tmrVal;
            SCHANNEL_REPEAT(chL) = 0;
            SCHANNEL_LENGTH(chL) = ipc->snd_len_words;

            ipc->stream_frames = 0u;

            /* Single non-cascaded TIMER3 @ DIV_64: (timerTicks * 2 * spf) / 64 = 8,750 exact ticks/frame */
            {
                uint32_t tmr3Ticks = ((uint32_t)ipc->snd_timer * 2u * (uint32_t)ipc->snd_spf + 32u) >> 6;
                REG_TM3CNT_H = 0;
                REG_TM3CNT_L = (uint16_t)(0u - tmr3Ticks);
            }

            old_ime = REG_IME;
            REG_IME = 0;
            REG_IF = IRQ_TIMER3;
            REG_IE |= IRQ_TIMER3;
            SCHANNEL_CR(chR) = crR;
            SCHANNEL_CR(chL) = crL;
            REG_TM3CNT_H = TIMER_DIV_64 | TIMER_IRQ_REQ | TIMER_ENABLE;
            sStreamChR = chR;
            sStreamChL = chL;
            REG_IME = old_ime;

            ipc->snd_ret = (int32_t)((chR & 0xFF) | ((chL & 0xFF) << 8));
            break;
        }

        default:
            ipc->snd_ret = -1;
            break;
    }
}

static void handle_pm_cmd(DualIpc *ipc)
{
    uint8_t ctrl = pmic_read(PMIC_REG_CONTROL);
    if (ipc->pm_bottom_bl)
        ctrl |= PMIC_BACKLIGHT_BOTTOM;
    else
        ctrl &= (uint8_t)~PMIC_BACKLIGHT_BOTTOM;
    pmic_write(PMIC_REG_CONTROL, ctrl);
}

static inline void arm7_halt(void)
{
    __asm__ volatile ("swi 0x060000" ::: "r0", "r1", "r2", "r3", "memory");
}

static inline void arm7_irq_disable(void)
{
    __asm__ volatile ("msr cpsr_c, #0x9F" ::: "memory");
}

static inline void arm7_irq_enable(void)
{
    __asm__ volatile ("msr cpsr_c, #0x1F" ::: "memory");
}

void dual_arm7_main(void)
{
    DualIpc *ipc = DUAL_IPC;

    ipc->snd_seq = 0;
    ipc->snd_ack = 0;
    ipc->pm_seq = 0;
    ipc->pm_ack = 0;
    ipc->ext_keys = REG_EXTKEYIN;

    sound_hw_enable();

    REG_DISPSTAT = (1u << 3);
    REG_IPC_SYNC = (1u << 14);
    REG_IF = 0xFFFFFFFFu;
    REG_IE = IRQ_VBLANK | IRQ_IPC_SYNC;
    REG_IME = 1;

    ipc->arm7_ready = DUAL_IPC_MAGIC;

    while (1)
    {
        if (ipc->snd_seq != ipc->snd_ack)
        {
            handle_sound_cmd(ipc);
            ipc->snd_ack = ipc->snd_seq;
        }
        if (ipc->pm_seq != ipc->pm_ack)
        {
            handle_pm_cmd(ipc);
            ipc->pm_ack = ipc->pm_seq;
        }
        ipc->ext_keys = REG_EXTKEYIN;

        /* Mask CPU IRQ across the idle check + Halt so an IPC_SYNC arriving in the
         * window leaves REG_IF set and wakes HALTCNT immediately instead of sleeping
         * until the next VBlank/Timer3. */
        arm7_irq_disable();
        if (ipc->snd_seq == ipc->snd_ack && ipc->pm_seq == ipc->pm_ack)
            arm7_halt();
        arm7_irq_enable();
    }
}
