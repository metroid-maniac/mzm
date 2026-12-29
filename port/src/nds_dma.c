#include "nds_hal.h"
#include <nds_vrom.h>
#include "dma.h"
#include "gba/dma.h"
#include "gba/memory.h"

#include <string.h>

/* Linker symbols for MZM hot IWRAM globals placed in DTCM */
extern u8 __mzm_dtcm_start[];
extern u8 __mzm_dtcm_end[];
extern volatile u8 gNdsInIrq;

/* HBlank DMA0 state in DTCM (runs 160x/frame in HBlank ISR) */
static boolu8 sHdmaActive __attribute__((section(".dtcm"))) = FALSE;
static const u8 *sHdmaSrc __attribute__((section(".dtcm"))) = NULL;
static void *sHdmaDst __attribute__((section(".dtcm"))) = NULL;
static u32 sHdmaCount __attribute__((section(".dtcm"))) = 0;
static u8 sHdmaBitSize __attribute__((section(".dtcm"))) = 16;

boolu8 nds_hdma_is_active(void)
{
    return sHdmaActive;
}

void nds_hdma_vblank_reset(void)
{
    /* Nothing extra needed; each scanline indexes directly by gba_line */
}

void nds_hdma_hblank_step(u16 line)
{
    u16 maxLines = nds_hal_is_native_viewport() ? NDS_SCREEN_HEIGHT : 160u;
    if (!sHdmaActive || !sHdmaSrc || !sHdmaDst || line >= maxLines)
        return;

    if (sHdmaBitSize == 32)
    {
        const u32 *src32 = (const u32 *)sHdmaSrc + (line * sHdmaCount);
        u32 i;
        for (i = 0; i < sHdmaCount; i++)
            nds_io_write32((u8 *)sHdmaDst + i * 4, src32[i]);
    }
    else
    {
        const u16 *src16 = (const u16 *)sHdmaSrc + (line * sHdmaCount);
        u32 i;
        for (i = 0; i < sHdmaCount; i++)
            nds_io_write16((u8 *)sHdmaDst + i * 2, src16[i]);
    }
}

/* GBA/NDS OBJ dimensions indexed by [shape (attr0 bits 14-15)][size (attr1 bits 14-15)] */
static const u8 sOamWidth[4][4] = {
    {  8, 16, 32, 64 }, /* Square */
    { 16, 32, 32, 64 }, /* Wide */
    {  8,  8, 16, 32 }, /* Tall */
    {  8,  8,  8,  8 }, /* Prohibited */
};

static const u8 sOamHeight[4][4] = {
    {  8, 16, 32, 64 }, /* Square */
    {  8,  8, 16, 32 }, /* Wide */
    { 16, 32, 32, 64 }, /* Tall */
    {  8,  8,  8,  8 }, /* Prohibited */
};

