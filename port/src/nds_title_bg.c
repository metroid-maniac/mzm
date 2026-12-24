#include "nds_hal.h"
#include "syscalls.h"
#include "data/ending_and_gallery_data.h"
#include "structs/fusion_gallery.h"

extern const struct FusionGalleryImageEntry sFusionGalleryData[];

/*
 * Native NDS Mode 3 512x512 8bpp bitmaps for BG3 (placed in NitroFS .vrom).
 * Title Screen stores full 256x392; Credits Wall, Ending Images, and Fusion Gallery
 * store only the 16px top/bot + 8px left/right margins (~5-7 KB each) and reconstruct
 * the 240xorigH center on-the-fly from the existing GBA 4bpp tile/tilemap data,
 * keeping mzm_dual.gba within its original 8 MB ROM size.
 * Lives in contiguous VRAM_D + VRAM_B (0x06020000..0x0605FFFF, screenBase=8, BG3CNT=0xE883).
 */
static const u32 sNdsTitleBg3BitmapLz[] __attribute__((section(".vrom"))) = {
#include "nds_title_bg_data.inc"
};

static const u32 sNdsCreditsWallMarginLz[] __attribute__((section(".vrom"))) = {
#include "nds_credits_wall_data.inc"
};

static const u32 sNdsEndingImg0Lz[] __attribute__((section(".vrom"))) = {
#include "nds_ending_image_0_data.inc"
};
static const u32 sNdsEndingImg1Lz[] __attribute__((section(".vrom"))) = {
#include "nds_ending_image_1_data.inc"
};
static const u32 sNdsEndingImg2Lz[] __attribute__((section(".vrom"))) = {
#include "nds_ending_image_2_data.inc"
};
static const u32 sNdsEndingImg3Lz[] __attribute__((section(".vrom"))) = {
#include "nds_ending_image_3_data.inc"
};
static const u32 sNdsEndingImg4Lz[] __attribute__((section(".vrom"))) = {
#include "nds_ending_image_4_data.inc"
};
static const u32 sNdsEndingImg5Lz[] __attribute__((section(".vrom"))) = {
#include "nds_ending_image_5_data.inc"
};
static const u32 sNdsEndingImg6Lz[] __attribute__((section(".vrom"))) = {
#include "nds_ending_image_6_data.inc"
};
static const u32 sNdsEndingImg7Lz[] __attribute__((section(".vrom"))) = {
#include "nds_ending_image_7_data.inc"
};

static const u32 * const sNdsEndingImgMargins[8] = {
    sNdsEndingImg0Lz, sNdsEndingImg1Lz, sNdsEndingImg2Lz, sNdsEndingImg3Lz,
    sNdsEndingImg4Lz, sNdsEndingImg5Lz, sNdsEndingImg6Lz, sNdsEndingImg7Lz,
};

static const u32 sNdsFusionImg0Lz[] __attribute__((section(".vrom"))) = {
#include "nds_fusion_image_0_data.inc"
};
static const u32 sNdsFusionImg1Lz[] __attribute__((section(".vrom"))) = {
#include "nds_fusion_image_1_data.inc"
};
static const u32 sNdsFusionImg2Lz[] __attribute__((section(".vrom"))) = {
#include "nds_fusion_image_2_data.inc"
};
static const u32 sNdsFusionImg3Lz[] __attribute__((section(".vrom"))) = {
#include "nds_fusion_image_3_data.inc"
};
static const u32 sNdsFusionImg4Lz[] __attribute__((section(".vrom"))) = {
#include "nds_fusion_image_4_data.inc"
};
static const u32 sNdsFusionImg5Lz[] __attribute__((section(".vrom"))) = {
#include "nds_fusion_image_5_data.inc"
};
static const u32 sNdsFusionImg6Lz[] __attribute__((section(".vrom"))) = {
#include "nds_fusion_image_6_data.inc"
};
static const u32 sNdsFusionImg7Lz[] __attribute__((section(".vrom"))) = {
#include "nds_fusion_image_7_data.inc"
};
static const u32 sNdsFusionImg8Lz[] __attribute__((section(".vrom"))) = {
#include "nds_fusion_image_8_data.inc"
};
static const u32 sNdsFusionImg9Lz[] __attribute__((section(".vrom"))) = {
#include "nds_fusion_image_9_data.inc"
};
static const u32 sNdsFusionImg10Lz[] __attribute__((section(".vrom"))) = {
#include "nds_fusion_image_10_data.inc"
};
static const u32 sNdsFusionImg11Lz[] __attribute__((section(".vrom"))) = {
#include "nds_fusion_image_11_data.inc"
};
static const u32 sNdsFusionImg12Lz[] __attribute__((section(".vrom"))) = {
#include "nds_fusion_image_12_data.inc"
};

