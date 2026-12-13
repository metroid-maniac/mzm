#include <nds.h>
#include <stdio.h>
#include <string.h>
#ifdef DUAL_MODE
#include "dual_ipc.h"
#endif

#ifndef DUAL_MODE
/* Virtual GBA RAM buffers allocated in NDS Main RAM (gNdsIwram is placed by linker script) */
u8 gNdsEwram[256 * 1024] __attribute__((aligned(4)));
u8 gNdsSram[32 * 1024]   __attribute__((aligned(4)));
#endif

#define NDS_SCREEN_OFFSET_X 8
#define NDS_SCREEN_OFFSET_Y 16

/* Upstream MZM interrupt callbacks */
extern void CallbackCallVblank(void);
extern void CallbackCallHblank(void);
extern void CallbackCallVcount(void);

/* HBlank DMA hook in nds_dma.c */
extern void nds_hdma_vblank_reset(void);
extern void nds_hdma_hblank_step(u16 gba_line);
extern u8 nds_hdma_is_active(void);

void nds_hal_update_hblank_irq(void);

/* VROM, SRAM & Audio hooks */
extern u8 nds_vrom_init(const char *romPath);
extern unsigned int nds_vrom_get_debug_off(void);
extern unsigned int nds_vrom_get_debug_f0(void);
extern unsigned int nds_vrom_get_debug_f1(void);
extern unsigned int nds_vrom_is_dldi(void);
extern void nds_sram_init(const char *romPath, u8 useDldi);
extern void nds_sram_flush_pending(void);
extern int nds_sram_get_type(void);
extern unsigned int nds_sram_get_size(void);
extern unsigned int nds_sram_is_dldi(void);
extern void nds_audio_vblank_tick(void);
extern unsigned int nds_audio_pump(void);
extern unsigned int nds_audio_get_pump_count(void);
extern unsigned int nds_audio_get_max_lag(void);
extern void nds_audio_psg_write(u32 regAddr, u16 val, u8 is8Bit);

/* Shadowed GBA I/O registers (placed in DTCM for zero-wait-state HBlank/VBlank/IO access) */
static u16 sGbaDispcnt __attribute__((section(".dtcm"))) = 0;
static u16 sGbaDispstat __attribute__((section(".dtcm"))) = 0;
static u16 sGbaIe __attribute__((section(".dtcm"))) = 0;
static u16 sGbaIf __attribute__((section(".dtcm"))) = 0;
static u16 sGbaIme __attribute__((section(".dtcm"))) = 0;
static u16 sGbaWaitcnt __attribute__((section(".dtcm"))) = 0;
static u16 sGbaBgHofs[4] __attribute__((section(".dtcm"))) = {0, 0, 0, 0};
static u16 sGbaBgVofs[4] __attribute__((section(".dtcm"))) = {0, 0, 0, 0};
static u16 sGbaWin0H __attribute__((section(".dtcm"))) = 0;
static u16 sGbaWin1H __attribute__((section(".dtcm"))) = 0;
static u16 sGbaWin0V __attribute__((section(".dtcm"))) = 0;
static u16 sGbaWin1V __attribute__((section(".dtcm"))) = 0;

/* Sub 2D Engine (Bottom Screen) shadowed registers and state */
static volatile u8 sNdsTargetEngine __attribute__((section(".dtcm"))) = 0; /* 0 = MAIN, 1 = SUB */
static u16 sSubDispcnt __attribute__((section(".dtcm"))) = 0;
static u16 sSubBgHofs[4] __attribute__((section(".dtcm"))) = {0, 0, 0, 0};
static u16 sSubBgVofs[4] __attribute__((section(".dtcm"))) = {0, 0, 0, 0};
static u16 sSubWin0H __attribute__((section(".dtcm"))) = 0;
static u16 sSubWin1H __attribute__((section(".dtcm"))) = 0;
static u16 sSubWin0V __attribute__((section(".dtcm"))) = 0;
static u16 sSubWin1V __attribute__((section(".dtcm"))) = 0;

static volatile u8 sSubScreenEnabled __attribute__((section(".dtcm"))) = 0;
static volatile u8 sSubDimCurrent __attribute__((section(".dtcm"))) = 16;
static volatile u8 sSubDimTarget __attribute__((section(".dtcm"))) = 16;
static volatile u8 sSubFadeOutPendingOff __attribute__((section(".dtcm"))) = 0;
static volatile u8 sSubBacklightOffPending __attribute__((section(".dtcm"))) = 0;
static u8 sMainDimCurrent __attribute__((section(".dtcm"))) = 0;
static u8 sMainDimTarget __attribute__((section(".dtcm"))) = 0;
static volatile u16 sMainUndimScanline __attribute__((section(".dtcm"))) = 192u;