void nds_oam_copy(const void *src, u32 byteLen)
{
    const u16 *s = (const u16 *)src;
    u8 isSub = nds_hal_get_engine();
    vu16 *d = isSub ? (vu16 *)0x07000400u : (vu16 *)OAM_BASE;
    u32 numEntries = byteLen / 8;
    u32 i;
    u8 nativeViewport = isSub ? 0u : nds_hal_is_native_viewport();
    u32 dstOffset = nds_border_oam_count(isSub);
    u32 gameCount;

    if (numEntries > 128)
        numEntries = 128;

    if (dstOffset > 0u)
    {
        nds_border_write_oam(d, isSub, 0u);
        for (i = 0; i < dstOffset && i < numEntries; i++)
            d[i * 4 + 3] = s[i * 4 + 3];
    }

    gameCount = (numEntries > dstOffset) ? (numEntries - dstOffset) : 0u;

    for (i = 0; i < gameCount; i++)
    {
        u16 attr0 = s[i * 4 + 0];
        u16 attr1 = s[i * 4 + 1];
        u16 attr2 = s[i * 4 + 2];
        u32 dstIdx = i + dstOffset;
        u16 aff   = s[dstIdx * 4 + 3];

        u16 objMode = attr0 & 0x0300u;

        if (objMode == 0x0200u)
        {
            /* Already disabled */
        }
        else if (nativeViewport)
        {
            u16 y = attr0 & 0x00FFu;
            u16 x = attr1 & 0x01FFu;
            u32 shape = (attr0 >> 14) & 3u;
            u32 size  = (attr1 >> 14) & 3u;
            u32 w = sOamWidth[shape][size];
            u32 h = sOamHeight[shape][size];

            if (objMode == 0x0300u)
            {
                w <<= 1;
                h <<= 1;
            }

            /*
             * Hide unused OAM entries parked by ResetFreeOam() at (x=255, y=255)
             * as well as sprites completely outside [0, 256) x [0, 192).
             */
            if ((x == 255u && y == 255u) ||
                (y >= 192u && (y + h) <= 256u) ||
                (x >= 256u && (x + w) <= 512u))
            {
                attr0 = (attr0 & ~0x0300u) | 0x0200u;
            }
        }
        else
        {
            u16 y = attr0 & 0x00FFu;
            u16 x = attr1 & 0x01FFu;
            u32 shape = (attr0 >> 14) & 3u;
            u32 size  = (attr1 >> 14) & 3u;
            u32 w = sOamWidth[shape][size];
            u32 h = sOamHeight[shape][size];

            if (objMode == 0x0300u) /* Affine double-size */
            {
                w <<= 1;
                h <<= 1;
            }

            /*
             * Hide unused OAM entries parked by ResetFreeOam() at (x=255, y=255),
             * then offset into NDS [0, 256) x [0, 192) and hide only if completely
             * outside the NDS screen (so expanded 256x192 visor/intro OAMs in the
             * outer 8px/16px margins remain visible!).
             */
            if (x == 255u && y == 255u)
            {
                attr0 = (attr0 & ~0x0300u) | 0x0200u;
            }
            else
            {
                u16 newY = (u16)((y + NDS_SCREEN_OFFSET_Y) & 0x00FFu);
                u16 newX = (u16)((x + NDS_SCREEN_OFFSET_X) & 0x01FFu);
                if ((newY >= 192u && (newY + h) <= 256u) ||
                    (newX >= 256u && (newX + w) <= 512u))
                {
                    attr0 = (attr0 & ~0x0300u) | 0x0200u;
                }
                else
                {
                    attr0 = (attr0 & 0xFF00u) | newY;
                    attr1 = (attr1 & 0xFE00u) | newX;
                }
            }
        }

        d[dstIdx * 4 + 0] = attr0;
        d[dstIdx * 4 + 1] = attr1;
        d[dstIdx * 4 + 2] = attr2;
        d[dstIdx * 4 + 3] = aff;
    }
}