static const u32 * const sNdsFusionImgMargins[13] = {
    sNdsFusionImg0Lz, sNdsFusionImg1Lz, sNdsFusionImg2Lz, sNdsFusionImg3Lz,
    sNdsFusionImg4Lz, sNdsFusionImg5Lz, sNdsFusionImg6Lz, sNdsFusionImg7Lz,
    sNdsFusionImg8Lz, sNdsFusionImg9Lz, sNdsFusionImg10Lz, sNdsFusionImg11Lz,
    sNdsFusionImg12Lz,
};

static void nds_mode3_init_bg3_affine(void)
{
    *(vs16 *)0x04000030u = 0x0100; /* REG_BG3PA */
    *(vs16 *)0x04000032u = 0x0000; /* REG_BG3PB */
    *(vs16 *)0x04000034u = 0x0000; /* REG_BG3PC */
    *(vs16 *)0x04000036u = 0x0100; /* REG_BG3PD */
    *(vs32 *)0x04000038u = 0;      /* REG_BG3X */
    *(vs32 *)0x0400003Cu = 0;      /* REG_BG3Y */
}

void nds_mode3_load_bg3_bitmap(const u32 *lzData, u32 height)
{
    vu32 *vramBase = (vu32 *)0x06020000u;
    vu32 *tmpSrc   = (vu32 *)0x06040000u;
    u32 y, x;

    nds_hal_claim_vram_d_for_title();
    nds_mode3_set_active(1u);

    LZ77UncompVram(lzData, (void *)0x06040000u);

    for (y = 0; y < height; y++)
    {
        const vu32 *srcRow = tmpSrc + (y * 256u) / 4u;
        vu32 *dstRow = vramBase + (y * 512u) / 4u;
        for (x = 0; x < 256u / 4u; x++)
            dstRow[x] = srcRow[x];
        for (x = 256u / 4u; x < 512u / 4u; x++)
            dstRow[x] = 0u;
    }

    nds_mode3_init_bg3_affine();
}

static void render_4bpp_tilemap_to_mode3(
    const u8 *gfx, const u16 *tt, u32 tileRows, u32 dstY0)
{
    u8 *vramBase = (u8 *)0x06020000u;
    u32 ty, tx, py, px;

    for (ty = 0; ty < tileRows; ty++)
    {
        for (tx = 0; tx < 30u; tx++)
        {
            u16 entry = tt[ty * 32u + tx];
            u32 tid = entry & 0x3FFu;
            u32 hflip = (entry >> 10) & 1u;
            u32 vflip = (entry >> 11) & 1u;
            u8 bank = (u8)((entry >> 12) << 4);
            const u8 *tile = gfx + tid * 32u;

            for (py = 0; py < 8u; py++)
            {
                u32 sy = vflip ? (7u - py) : py;
                u16 *dst = (u16 *)(vramBase + (dstY0 + ty * 8u + py) * 512u + (8u + tx * 8u));
                for (px = 0; px < 8u; px += 2u)
                {
                    u32 sx0 = hflip ? (7u - px) : px;
                    u32 sx1 = hflip ? (6u - px) : (px + 1u);
                    u8 b0 = tile[sy * 4u + (sx0 >> 1)];
                    u8 b1 = tile[sy * 4u + (sx1 >> 1)];
                    u8 c0 = (sx0 & 1u) ? (b0 >> 4) : (b0 & 0xFu);
                    u8 c1 = (sx1 & 1u) ? (b1 >> 4) : (b1 & 0xFu);
                    u8 p0 = c0 ? (u8)(bank | c0) : 0u;
                    u8 p1 = c1 ? (u8)(bank | c1) : 0u;
                    dst[px >> 1] = (u16)(p0 | ((u16)p1 << 8));
                }
            }
        }
    }
}