/* 16 / 2 = 8 frames (~133ms), matching MZM's elevator fade (COLOR_FADING_SPEED_FASTER) */
#define NDS_SUB_FADE_STEP 2u

volatile u8 gNdsInIrq __attribute__((section(".dtcm"))) = 0;
volatile u8 gNdsInVblankWait __attribute__((section(".dtcm"))) = 0;
volatile u8 gNdsIoBusy __attribute__((section(".dtcm"))) = 0;

extern void nds_sub_map_vblank(void);
#ifdef DUAL_MODE
#define nds_sub_map_is_seamless_pause nds_sub_map_is_seamless_pause_impl
#endif

void nds_hal_set_engine(u8 engine)
{
    sNdsTargetEngine = engine ? 1u : 0u;
}

u8 nds_hal_get_engine(void)
{
    return sNdsTargetEngine;
}

void nds_main_screen_set_dim(u8 level)
{
    if (level > 16u)
        level = 16u;
    sMainDimTarget = level;
}

void nds_main_screen_set_dim_immediate(u8 level)
{
    if (level > 16u)
        level = 16u;
    sMainDimTarget = level;
    sMainDimCurrent = level;
    *(vu16 *)0x0400006Cu = level ? (u16)((2u << 14) | level) : 0u;
}

void nds_main_screen_set_undim_scanline(u16 y)
{
    if (y > 192u)
        y = 192u;
    sMainUndimScanline = y;
    nds_hal_update_hblank_irq();
}

extern u16 gMainGameMode;

static u8 sNdsMode3Bg3Active = 0u;
static u16 sNdsMode3GameMode = 0xFFFFu;

void nds_sub_screen_prepare_vram(void)
{
    u32 oldIme;

    sNdsMode3Bg3Active = 0u;
    sNdsMode3GameMode = 0xFFFFu;
    vramSetBankD(VRAM_D_SUB_SPRITE);
    if ((*(vu32 *)0x04000000u & 7u) == 3u)
        *(vu32 *)0x04000000u &= ~7u;

    oldIme = *(vu32 *)0x04000208u;
    *(vu32 *)0x04000208u = 0u;
    if (!sSubScreenEnabled || sSubFadeOutPendingOff)
    {
        sSubFadeOutPendingOff = 0u;
        sSubDimCurrent = 16u;
        sSubDimTarget = 16u;
        *(vu16 *)0x0400106Cu = (u16)((2u << 14) | 16u);
    }
    *(vu32 *)0x04000208u = oldIme;
}

void nds_mode3_set_active(u8 active)
{
    if (active)
    {
        sNdsMode3Bg3Active = 1u;
        sNdsMode3GameMode = gMainGameMode;
    }
    else
    {
        sNdsMode3Bg3Active = 0u;
        sNdsMode3GameMode = 0xFFFFu;
        nds_sub_screen_prepare_vram();
    }
}

static inline u8 nds_mode3_bg3_is_active(void)
{
    if (sNdsMode3Bg3Active && gMainGameMode != sNdsMode3GameMode)
        nds_mode3_set_active(0u);
    return (gMainGameMode == 2u || sNdsMode3Bg3Active) ? 1u : 0u;
}

void nds_sub_screen_set_enabled(u8 enabled)
{
    u32 oldIme;
    u8 needPowerOn = 0u;

    if (enabled)
    {
        vramSetBankD(VRAM_D_SUB_SPRITE);

        oldIme = *(vu32 *)0x04000208u;
        *(vu32 *)0x04000208u = 0u;
        sSubFadeOutPendingOff = 0u;
        sSubBacklightOffPending = 0u;
        if (!sSubScreenEnabled)
        {
            sSubDimCurrent = 16u;
            *(vu16 *)0x0400106Cu = (u16)((2u << 14) | 16u);
            sSubScreenEnabled = 1u;
            needPowerOn = 1u;
        }
        sSubDimTarget = 0u;
        *(vu32 *)0x04000208u = oldIme;

        if (needPowerOn)
        {
            powerOn(PM_BACKLIGHT_BOTTOM);
        }
    }
    else
    {
        oldIme = *(vu32 *)0x04000208u;
        *(vu32 *)0x04000208u = 0u;
        if (sSubScreenEnabled)
        {
            sSubFadeOutPendingOff = 1u;
            sSubDimTarget = 16u;
        }
        *(vu32 *)0x04000208u = oldIme;
    }
}

