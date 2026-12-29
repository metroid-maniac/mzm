/*
 * Bare-metal NDS ARM9 Runtime for Dual-Mode (replaces libnds9 + libfat completely).
 * Placed in 32 KB ITCM for 1-cycle execution on NDS.
 */
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "dual_ipc.h"

#define REG_DISPSTAT_9  (*(volatile uint16_t *)0x04000004)
#define REG_IPC_SYNC_9  (*(volatile uint16_t *)0x04000180)
#define REG_EXMEMCNT_9  (*(volatile uint16_t *)0x04000204)
#define REG_IME_9       (*(volatile uint32_t *)0x04000208)
#define REG_IE_9        (*(volatile uint32_t *)0x04000210)
#define REG_IF_9        (*(volatile uint32_t *)0x04000214)
#define REG_VRAMCNT_A   (*(volatile uint8_t  *)0x04000240)
#define REG_VRAMCNT_B   (*(volatile uint8_t  *)0x04000241)
#define REG_VRAMCNT_C   (*(volatile uint8_t  *)0x04000242)
#define REG_VRAMCNT_D   (*(volatile uint8_t  *)0x04000243)
#define REG_VRAMCNT_E   (*(volatile uint8_t  *)0x04000244)
#define REG_POWCNT1_9   (*(volatile uint16_t *)0x04000304)

#define IRQ_VBLANK_BIT  (1u << 0)
#define IRQ_HBLANK_BIT  (1u << 1)

typedef void (*VoidFn)(void);

static VoidFn sVblankFn __attribute__((section(".dtcm"))) = NULL;
static VoidFn sHblankFn __attribute__((section(".dtcm"))) = NULL;
static volatile uint32_t sVblankCount __attribute__((section(".dtcm"))) = 0;

extern void nds_hal_init(const char *romPath);
extern void agbmain(void);

static void __attribute__((section(".itcm"))) dual_nds_irq_handler(void)
{
    uint32_t ie, if_flags, active;
    if (REG_IME_9 == 0u)
        return;
    ie = REG_IE_9;
    if_flags = REG_IF_9;
    active = ie & if_flags;

    REG_IF_9 = active;
    *(volatile uint32_t *)0x03007FF8u |= active;

    if (active & IRQ_HBLANK_BIT)
    {
        if (sHblankFn != NULL)
            sHblankFn();
    }
    if (active & IRQ_VBLANK_BIT)
    {
        sVblankCount++;
        if (sVblankFn != NULL)
            sVblankFn();
    }
}

void __attribute__((section(".itcm"))) dual_nds_irq_init(void)
{
    REG_IME_9 = 0;
    REG_IE_9 = 0;
    REG_IF_9 = 0xFFFFFFFFu;
    *(volatile uint32_t *)0x03007FF8u = 0;
    *(volatile uint32_t *)0x03007FFCu = (uint32_t)dual_nds_irq_handler;
    REG_IME_9 = 1;
}

void __attribute__((section(".itcm"))) irqSet(uint32_t irq, VoidFn fn)
{
    if (irq & IRQ_VBLANK_BIT)
        sVblankFn = fn;
    if (irq & IRQ_HBLANK_BIT)
        sHblankFn = fn;
}

void __attribute__((section(".itcm"))) irqEnable(uint32_t irq)
{
    uint32_t old_ime = REG_IME_9;
    REG_IME_9 = 0;
    if (irq & IRQ_VBLANK_BIT)
        REG_DISPSTAT_9 |= (1u << 3);
    if (irq & IRQ_HBLANK_BIT)
        REG_DISPSTAT_9 |= (1u << 4);
    REG_IE_9 |= irq;
    REG_IME_9 = old_ime;
}

void __attribute__((section(".itcm"))) irqDisable(uint32_t irq)
{
    uint32_t old_ime = REG_IME_9;
    REG_IME_9 = 0;
    if (irq & IRQ_VBLANK_BIT)
        REG_DISPSTAT_9 &= (uint16_t)~(1u << 3);
    if (irq & IRQ_HBLANK_BIT)
        REG_DISPSTAT_9 &= (uint16_t)~(1u << 4);
    REG_IE_9 &= ~irq;
    REG_IME_9 = old_ime;
}