static void nds_mode3_load_from_gba_tiles(
    const u32 *topGfxLz, const u32 *botGfxLz,
    const u32 *topTtLz, const u32 *botTtLz,
    const u32 *marginLz, u32 origH)
{
    /* Use non-translated VRAM_A regions as scratch while rendering into VRAM_D+B (0x06020000+):
     * 0x06000000..0x0600FFFF and 0x06018000..0x0601FFFF bypass nds_translate_vram_ptr()
     * (0x06010000..0x06017FFF would be redirected to OBJ VRAM_E at 0x06400000). */
    u8 *topGfx  = (u8 *)0x06000000u;
    u8 *botGfx  = (u8 *)0x06008000u;
    u16 *topTt  = (u16 *)0x06018000u;
    u16 *botTt  = (u16 *)0x06019000u;
    u8 *margin  = (u8 *)0x0601A000u;
    vu32 *vram32 = (vu32 *)0x06020000u;
    u8 *vram8   = (u8 *)0x06020000u;
    u32 y, x;
    u32 fullH = origH + 32u;

    nds_hal_claim_vram_d_for_title();
    nds_mode3_set_active(1u);

    LZ77UncompVram(topGfxLz, topGfx);
    LZ77UncompVram(botGfxLz, botGfx);
    LZ77UncompVram(topTtLz, topTt);
    LZ77UncompVram(botTtLz, botTt);
    LZ77UncompVram(marginLz, margin);

    /* Render 240xorigH center from original GBA 4bpp tiles */
    render_4bpp_tilemap_to_mode3(topGfx, topTt, 32u, 16u);
    render_4bpp_tilemap_to_mode3(botGfx, botTt, (origH - 256u) / 8u, 16u + 256u);

    /* Copy top 256x16, bottom 256x16, left 8xorigH, right 8xorigH margins */
    const u32 *mTop = (const u32 *)margin;
    const u32 *mBot = (const u32 *)(margin + 256u * 16u);
    const u32 *mLft = (const u32 *)(margin + 256u * 32u);
    const u32 *mRgt = (const u32 *)(margin + 256u * 32u + 8u * origH);

    for (y = 0; y < 16u; y++)
    {
        vu32 *dstTop = vram32 + (y * 512u) / 4u;
        vu32 *dstBot = vram32 + ((16u + origH + y) * 512u) / 4u;
        for (x = 0; x < 256u / 4u; x++)
        {
            dstTop[x] = mTop[y * 64u + x];
            dstBot[x] = mBot[y * 64u + x];
        }
        for (x = 256u / 4u; x < 512u / 4u; x++)
        {
            dstTop[x] = 0u;
            dstBot[x] = 0u;
        }
    }

    for (y = 0; y < origH; y++)
    {
        vu32 *dstL = (vu32 *)(vram8 + (16u + y) * 512u);
        vu32 *dstR = (vu32 *)(vram8 + (16u + y) * 512u + 248u);
        dstL[0] = mLft[y * 2u];
        dstL[1] = mLft[y * 2u + 1u];
        dstR[0] = mRgt[y * 2u];
        dstR[1] = mRgt[y * 2u + 1u];
    }

    /* Clear scratch VRAM_A so subsequent BG0/BG1 text loads start clean */
    for (x = 0; x < 0x20000u / 4u; x++)
        ((vu32 *)0x06000000u)[x] = 0u;

    (void)fullH;
    nds_mode3_init_bg3_affine();
}