void nds_sub_screen_set_enabled_immediate(u8 enabled)
{
    u32 oldIme;

    if (enabled)
    {
        u8 needPowerOn = 0u;
        vramSetBankD(VRAM_D_SUB_SPRITE);

        oldIme = *(vu32 *)0x04000208u;
        *(vu32 *)0x04000208u = 0u;
        sSubFadeOutPendingOff = 0u;
        sSubBacklightOffPending = 0u;
        sSubDimCurrent = 0u;
        sSubDimTarget = 0u;
        *(vu16 *)0x0400106Cu = 0u; /* Sub Engine REG_MASTER_BRIGHT_SUB = normal */
        if (!sSubScreenEnabled)
        {
            sSubScreenEnabled = 1u;
            needPowerOn = 1u;
        }
        *(vu32 *)0x04000208u = oldIme;

        if (needPowerOn)
        {
            powerOn(PM_BACKLIGHT_BOTTOM);
        }
    }
    else
    {
        /* Keep Sub 2D engine in normal mode with all layers off + black backdrop + full dark master bright
         * so emulators (e.g. melonDS) show pure black instead of white, while powerOff(PM_BACKLIGHT_BOTTOM)
         * physically turns off the bottom screen backlight on real DS hardware. */
        oldIme = *(vu32 *)0x04000208u;
        *(vu32 *)0x04000208u = 0u;
        *(vu32 *)0x04001000u = (1u << 16);
        *(vu16 *)0x05000400u = 0u;
        *(vu16 *)0x0400106Cu = (u16)((2u << 14) | 16u);
        sSubDispcnt = 0u;
        sSubDimCurrent = 16u;
        sSubDimTarget = 16u;
        sSubFadeOutPendingOff = 0u;
        sSubBacklightOffPending = 0u;
        sSubScreenEnabled = 0u;
        *(vu32 *)0x04000208u = oldIme;

        powerOff(PM_BACKLIGHT_BOTTOM);
    }
}

u8 nds_sub_screen_is_enabled(void)
{
    return sSubScreenEnabled;
}

void nds_hal_claim_vram_d_for_title(void)
{
    nds_sub_screen_set_enabled_immediate(0u);
    vramSetBankD(VRAM_D_MAIN_BG_0x06020000);
}

static void __attribute__((noinline)) nds_sub_fade_vblank_step(void)
{
    u8 cur = sSubDimCurrent;
    u8 tgt = sSubDimTarget;

    if (cur != tgt)
    {
        if (cur < tgt)
            cur = (u8)((tgt - cur > (int)NDS_SUB_FADE_STEP) ? (cur + NDS_SUB_FADE_STEP) : tgt);
        else
            cur = (u8)((cur - tgt > (int)NDS_SUB_FADE_STEP) ? (cur - NDS_SUB_FADE_STEP) : tgt);
        sSubDimCurrent = cur;
    }

    if (cur >= 16u && sSubFadeOutPendingOff)
    {
        *(vu32 *)0x04001000u = (1u << 16);
        *(vu16 *)0x05000400u = 0u;
        *(vu16 *)0x0400106Cu = (u16)((2u << 14) | 16u);
        sSubDispcnt = 0u;
        sSubFadeOutPendingOff = 0u;
        sSubScreenEnabled = 0u;
        sSubBacklightOffPending = 1u;
    }
    else
    {
        *(vu16 *)0x0400106Cu = cur ? (u16)((2u << 14) | cur) : 0u;
    }
}

static void __attribute__((section(".itcm"))) nds_vblank_isr(void)
{
    u8 prevEngine = sNdsTargetEngine;
    sNdsTargetEngine = 0u;
    gNdsInIrq = 1;
    nds_hdma_vblank_reset();
    nds_audio_vblank_tick();

    /* Smoothly step Main Engine pause dimming (REG_MASTER_BRIGHT) and restore
     * full-frame brightness before scanline 0 (after any HBlank undim split). */
    if (sMainDimCurrent != sMainDimTarget)
    {
        if (sMainDimCurrent < sMainDimTarget)
            sMainDimCurrent++;
        else
            sMainDimCurrent--;
    }
    *(vu16 *)0x0400006Cu = sMainDimCurrent ? (u16)((2u << 14) | sMainDimCurrent) : 0u;

    /* Smoothly step Sub Engine fade-in / fade-out (REG_MASTER_BRIGHT_SUB) */
    if (sSubDimCurrent != sSubDimTarget || sSubFadeOutPendingOff)
    {
        nds_sub_fade_vblank_step();
    }

    if (!gNdsIoBusy && sGbaIme && (sGbaIe & 0x0001u))
    {
        CallbackCallVblank();
    }

    nds_sub_map_vblank();

    gNdsInIrq = 0;
    sNdsTargetEngine = prevEngine;
}