static void __attribute__((noinline)) copy_chunk(const void *src, void *dst, u32 len, u8 bitSize)
{
    u32 dAddr = (u32)dst;

    /* Route DMA transfers targeting GBA I/O registers through the HAL translation layer */
    if (dAddr >= 0x04000000u && dAddr < 0x04000400u)
    {
        if (nds_is_vrom(src))
        {
            static u8 buf[64];
            u32 sAddr = (u32)src;
            u8 *d = (u8 *)dst;
            while (len > 0)
            {
                u32 chunk = len > sizeof(buf) ? sizeof(buf) : len;
                nds_vrom_read(sAddr, buf, chunk);
                if (bitSize == 32 && (chunk & 3) == 0)
                {
                    const u32 *s32 = (const u32 *)buf;
                    u32 i, n = chunk >> 2;
                    for (i = 0; i < n; i++)
                        nds_io_write32(d + i * 4, s32[i]);
                }
                else
                {
                    const u16 *s16 = (const u16 *)buf;
                    u32 i, n = chunk >> 1;
                    for (i = 0; i < n; i++)
                        nds_io_write16(d + i * 2, s16[i]);
                }
                sAddr += chunk;
                d += chunk;
                len -= chunk;
            }
        }
        else
        {
            src = nds_translate_vram_cptr(src);
            if (bitSize == 32 && (len & 3) == 0 && (((u32)src & 3) == 0))
            {
                const u32 *s32 = (const u32 *)src;
                u32 i, n = len >> 2;
                for (i = 0; i < n; i++)
                    nds_io_write32((u8 *)dst + i * 4, s32[i]);
            }
            else
            {
                const u16 *s16 = (const u16 *)src;
                u32 i, n = len >> 1;
                for (i = 0; i < n; i++)
                    nds_io_write16((u8 *)dst + i * 2, s16[i]);
            }
        }
        return;
    }

    /* Intercept OAM transfers to apply 240x160 -> 256x192 centering */
    if (dAddr == (u32)OAM_BASE)
    {
        if (nds_is_vrom(src))
        {
            static u8 tmp[OAM_SIZE];
            u32 clen = len > OAM_SIZE ? OAM_SIZE : len;
            nds_vrom_read((u32)src, tmp, clen);
            nds_oam_copy(tmp, clen);
        }
        else
        {
            nds_oam_copy(src, len);
        }
        return;
    }

    /* Split transfers crossing GBA BG VRAM (0x06000000..0x0600FFFF) -> OBJ VRAM (0x06010000+) */
    if (dAddr >= 0x06000000u && dAddr < 0x06010000u && (dAddr + len) > 0x06010000u)
    {
        u32 first = 0x06010000u - dAddr;
        copy_chunk(src, dst, first, bitSize);
        copy_chunk((const u8 *)src + first, (void *)0x06010000u, len - first, bitSize);
        return;
    }

    dst = nds_translate_vram_ptr(dst);

    if (nds_is_vrom(src))
    {
        /* Read from NitroFS VROM cache in 512-byte chunks and write 16/32-bit safe for VRAM */
        static u8 bufs[2][512];
        u8 *buf = bufs[gNdsInIrq];
        u32 sAddr = (u32)src;
        u8 *d = (u8 *)dst;
        while (len > 0)
        {
            u32 chunk = len > 512u ? 512u : len;
            nds_vrom_read(sAddr, buf, chunk);
            if (bitSize == 32 && (chunk & 3) == 0 && (((u32)d & 3) == 0))
            {
                const u32 *s32 = (const u32 *)buf;
                vu32 *d32 = (vu32 *)d;
                u32 n = chunk >> 2;
                while (n--) *d32++ = *s32++;
            }
            else
            {
                const u16 *s16 = (const u16 *)buf;
                vu16 *d16 = (vu16 *)d;
                u32 n = chunk >> 1;
                while (n--) *d16++ = *s16++;
            }
            sAddr += chunk;
            d += chunk;
            len -= chunk;
            nds_audio_pump();
        }
        return;
    }

    src = nds_translate_vram_cptr(src);

    if (bitSize == 32 && (len & 3) == 0 && (((u32)src & 3) == 0) && (((u32)dst & 3) == 0))
    {
        const u32 *s32 = (const u32 *)src;
        vu32 *d32 = (vu32 *)dst;
        u32 n = len >> 2;
        while (n--) *d32++ = *s32++;
    }
    else
    {
        const u16 *s16 = (const u16 *)src;
        vu16 *d16 = (vu16 *)dst;
        u32 n = len >> 1;
        while (n--) *d16++ = *s16++;
    }
}