void __attribute__((section(".itcm"))) swiWaitForVBlank(void)
{
    uint32_t start = sVblankCount;
    while (sVblankCount == start)
    {
        __asm__ volatile ("mcr p15, 0, %0, c7, c0, 4" :: "r"(0));
    }
}

void __attribute__((section(".itcm"))) DC_FlushRange(const void *base, uint32_t size)
{
    uint32_t addr = (uint32_t)base & ~31u;
    uint32_t end = ((uint32_t)base + size + 31u) & ~31u;
    while (addr < end)
    {
        __asm__ volatile ("mcr p15, 0, %0, c7, c14, 1" :: "r"(addr));
        addr += 32u;
    }
    __asm__ volatile ("mcr p15, 0, %0, c7, c10, 4" :: "r"(0));
}

void __attribute__((section(".itcm"))) sysSetBusOwners(bool arm9Slot1, bool arm9Slot2)
{
    uint16_t val = REG_EXMEMCNT_9;
    if (arm9Slot2)
        val &= (uint16_t)~(1u << 7);
    else
        val |= (1u << 7);
    if (arm9Slot1)
        val &= (uint16_t)~(1u << 11);
    else
        val |= (1u << 11);
    REG_EXMEMCNT_9 = val;
}

void __attribute__((section(".itcm"))) powerOn(int bits)
{
    /* Only PM_BACKLIGHT_BOTTOM (bit 2 -> 0x00040000 in libnds PM_BITS) is used */
    (void)bits;
    DualIpc *ipc = DUAL_IPC;
    if (ipc->arm7_ready != DUAL_IPC_MAGIC)
        return;
    ipc->pm_bottom_bl = 1u;
    ipc->pm_seq = ipc->pm_seq + 1u;
    REG_IPC_SYNC_9 |= (1u << 13);
}

void __attribute__((section(".itcm"))) powerOff(int bits)
{
    (void)bits;
    DualIpc *ipc = DUAL_IPC;
    if (ipc->arm7_ready != DUAL_IPC_MAGIC)
        return;
    ipc->pm_bottom_bl = 0u;
    ipc->pm_seq = ipc->pm_seq + 1u;
    REG_IPC_SYNC_9 |= (1u << 13);
}

/* ===== 16-Channel Hardware Sound IPC Wrappers (libnds-compatible signatures) ===== */
static int32_t __attribute__((section(".itcm"))) send_snd_cmd(uint32_t cmd)
{
    DualIpc *ipc = DUAL_IPC;
    if (ipc->arm7_ready != DUAL_IPC_MAGIC)
        return -1;
    ipc->snd_cmd = cmd;
    ipc->snd_seq = ipc->snd_seq + 1u;
    REG_IPC_SYNC_9 |= (1u << 13);
    while (ipc->snd_ack != ipc->snd_seq)
        ;
    return ipc->snd_ret;
}

void soundEnable(void) {}

void __attribute__((section(".itcm"))) soundKill(int soundId)
{
    if (soundId < 0 || soundId >= 16)
        return;
    DUAL_IPC->snd_ch = (uint8_t)soundId;
    (void)send_snd_cmd(DUAL_SND_KILL);
}

void __attribute__((section(".itcm"))) soundSetFreq(int soundId, uint16_t freq)
{
    if (soundId < 0 || soundId >= 16)
        return;
    DUAL_IPC->snd_ch = (uint8_t)soundId;
    DUAL_IPC->snd_freq = freq;
    (void)send_snd_cmd(DUAL_SND_SET_FREQ);
}

void __attribute__((section(".itcm"))) soundSetVolume(int soundId, uint8_t volume)
{
    if (soundId < 0 || soundId >= 16)
        return;
    DUAL_IPC->snd_ch = (uint8_t)soundId;
    DUAL_IPC->snd_vol = volume;
    (void)send_snd_cmd(DUAL_SND_SET_VOL);
}