/* Upstream MZM state for viewport mode & bottom-screen debug display */
extern u8 gSubGameMode1;
extern u16 gFrameCounter16Bit;

extern u8 nds_sub_map_is_seamless_pause(void);

u8 __attribute__((section(".itcm"))) nds_hal_is_native_viewport(void)
{
    u16 mode = gMainGameMode;
    /* GM_INGAME (4), GM_DEMO (11), and seamless pause (Main still displays native 256x192 gameplay) */
    return (mode == 4u || mode == 11u || nds_sub_map_is_seamless_pause()) ? 1u : 0u;
}

static void __attribute__((section(".itcm"))) nds_hblank_isr(void)
{
    u16 vcount = *(vu16 *)0x04000006;
    u8 prevEngine = sNdsTargetEngine;

    sNdsTargetEngine = 0u;
    gNdsInIrq = 1;
    if (sMainUndimScanline < 192u && vcount < 192u &&
        (u16)(vcount + 1u) >= sMainUndimScanline)
    {
        *(vu16 *)0x0400006Cu = 0u;
    }
    if (nds_hal_is_native_viewport())
    {
        /* Native 256x192: vcount 262 loads line 0, vcount 0..190 loads lines 1..191 */
        if (vcount == 262u)
        {
            nds_hdma_hblank_step(0u);
        }
        else if (vcount < 191u)
        {
            nds_hdma_hblank_step((u16)(vcount + 1u));
        }

        if (vcount < 192u)
        {
            if (sGbaIme && (sGbaDispstat & (1u << 4)) && (sGbaIe & 0x0002u))
            {
                CallbackCallHblank();
            }
        }
    }
    else
    {
        /* Centered 240x160: NDS vcount 15..174 sets up GBA lines 0..159 (NDS 16..175) */
        if (vcount >= (NDS_SCREEN_OFFSET_Y - 1) && vcount < (NDS_SCREEN_OFFSET_Y - 1 + 160))
        {
            nds_hdma_hblank_step((u16)(vcount - (NDS_SCREEN_OFFSET_Y - 1)));
        }

        if (vcount >= NDS_SCREEN_OFFSET_Y && vcount < (NDS_SCREEN_OFFSET_Y + 160))
        {
            if (sGbaIme && (sGbaDispstat & (1u << 4)) && (sGbaIe & 0x0002u))
            {
                CallbackCallHblank();
            }
        }
    }
    gNdsInIrq = 0;
    sNdsTargetEngine = prevEngine;
}

void nds_hal_update_hblank_irq(void)
{
    if (nds_hdma_is_active() || sMainUndimScanline < 192u ||
        ((sGbaDispstat & (1u << 4)) && (sGbaIe & 0x0002u)))
        irqEnable(IRQ_HBLANK);
    else
        irqDisable(IRQ_HBLANK);
}

static u32 sNdsFrameCount __attribute__((section(".dtcm"))) = 0;

void nds_hal_init(const char *romPath)
{
#ifndef DUAL_MODE
    defaultExceptionHandler();
#endif

    /* Put Main 2D engine on Top screen, Sub engine on Bottom screen */
    lcdMainOnTop();
    sysSetBusOwners(true, true);

    /*
     * Dual-screen VRAM allocation:
     *   VRAM_A (128 KB): Main BG   (0x06000000) — Top Screen BG (64 KB GBA BG)
     *   VRAM_E ( 64 KB): Main OBJ  (0x06400000) — Top Screen OBJ (32 KB GBA OBJ)
     *   VRAM_C (128 KB): Sub BG    (0x06200000) — Bottom Screen BG (64 KB GBA BG)
     *   VRAM_D (128 KB): Sub OBJ   (0x06600000) — Bottom Screen OBJ (32 KB GBA OBJ)
     *                    (temporarily switched to Main BG 0x06020000 on Title Screen while Sub is off)
     *   VRAM_B (128 KB): Main BG   (0x06040000) — Title Screen Mode 3 BG3 upper half
     */
    vramSetBankA(VRAM_A_MAIN_BG_0x06000000);
    vramSetBankB(VRAM_B_MAIN_BG_0x06040000);
    vramSetBankC(VRAM_C_SUB_BG);
    vramSetBankD(VRAM_D_SUB_SPRITE);
    vramSetBankE(VRAM_E_MAIN_SPRITE);

    /* Clear Main & Sub BG/OBJ VRAM, Palettes, OAM */
    memset((void *)0x06000000, 0, 0x10000);
    memset((void *)0x06400000, 0, 0x8000);
    memset((void *)0x06200000, 0, 0x10000);
    memset((void *)0x06600000, 0, 0x8000);
    memset((void *)0x05000000, 0, 0x800);
    memset((void *)0x07000000, 0, 0x800);

    /* Start with Main Engine blanked in 2D mode, normal brightness; Sub Engine turned off */
    *(vu32 *)0x04000000 = (1u << 16) | (1u << 7);
    *(vu16 *)0x0400006C = 0; /* Main Engine REG_MASTER_BRIGHT = 0 */
    nds_sub_screen_set_enabled_immediate(0u);

#ifndef DUAL_MODE
    /* Initialize NitroFS VROM (Slot-1 primary, automatic DLDI fallback on flashcarts) */
    nds_vrom_init(romPath);

    /* Initialize Save Memory (Cartridge Flash/EEPROM on emulators, DLDI .sav on flashcarts) */
    nds_sram_init(romPath, (u8)nds_vrom_is_dldi());
#else
    (void)romPath;
    nds_sram_init(NULL, 0);
#endif

    /* Install VBlank & HBlank handlers via libnds */
    irqSet(IRQ_VBLANK, nds_vblank_isr);
    irqSet(IRQ_HBLANK, nds_hblank_isr);
    irqEnable(IRQ_VBLANK);
}