static void __attribute__((noinline)) fill_chunk(u32 value, void *dst, u32 len, u8 bitSize)
{
    u32 dAddr = (u32)dst;

    /* When init_game / soft_reset wipes IWRAM_BASE, also clear MZM globals relocated to DTCM */
    if (dst == (void *)IWRAM_BASE && value == 0 && len >= 0x4000u)
    {
        u32 dtcmLen = (u32)(__mzm_dtcm_end - __mzm_dtcm_start);
        if (dtcmLen > 0)
            memset(__mzm_dtcm_start, 0, dtcmLen);
    }

    /* Preserve border OAM entries when game clears/fills OAM */
    if (dAddr >= (u32)OAM_BASE && dAddr < (u32)OAM_BASE + OAM_SIZE)
    {
        u8 isSub = nds_hal_get_engine();
        if (nds_border_oam_count(isSub) > 0u)
        {
            vu16 *d = isSub ? (vu16 *)0x07000400u : (vu16 *)OAM_BASE;
            nds_border_write_oam(d, isSub, 1u);
            return;
        }
    }

    /* Split fills crossing GBA BG VRAM -> OBJ VRAM */
    if (dAddr >= 0x06000000u && dAddr < 0x06010000u && (dAddr + len) > 0x06010000u)
    {
        u32 first = 0x06010000u - dAddr;
        fill_chunk(value, dst, first, bitSize);
        fill_chunk(value, (void *)0x06010000u, len - first, bitSize);
        return;
    }

    dst = nds_translate_vram_ptr(dst);

    if (bitSize == 32 && (len & 3) == 0 && (((u32)dst & 3) == 0))
    {
        vu32 *d32 = (vu32 *)dst;
        u32 n = len >> 2;
        while (n--) *d32++ = value;
    }
    else
    {
        vu16 *d16 = (vu16 *)dst;
        u16 v16 = (u16)value;
        u32 n = len >> 1;
        while (n--) *d16++ = v16;
    }
}

#ifdef DUAL_MODE
void nds_DmaTransfer(u8 channel, const void *src, void *dst, u32 len, u8 bitSize)
#else
void DmaTransfer(u8 channel, const void *src, void *dst, u32 len, u8 bitSize)
#endif
{
    const u8 *s = (const u8 *)src;
    u8 *d = (u8 *)dst;
    u32 step;
    (void)channel;
    if (len == 0)
        return;
    step = (!gNdsInIrq && !nds_is_vrom(src)) ? 2048u : len;
    while (len > 0u)
    {
        u32 chunk = len > step ? step : len;
        copy_chunk(s, d, chunk, bitSize);
        s += chunk;
        d += chunk;
        len -= chunk;
        nds_audio_pump();
    }
}

#ifdef DUAL_MODE
void nds_BitFill(u8 channel, u32 value, void *dst, u32 len, u8 bitSize)
#else
void BitFill(u8 channel, u32 value, void *dst, u32 len, u8 bitSize)
#endif
{
    (void)channel;
    if (len == 0)
        return;
    fill_chunk(value, dst, len, bitSize);
    nds_audio_pump();
}

void nds_dma_set(u8 channel, const void *src, void *dst, u32 cnt)
{
    u16 cntHi = (u16)(cnt >> 16);
    u32 count = cnt & 0xFFFFu;
    u8 bitSize = (cntHi & DMA_32BIT) ? 32 : 16;

    if (channel == 0)
    {
        if (!(cntHi & DMA_ENABLE))
        {
            if (sHdmaActive)
            {
                sHdmaActive = FALSE;
                nds_hal_update_hblank_irq();
            }
            return;
        }
        if ((cntHi & DMA_START_MASK) == DMA_START_HBLANK)
        {
            sHdmaSrc = (const u8 *)src;
            sHdmaDst = dst;
            sHdmaCount = count ? count : 1;
            sHdmaBitSize = bitSize;
            if (!sHdmaActive)
            {
                sHdmaActive = TRUE;
                nds_hal_update_hblank_irq();
            }
            return;
        }
        if (sHdmaActive)
        {
            sHdmaActive = FALSE;
            nds_hal_update_hblank_irq();
        }
    }

    if (!(cntHi & DMA_ENABLE))
        return;

    if (count == 0)
        count = (channel == 3) ? 0x10000u : 0x4000u;

    u32 byteLen = count * (bitSize / 8u);

    if (cntHi & DMA_SRC_FIXED)
    {
        u32 val = (bitSize == 32) ? *(const u32 *)src : (u32)(*(const u16 *)src);
        fill_chunk(val, dst, byteLen, bitSize);
    }
    else
    {
#ifdef DUAL_MODE
        nds_DmaTransfer(channel, src, dst, byteLen, bitSize);
#else
        DmaTransfer(channel, src, dst, byteLen, bitSize);
#endif
    }
}
