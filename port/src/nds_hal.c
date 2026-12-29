#include <nds.h>
#include <stdio.h>
#include <string.h>
#ifndef DUAL_MODE
#include <fat.h>
#include <fcntl.h>
#include <unistd.h>
#endif
#ifdef DUAL_MODE
#include "dual_ipc.h"
#endif

#ifndef DUAL_MODE
/* Virtual GBA RAM buffers allocated in NDS Main RAM (gNdsIwram is placed by linker script) */
u8 gNdsEwram[256 * 1024] __attribute__((aligned(4)));
u8 gNdsSram[32 * 1024]   __attribute__((aligned(32)));
#endif

#define NDS_SCREEN_OFFSET_X 8
#define NDS_SCREEN_OFFSET_Y 16
#define NDS_BORDER_OAM_COUNT        14u
#define NDS_CUSTOM_BORDER_OAM_COUNT 26u
#define NDS_ENGINE_MAIN 0u
#define NDS_ENGINE_SUB  1u

void nds_hal_release_vram_d_to_sub_sprite(void);
u16 nds_io_write16(void *addr, u16 val);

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
extern unsigned int nds_vrom_dldi_patched(void);
extern const char *nds_vrom_get_rom_path(void);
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
#ifndef DUAL_MODE
static u16 sGbaWinIn __attribute__((section(".dtcm"))) = 0;
static u16 sGbaWinOut __attribute__((section(".dtcm"))) = 0;
static u16 sGbaBldcnt __attribute__((section(".dtcm"))) = 0;
static u8 sBorderWinActive __attribute__((section(".dtcm"))) = 0;
#endif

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
static volatile u8 sSubPendingVblankDim __attribute__((section(".dtcm"))) = 0xFFu;
static volatile u8 sSubPendingVblankOff __attribute__((section(".dtcm"))) = 0;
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

#ifndef DUAL_MODE
u8 nds_hal_is_engine_custom(u8 engine);
#endif

void nds_main_title_set_fade(u8 level)
{
    if (level > 16u)
        level = 16u;
#ifndef DUAL_MODE
    if (nds_hal_is_engine_custom(NDS_ENGINE_MAIN))
    {
        u8 prev = sNdsTargetEngine;
        sNdsTargetEngine = NDS_ENGINE_MAIN;
        nds_main_screen_set_dim_immediate(0u);
        nds_io_write16((void *)0x04000050u, level ? 0x00FFu : 0x0000u);
        *(vu16 *)0x04000054u = level;
        sNdsTargetEngine = prev;
        return;
    }
#endif
    nds_main_screen_set_dim_immediate(level);
}

void nds_main_screen_set_undim_scanline(u16 y)
{
    if (y > 192u)
        y = 192u;
    sMainUndimScanline = y;
    nds_hal_update_hblank_irq();
}

extern u16 gMainGameMode;
extern u8 gNdsFileSelectOnSub;
extern u8 gNdsTopScreenMode;
extern u8 gNdsTouchScreenMode;

static u8 sNdsMode3Bg3Active = 0u;
static u16 sNdsMode3GameMode = 0xFFFFu;
static u8 sVramDClaimedForMain __attribute__((section(".dtcm"))) = 0u;

#ifndef DUAL_MODE
/* Custom 15-bit 256x192 border bitmaps packed as 26 1D bitmap sprites (21,504 bytes = 0x5400 each):
 *   0.. 7: Top bar    (8 x 32x16 = 8192 bytes, tileNum 288 + i*8)
 *   8..15: Bottom bar (8 x 32x16 = 8192 bytes, tileNum 352 + (i-8)*8)
 *  16..20: Left bar   (5 x  8x32 = 2560 bytes, tileNum 416 + (i-16)*4)
 *  21..25: Right bar  (5 x  8x32 = 2560 bytes, tileNum 436 + (i-21)*4)
 */
#define NDS_CUSTOM_BORDER_PIXELS (8u * 32u * 16u * 2u + 5u * 8u * 32u * 2u)
#define NDS_CUSTOM_BORDER_BYTES  (NDS_CUSTOM_BORDER_PIXELS * 2u)
/* Store Touch custom border (21 KB) in unused VRAM_H_LCD (32 KB @ 0x06898000),
 * and Top custom border (21 KB) directly in Main OBJ VRAM_E (0x06409000) -> 0 bytes of Main RAM BSS! */
#define NDS_CUSTOM_TOUCH_STORE   ((u16 *)0x06898000u)
static u8 sCustomTopLoaded = 0u;
static u8 sCustomTouchLoaded = 0u;

static u16 bmp_read_le16(const u8 *p)
{
    return (u16)((u16)p[0] | ((u16)p[1] << 8));
}