void nds_halt_vblank(void)
{
    nds_audio_pump();
    nds_sram_flush_pending();
    nds_audio_pump();
    gNdsInVblankWait = 1;
    swiWaitForVBlank();
    gNdsInVblankWait = 0;
    sNdsFrameCount++;

    if (sSubBacklightOffPending)
    {
        sSubBacklightOffPending = 0u;
        if (!sSubScreenEnabled)
            powerOff(PM_BACKLIGHT_BOTTOM);
    }
}

#ifdef DUAL_MODE
#define nds_translate_vram_ptr  nds_translate_vram_ptr_impl
#define nds_translate_vram_cptr nds_translate_vram_cptr_impl
#endif

void * __attribute__((section(".itcm"))) nds_translate_vram_ptr(void *ptr)
{
    u32 addr = (u32)ptr;
    if (sNdsTargetEngine)
    {
        if (addr >= 0x06000000u && addr < 0x06010000u)
            return (void *)(0x06200000u + (addr - 0x06000000u));
        if (addr >= 0x06010000u && addr < 0x06018000u)
            return (void *)(0x06600000u + (addr - 0x06010000u));
        if (addr >= 0x06400000u && addr < 0x06408000u)
            return (void *)(0x06600000u + (addr - 0x06400000u));
        if (addr >= 0x05000000u && addr < 0x05000400u)
            return (void *)(0x05000400u + (addr - 0x05000000u));
        if (addr >= 0x07000000u && addr < 0x07000400u)
            return (void *)(0x07000400u + (addr - 0x07000000u));
        return ptr;
    }
    if (addr >= 0x06010000u && addr < 0x06018000u)
        return (void *)(0x06400000u + (addr - 0x06010000u));
    return ptr;
}

const void * __attribute__((section(".itcm"))) nds_translate_vram_cptr(const void *ptr)
{
    u32 addr = (u32)ptr;
    if (sNdsTargetEngine)
    {
        if (addr >= 0x06000000u && addr < 0x06010000u)
            return (const void *)(0x06200000u + (addr - 0x06000000u));
        if (addr >= 0x06010000u && addr < 0x06018000u)
            return (const void *)(0x06600000u + (addr - 0x06010000u));
        if (addr >= 0x06400000u && addr < 0x06408000u)
            return (const void *)(0x06600000u + (addr - 0x06400000u));
        if (addr >= 0x05000000u && addr < 0x05000400u)
            return (const void *)(0x05000400u + (addr - 0x05000000u));
        if (addr >= 0x07000000u && addr < 0x07000400u)
            return (const void *)(0x07000400u + (addr - 0x07000000u));
        return ptr;
    }
    if (addr >= 0x06010000u && addr < 0x06018000u)
        return (const void *)(0x06400000u + (addr - 0x06010000u));
    return ptr;
}

static u16 __attribute__((section(".itcm"))) offset_win_h(u16 val)
{
    if (val == 0)
        return 0;
    u32 left = ((val >> 8) & 0xFFu) + NDS_SCREEN_OFFSET_X;
    u32 right = val & 0xFFu;
    if (left > 255u)
        left = 255u;
    if (right == 0)
        right = 240u + NDS_SCREEN_OFFSET_X;
    else
    {
        right += NDS_SCREEN_OFFSET_X;
        if (right > 255u)
            right = 255u;
    }
    return (u16)((left << 8) | right);
}