void __attribute__((section(".itcm"))) soundSetPan(int soundId, uint8_t pan)
{
    if (soundId < 0 || soundId >= 16)
        return;
    DUAL_IPC->snd_ch = (uint8_t)soundId;
    DUAL_IPC->snd_pan = pan;
    (void)send_snd_cmd(DUAL_SND_SET_PAN);
}

int __attribute__((section(".itcm"))) dual_play_sample(
    const void *data, uint8_t format, uint32_t dataSize,
    uint16_t freq, uint8_t volume, uint8_t pan, bool loop, uint16_t loopPoint)
{
    uint32_t totalWords = dataSize >> 2;
    if (totalWords == 0)
        return -1;
    DUAL_IPC->snd_data = (uint32_t)data;
    DUAL_IPC->snd_fmt = format;
    DUAL_IPC->snd_freq = freq;
    DUAL_IPC->snd_vol = volume;
    DUAL_IPC->snd_pan = pan;
    DUAL_IPC->snd_loop = loop ? 1u : 0u;
    DUAL_IPC->snd_loop_point = loop ? loopPoint : 0u;
    DUAL_IPC->snd_len_words = (loop && loopPoint < totalWords) ? (totalWords - loopPoint) : totalWords;
    return (int)send_snd_cmd(DUAL_SND_PLAY_SAMPLE);
}

int __attribute__((section(".itcm"))) dual_play_psg(uint8_t cycle, uint16_t freq, uint8_t volume, uint8_t pan)
{
    DUAL_IPC->snd_duty = cycle;
    DUAL_IPC->snd_freq = freq;
    DUAL_IPC->snd_vol = volume;
    DUAL_IPC->snd_pan = pan;
    return (int)send_snd_cmd(DUAL_SND_PLAY_PSG);
}

int __attribute__((section(".itcm"))) dual_play_noise(uint16_t freq, uint8_t volume, uint8_t pan)
{
    DUAL_IPC->snd_freq = freq;
    DUAL_IPC->snd_vol = volume;
    DUAL_IPC->snd_pan = pan;
    return (int)send_snd_cmd(DUAL_SND_PLAY_NOISE);
}

int __attribute__((section(".itcm"))) dual_stream_start(
    const void *bufR, const void *bufL, uint8_t format,
    uint32_t dataSize, uint16_t timerTicks, uint16_t spf)
{
    uint32_t totalWords = dataSize >> 2;
    if (totalWords == 0 || timerTicks == 0 || spf == 0)
        return -1;
    DUAL_IPC->snd_data      = (uint32_t)bufR;
    DUAL_IPC->snd_data2     = (uint32_t)bufL;
    DUAL_IPC->snd_fmt       = format;
    DUAL_IPC->snd_len_words = totalWords;
    DUAL_IPC->snd_timer     = timerTicks;
    DUAL_IPC->snd_spf       = spf;
    return (int)send_snd_cmd(DUAL_SND_STREAM_START);
}

void __attribute__((section(".itcm"))) dual_stream_stop(void)
{
    (void)send_snd_cmd(DUAL_SND_STREAM_STOP);
}

uint32_t __attribute__((section(".itcm"))) dual_stream_get_frames(void)
{
    return DUAL_IPC->stream_frames;
}

void nds_dual_main(void)
{
    /* Power on both 2D engines and place Main engine on Top LCD */
    REG_POWCNT1_9 = 0x820Fu;

    /* Ensure ARM9 owns Slot-2 with safe timing (SRAM 18c, ROM N=8c, S=4c) and
     * ARM7 keeps Main RAM priority (bit 15 = 1, matching NDS BIOS/libnds) so
     * ARM9 bursts never starve ARM7 SPU DMA FIFOs during room transitions. */
    REG_EXMEMCNT_9 = 0xC017u;

    /* Initialize ARM9 IRQ dispatcher in DTCM (0x03007FFC) */
    dual_nds_irq_init();

    /* Wait for custom ARM7 firmware to initialize audio + PMIC */
    while (DUAL_IPC->arm7_ready != DUAL_IPC_MAGIC)
        ;

    /* Initialize NDS HAL (VRAM, palettes, interrupts, Slot-2 SRAM) */
    nds_hal_init(NULL);

    while (1)
    {
        agbmain();
    }
}