void nds_title_load_bg3_bitmap(void)
{
    nds_mode3_load_bg3_bitmap(sNdsTitleBg3BitmapLz, 392u);
}

void nds_title_snapshot_to_vram_b(u32 scrollY)
{
    vu32 *vramSrcBase = (vu32 *)0x06020000u;
    vu32 *vramAHiDst  = (vu32 *)0x06010000u;
    u32 y, x;

    /* Copy visible 256x192 slice from live 512x512 VRAM_D+B into unused upper VRAM_A (0x06010000, 48 KB).
     * Because 0x06010000 is completely disjoint from live BG3 scanout (0x06020000+), there is zero flicker. */
    for (y = 0; y < 192u; y++)
    {
        u32 sy = (scrollY + y) & 0x1FFu;
        const vu32 *srcRow = vramSrcBase + (sy * 512u) / 4u;
        vu32 *dstRow = vramAHiDst + (y * 256u) / 4u;
        for (x = 0; x < 256u / 4u; x++)
            dstRow[x] = srcRow[x];
    }

    /* Wait for VBlank before atomically flipping BG3 to the 256x256 snapshot at screenBase=4 (0x06010000) */
    nds_halt_vblank();

    /* Point Main BG3 to 256x256 8bpp bitmap at screenBase=4 (0x06010000), priority 3 */
    *(vu16 *)0x0400000Eu = 0x4483u;
    nds_mode3_init_bg3_affine();

    /* Release VRAM_D back to Sub Engine sprites so File Select can run on the Bottom Screen */
    nds_hal_release_vram_d_to_sub_sprite();
}

void nds_title_load_settled_vram_b(u32 scrollY)
{
    vu32 *tmpSrc     = (vu32 *)0x06040000u;
    vu32 *vramAHiDst = (vu32 *)0x06010000u;
    u32 y, x;

    /* Decompress 256x392 (98 KB) into VRAM_B (128 KB) without touching VRAM_D, then extract 256x192 into upper VRAM_A */
    LZ77UncompVram(sNdsTitleBg3BitmapLz, (void *)0x06040000u);

    for (y = 0; y < 192u; y++)
    {
        u32 sy = scrollY + y;
        if (sy >= 392u)
            sy = 391u;
        const vu32 *srcRow = tmpSrc + (sy * 256u) / 4u;
        vu32 *dstRow = vramAHiDst + (y * 256u) / 4u;
        for (x = 0; x < 256u / 4u; x++)
            dstRow[x] = srcRow[x];
    }

    *(vu16 *)0x0400000Eu = 0x4483u;
    nds_mode3_init_bg3_affine();
}

void nds_credits_load_wall_bitmap(void)
{
    nds_mode3_load_from_gba_tiles(
        sCreditsChozoWallBackgroundGfx, sCreditsChozoWallBottomGfx,
        sCreditsChozoWallBackgroundTileTable, sCreditsChozoWallBottomTileTable,
        sNdsCreditsWallMarginLz, 384u);
}

void nds_ending_load_image_bitmap(u8 endingNbr)
{
    if (endingNbr < 8u)
    {
        nds_mode3_load_from_gba_tiles(
            sEndingImagesTopGfxPointers[endingNbr],
            sEndingImagesBottomGfxPointers[endingNbr],
            sEndingImagesTopTileTablePointers[endingNbr],
            sEndingImagesHalfTileTablePointers[endingNbr],
            sNdsEndingImgMargins[endingNbr], 416u);
    }
}

void nds_fusion_load_image_bitmap(u8 imageId)
{
    if (imageId < 13u)
    {
        nds_mode3_load_from_gba_tiles(
            sFusionGalleryData[imageId].pTopGfx,
            sFusionGalleryData[imageId].pBottomGfx,
            sFusionGalleryData[imageId].pTopTileTable,
            sFusionGalleryData[imageId].pBottomTileTable,
            sNdsFusionImgMargins[imageId], 416u);
    }
}