static u16 __attribute__((section(".itcm"))) offset_win_v(u16 val)
{
    if (val == 0)
        return 0;
    u32 top = ((val >> 8) & 0xFFu) + NDS_SCREEN_OFFSET_Y;
    u32 bottom = (val & 0xFFu) + NDS_SCREEN_OFFSET_Y;
    if (top > 192) top = 192;
    if (bottom > 192) bottom = 192;
    return (u16)((top << 8) | bottom);
}

u16 __attribute__((section(".itcm"))) nds_io_write16(void *addr, u16 val)
{
    u32 a = (u32)addr;

    if (a < 0x04000000u || a >= 0x04000400u)
    {
        *(vu16 *)nds_translate_vram_ptr(addr) = val;
        return val;
    }

    if (sNdsTargetEngine && (a == 0x04000000u || (a >= 0x04000008u && a <= 0x04000056u)))
    {
        u32 sub = a + 0x1000u;
        switch (a)
        {
            case 0x04000000u: /* REG_DISPCNT -> REG_DISPCNT_SUB */
            {
                sSubDispcnt = val;
                u32 nds_cnt = ((u32)val & 0xFF87u) | (1u << 16);
                if (val & (1u << 6)) /* GBA DCNT_OBJ_1D -> NDS DISPLAY_SPR_1D (bit 4) */
                    nds_cnt |= (1u << 4);
                *(vu32 *)0x04001000u = nds_cnt;
                break;
            }
            case 0x04000010u: sSubBgHofs[0] = val; *(vu16 *)sub = (u16)(val - NDS_SCREEN_OFFSET_X); break;
            case 0x04000012u: sSubBgVofs[0] = val; *(vu16 *)sub = (u16)(val - NDS_SCREEN_OFFSET_Y); break;
            case 0x04000014u: sSubBgHofs[1] = val; *(vu16 *)sub = (u16)(val - NDS_SCREEN_OFFSET_X); break;
            case 0x04000016u: sSubBgVofs[1] = val; *(vu16 *)sub = (u16)(val - NDS_SCREEN_OFFSET_Y); break;
            case 0x04000018u: sSubBgHofs[2] = val; *(vu16 *)sub = (u16)(val - NDS_SCREEN_OFFSET_X); break;
            case 0x0400001Au: sSubBgVofs[2] = val; *(vu16 *)sub = (u16)(val - NDS_SCREEN_OFFSET_Y); break;
            case 0x0400001Cu: sSubBgHofs[3] = val; *(vu16 *)sub = (u16)(val - NDS_SCREEN_OFFSET_X); break;
            case 0x0400001Eu: sSubBgVofs[3] = val; *(vu16 *)sub = (u16)(val - NDS_SCREEN_OFFSET_Y); break;
            case 0x04000040u: sSubWin0H = val; *(vu16 *)sub = offset_win_h(val); break;
            case 0x04000042u: sSubWin1H = val; *(vu16 *)sub = offset_win_h(val); break;
            case 0x04000044u: sSubWin0V = val; *(vu16 *)sub = offset_win_v(val); break;
            case 0x04000046u: sSubWin1V = val; *(vu16 *)sub = offset_win_v(val); break;
            default:
                *(vu16 *)sub = val;
                break;
        }
        return val;
    }

    switch (a)
    {
        case 0x04000000u: /* REG_DISPCNT */
        {
            sGbaDispcnt = val;
            u32 nds_cnt = ((u32)val & 0xFF87u) | (1u << 16);
            if (val & (1u << 6)) /* GBA DCNT_OBJ_1D -> NDS DISPLAY_SPR_1D (bit 4) */
                nds_cnt |= (1u << 4);
            /* On Title Screen (GM_TITLE == 2) or active Mode 3 scene, use NDS Mode 3 so BG3 is 8bpp bitmap in VRAM_D+B */
            if (nds_mode3_bg3_is_active() && (nds_cnt & 7u) == 0u && (nds_cnt & (1u << 11)))
                nds_cnt |= 3u;
            *(vu32 *)0x04000000u = nds_cnt;
            break;
        }
        case 0x04000004u: /* REG_DISPSTAT */
            sGbaDispstat = val;
            nds_hal_update_hblank_irq();
            break;

        case 0x04000010u: sGbaBgHofs[0] = val; *(vu16 *)a = nds_hal_is_native_viewport() ? val : (u16)(val - NDS_SCREEN_OFFSET_X); break;
        case 0x04000012u: sGbaBgVofs[0] = val; *(vu16 *)a = nds_hal_is_native_viewport() ? val : (u16)(val - NDS_SCREEN_OFFSET_Y); break;
        case 0x04000014u: sGbaBgHofs[1] = val; *(vu16 *)a = nds_hal_is_native_viewport() ? val : (u16)(val - NDS_SCREEN_OFFSET_X); break;
        case 0x04000016u: sGbaBgVofs[1] = val; *(vu16 *)a = nds_hal_is_native_viewport() ? val : (u16)(val - NDS_SCREEN_OFFSET_Y); break;
        case 0x04000018u: sGbaBgHofs[2] = val; *(vu16 *)a = nds_hal_is_native_viewport() ? val : (u16)(val - NDS_SCREEN_OFFSET_X); break;
        case 0x0400001Au: sGbaBgVofs[2] = val; *(vu16 *)a = nds_hal_is_native_viewport() ? val : (u16)(val - NDS_SCREEN_OFFSET_Y); break;
        case 0x0400001Cu:
            sGbaBgHofs[3] = val;
            if (nds_mode3_bg3_is_active())
            {
                *(vs16 *)0x04000030u = 0x0100;
                *(vs16 *)0x04000032u = 0x0000;
                *(vs16 *)0x04000034u = 0x0000;
                *(vs16 *)0x04000036u = 0x0100;
                *(vs32 *)0x04000038u = (s32)((u32)(val & 0x1FFu) << 8);
            }
            else
            {
                *(vu16 *)a = nds_hal_is_native_viewport() ? val : (u16)(val - NDS_SCREEN_OFFSET_X);
            }
            break;
        case 0x0400001Eu:
            sGbaBgVofs[3] = val;
            if (nds_mode3_bg3_is_active())
            {
                *(vs32 *)0x0400003Cu = (s32)((u32)(val & 0x1FFu) << 8);
            }
            else
            {
                *(vu16 *)a = nds_hal_is_native_viewport() ? val : (u16)(val - NDS_SCREEN_OFFSET_Y);
            }
            break;

        case 0x04000040u: sGbaWin0H = val; *(vu16 *)a = nds_hal_is_native_viewport() ? val : offset_win_h(val); break;
        case 0x04000042u: sGbaWin1H = val; *(vu16 *)a = nds_hal_is_native_viewport() ? val : offset_win_h(val); break;
        case 0x04000044u: sGbaWin0V = val; *(vu16 *)a = nds_hal_is_native_viewport() ? val : offset_win_v(val); break;
        case 0x04000046u: sGbaWin1V = val; *(vu16 *)a = nds_hal_is_native_viewport() ? val : offset_win_v(val); break;

        case 0x04000200u: /* REG_IE */
            sGbaIe = val;
            nds_hal_update_hblank_irq();
            break;
        case 0x04000202u: /* REG_IF */
            sGbaIf &= (u16)~val;
            break;
        case 0x04000204u: /* REG_WAITCNT */
            sGbaWaitcnt = val;
            break;
        case 0x04000208u: /* REG_IME */
            sGbaIme = val & 1u;
            break;

        default:
            /* Pass through BGxCNT, BG2 affine, WININ/WINOUT, MOSAIC, BLDCNT/BLDALPHA/BLDY */
            if (a <= 0x04000056u)
            {
                *(vu16 *)a = val;
            }
            else if (a >= 0x04000060u && a <= 0x04000084u)
            {
                nds_audio_psg_write(a, val, 0);
            }
            /* Ignore other GBA-only DMA/timer/SIO registers to protect NDS hardware */
            break;
    }

    return val;
}