static u32 bmp_read_le32(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

static int open_custom_bmp(const char *romPath, const char *suffix)
{
    static const char * const sPrefixes[4] = {
        "mzm_nds", "/mzm_nds", "fat:/mzm_nds", "sd:/mzm_nds"
    };
    char pathBuf[256];
    size_t slen = strlen(suffix);
    u32 i;
    int fd;

    if (romPath != NULL && romPath[0] != '\0')
    {
        size_t len = strlen(romPath);
        if (len >= 4 && romPath[len - 4] == '.' &&
            (romPath[len - 3] == 'n' || romPath[len - 3] == 'N') &&
            (romPath[len - 2] == 'd' || romPath[len - 2] == 'D') &&
            (romPath[len - 1] == 's' || romPath[len - 1] == 'S'))
        {
            len -= 4;
        }
        if (len + slen < sizeof(pathBuf))
        {
            memcpy(pathBuf, romPath, len);
            memcpy(pathBuf + len, suffix, slen + 1);
            fd = open(pathBuf, O_RDONLY);
            if (fd >= 0)
                return fd;
        }
    }

    for (i = 0; i < 4; i++)
    {
        size_t plen = strlen(sPrefixes[i]);
        memcpy(pathBuf, sPrefixes[i], plen);
        memcpy(pathBuf + plen, suffix, slen + 1);
        fd = open(pathBuf, O_RDONLY);
        if (fd >= 0)
            return fd;
    }
    return -1;
}

static u8 nds_load_custom_border_bmp(const char *romPath, const char *suffix, u16 *dst)
{
    u8 hdr[70];
    u16 rowBuf[256];
    u32 bfOffBits, biSize, biCompression;
    s32 biWidth, biHeight;
    u16 biPlanes, biBitCount;
    u8 fmt = 0u; /* 0 = X1R5G5B5 (standard 15-bit BMP), 1 = X1B5G5R5, 2 = RGB565 */
    u32 rowIdx;
    int fd;

    fd = open_custom_bmp(romPath, suffix);
    if (fd < 0)
        return 0u;

    memset(hdr, 0, sizeof(hdr));
    if (read(fd, hdr, sizeof(hdr)) < 54)
    {
        close(fd);
        return 0u;
    }

    if (hdr[0] != 'B' || hdr[1] != 'M')
    {
        close(fd);
        return 0u;
    }

    bfOffBits     = bmp_read_le32(hdr + 10);
    biSize        = bmp_read_le32(hdr + 14);
    biWidth       = (s32)bmp_read_le32(hdr + 18);
    biHeight      = (s32)bmp_read_le32(hdr + 22);
    biPlanes      = bmp_read_le16(hdr + 26);
    biBitCount    = bmp_read_le16(hdr + 28);
    biCompression = bmp_read_le32(hdr + 30);

    if (biSize < 40u || biWidth != 256 || (biHeight != 192 && biHeight != -192) ||
        biPlanes != 1u || biBitCount != 16u)
    {
        close(fd);
        return 0u;
    }

    if (biCompression == 0u)
    {
        fmt = 0u;
    }
    else if (biCompression == 3u)
    {
        u32 rMask = bmp_read_le32(hdr + 54);
        u32 gMask = bmp_read_le32(hdr + 58);
        u32 bMask = bmp_read_le32(hdr + 62);
        if (rMask == 0x7C00u && gMask == 0x03E0u && bMask == 0x001Fu)
            fmt = 0u;
        else if (rMask == 0x001Fu && gMask == 0x03E0u && bMask == 0x7C00u)
            fmt = 1u;
        else if (rMask == 0xF800u && gMask == 0x07E0u && bMask == 0x001Fu)
            fmt = 2u;
        else
        {
            close(fd);
            return 0u;
        }
    }
    else
    {
        close(fd);
        return 0u;
    }

    if (lseek(fd, (off_t)bfOffBits, SEEK_SET) != (off_t)bfOffBits)
    {
        close(fd);
        return 0u;
    }

    for (rowIdx = 0; rowIdx < 192u; rowIdx++)
    {
        u32 got = 0u;
        u32 sy = (biHeight > 0) ? (191u - rowIdx) : rowIdx;
        u32 x;

        while (got < sizeof(rowBuf))
        {
            ssize_t n = read(fd, (u8 *)rowBuf + got, sizeof(rowBuf) - got);
            if (n <= 0)
            {
                close(fd);
                return 0u;
            }
            got += (u32)n;
        }

        if (sy < 16u || sy >= 176u)
        {
            u32 baseOff = (sy < 16u) ? 0u : 4096u;
            u32 ly = (sy < 16u) ? sy : (sy - 176u);
            for (x = 0; x < 256u; x++)
            {
                u16 raw = rowBuf[x];
                u16 ndsPx;
                if (fmt == 0u)
                    ndsPx = (u16)(0x8000u | ((raw & 0x001Fu) << 10) | (raw & 0x03E0u) | ((raw >> 10) & 0x001Fu));
                else if (fmt == 1u)
                    ndsPx = (u16)(0x8000u | (raw & 0x7FFFu));
                else
                    ndsPx = (u16)(0x8000u | ((raw & 0x001Fu) << 10) | ((raw >> 1) & 0x03E0u) | ((raw >> 11) & 0x001Fu));
                dst[baseOff + (x >> 5) * 512u + ly * 32u + (x & 31u)] = ndsPx;
            }
        }
        else
        {
            u32 relY = sy - 16u;
            u32 seg = relY >> 5;
            u32 ly = relY & 31u;
            for (x = 0; x < 8u; x++)
            {
                u16 rawL = rowBuf[x];
                u16 rawR = rowBuf[248u + x];
                u16 pxL, pxR;
                if (fmt == 0u)
                {
                    pxL = (u16)(0x8000u | ((rawL & 0x001Fu) << 10) | (rawL & 0x03E0u) | ((rawL >> 10) & 0x001Fu));
                    pxR = (u16)(0x8000u | ((rawR & 0x001Fu) << 10) | (rawR & 0x03E0u) | ((rawR >> 10) & 0x001Fu));
                }
                else if (fmt == 1u)
                {
                    pxL = (u16)(0x8000u | (rawL & 0x7FFFu));
                    pxR = (u16)(0x8000u | (rawR & 0x7FFFu));
                }
                else
                {
                    pxL = (u16)(0x8000u | ((rawL & 0x001Fu) << 10) | ((rawL >> 1) & 0x03E0u) | ((rawL >> 11) & 0x001Fu));
                    pxR = (u16)(0x8000u | ((rawR & 0x001Fu) << 10) | ((rawR >> 1) & 0x03E0u) | ((rawR >> 11) & 0x001Fu));
                }
                dst[8192u + seg * 256u + ly * 8u + x] = pxL;
                dst[9472u + seg * 256u + ly * 8u + x] = pxR;
            }
        }
    }

    close(fd);
    return 1u;
}

static void nds_custom_border_upload_vram(u32 vramAddr, const u16 *src)
{
    const u32 *s32 = (const u32 *)src;
    vu32 *d32 = (vu32 *)vramAddr;
    u32 i;
    for (i = 0; i < (NDS_CUSTOM_BORDER_BYTES / 4u); i++)
        d32[i] = s32[i];
}

static void nds_custom_border_init(const char *romPath)
{
    if (!nds_vrom_is_dldi())
    {
        if (!nds_vrom_dldi_patched() || !fatInit(4, true))
            return;
    }

    vramSetBankH(VRAM_H_LCD);

    sCustomTopLoaded = nds_load_custom_border_bmp(romPath, ".top.bmp", (u16 *)0x06409000u);

    sCustomTouchLoaded = nds_load_custom_border_bmp(romPath, ".touch.bmp", NDS_CUSTOM_TOUCH_STORE);
    if (sCustomTouchLoaded)
        nds_custom_border_upload_vram(0x06609000u, NDS_CUSTOM_TOUCH_STORE);
}

u8 nds_custom_border_is_loaded(u8 engine)
{
    return engine ? sCustomTouchLoaded : sCustomTopLoaded;
}

void nds_custom_border_render_sub_bg3(u16 *vramDst)
{
    const u16 *src = NDS_CUSTOM_TOUCH_STORE;
    u32 y, x;
    /* Clear center 240x160 to 0x0000 (transparent) and unpack 26 custom border sprites into 256x192 BG3 */
    for (y = 0; y < 16u; y++)
    {
        for (x = 0; x < 256u; x++)
            vramDst[y * 256u + x] = src[(x >> 5) * 512u + y * 32u + (x & 31u)];
    }
    for (y = 16u; y < 176u; y++)
    {
        u32 relY = y - 16u;
        u32 seg = relY >> 5;
        u32 ly = relY & 31u;
        for (x = 0; x < 8u; x++)
            vramDst[y * 256u + x] = src[8192u + seg * 256u + ly * 8u + x];
        for (x = 8u; x < 248u; x++)
            vramDst[y * 256u + x] = 0u;
        for (x = 0; x < 8u; x++)
            vramDst[y * 256u + 248u + x] = src[9472u + seg * 256u + ly * 8u + x];
    }
    for (y = 176u; y < 192u; y++)
    {
        u32 ly = y - 176u;
        for (x = 0; x < 256u; x++)
            vramDst[y * 256u + x] = src[4096u + (x >> 5) * 512u + ly * 32u + (x & 31u)];
    }
}
#endif

u8 nds_hal_is_engine_custom(u8 engine)
{
#ifndef DUAL_MODE
    if (engine)
        return (gNdsTouchScreenMode == 3u && sCustomTouchLoaded) ? 1u : 0u;
    return (gNdsTopScreenMode == 2u && sCustomTopLoaded) ? 1u : 0u;
#else
    (void)engine;
    return 0u;
#endif
}

u8 nds_hal_is_engine_gba(u8 engine)
{
    if (engine)
        return (gNdsTouchScreenMode == 1u || gNdsTouchScreenMode == 3u) ? 1u : 0u;
    return (gNdsTopScreenMode != 0u) ? 1u : 0u;
}

u32 nds_border_oam_count(u8 engine)
{
    if (!nds_hal_is_engine_gba(engine))
        return 0u;
    if (nds_hal_is_engine_custom(engine) && !(engine && sVramDClaimedForMain))
        return NDS_CUSTOM_BORDER_OAM_COUNT;
    return NDS_BORDER_OAM_COUNT;
}

#ifdef DUAL_MODE
u8 nds_hal_is_current_engine_wide_impl(void)
#else
u8 nds_hal_is_current_engine_wide(void)
#endif
{
    return nds_hal_is_engine_gba(sNdsTargetEngine) ? 0u : 1u;
}

u8 nds_hal_is_vram_d_claimed(void)
{
    return sVramDClaimedForMain;
}

static void nds_border_fill_vram(u32 vramAddr)
{
    vu32 *dst = (vu32 *)vramAddr;
    u32 i;
    /* 4096 bytes = 64x32 or 32x64 16-bit direct color bitmap of 0x8000 (opaque pure black) */
    for (i = 0; i < (4096u / 4u); i++)
        dst[i] = 0x80008000u;
}

/* 14 high-priority pure black 1D Bitmap OBJs covering 256x192 outside centered 240x160 [8..247]x[16..175]:
 *  0.. 3: Top bar    (64x32 at y=240/-16, x=0,64,128,192 -> covers y=0..15, x=0..255)
 *  4.. 7: Bottom bar (64x32 at y=176,     x=0,64,128,192 -> covers y=176..191, x=0..255)
 *  8..10: Left bar   (32x64 at x=488/-24, y=16,80,144    -> covers x=0..7, y=16..175)
 * 11..13: Right bar  (32x64 at x=248,     y=16,80,144    -> covers x=248..255, y=16..175)
 */
static const u16 sNdsBorderOamAttr01[NDS_BORDER_OAM_COUNT][2] = {
    { 0x4C00u | 240u, 0xC000u |   0u },
    { 0x4C00u | 240u, 0xC000u |  64u },
    { 0x4C00u | 240u, 0xC000u | 128u },
    { 0x4C00u | 240u, 0xC000u | 192u },
    { 0x4C00u | 176u, 0xC000u |   0u },
    { 0x4C00u | 176u, 0xC000u |  64u },
    { 0x4C00u | 176u, 0xC000u | 128u },
    { 0x4C00u | 176u, 0xC000u | 192u },
    { 0x8C00u |  16u, 0xC000u | 488u },
    { 0x8C00u |  80u, 0xC000u | 488u },
    { 0x8C00u | 144u, 0xC000u | 488u },
    { 0x8C00u |  16u, 0xC000u | 248u },
    { 0x8C00u |  80u, 0xC000u | 248u },
    { 0x8C00u | 144u, 0xC000u | 248u },
};

#ifndef DUAL_MODE
static const u16 sNdsCustomBorderOam[NDS_CUSTOM_BORDER_OAM_COUNT][3] = {
    /* Top bar: 8 x 32x16 (Horizontal, size 2) at y=0, x=0..224, tileNum=288..344 */
    { 0x4C00u |   0u, 0x8000u |   0u, 0xF000u | 288u },
    { 0x4C00u |   0u, 0x8000u |  32u, 0xF000u | 296u },
    { 0x4C00u |   0u, 0x8000u |  64u, 0xF000u | 304u },
    { 0x4C00u |   0u, 0x8000u |  96u, 0xF000u | 312u },
    { 0x4C00u |   0u, 0x8000u | 128u, 0xF000u | 320u },
    { 0x4C00u |   0u, 0x8000u | 160u, 0xF000u | 328u },
    { 0x4C00u |   0u, 0x8000u | 192u, 0xF000u | 336u },
    { 0x4C00u |   0u, 0x8000u | 224u, 0xF000u | 344u },
    /* Bottom bar: 8 x 32x16 (Horizontal, size 2) at y=176, x=0..224, tileNum=352..408 */
    { 0x4C00u | 176u, 0x8000u |   0u, 0xF000u | 352u },
    { 0x4C00u | 176u, 0x8000u |  32u, 0xF000u | 360u },
    { 0x4C00u | 176u, 0x8000u |  64u, 0xF000u | 368u },
    { 0x4C00u | 176u, 0x8000u |  96u, 0xF000u | 376u },
    { 0x4C00u | 176u, 0x8000u | 128u, 0xF000u | 384u },
    { 0x4C00u | 176u, 0x8000u | 160u, 0xF000u | 392u },
    { 0x4C00u | 176u, 0x8000u | 192u, 0xF000u | 400u },
    { 0x4C00u | 176u, 0x8000u | 224u, 0xF000u | 408u },
    /* Left bar: 5 x 8x32 (Vertical, size 1) at x=0, y=16..144, tileNum=416..432 */
    { 0x8C00u |  16u, 0x4000u |   0u, 0xF000u | 416u },
    { 0x8C00u |  48u, 0x4000u |   0u, 0xF000u | 420u },
    { 0x8C00u |  80u, 0x4000u |   0u, 0xF000u | 424u },
    { 0x8C00u | 112u, 0x4000u |   0u, 0xF000u | 428u },
    { 0x8C00u | 144u, 0x4000u |   0u, 0xF000u | 432u },
    /* Right bar: 5 x 8x32 (Vertical, size 1) at x=248, y=16..144, tileNum=436..452 */
    { 0x8C00u |  16u, 0x4000u | 248u, 0xF000u | 436u },
    { 0x8C00u |  48u, 0x4000u | 248u, 0xF000u | 440u },
    { 0x8C00u |  80u, 0x4000u | 248u, 0xF000u | 444u },
    { 0x8C00u | 112u, 0x4000u | 248u, 0xF000u | 448u },
    { 0x8C00u | 144u, 0x4000u | 248u, 0xF000u | 452u },
};
#endif

void nds_border_write_oam(vu16 *oamDst, u8 isSub, u8 hideGameSprites)
{
    u32 count;
    u32 i;

#ifndef DUAL_MODE
    if (nds_hal_is_engine_custom(isSub) && !(isSub && sVramDClaimedForMain))
    {
        count = NDS_CUSTOM_BORDER_OAM_COUNT;
        for (i = 0; i < count; i++)
        {
            oamDst[i * 4u + 0u] = sNdsCustomBorderOam[i][0];
            oamDst[i * 4u + 1u] = sNdsCustomBorderOam[i][1];
            oamDst[i * 4u + 2u] = sNdsCustomBorderOam[i][2];
        }
    }
    else
#endif
    {
        /* Priority 0, Alpha 15 (16/16 opaque), 1D Bitmap tileNum: 0 in VRAM_I (if VRAM_D claimed on Sub), else 256 (0x8000) */
        u16 attr2 = (u16)(0xF000u | ((isSub && sVramDClaimedForMain) ? 0u : 256u));
        count = NDS_BORDER_OAM_COUNT;
        for (i = 0; i < count; i++)
        {
            oamDst[i * 4u + 0u] = sNdsBorderOamAttr01[i][0];
            oamDst[i * 4u + 1u] = sNdsBorderOamAttr01[i][1];
            oamDst[i * 4u + 2u] = attr2;
        }
    }

    if (hideGameSprites)
    {
        for (i = count; i < 128u; i++)
            oamDst[i * 4u + 0u] = 0x0200u;
    }
}

void nds_hal_refresh_border(u8 engine)
{
    u8 prev = sNdsTargetEngine;
    sNdsTargetEngine = engine;
    nds_io_write16((void *)0x04000000u, engine ? sSubDispcnt : sGbaDispcnt);
    sNdsTargetEngine = prev;
}

void nds_sub_screen_prepare_vram(void)
{
    u32 oldIme;

    sNdsMode3Bg3Active = 0u;
    sNdsMode3GameMode = 0xFFFFu;
    nds_hal_release_vram_d_to_sub_sprite();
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

static u8 __attribute__((noinline)) nds_mode3_bg3_is_active(void)
{
    if (sNdsMode3Bg3Active && gMainGameMode != sNdsMode3GameMode)
    {
        if (!((sNdsMode3GameMode == 2u && gMainGameMode == 3u && gNdsFileSelectOnSub) ||
              (sNdsMode3GameMode == 3u && gMainGameMode == 2u)))
            nds_mode3_set_active(0u);
    }
    return (gMainGameMode == 2u || sNdsMode3Bg3Active) ? 1u : 0u;
}

static void __attribute__((noinline)) nds_sub_screen_set_enabled_internal(u8 enabled, u8 claimSubSprite, u8 keepDim)
{
    u32 oldIme;
    u8 needPowerOn = 0u;

    if (enabled)
    {
        if (claimSubSprite)
            nds_hal_release_vram_d_to_sub_sprite();

        oldIme = *(vu32 *)0x04000208u;
        *(vu32 *)0x04000208u = 0u;
        sSubFadeOutPendingOff = 0u;
        sSubBacklightOffPending = 0u;
        sSubPendingVblankDim = 0xFFu;
        sSubPendingVblankOff = 0u;
        if (!sSubScreenEnabled)
        {
            sSubDimCurrent = 16u;
            *(vu16 *)0x0400106Cu = (u16)((2u << 14) | 16u);
            sSubScreenEnabled = 1u;
            needPowerOn = 1u;
        }
        sSubDimTarget = keepDim ? sSubDimCurrent : 0u;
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
            sSubPendingVblankDim = 0xFFu;
            sSubPendingVblankOff = 0u;
            sSubFadeOutPendingOff = 1u;
            sSubDimTarget = 16u;
        }
        *(vu32 *)0x04000208u = oldIme;
    }
}

void nds_sub_screen_set_enabled(u8 enabled)
{
    nds_sub_screen_set_enabled_internal(enabled, 1u, 0u);
}

void nds_sub_screen_set_enabled_bg_only(u8 enabled)
{
    nds_sub_screen_set_enabled_internal(enabled, 0u, 0u);
}

void nds_sub_screen_set_enabled_immediate(u8 enabled)
{
    u32 oldIme;

    if (enabled)
    {
        u8 needPowerOn = 0u;
        nds_hal_release_vram_d_to_sub_sprite();

        oldIme = *(vu32 *)0x04000208u;
        *(vu32 *)0x04000208u = 0u;
        sSubFadeOutPendingOff = 0u;
        sSubBacklightOffPending = 0u;
        sSubPendingVblankDim = 0xFFu;
        sSubPendingVblankOff = 0u;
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
        sSubPendingVblankDim = 0xFFu;
        sSubPendingVblankOff = 0u;
        sSubScreenEnabled = 0u;
        *(vu32 *)0x04000208u = oldIme;

        powerOff(PM_BACKLIGHT_BOTTOM);
    }
}

u8 nds_sub_screen_is_enabled(void)
{
    return sSubScreenEnabled;
}

void nds_sub_screen_enable_keep_dim(void)
{
    nds_sub_screen_set_enabled_internal(1u, 1u, 1u);
}

void nds_sub_screen_enable_bg_only_keep_dim(void)
{
    nds_sub_screen_set_enabled_internal(1u, 0u, 1u);
}

void nds_sub_screen_set_dim_immediate(u8 level)
{
    u32 oldIme;

    if (level > 16u)
        level = 16u;

    oldIme = *(vu32 *)0x04000208u;
    *(vu32 *)0x04000208u = 0u;
    sSubFadeOutPendingOff = 0u;
    sSubPendingVblankDim = 0xFFu;
    sSubPendingVblankOff = 0u;
    sSubDimCurrent = level;
    sSubDimTarget = level;
    *(vu16 *)0x0400106Cu = level ? (u16)((2u << 14) | level) : 0u;
    *(vu32 *)0x04000208u = oldIme;
}

void nds_sub_screen_queue_dim_vblank(u8 level)
{
    u32 oldIme;

    if (level > 16u)
        level = 16u;

    oldIme = *(vu32 *)0x04000208u;
    *(vu32 *)0x04000208u = 0u;
    sSubFadeOutPendingOff = 0u;
    sSubPendingVblankDim = level;
    sSubPendingVblankOff = 0u;
    *(vu32 *)0x04000208u = oldIme;
}

void nds_sub_screen_queue_off_vblank(void)
{
    u32 oldIme;

    oldIme = *(vu32 *)0x04000208u;
    *(vu32 *)0x04000208u = 0u;
    sSubFadeOutPendingOff = 0u;
    sSubPendingVblankDim = 16u;
    sSubPendingVblankOff = 1u;
    *(vu32 *)0x04000208u = oldIme;
}

u8 nds_sub_screen_get_dim(void)
{
    return sSubDimCurrent;
}

u8 nds_sub_screen_is_fading_out(void)
{
    return sSubFadeOutPendingOff;
}

void nds_hal_claim_vram_d_for_title(void)
{
    /* Only disable Sub screen if it is using Sub OBJ (VRAM_D); BG-only Chozo screen in VRAM_C can stay active. */
    if (sSubScreenEnabled && (sSubDispcnt & (1u << 12)))
        nds_sub_screen_set_enabled_immediate(0u);
    vramSetBankD(VRAM_D_MAIN_BG_0x06020000);
    sVramDClaimedForMain = 1u;
    /* Map VRAM_I (16 KB) to Sub Sprite 0x06600000 so Sub Engine GBA border sprites remain available during BG-only Chozo screen */
    vramSetBankI(VRAM_I_SUB_SPRITE);
    nds_border_fill_vram(0x06600000u);
    if (sSubScreenEnabled && nds_hal_is_engine_gba(NDS_ENGINE_SUB))
        nds_border_write_oam((vu16 *)0x07000400u, 1u, 1u);
}

void nds_hal_release_vram_d_to_sub_sprite(void)
{
    vramSetBankI(VRAM_I_LCD);
    vramSetBankD(VRAM_D_SUB_SPRITE);
    sVramDClaimedForMain = 0u;
    nds_border_fill_vram(0x06608000u);
#ifndef DUAL_MODE
    if (sCustomTouchLoaded)
        nds_custom_border_upload_vram(0x06609000u, NDS_CUSTOM_TOUCH_STORE);
#endif
    if (sSubScreenEnabled && nds_hal_is_engine_gba(NDS_ENGINE_SUB))
        nds_border_write_oam((vu16 *)0x07000400u, 1u, !(sSubDispcnt & (1u << 12)));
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

    if (sSubPendingVblankDim != 0xFFu)
    {
        if (sSubPendingVblankOff)
        {
            *(vu32 *)0x04001000u = (1u << 16);
            *(vu16 *)0x05000400u = 0u;
            *(vu16 *)0x0400106Cu = (u16)((2u << 14) | 16u);
            sSubDispcnt = 0u;
            sSubDimCurrent = 16u;
            sSubDimTarget = 16u;
            sSubFadeOutPendingOff = 0u;
            sSubScreenEnabled = 0u;
            sSubBacklightOffPending = 1u;
        }
        else
        {
            u8 lvl = sSubPendingVblankDim;
            sSubDimCurrent = lvl;
            sSubDimTarget = lvl;
            *(vu16 *)0x0400106Cu = lvl ? (u16)((2u << 14) | lvl) : 0u;
        }
        sSubPendingVblankDim = 0xFFu;
        sSubPendingVblankOff = 0u;
    }

    nds_sub_map_vblank();

    gNdsInIrq = 0;
    sNdsTargetEngine = prevEngine;
}

/* Upstream MZM state for viewport mode & bottom-screen debug display */
extern u8 gSubGameMode1;
extern u8 gSubGameModeStage;
extern s8 gCurrentCutscene;
extern u16 gFrameCounter16Bit;

extern u8 nds_sub_map_is_seamless_pause(void);

u8 __attribute__((section(".itcm"), noinline)) nds_hal_is_native_viewport(void)
{
    u16 mode = gMainGameMode;
    /* GM_INGAME (4), GM_DEMO (11), seamless pause (Main still displays native 256x192 gameplay),
     * and GM_CUTSCENE (10) pre-init fade-out (stages 0..1 still display the in-game frame,
     * except CUTSCENE_COULD_I_SURVIVE (3) which transitions directly from GM_TOURIAN_ESCAPE) */
    return (mode == 4u || mode == 11u || nds_sub_map_is_seamless_pause() ||
            (mode == 10u && gSubGameModeStage < 2u && gCurrentCutscene != 3)) ? 1u : 0u;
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

        if ((gMainGameMode == 7u && (vcount == 262u || vcount < 192u)) ||
            (vcount >= NDS_SCREEN_OFFSET_Y && vcount < (NDS_SCREEN_OFFSET_Y + 160)))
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

    /* Populate opaque pure-black 1D Bitmap OBJ tiles in unused upper OBJ VRAM for GBA-mode border masking */
    nds_border_fill_vram(0x06408000u);
    nds_border_fill_vram(0x06608000u);

    /* Start with Main Engine blanked in 2D mode, normal brightness; Sub Engine turned off */
    *(vu32 *)0x04000000 = (1u << 16) | (1u << 7);
    *(vu16 *)0x0400006C = 0; /* Main Engine REG_MASTER_BRIGHT = 0 */
    nds_sub_screen_set_enabled_immediate(0u);

#ifndef DUAL_MODE
    /* Initialize NitroFS VROM (DLDI first when DLDI-patched, Slot-1 0xB7 primary on emulators) */
    nds_vrom_init(romPath);
    {
        const char *resolvedPath = nds_vrom_get_rom_path();
        if (resolvedPath == NULL)
            resolvedPath = romPath;

        /* Initialize Save Memory (Cartridge Flash/EEPROM on emulators, DLDI .sav on flashcarts) */
        nds_sram_init(resolvedPath, (u8)nds_vrom_is_dldi());

        /* Load optional custom 15-bit 256x192 border BMPs (<romname>.top.bmp / <romname>.touch.bmp) */
        nds_custom_border_init(resolvedPath);
    }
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

static u16 __attribute__((noinline)) offset_win_h(u16 val)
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

static u16 __attribute__((noinline)) offset_win_v(u16 val)
{
    if (val == 0)
        return 0;
    u32 top = ((val >> 8) & 0xFFu) + NDS_SCREEN_OFFSET_Y;
    u32 bottom = (val & 0xFFu) + NDS_SCREEN_OFFSET_Y;
    if (top > 192) top = 192;
    if (bottom > 192) bottom = 192;
    return (u16)((top << 8) | bottom);
}

#ifdef DUAL_MODE
#define NDS_NON_ITCM static inline
#else
#define NDS_NON_ITCM static __attribute__((noinline))
#endif

static inline u32 nds_dispcnt_apply_border(u32 nds_cnt, u16 val, u8 engine)
{
    if (nds_hal_is_engine_gba(engine))
    {
        nds_cnt |= (1u << 6) | (1u << 12); /* DISPLAY_SPR_1D_BMP + DCNT_OBJ */
        if (val & 0x0080u) /* DCNT_BLANK: keep border visible, hide BGs/game sprites */
            nds_cnt &= ~((1u << 7) | 0x0F00u);
        if ((val & 0x0080u) || !(val & (1u << 12)))
            nds_border_write_oam(engine ? (vu16 *)0x07000400u : (vu16 *)0x07000000u, engine, 1u);
    }
    return nds_cnt;
}

NDS_NON_ITCM void nds_apply_sub_dispcnt(u16 val)
{
    sSubDispcnt = val;
    u32 nds_cnt = ((u32)val & 0xFF87u) | (1u << 16);
    if ((nds_cnt & 7u) == 1u) /* GBA Mode 1 (BG2 affine) -> NDS Mode 2 */
        nds_cnt = (nds_cnt & ~7u) | 2u;
    if (val & (1u << 6)) /* GBA DCNT_OBJ_1D -> NDS DISPLAY_SPR_1D (bit 4) */
        nds_cnt |= (1u << 4);
    nds_cnt = nds_dispcnt_apply_border(nds_cnt, val, NDS_ENGINE_SUB);
    *(vu32 *)0x04001000u = nds_cnt;
}

NDS_NON_ITCM void nds_apply_main_border_regs(void)
{
    u16 val = sGbaDispcnt;
    u32 nds_cnt = ((u32)val & 0xFF87u) | (1u << 16);
    if ((nds_cnt & 7u) == 1u) /* GBA Mode 1 (BG2 affine) -> NDS Mode 2 */
        nds_cnt = (nds_cnt & ~7u) | 2u;

    if (val & (1u << 6)) /* GBA DCNT_OBJ_1D -> NDS DISPLAY_SPR_1D (bit 4) */
        nds_cnt |= (1u << 4);

    /* On Title Screen (GM_TITLE == 2) or active Mode 3 scene, use NDS Mode 3 so BG3 is 8bpp bitmap in VRAM_D+B */
    if (nds_mode3_bg3_is_active() && (nds_cnt & 7u) == 0u && (nds_cnt & (1u << 11)))
        nds_cnt |= 3u;

    nds_cnt = nds_dispcnt_apply_border(nds_cnt, val, NDS_ENGINE_MAIN);

#ifndef DUAL_MODE
    if (nds_hal_is_engine_custom(NDS_ENGINE_MAIN))
    {
        u8 isBrightnessFadeWithObj = ((sGbaBldcnt & 0x00C0u) >= 0x0080u) && (sGbaBldcnt & 0x0010u);
        u8 gameUsesWin = (val & 0xE000u) != 0u;

        if (isBrightnessFadeWithObj && !gameUsesWin)
        {
            /* Keep color effects inside 240x160 [8..247]x[16..175] via WIN0 so the outer custom border never fades */
            nds_cnt |= (1u << 13); /* DCNT_WIN0 */
            *(vu16 *)0x04000040u = 0x08F8u;
            *(vu16 *)0x04000044u = 0x10B0u;
            *(vu16 *)0x04000048u = (u16)((sGbaWinIn & 0xFF00u) | 0x003Fu);
            *(vu16 *)0x0400004Au = (u16)((sGbaWinOut & 0xFF00u) | 0x001Fu);
            *(vu16 *)0x04000050u = sGbaBldcnt;
            sBorderWinActive = 1u;
        }
        else
        {
            if (sBorderWinActive)
            {
                *(vu16 *)0x04000040u = nds_hal_is_native_viewport() ? sGbaWin0H : offset_win_h(sGbaWin0H);
                *(vu16 *)0x04000044u = nds_hal_is_native_viewport() ? sGbaWin0V : offset_win_v(sGbaWin0V);
                *(vu16 *)0x04000048u = sGbaWinIn;
                *(vu16 *)0x0400004Au = sGbaWinOut;
                sBorderWinActive = 0u;
            }

            if (isBrightnessFadeWithObj && (!(val & (1u << 12)) || (val & 0x0080u)))
                *(vu16 *)0x04000050u = (u16)(sGbaBldcnt & ~0x0010u);
            else
                *(vu16 *)0x04000050u = sGbaBldcnt;
        }
    }
    else if (sBorderWinActive)
    {
        *(vu16 *)0x04000040u = nds_hal_is_native_viewport() ? sGbaWin0H : offset_win_h(sGbaWin0H);
        *(vu16 *)0x04000044u = nds_hal_is_native_viewport() ? sGbaWin0V : offset_win_v(sGbaWin0V);
        *(vu16 *)0x04000048u = sGbaWinIn;
        *(vu16 *)0x0400004Au = sGbaWinOut;
        *(vu16 *)0x04000050u = sGbaBldcnt;
        sBorderWinActive = 0u;
    }
#endif

    *(vu32 *)0x04000000u = nds_cnt;
}

NDS_NON_ITCM void nds_io_write16_win_bld(u32 a, u16 val)
{
    switch (a)
    {
        case 0x04000040u:
            sGbaWin0H = val;
#ifndef DUAL_MODE
            if (!sBorderWinActive)
#endif
                *(vu16 *)a = nds_hal_is_native_viewport() ? val : offset_win_h(val);
            break;
        case 0x04000042u: sGbaWin1H = val; *(vu16 *)a = nds_hal_is_native_viewport() ? val : offset_win_h(val); break;
        case 0x04000044u:
            sGbaWin0V = val;
#ifndef DUAL_MODE
            if (!sBorderWinActive)
#endif
                *(vu16 *)a = nds_hal_is_native_viewport() ? val : offset_win_v(val);
            break;
        case 0x04000046u: sGbaWin1V = val; *(vu16 *)a = nds_hal_is_native_viewport() ? val : offset_win_v(val); break;
#ifndef DUAL_MODE
        case 0x04000048u:
            sGbaWinIn = val;
            *(vu16 *)a = sBorderWinActive ? (u16)((val & 0xFF00u) | 0x003Fu) : val;
            break;
        case 0x0400004Au:
            sGbaWinOut = val;
            *(vu16 *)a = sBorderWinActive ? (u16)((val & 0xFF00u) | 0x001Fu) : val;
            break;
        case 0x04000050u:
            sGbaBldcnt = val;
            if (nds_hal_is_engine_custom(NDS_ENGINE_MAIN))
                nds_apply_main_border_regs();
            else
                *(vu16 *)a = val;
            break;
#endif
    }
}

NDS_NON_ITCM u16 nds_sub_io_write16(u32 a, u16 val)
{
    u32 sub = a + 0x1000u;
    switch (a)
    {
        case 0x04000000u: /* REG_DISPCNT -> REG_DISPCNT_SUB */
            nds_apply_sub_dispcnt(val);
            break;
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

u16 __attribute__((section(".itcm"))) nds_io_write16(void *addr, u16 val)
{
    u32 a = (u32)addr;

    if (a < 0x04000000u || a >= 0x04000400u)
    {
        *(vu16 *)nds_translate_vram_ptr(addr) = val;
        return val;
    }

    if (sNdsTargetEngine && (a == 0x04000000u || (a >= 0x04000008u && a <= 0x04000056u)))
        return nds_sub_io_write16(a, val);

    switch (a)
    {
        case 0x04000000u: /* REG_DISPCNT */
        {
            sGbaDispcnt = val;
            nds_apply_main_border_regs();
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

        case 0x04000040u:
        case 0x04000042u:
        case 0x04000044u:
        case 0x04000046u:
#ifndef DUAL_MODE
        case 0x04000048u:
        case 0x0400004Au:
        case 0x04000050u:
#endif
            nds_io_write16_win_bld(a, val);
            break;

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
#ifndef DUAL_MODE
        else if (a == 0x04000048u)
            nds_io_write16((void *)0x04000048u, (sGbaWinIn & 0xFF00u) | val);
        else if (a == 0x04000049u)
            nds_io_write16((void *)0x04000048u, (sGbaWinIn & 0x00FFu) | ((u16)val << 8));
        else if (a == 0x0400004Au)
            nds_io_write16((void *)0x0400004Au, (sGbaWinOut & 0xFF00u) | val);
        else if (a == 0x0400004Bu)
            nds_io_write16((void *)0x0400004Au, (sGbaWinOut & 0x00FFu) | ((u16)val << 8));
        else if (a == 0x04000050u)
            nds_io_write16((void *)0x04000050u, (sGbaBldcnt & 0xFF00u) | val);
        else if (a == 0x04000051u)
            nds_io_write16((void *)0x04000050u, (sGbaBldcnt & 0x00FFu) | ((u16)val << 8));
#endif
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
#ifndef DUAL_MODE
        case 0x04000048u: return sGbaWinIn;
        case 0x0400004Au: return sGbaWinOut;
        case 0x04000050u: return sGbaBldcnt;
#endif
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
#ifndef DUAL_MODE
        if (a == 0x04000048u)
            return (u8)(sGbaWinIn & 0xFFu);
        if (a == 0x04000049u)
            return (u8)(sGbaWinIn >> 8);
        if (a == 0x0400004Au)
            return (u8)(sGbaWinOut & 0xFFu);
        if (a == 0x0400004Bu)
            return (u8)(sGbaWinOut >> 8);
        if (a == 0x04000050u)
            return (u8)(sGbaBldcnt & 0xFFu);
        if (a == 0x04000051u)
            return (u8)(sGbaBldcnt >> 8);
#endif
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