u8 nds_io_write8(void *addr, u8 val)
{
    u32 a = (u32)addr;
    if (a < 0x04000000u || a >= 0x04000400u)
    {
        *(vu8 *)nds_translate_vram_ptr(addr) = val;
        return val;
    }

    if (a <= 0x04000056u)
    {
        if (sNdsTargetEngine && (a <= 0x04000001u || a >= 0x04000008u))
        {
            if (a == 0x04000000u)
                nds_io_write16((void *)0x04000000u, (sSubDispcnt & 0xFF00u) | val);
            else if (a == 0x04000001u)
                nds_io_write16((void *)0x04000000u, (sSubDispcnt & 0x00FFu) | ((u16)val << 8));
            else
                *(vu8 *)(a + 0x1000u) = val;
            return val;
        }
        if (a == 0x04000000u)
            nds_io_write16((void *)0x04000000u, (sGbaDispcnt & 0xFF00u) | val);
        else if (a == 0x04000001u)
            nds_io_write16((void *)0x04000000u, (sGbaDispcnt & 0x00FFu) | ((u16)val << 8));
        else
            *(vu8 *)a = val;
    }
    else if (a >= 0x04000060u && a <= 0x04000084u)
    {
        nds_audio_psg_write(a, val, 1);
    }

    return val;
}

u32 nds_io_write32(void *addr, u32 val)
{
    u32 a = (u32)addr;
    if (a < 0x04000000u || a >= 0x04000400u)
    {
        *(vu32 *)nds_translate_vram_ptr(addr) = val;
        return val;
    }

    nds_io_write16(addr, (u16)(val & 0xFFFFu));
    nds_io_write16((u8 *)addr + 2, (u16)(val >> 16));
    return val;
}

u64 nds_io_write64(void *addr, u64 val)
{
    *(vu64 *)nds_translate_vram_ptr(addr) = val;
    return val;
}

u16 __attribute__((section(".itcm"))) nds_io_read16(const void *addr)
{
    u32 a = (u32)addr;
    if (a < 0x04000000u || a >= 0x04000400u)
        return *(const vu16 *)nds_translate_vram_cptr(addr);

    if (sNdsTargetEngine && (a == 0x04000000u || (a >= 0x04000008u && a <= 0x04000056u)))
    {
        if (a == 0x04000000u)
            return sSubDispcnt;
        return *(vu16 *)(a + 0x1000u);
    }

    switch (a)
    {
        case 0x04000000u: return sGbaDispcnt;
        case 0x04000004u: return (sGbaDispstat & 0xFFF8u) | (*(vu16 *)0x04000004u & 0x0007u);
        case 0x04000006u:
        {
            if (!gNdsInIrq)
                nds_audio_pump();
            u16 v = *(vu16 *)0x04000006u;
            if (nds_hal_is_native_viewport())
                return v;
            return (v < NDS_SCREEN_OFFSET_Y) ? 0 : (u16)(v - NDS_SCREEN_OFFSET_Y);
        }
        case 0x04000130u: /* REG_KEYINPUT: exact 1:1 match (active-low) */
        {
            u16 keys = *(vu16 *)0x04000130u;
#ifdef NDS_AUTOTEST
            /* Automated input script to navigate Language -> Intro -> Title -> File Select -> New Game */
            if (sNdsFrameCount > 30 && (sNdsFrameCount % 45u) < 4u)
                keys &= ~(1u << 0); /* KEY_A */
            else if (sNdsFrameCount > 90 && (sNdsFrameCount % 60u) < 4u)
                keys &= ~(1u << 3); /* KEY_START */
#endif
            return keys;
        }
        case 0x04000200u: return sGbaIe;
        case 0x04000202u: return sGbaIf;
        case 0x04000204u: return sGbaWaitcnt;
        case 0x04000208u: return sGbaIme;
        default:
            if (a <= 0x04000056u)
                return *(vu16 *)a;
            return 0;
    }
}

u8 nds_io_read8(const void *addr)
{
    u32 a = (u32)addr;
    if (a < 0x04000000u || a >= 0x04000400u)
        return *(const vu8 *)nds_translate_vram_cptr(addr);

    if (a == 0x04000006u)
        return (u8)nds_io_read16(addr);

    if (a <= 0x04000056u)
    {
        if (sNdsTargetEngine && (a <= 0x04000001u || a >= 0x04000008u))
        {
            if (a == 0x04000000u)
                return (u8)(sSubDispcnt & 0xFFu);
            if (a == 0x04000001u)
                return (u8)(sSubDispcnt >> 8);
            return *(vu8 *)(a + 0x1000u);
        }
        return *(vu8 *)a;
    }
    return 0;
}

u32 nds_io_read32(const void *addr)
{
    u32 a = (u32)addr;
    if (a < 0x04000000u || a >= 0x04000400u)
        return *(const vu32 *)nds_translate_vram_cptr(addr);

    return (u32)nds_io_read16(addr) | ((u32)nds_io_read16((const u8 *)addr + 2) << 16);
}

u64 nds_io_read64(const void *addr)
{
    return *(const vu64 *)nds_translate_vram_cptr(addr);
}

#ifdef DUAL_MODE
u8 nds_hal_is_y_pressed_impl(void)
{
    return (DUAL_IPC->ext_keys & (1u << 1)) == 0 ? 1 : 0;
}
#else
u8 nds_hal_is_y_pressed(void)
{
    scanKeys();
    return (keysCurrent() & KEY_Y) ? 1 : 0;
}
#endif
