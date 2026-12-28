#include <string.h>
#include "io.h"
#include "gba/memory.h"
#include "gba/dma.h"
#include "syscalls.h"
#include "nds_hal.h"
#include "gba.h"
#include "dma.h"
#include "macros.h"
#include "callbacks.h"
#include "oam.h"
#include "minimap.h"
#include "samus.h"
#include "in_game_cutscene.h"
#include "temp_globals.h"
#include "text.h"

#include "menus/pause_screen.h"
#include "menus/pause_screen_map.h"
#include "menus/pause_screen_sub_menus.h"
#include "menus/status_screen.h"
#include "init_helpers.h"
#include "syscall_wrappers.h"

#include "data/shortcut_pointers.h"
#include "data/menus/file_select_data.h"
#include "data/menus/pause_screen_data.h"
#include "data/menus/pause_screen_map_data.h"
#include "data/sprites/area_banner.h"

#include "constants/color_fading.h"
#include "constants/connection.h"
#include "constants/cutscene.h"
#include "constants/demo.h"
#include "constants/game_state.h"
#include "constants/in_game_cutscene.h"
#include "constants/menus/pause_screen.h"
#include "constants/samus.h"

#include "structs/color_effects.h"
#include "structs/cutscene.h"
#include "structs/demo.h"
#include "structs/display.h"
#include "structs/game_state.h"
#include "structs/hud.h"
#include "structs/in_game_cutscene.h"
#include "structs/minimap.h"
#include "structs/samus.h"
#include "structs/text.h"
#include "structs/menus/pause_screen.h"

/* Dedicated NDS Main RAM buffers for PauseScreen (never collide with gameplay RAM) */
struct PauseScreenData gNdsPauseScreenData __attribute__((aligned(4)));
struct PauseScreenEwramData gNdsPauseScreenEwram __attribute__((aligned(4)));

/* Independent Sub Engine OAM staging buffer for tear-free VBlank sync during live gameplay */
static union OamData sSubOamData[128] __attribute__((aligned(4)));
static volatile u8 sSubLiveActive = 0;
static volatile u8 sSubOamDirty = 0;
static volatile u16 sSubLiveBg3Hofs = 0;
static volatile u16 sSubLiveBg3Vofs = 0;

/* Live map tracking state */
static u8 sLiveInitialized = 0;
static u8 sSubVramStaticLoaded = 0;
static u8 sSubChozoActive = 0;
static u8 sSubSyncFadeIn = 0;
static u8 sSubSyncFadeOut = 0;
static u8 sLastArea = 0xFF;
static u8 sLastMapX = 0xFF;
static u8 sLastMapY = 0xFF;
static u8 sLastSuitType = 0xFF;
static u8 sLastIgtSeconds = 0xFF;
static u16 sLastTankSum = 0xFFFF;
static u8 sCompletionRefresh = 0;

static u16 live_tank_sum(void)
{
    return gEquipment.maxEnergy + gEquipment.maxMissiles * 3 + gEquipment.maxSuperMissiles * 5 +
        gEquipment.maxPowerBombs * 7;
}

/* Seamless pause state (preserves gameplay state on Main Engine without reloading room) */
static u8 sSeamlessPause = 0;
static u8 sSavedSubGameMode1 = 0;
static u8 sSavedSubGameMode3 = 0;
static struct Message sSavedMessage;
static u8 sSavedSuitMiscActivation = 0;
static union OamData sSavedMainOamData[128] __attribute__((aligned(4)));
static u8 sSavedMainNextOamSlot = 0;

/* Top-screen "PAUSE" banner overlay (area banner style, kept undimmed via HBlank split) */
#define NDS_PAUSE_BANNER_OAM_COUNT 11u
static volatile u8 sPauseBannerActive = 0;
static volatile u8 sPauseBannerPendingUpload = 0;
static u8 sPauseBannerSlot = 15;
static u8 sPauseBannerPalRow = 15; /* OBJ palette row (0..15), chosen independently of the tile slot */
static u8 sPauseBannerAnimStep = 0;
static u8 sSavedPauseBannerVram[0x800] __attribute__((aligned(4)));
static u16 sSavedPauseBannerPal[16] __attribute__((aligned(4)));
static u32 sPauseBannerTiles[0x800 / sizeof(u32)] __attribute__((aligned(4)));
static u16 sPauseBannerPalBuf[16] __attribute__((aligned(4)));
static union OamData sMainPauseOamData[128] __attribute__((aligned(4)));

/* Matches sAreaBannerOam_SpawnBottom frame timings (1,1,1,1,2,2,2 frames -> static at y=176) */
static const u8 sPauseBannerSlideY[] = {
    190, 188, 186, 184, 182, 182, 180, 180, 178, 178, 176
};

extern void VBlankCodeInGame(void);
extern void UpdateMusicAfterPause(void);

#define NDS_PAUSE_DIM_LEVEL 6u

static u8 pause_banner_pick_gfx_slot(u8* pPalRow)
{
    u16 usedMask = 0;
    u16 usedPalMask = 0;
    u32 i;

    for (i = 0; i < 128u; i++)
    {
        u16 attr0 = sSavedMainOamData[i].all.attr0;
        u16 attr1 = sSavedMainOamData[i].all.attr1;
        u16 attr2 = sSavedMainOamData[i].all.attr2;
        u16 y = attr0 & 0x00FFu;
        u16 x = attr1 & 0x01FFu;

        if ((attr0 & 0x0300u) == 0x0200u || (x == 255u && y == 255u))
            continue;

        u16 tile = attr2 & 0x03FFu;
        u16 pal = (attr2 >> 12) & 0x0Fu;
        {
            /* MZM uses 2D OBJ mapping (32 tiles per row in 4bpp OBJ VRAM).
             * Mark every 64-tile slot (2 rows) touched by any row of this sprite. */
            static const u8 sTileWidth[3][4] = {
                { 1, 2, 4, 8 },
                { 2, 4, 4, 8 },
                { 1, 1, 2, 4 },
            };
            static const u8 sTileHeight[3][4] = {
                { 1, 2, 4, 8 },
                { 1, 1, 2, 4 },
                { 2, 4, 4, 8 },
            };
            u32 shape = (attr0 >> 14) & 3u;
            u32 size = (attr1 >> 14) & 3u;
            u32 tw = (shape < 3u) ? sTileWidth[shape][size] : 1u;
            u32 th = (shape < 3u) ? sTileHeight[shape][size] : 1u;
            u32 rowWidth = (attr0 & 0x2000u) ? (tw * 2u) : tw;
            u32 ry;

            for (ry = 0; ry < th; ry++)
            {
                u32 rowStart = (u32)tile + ry * 32u;
                u32 rowEnd = rowStart + rowWidth - 1u;
                usedMask |= (u16)(1u << ((rowStart & 0x3FFu) >> 6));
                usedMask |= (u16)(1u << ((rowEnd & 0x3FFu) >> 6));
            }
        }
        usedPalMask |= (u16)(1u << pal);
    }

    /* Palette row: highest free row among 15..0 (fallback 15) */
    *pPalRow = 15u;
    for (i = 16u; i > 0u; i--)
    {
        if (!(usedPalMask & (1u << (i - 1u))))
        {
            *pPalRow = (u8)(i - 1u);
            break;
        }
    }

    /* Tile slot: highest 64-tile slot in 0x000..0x3FF not covered by any visible sprite (fallback 15) */
    for (i = 16u; i > 0u; i--)
    {
        if (!(usedMask & (1u << (i - 1u))))
            return (u8)(i - 1u);
    }
    return 15u;
}

static void pause_banner_prepare(void)
{
    static const u16 sPauseChars[5] = { 0x0090u, 0x0081u, 0x0095u, 0x0093u, 0x0085u }; /* PAUSE */
    static const u16 sSidePadX[4] = { 0u, 8u, 240u, 248u };
    u8 palRow;
    u8 slot = pause_banner_pick_gfx_slot(&palRow);
    u16 baseTile = (u16)((u16)slot * 0x40u);
    u16 palAttr = (u16)((u16)palRow << 12);
    u8 y0 = (u8)(sPauseBannerSlideY[0] - (NDS_TOP_IS_GBA() ? NDS_SCREEN_OFFSET_Y : 0u));
    u32 totalWidth = 0;
    u32 indent;
    u32 i;

    /* Backup the selected Main OBJ VRAM slot and OBJ palette row for lossless restore on unpause */
    memcpy(sSavedPauseBannerVram, (const void *)(0x06400000u + (u32)slot * 0x800u), sizeof(sSavedPauseBannerVram));
    memcpy(sSavedPauseBannerPal, (const void *)(0x05000200u + (u32)palRow * 32u), sizeof(sSavedPauseBannerPal));

    /* Copy area banner location-text palette into RAM (safe from VROM outside IRQ) */
    DMA3_COPY_16(sAreaBannerLocationTextPal, sPauseBannerPalBuf, 16);

    /* Render "PAUSE" centered inside the 224px (28-tile) text area on solid index-15 background */
    memset(sPauseBannerTiles, 0xFF, sizeof(sPauseBannerTiles));
    for (i = 0; i < ARRAY_SIZE(sPauseChars); i++)
        totalWidth += TextGetCharacterWidth(sPauseChars[i]);
    indent = (224u - totalWidth) / 2u;
    for (i = 0; i < ARRAY_SIZE(sPauseChars); i++)
    {
        TextDrawMessageCharacter(sPauseChars[i], sPauseBannerTiles, (u16)indent, 0);
        indent += TextGetCharacterWidth(sPauseChars[i]);
    }

    /* Build Main OAM with the 11 PAUSE banner sprites at indices 0..10 (highest priority)
     * while preserving all affine matrix parameters in place. */
    for (i = 0; i < 7u; i++)
    {
        sMainPauseOamData[i].all.attr0 = (u16)((OAM_SHAPE_HORIZONTAL << 14) | y0);
        sMainPauseOamData[i].all.attr1 = (u16)((OAM_SIZE_H_32x16 << 14) | (16u + i * 32u));
        sMainPauseOamData[i].all.attr2 = (u16)(palAttr | (baseTile + i * 4u));
    }
    for (i = 0; i < 4u; i++)
    {
        sMainPauseOamData[7u + i].all.attr0 = (u16)((OAM_SHAPE_VERTICAL << 14) | y0);
        sMainPauseOamData[7u + i].all.attr1 = (u16)((OAM_SIZE_V_8x16 << 14) | sSidePadX[i]);
        sMainPauseOamData[7u + i].all.attr2 = (u16)(palAttr | (baseTile + 0x1Fu));
    }
    for (i = NDS_PAUSE_BANNER_OAM_COUNT; i < 128u; i++)
    {
        sMainPauseOamData[i].all.attr0 = sSavedMainOamData[i - NDS_PAUSE_BANNER_OAM_COUNT].all.attr0;
        sMainPauseOamData[i].all.attr1 = sSavedMainOamData[i - NDS_PAUSE_BANNER_OAM_COUNT].all.attr1;
        sMainPauseOamData[i].all.attr2 = sSavedMainOamData[i - NDS_PAUSE_BANNER_OAM_COUNT].all.attr2;
    }
    for (i = 0; i < 128u; i++)
        sMainPauseOamData[i].all.affineParam = sSavedMainOamData[i].all.affineParam;

    sPauseBannerSlot = slot;
    sPauseBannerPalRow = palRow;
    sPauseBannerAnimStep = 0;
    sPauseBannerPendingUpload = 1;
    sPauseBannerActive = 1;
}

static void build_live_sub_oam(void)
{
    static union OamData savedOam[128];
    u8 savedNextSlot = gNextOamSlot;
    s16 savedOamX = gOamXOffset_NonGameplay;
    s16 savedOamY = gOamYOffset_NonGameplay;

    s16 savedBg0H = gBg0HOFS_NonGameplay;
    s16 savedBg0V = gBg0VOFS_NonGameplay;

    memcpy(savedOam, gOamData, sizeof(savedOam));

    /* Menu OAM bound to BG0 (e.g. completion info) is positioned relative to the BG0 scroll
     * globals, which hold stale gameplay values until a pause resets them. Use zero here. */
    gBg0HOFS_NonGameplay = 0;
    gBg0VOFS_NonGameplay = 0;

    gNextOamSlot = 0;
    gOamXOffset_NonGameplay = 4;
    gOamYOffset_NonGameplay = 4;

    ProcessMenuOam(1, PAUSE_SCREEN_DATA.overlayOam, sPauseScreenOverlayOam);
    ProcessMenuOam(ARRAY_SIZE(PAUSE_SCREEN_DATA.miscOam), PAUSE_SCREEN_DATA.miscOam, sPauseScreenMiscOam);

    if (PAUSE_SCREEN_DATA.currentArea == gCurrentArea)
    {
        ProcessMenuOam(ARRAY_SIZE(PAUSE_SCREEN_DATA.samusIconOam),
            PAUSE_SCREEN_DATA.samusIconOam, sPauseScreenSamusIconOam);
    }
    ProcessMenuOam(ARRAY_SIZE(PAUSE_SCREEN_DATA.targetsOam),
        PAUSE_SCREEN_DATA.targetsOam, sPauseScreenTargetsOam);
    ProcessMenuOam(ARRAY_SIZE(PAUSE_SCREEN_DATA.bossIconOam),
        PAUSE_SCREEN_DATA.bossIconOam, sPauseScreenBossIconsOam);
    ResetFreeOam();

    memcpy(sSubOamData, gOamData, sizeof(sSubOamData));

    memcpy(gOamData, savedOam, sizeof(savedOam));
    gNextOamSlot = savedNextSlot;
    gOamXOffset_NonGameplay = savedOamX;
    gOamYOffset_NonGameplay = savedOamY;
    gBg0HOFS_NonGameplay = savedBg0H;
    gBg0VOFS_NonGameplay = savedBg0V;
}

static void expand_visor_top_2rows(u16 *dst2rows, const u16 *top2rows)
{
    static const u8 lBezelMap[7] = { 0, 1, 2, 2, 3, 4, 5 };
    static const u8 rBezelMap[7] = { 24, 25, 26, 27, 27, 28, 29 };
    /* Exact 8-row vertical purple trapezoid gradient matching menu_names tiles 0x66..0x68:
     * y=0: 8, y=1: 1, y=2: 2, y=3..7: 3 */
    static const u32 sTrapezoidFillTile[8] = {
        0x88888888u, 0x11111111u, 0x22222222u, 0x33333333u,
        0x33333333u, 0x33333333u, 0x33333333u, 0x33333333u,
    };
    u32 shiftedStatus[4 * 8];
    const u32 *statusSrc = (const u32 *)nds_translate_vram_cptr((const void *)(VRAM_BASE + 0x0CC0));
    u32 dr, i, c, y;

    /* Build 4px-left-shifted copies of menu_names tiles 0x66..0x68 into free tiles 0x76..0x79
     * (VRAM_BASE + 0x0EC0) so the "STATUS" text is centered inside the widened 6-tile R prompt box,
     * keeping the top-left corner highlight pixel (9) directly adjacent to the left bevel (0x65). */
    shiftedStatus[0 * 8 + 0] = 0x88888889u;
    shiftedStatus[1 * 8 + 0] = 0x88888888u;
    shiftedStatus[2 * 8 + 0] = 0x88888888u;
    shiftedStatus[3 * 8 + 0] = 0x88888888u;
    for (i = 0; i < 4; i++)
    {
        shiftedStatus[i * 8 + 1] = 0x11111111u;
        shiftedStatus[i * 8 + 2] = 0x22222222u;
    }
    for (y = 3; y < 8; y++)
    {
        u32 t0 = statusSrc[0 * 8 + y];
        u32 t1 = statusSrc[1 * 8 + y];
        u32 t2 = statusSrc[2 * 8 + y];
        shiftedStatus[0 * 8 + y] = 0x00003333u | (t0 << 16);
        shiftedStatus[1 * 8 + y] = (t0 >> 16) | (t1 << 16);
        shiftedStatus[2 * 8 + y] = (t1 >> 16) | (t2 << 16);
        shiftedStatus[3 * 8 + y] = (t2 >> 16) | 0x33330000u;
    }
    DmaTransfer(3, shiftedStatus, VRAM_BASE + 0x0EC0, sizeof(shiftedStatus), 32);

    /* Populate free tile 0x7A (VRAM_BASE + 0x0F40) with the purple trapezoid gradient fill */
    DmaTransfer(3, sTrapezoidFillTile, VRAM_BASE + 0x0F40, sizeof(sTrapezoidFillTile), 32);

    memset(dst2rows, 0, 2 * 32 * sizeof(u16));
    for (dr = 0; dr < 2; dr++)
    {
        const u16 *src = &top2rows[dr * 32];
        u16 *dst = &dst2rows[dr * 32];

        /* Left wing (sx=0..6): on row 0, if text tiles (0x060..0x064) are present, widen trapezoid inside before right bevel (src[5]) */
        if (dr == 0 && (src[2] & 0x3FFu) < 0x100u)
        {
            u16 boxFill = (u16)((src[1] & 0xF000u) | 0x007Au);
            dst[(0u - 1u) & 31u] = src[0];
            for (i = 0; i < 4; i++)
                dst[(1u + i - 1u) & 31u] = src[1u + i];
            dst[(5u - 1u) & 31u] = boxFill;
            dst[(6u - 1u) & 31u] = src[5];
        }
        else
        {
            for (i = 0; i < 7; i++)
                dst[(i - 1u) & 31u] = src[lBezelMap[i]];
        }

        /* Center metallic bevel + purple area-name header (sx=7..24) */
        for (c = 6; c < 24; c++)
            dst[c & 31u] = src[c];

        /* Right wing (sx=25..31): on row 0, if text tiles (0x065..0x069) are present, use 4px-left-shifted tiles 0x76..0x79 to center "STATUS" */
        if (dr == 0 && (src[27] & 0x3FFu) < 0x100u)
        {
            u16 pal = (u16)(src[25] & 0xF000u);
            dst[(25u - 1u) & 31u] = src[24];
            dst[(26u - 1u) & 31u] = (u16)(pal | 0x0076u);
            dst[(27u - 1u) & 31u] = (u16)(pal | 0x0077u);
            dst[(28u - 1u) & 31u] = (u16)(pal | 0x0078u);
            dst[(29u - 1u) & 31u] = (u16)(pal | 0x0079u);
            dst[(30u - 1u) & 31u] = src[28];
            dst[(31u - 1u) & 31u] = src[29];
        }
        else
        {
            for (i = 0; i < 7; i++)
                dst[(25u + i - 1u) & 31u] = src[rBezelMap[i]];
        }
    }
}

void nds_upload_visor_top_32x24(const u16 *top2rows)
{
    u16 rows[2 * 32];
    expand_visor_top_2rows(rows, top2rows);
    /* Screen rows sy=0..1 map to tilemap rows tm_y=30..31 (VRAM_BASE + 0xC800 + 30*64 = 0xCF80) */
    DmaTransfer(3, rows, VRAM_BASE + 0xCF80, sizeof(rows), 16);
}

void nds_upload_visor_bg1_32x24(const u16 *src30x20, const u16 *top2rows)
{
    static const u8 blMap[13] = { 0, 1, 2, 3, 4, 4, 5, 6, 7, 8, 9, 10, 11 };
    static const u8 brMap[13] = { 18, 19, 20, 21, 22, 23, 24, 25, 25, 26, 27, 28, 29 };
    static u16 buf[32 * 32];
    u32 dr, i, c;

    memset(buf, 0, sizeof(buf));

    /* Top metallic visor housing: sy=0..1 -> tm_y=30..31 */
    expand_visor_top_2rows(&buf[30 * 32], top2rows);

    /* Bottom metallic visor lip: sy=23 -> tm_y=21 */
    {
        const u16 *src19 = &src30x20[19 * 32];
        u16 *dst21 = &buf[21 * 32];
        for (i = 0; i < 13; i++)
            dst21[(i - 1u) & 31u] = src19[blMap[i]];
        for (c = 12; c < 18; c++)
            dst21[c & 31u] = src19[c];
        for (i = 0; i < 13; i++)
            dst21[(19u + i - 1u) & 31u] = src19[brMap[i]];
    }

    /* Bottom SELECT & A prompts: src R17..18 -> sy=21..22 -> tm_y=19..20 */
    for (dr = 0; dr < 2; dr++)
    {
        const u16 *src = &src30x20[(17u + dr) * 32u];
        u16 *dst = &buf[(19u + dr) * 32u];
        for (c = 0; c < 30; c++)
        {
            if (src[c] != 0)
            {
                u32 sx = c + ((c >= 20) ? 2u : 1u);
                dst[(sx - 1u) & 31u] = src[c];
            }
        }
    }

    DmaTransfer(3, buf, VRAM_BASE + 0xC800, sizeof(buf), 16);
}

void nds_upload_visor_bg2_32x24(const u16 *src30x20, u8 isWorldMap)
{
    static const u8 lRowMap[23] = {
        1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 10, 11, 11, 12, 13, 14, 15, 15, 16, 16, 17, 18, 19
    };
    static const u8 rRowMap[23] = {
        1, 2, 3, 4, 4, 4, 5, 6, 7, 8, 9, 10, 11, 11, 11, 12, 13, 14, 15, 16, 17, 18, 19
    };
    static u16 buf[32 * 32];
    u32 i, sr, c;
    u32 rStart = isWorldMap ? 26u : 21u;

    if (isWorldMap)
    {
        /* World map overlay uses tile 0xD0 (pal 9) across the entire screen as the
         * alpha-blended dark filter; fill all 32x32 tiles so expanded NDS rows/cols
         * (sy=0, 1..3, 20..21 and sx=4, 27) are covered just like on GBA. */
        u16 fill = (u16)((9u << 12) | 0xD0u);
        for (i = 0; i < 32u * 32u; i++)
            buf[i] = fill;
    }
    else
    {
        memset(buf, 0, sizeof(buf));
    }

    /* Left holographic cyan bracket: sx=0..3, sy=1..23 -> tm_y=(sy-2)&31 */
    for (i = 0; i < 23; i++)
    {
        u32 tmY = ((1u + i) - 2u) & 31u;
        const u16 *src = &src30x20[lRowMap[i] * 32u];
        for (c = 0; c < 4; c++)
            buf[tmY * 32u + ((c - 1u) & 31u)] = src[c];
    }

    /* Right holographic cyan bracket (+ bottom-right mini world-map inset on area map) */
    for (i = 0; i < 23; i++)
    {
        u32 tmY = ((1u + i) - 2u) & 31u;
        const u16 *src = &src30x20[rRowMap[i] * 32u];
        for (c = rStart; c < 30; c++)
            buf[tmY * 32u + (((c + 2u) - 1u) & 31u)] = src[c];
    }

    /* Center elements (SELECT underline at R18..19 -> sy=22..23; World Map blocks centered at +1 col, +2 rows) */
    for (sr = 2; sr < 20; sr++)
    {
        const u16 *src = &src30x20[sr * 32u];
        u32 sy = (sr >= 18u) ? (sr + 4u) : (sr + 2u);
        if (sy < 24u)
        {
            u32 tmY = (sy - 2u) & 31u;
            for (c = 4; c < rStart; c++)
            {
                if (src[c] != 0)
                    buf[tmY * 32u + (((c + 1u) - 1u) & 31u)] = src[c];
            }
        }
    }

    DmaTransfer(3, buf, VRAM_BASE + 0xD000, sizeof(buf), 16);
}

void nds_sub_map_invalidate(void)
{
    sLiveInitialized = 0;
    sSubVramStaticLoaded = 0;
    sLastArea = 0xFF;
    sLastMapX = 0xFF;
    sLastMapY = 0xFF;
    sLastSuitType = 0xFF;
}

#ifdef DUAL_MODE
void nds_sub_map_invalidate_vram_impl(void)
#else
void nds_sub_map_invalidate_vram(void)
#endif
{
    sSubVramStaticLoaded = 0;
}

#ifdef DUAL_MODE
void nds_sub_map_mark_vram_loaded_impl(void)
#else
void nds_sub_map_mark_vram_loaded(void)
#endif
{
    sSubVramStaticLoaded = 1;
}

u8 nds_sub_chozo_bg_is_active(void)
{
    return sSubChozoActive;
}

void nds_sub_chozo_bg_mark_active(void)
{
    sSubChozoActive = 1;
}

void nds_sub_chozo_bg_clear_flag(void)
{
    sSubChozoActive = 0;
}

static void nds_sub_chozo_bg_show_internal(u8 keepDim)
{
    if (!NDS_TOUCH_ENABLED())
        return;

    if (sSubChozoActive)
    {
        if (!nds_sub_screen_is_enabled() || nds_sub_screen_is_fading_out())
        {
            if (keepDim)
                nds_sub_screen_enable_bg_only_keep_dim();
            else
                nds_sub_screen_set_enabled_bg_only(1u);
        }
        return;
    }

    /* If Sub screen is showing something else (e.g. live map), fade it out first before swapping VRAM */
    if (nds_sub_screen_is_enabled())
    {
        if (!nds_sub_screen_is_fading_out())
            nds_sub_screen_set_enabled(0u);
        return;
    }

    sSubLiveActive = 0;
    sSubOamDirty = 0;
    sLiveInitialized = 0;
    sSubVramStaticLoaded = 0;
    sSeamlessPause = 0;

    nds_hal_set_engine(NDS_ENGINE_SUB);

    WRITE_16(REG_DISPCNT, 0);
    DmaTransfer(3, sFileSelectPal, PALRAM_BASE, sizeof(sFileSelectPal), 16);
    SET_BACKDROP_COLOR(COLOR_BLACK);

#if defined(NDS) && !defined(DUAL_MODE)
    if (nds_hal_is_engine_custom(NDS_ENGINE_SUB))
    {
        /* Sub Engine Mode 3: BG2 = 4bpp Chozo BG (charBase 0, screenBase 10),
         * BG3 = 16-bit direct-color 256x192 custom border bitmap at 0x06208000 (screenBase 2, prio 0).
         * Works even while VRAM_D is claimed by Main Engine (Title/Credits/Galleries). */
        CallLZ77UncompVram(sFileSelectChozoBackgroundGfx, VRAM_BASE + 0x0000);
        CallLZ77UncompVram(sFileSelectChozoBackgroundTileTable, VRAM_BASE + 0x5000);
        nds_custom_border_render_sub_bg3((u16 *)0x06208000u);

        WRITE_16(REG_BG2CNT, CREATE_BGCNT(0, 10, BGCNT_LOW_PRIORITY, BGCNT_SIZE_256x256));
        WRITE_16(REG_BG2HOFS, NON_GAMEPLAY_START_BG_POS / PIXEL_SIZE);
        WRITE_16(REG_BG2VOFS, NON_GAMEPLAY_START_BG_POS / PIXEL_SIZE);
        *(vu16 *)0x0400100Eu = 0x4284u; /* REG_BG3CNT_SUB: 256x256, screenBase 2 (0x06208000), 16-bit direct color, prio 0 */
        *(vs16 *)0x04001030u = 0x0100;  /* REG_BG3PA_SUB */
        *(vs16 *)0x04001032u = 0x0000;
        *(vs16 *)0x04001034u = 0x0000;
        *(vs16 *)0x04001036u = 0x0100;  /* REG_BG3PD_SUB */
        *(vs32 *)0x04001038u = 0;       /* REG_BG3X_SUB */
        *(vs32 *)0x0400103Cu = 0;       /* REG_BG3Y_SUB */
        WRITE_16(REG_BLDCNT, 0);
        WRITE_16(REG_BLDALPHA, 0);
        WRITE_16(REG_BLDY, 0);
        WRITE_16(REG_MOSAIC, 0);
        *(vu32 *)0x04001000u = (1u << 16) | (1u << 10) | (1u << 11) | 3u; /* Mode 3 + BG2 + BG3 (no OBJ needed) */
    }
    else
#endif
    {
        CallLZ77UncompVram(sFileSelectChozoBackgroundGfx, VRAM_BASE + 0x8000);
        CallLZ77UncompVram(sFileSelectChozoBackgroundTileTable, VRAM_BASE + 0xF800);

        WRITE_16(REG_BG3CNT, CREATE_BGCNT(2, 31, BGCNT_LOW_PRIORITY, BGCNT_SIZE_256x256));
        WRITE_16(REG_BG3HOFS, NON_GAMEPLAY_START_BG_POS / PIXEL_SIZE);
        WRITE_16(REG_BG3VOFS, NON_GAMEPLAY_START_BG_POS / PIXEL_SIZE);
        WRITE_16(REG_BLDCNT, 0);
        WRITE_16(REG_BLDALPHA, 0);
        WRITE_16(REG_BLDY, 0);
        WRITE_16(REG_MOSAIC, 0);
        WRITE_16(REG_DISPCNT, DCNT_BG3);
    }

    nds_hal_set_engine(NDS_ENGINE_MAIN);

    sSubChozoActive = 1;
    if (keepDim)
        nds_sub_screen_enable_bg_only_keep_dim();
    else
        nds_sub_screen_set_enabled_bg_only(1u);
}

void nds_sub_chozo_bg_show(void)
{
    nds_sub_chozo_bg_show_internal(0u);
}

void nds_sub_map_on_mode_change(u16 mainGameMode)
{
    if (mainGameMode == GM_FILE_SELECT)
    {
        /* FileSelectMenuHandler owns Sub screen lifecycle (including live Dual<->Single switching) */
        sSubLiveActive = 0;
        sSubOamDirty = 0;
        sLiveInitialized = 0;
        sSubVramStaticLoaded = 0;
        sSeamlessPause = 0;
        sPauseBannerActive = 0;
        sPauseBannerPendingUpload = 0;
        sSubSyncFadeIn = 0;
        sSubSyncFadeOut = 0;
        return;
    }

    if (NDS_TOUCH_ENABLED())
    {
        if (mainGameMode == GM_INGAME ||
            (mainGameMode == GM_CUTSCENE &&
             (gCurrentCutscene == CUTSCENE_KRAID_RISING ||
              gCurrentCutscene == CUTSCENE_RIDLEY_SPAWNING ||
              gCurrentCutscene == CUTSCENE_MECHA_RIDLEY_SEES_SAMUS ||
              gCurrentCutscene == CUTSCENE_SAMUS_IN_BLUE_SHIP)))
        {
            if (sSubChozoActive)
            {
                sSubChozoActive = 0;
                if (nds_sub_screen_is_enabled())
                    nds_sub_screen_set_enabled(0u);
            }
            /* Live map will be initialized/updated by InGameHandler / agbmain */
            return;
        }

        if (mainGameMode == GM_MAP_SCREEN)
        {
            if (gDemoState != DEMO_STATE_NONE)
            {
                nds_sub_chozo_bg_show();
                return;
            }
            if (gPauseScreenFlag != PAUSE_SCREEN_UNKNOWN_9)
            {
                /* PauseScreenHandler owns Sub Engine directly */
                sSubLiveActive = 0;
                sSubOamDirty = 0;
                sSubChozoActive = 0;
                nds_sub_screen_set_enabled(1u);
                return;
            }
        }

        if (mainGameMode == GM_TITLE ||
            mainGameMode == GM_DEMO ||
            (mainGameMode == GM_CUTSCENE && gCurrentCutscene != CUTSCENE_INTRO_TEXT) ||
            mainGameMode == GM_TOURIAN_ESCAPE ||
            mainGameMode == GM_CHOZODIA_ESCAPE ||
            mainGameMode == GM_GALLERY ||
            mainGameMode == GM_FUSION_GALLERY)
        {
            sSubLiveActive = 0;
            sSubOamDirty = 0;
            sLiveInitialized = 0;
            sSubVramStaticLoaded = 0;
            sSeamlessPause = 0;
            sPauseBannerActive = 0;
            sPauseBannerPendingUpload = 0;
            sSubSyncFadeIn = 0;
            sSubSyncFadeOut = 0;
            nds_main_screen_set_undim_scanline(NDS_SCREEN_HEIGHT);
            nds_main_screen_set_dim_immediate(0u);
            if (mainGameMode == GM_TITLE)
            {
                if (gSubGameMode1 <= 1)
                    nds_sub_chozo_bg_show_internal(1u);
                else if (gSubGameMode1 < 4)
                    nds_sub_chozo_bg_show();
            }
            else
            {
                nds_sub_chozo_bg_show();
            }
            return;
        }
    }

    /* Single-screen mode or modes where bottom screen is off (Intro, Soft Reset, Game Over, Erase SRAM):
     * fade out the bottom screen and ensure top screen has normal brightness. */
    sSubLiveActive = 0;
    sSubOamDirty = 0;
    sLiveInitialized = 0;
    sSubVramStaticLoaded = 0;
    sSubChozoActive = 0;
    sSeamlessPause = 0;
    sPauseBannerActive = 0;
    sPauseBannerPendingUpload = 0;
    sSubSyncFadeIn = 0;
    sSubSyncFadeOut = 0;
    nds_main_screen_set_undim_scanline(NDS_SCREEN_HEIGHT);
    nds_main_screen_set_dim_immediate(0u);
    if (nds_sub_screen_is_enabled())
        nds_sub_screen_set_enabled(0u);
}

void nds_sub_map_init_live(void)
{
    s32 i;

    sSubLiveActive = 0;
    sSubOamDirty = 0;

    nds_hal_set_engine(NDS_ENGINE_SUB);
    nds_sub_screen_prepare_vram();

    /* If Sub Engine was faded to black (e.g. after Chozo Hint or Map Download fade-out),
     * showing BG0 text, or needs static VRAM reload, disable display layers before reloading
     * palettes and VRAM so no mixed frame can appear. */
    u8 needPaletteReload = (!sSubVramStaticLoaded || (READ_16(REG_DISPCNT) & DCNT_BG0) ||
        (*(const vu16 *)0x05000402u == 0u && *(const vu16 *)0x05000404u == 0u)) ? 1u : 0u;
    if (needPaletteReload)
    {
        WRITE_16(REG_DISPCNT, 0);
    }

    memset(&gNdsPauseScreenData, 0, sizeof(gNdsPauseScreenData));

    PAUSE_SCREEN_DATA.currentArea = gCurrentArea;
    PAUSE_SCREEN_DATA.mapX = gMinimapX;
    PAUSE_SCREEN_DATA.mapY = gMinimapY;
    PAUSE_SCREEN_DATA.typeFlags = 0;
    PAUSE_SCREEN_DATA.onWorldMap = FALSE;

    /* Reload Sub Engine palettes whenever they may have been faded/cleared (e.g. Map Download) */
    if (needPaletteReload)
    {
        DmaTransfer(3, sTankIconsPal, PALRAM_OBJ, sizeof(sTankIconsPal), 16);
        DmaTransfer(3, sMinimapTilesPal, PALRAM_BASE, sizeof(sMinimapTilesPal), 16);
        DmaTransfer(3, sPauseScreen_3fcef0, PALRAM_BASE + 0xA0, sizeof(sPauseScreen_3fcef0), 16);
        *(u16 *)nds_translate_vram_ptr(sBgPalramPointer) = 0;
    }

    /* Load static tilesets into Sub VRAM once (avoids mid-screen LZ77 overwrites on pause) */
    if (!sSubVramStaticLoaded)
    {
        PauseScreenLoadStaticSubVram();
        sSubVramStaticLoaded = 1;
    }

    DmaTransfer(3, gDecompressedMinimapVisitedTiles, VRAM_BASE + 0xE000,
        sizeof(gDecompressedMinimapVisitedTiles), 16);

    /* Load BG1 visor housing (32x24 expanded in Touch NDS mode, original 30x20 in Touch GBA mode) */
    CallLZ77UncompWram(sMapScreenVisorOverlayTilemap, PAUSE_SCREEN_EWRAM.visorOverlayTilemap);
    if (IS_NDS_WIDE())
        nds_upload_visor_bg1_32x24(PAUSE_SCREEN_EWRAM.visorOverlayTilemap, &PAUSE_SCREEN_EWRAM.visorOverlayTilemap[0x2C0]);
    else
    {
        DmaTransfer(3, PAUSE_SCREEN_EWRAM.visorOverlayTilemap, VRAM_BASE + 0xC800, sizeof(PAUSE_SCREEN_EWRAM.visorOverlayTilemap), 16);
        DmaTransfer(3, &PAUSE_SCREEN_EWRAM.visorOverlayTilemap[0x2C0], VRAM_BASE + 0xC800, 0x80, 16);
    }

    CallLZ77UncompWram(sMapScreenOverlayTilemap, PAUSE_SCREEN_EWRAM.mapScreenOverlayTilemap);
    for (i = 0x24C; i < 0x252; i++)
    {
        PAUSE_SCREEN_EWRAM.mapScreenOverlayTilemap[i] = 0;
        PAUSE_SCREEN_EWRAM.mapScreenOverlayTilemap[i + 32] = 0;
    }

    /* Populate map borders, targets, boss icons, visor palette, area name, and Samus icon */
    PauseScreenGetAllMinimapData(UCHAR_MAX);
    ChozoStatueHintDeterminePath(FALSE);
    PauseScreenMapSetSpawnPosition(0);

    PauseScreenMapCheckExploredAreas();
    PauseScreenCheckAreasWithTargets();
    PauseScreenDetermineMapsViewable();
    LoadPauseScreenBgPalette();
    PauseScreenUpdateBottomVisorOverlay(2, 2);

    /* Completed save: show item counts and IGT (draws nothing otherwise) */
    PauseScreenDrawCompletionInfo(FALSE);

    if (IS_NDS_WIDE())
        nds_upload_visor_bg2_32x24(PAUSE_SCREEN_EWRAM.mapScreenOverlayTilemap, 0u);
    else
        DmaTransfer(3, PAUSE_SCREEN_EWRAM.mapScreenOverlayTilemap, VRAM_BASE + 0xD000, sizeof(PAUSE_SCREEN_EWRAM.mapScreenOverlayTilemap), 16);

    /* Persistent area name banner centered in top purple visor box */
    {
        Area areaIdx = (gCurrentArea < MAX_AMOUNT_OF_AREAS - 1) ? gCurrentArea : AREA_TEST;
        PAUSE_SCREEN_DATA.overlayOam[0].oamId = sPauseScreenAreaIconsData[areaIdx].nameOamId;
        PAUSE_SCREEN_DATA.overlayOam[0].exists = TRUE;
        PAUSE_SCREEN_DATA.overlayOam[0].yPosition = IS_NDS_WIDE() ? (u16)(s16)(12 - 16 * PIXEL_SIZE) : 12;
        PAUSE_SCREEN_DATA.overlayOam[0].xPosition = BLOCK_SIZE * 7 + QUARTER_BLOCK_SIZE;
        PAUSE_SCREEN_DATA.overlayOam[0].priority = 1;
        PAUSE_SCREEN_DATA.overlayOam[0].boundBackground = 4;
    }

    PAUSE_SCREEN_DATA.samusIconOam[0].oamId =
        (gEquipment.suitType != SUIT_SUITLESS) ? SAMUS_ICON_OAM_ID_SUIT : SAMUS_ICON_OAM_ID_SUITLESS;
    PAUSE_SCREEN_DATA.samusIconOam[0].exists = TRUE;
    PAUSE_SCREEN_DATA.samusIconOam[0].xPosition = gMinimapX * HALF_BLOCK_SIZE;
    PAUSE_SCREEN_DATA.samusIconOam[0].yPosition = gMinimapY * HALF_BLOCK_SIZE;
    PAUSE_SCREEN_DATA.samusIconOam[0].boundBackground = 3;
    PAUSE_SCREEN_DATA.samusIconOam[0].priority = 3;

    PAUSE_SCREEN_DATA.bossIconOam[0].boundBackground = 3;
    PAUSE_SCREEN_DATA.bossIconOam[0].priority = 3;
    PauseScreenUpdateBossIcons();

    /* Configure Sub Engine for map + visor overlay (BG1 + BG2 + BG3 + OBJ) */
    PAUSE_SCREEN_DATA.bg1cnt = CREATE_BGCNT(0, 25, sPauseScreen_BgCntPriority[BGCNT_HIGH_MID_PRIORITY], BGCNT_SIZE_256x256);
    PAUSE_SCREEN_DATA.bg2cnt = CREATE_BGCNT(0, 26, sPauseScreen_BgCntPriority[BGCNT_LOW_MID_PRIORITY], BGCNT_SIZE_256x256);
    PAUSE_SCREEN_DATA.bg3cnt = CREATE_BGCNT(2, 28, sPauseScreen_BgCntPriority[BGCNT_LOW_PRIORITY], BGCNT_SIZE_512x512);
    PAUSE_SCREEN_DATA.bldcnt = BLDCNT_BG2_FIRST_TARGET_PIXEL | BLDCNT_ALPHA_BLENDING_EFFECT |
        BLDCNT_BG3_SECOND_TARGET_PIXEL | BLDCNT_OBJ_SECOND_TARGET_PIXEL | BLDCNT_BACKDROP_SECOND_TARGET_PIXEL;
    PAUSE_SCREEN_DATA.dispcnt = DCNT_BG1 | DCNT_BG2 | DCNT_BG3 | DCNT_OBJ;

    WRITE_16(REG_BG0CNT, 0);
    WRITE_16(REG_BG1CNT, PAUSE_SCREEN_DATA.bg1cnt);
    WRITE_16(REG_BG2CNT, PAUSE_SCREEN_DATA.bg2cnt);
    WRITE_16(REG_BG3CNT, PAUSE_SCREEN_DATA.bg3cnt);
    WRITE_16(REG_BG1HOFS, 0);
    WRITE_16(REG_BG1VOFS, SUB_PIXEL_TO_PIXEL(BLOCK_SIZE * 16) & 0x1FFu);
    WRITE_16(REG_BG2HOFS, 0);
    WRITE_16(REG_BG2VOFS, 0);
    WRITE_16(REG_BLDCNT, PAUSE_SCREEN_DATA.bldcnt);
    WRITE_16(REG_BLDALPHA, C_16_2_8(6, 10));
    WRITE_16(REG_BLDY, 0);
    WRITE_16(REG_MOSAIC, 0);

    sSubLiveBg3Hofs = SUB_PIXEL_TO_PIXEL(gBg3HOFS_NonGameplay) & 0x1FFu;
    sSubLiveBg3Vofs = SUB_PIXEL_TO_PIXEL(gBg3VOFS_NonGameplay) & 0x1FFu;
    WRITE_16(REG_BG3HOFS, sSubLiveBg3Hofs);
    WRITE_16(REG_BG3VOFS, sSubLiveBg3Vofs);

    build_live_sub_oam();
    nds_oam_copy(sSubOamData, sizeof(sSubOamData));

    WRITE_16(REG_DISPCNT, PAUSE_SCREEN_DATA.dispcnt);

    sLastArea = gCurrentArea;
    sLastMapX = gMinimapX;
    sLastMapY = gMinimapY;
    sLastSuitType = gEquipment.suitType;
    sLastIgtSeconds = gInGameTimer.seconds;
    sLastTankSum = live_tank_sum();
    sCompletionRefresh = 30;
    sLiveInitialized = 1;
    sSubLiveActive = 1;
    sSubSyncFadeOut = 0;

    if (gSubGameMode1 == SUB_GAME_MODE_DOOR_TRANSITION &&
        gColorFading.type != COLOR_FADING_NONE &&
        !nds_sub_screen_is_enabled())
    {
        sSubSyncFadeIn = 1;
        nds_sub_screen_enable_keep_dim();
    }
    else
    {
        sSubSyncFadeIn = 0;
        nds_sub_screen_set_enabled(1u);
    }

    nds_hal_set_engine(NDS_ENGINE_MAIN);
}

void nds_sub_map_sync_color_fading(u8 useSecondColorSet, u8 stage, u8 color)
{
    if (!NDS_TOUCH_ENABLED() || gMainGameMode != GM_INGAME)
        return;

    if (!useSecondColorSet)
    {
        if (sSubSyncFadeIn)
        {
            if (stage >= COLOR_FADING_STAGE_FINISHED)
            {
                nds_sub_screen_queue_dim_vblank(0u);
                sSubSyncFadeIn = 0;
            }
            else
            {
                u8 dim = (color >= 32u) ? 0u : (u8)((32u - color + 1u) >> 1);
                if (dim > 16u)
                    dim = 16u;
                nds_sub_screen_queue_dim_vblank(dim);
            }
        }
    }
    else
    {
        if (!sSubSyncFadeOut && (sSubLiveActive || nds_sub_screen_is_enabled()) &&
            gSubGameMode1 == SUB_GAME_MODE_LOADING_ROOM &&
            (gCurrentArea != sLastArea ||
             (gCurrentCutscene != 0 &&
              gCurrentCutscene != CUTSCENE_KRAID_RISING &&
              gCurrentCutscene != CUTSCENE_RIDLEY_SPAWNING &&
              gCurrentCutscene != CUTSCENE_MECHA_RIDLEY_SEES_SAMUS &&
              gCurrentCutscene != CUTSCENE_SAMUS_IN_BLUE_SHIP) ||
             gTourianEscapeCutsceneStage != 0 ||
             gColorFading.type == COLOR_FADING_ESCAPE_FAILED ||
             gColorFading.type == COLOR_FADING_CHOZODIA_ESCAPE))
        {
            sSubSyncFadeOut = 1;
        }

        if (sSubSyncFadeOut)
        {
            if (stage >= COLOR_FADING_STAGE_FINISHED)
            {
                nds_sub_screen_queue_off_vblank();
                sSubLiveActive = 0;
                sSubOamDirty = 0;
                sLiveInitialized = 0;
                sSubSyncFadeOut = 0;
            }
            else
            {
                u8 dim = (u8)((color + 1u) >> 1);
                if (dim > 16u)
                    dim = 16u;
                nds_sub_screen_queue_dim_vblank(dim);
            }
        }
    }
}

void nds_sub_map_update_live(void)
{
    if (!NDS_TOUCH_ENABLED() || sSeamlessPause || gSubGameMode1 == 0)
        return;

    /* Wait for any prior fade-out (e.g. Chozo BG from a cutscene) to finish before loading live map */
    if (nds_sub_screen_is_fading_out())
        return;

    /* Keep bottom screen off during in-game opening/landing cutscenes until Samus opens her eyes
     * in IGC_CLOSE_UP (stage 4 transfers sSamusCloseUpEyesGfx_1 and advances stage to 5). */
    u8 openingEyesOpened = (gInGameCutscene.cutsceneNumber == (IGC_CLOSE_UP | IGC_STARTED_FLAG) &&
        gInGameCutscene.stage >= 5) ? 1u : 0u;
    if ((gHideHud && !openingEyesOpened) || gShipLandingFlag)
    {
        if (sSubLiveActive || nds_sub_screen_is_enabled())
        {
            sSubLiveActive = 0;
            sSubOamDirty = 0;
            sLiveInitialized = 0;
            nds_sub_screen_set_enabled(0u);
        }
        return;
    }

    /* Fade out the bottom screen in sync with the top screen during area transitions (elevators),
     * cutscenes, escapes, or Samus dying. */
    if (gSubGameMode1 == SUB_GAME_MODE_DYING)
    {
        if (sSubLiveActive || nds_sub_screen_is_enabled())
        {
            sSubLiveActive = 0;
            sSubOamDirty = 0;
            sLiveInitialized = 0;
            sSubSyncFadeIn = 0;
            sSubSyncFadeOut = 0;
            nds_sub_screen_set_enabled(0u);
        }
        return;
    }

    if (gSubGameMode1 == SUB_GAME_MODE_LOADING_ROOM &&
         (gCurrentArea != sLastArea ||
          (gCurrentCutscene != 0 &&
           gCurrentCutscene != CUTSCENE_KRAID_RISING &&
           gCurrentCutscene != CUTSCENE_RIDLEY_SPAWNING &&
           gCurrentCutscene != CUTSCENE_MECHA_RIDLEY_SEES_SAMUS &&
           gCurrentCutscene != CUTSCENE_SAMUS_IN_BLUE_SHIP) ||
          gTourianEscapeCutsceneStage != 0 ||
          gColorFading.type == COLOR_FADING_ESCAPE_FAILED ||
          gColorFading.type == COLOR_FADING_CHOZODIA_ESCAPE))
    {
        if (sSubLiveActive || nds_sub_screen_is_enabled())
        {
            sSubSyncFadeIn = 0;
            if (gColorFading.type != COLOR_FADING_NONE)
            {
                sSubSyncFadeOut = 1;
            }
            else
            {
                sSubLiveActive = 0;
                sSubOamDirty = 0;
                sLiveInitialized = 0;
                sSubSyncFadeOut = 0;
                nds_sub_screen_set_enabled(0u);
            }
        }
        return;
    }

    if (gSubGameMode1 == SUB_GAME_MODE_PLAYING)
    {
        sSubSyncFadeOut = 0;
        if (sSubSyncFadeIn)
        {
            sSubSyncFadeIn = 0;
            if (nds_sub_screen_is_enabled() && nds_sub_screen_get_dim() > 0)
                nds_sub_screen_set_dim_immediate(0u);
        }
    }

    if (!sLiveInitialized || gCurrentArea != sLastArea || gEquipment.suitType != sLastSuitType)
    {
        nds_sub_map_init_live();
        return;
    }

    nds_hal_set_engine(NDS_ENGINE_SUB);

    if (gMinimapX != sLastMapX || gMinimapY != sLastMapY || gUpdateMinimapFlag != 0)
    {
        DmaTransfer(3, gDecompressedMinimapVisitedTiles, VRAM_BASE + 0xE000,
            sizeof(gDecompressedMinimapVisitedTiles), 16);

        if (gCurrentArea < MAX_AMOUNT_OF_AREAS)
        {
            memcpy(PAUSE_SCREEN_EWRAM.mapTilemaps[gCurrentArea],
                gDecompressedMinimapVisitedTiles, sizeof(gDecompressedMinimapVisitedTiles));
        }

        PAUSE_SCREEN_DATA.mapX = gMinimapX;
        PAUSE_SCREEN_DATA.mapY = gMinimapY;
        PAUSE_SCREEN_DATA.samusIconOam[0].xPosition = gMinimapX * HALF_BLOCK_SIZE;
        PAUSE_SCREEN_DATA.samusIconOam[0].yPosition = gMinimapY * HALF_BLOCK_SIZE;

        if (gUpdateMinimapFlag == 1)
            ChozoStatueHintDeterminePath(FALSE);

        PauseScreenMapSetSpawnPosition(0);

        sLastMapX = gMinimapX;
        sLastMapY = gMinimapY;
    }

    /* Re-upload tank/IGT graphics and redraw shortly after (re)initialisation so the
     * completion info is correct on a fresh game start, not only after a pause. */
    if (sCompletionRefresh != 0)
    {
        sCompletionRefresh--;
        if (gGameCompletion.completedGame && (sCompletionRefresh == 29 || sCompletionRefresh == 0))
        {
            CallLZ77UncompVram(sTankIconsGfx, VRAM_BASE + 0x13000);
            PauseScreenDrawCompletionInfo(FALSE);
            sLastIgtSeconds = gInGameTimer.seconds;
            sLastTankSum = live_tank_sum();
        }
    }

    if (gGameCompletion.completedGame &&
        (gInGameTimer.seconds != sLastIgtSeconds || live_tank_sum() != sLastTankSum))
    {
        PauseScreenCountTanksInArea();
        PauseScreenDrawIgtAndTanks(FALSE, FALSE);
        PauseScreenDrawIgtAndTanks(FALSE, TRUE);
        sLastIgtSeconds = gInGameTimer.seconds;
        sLastTankSum = live_tank_sum();
    }

    UpdateMinimapAnimatedPalette();
    build_live_sub_oam();

    sSubLiveBg3Hofs = SUB_PIXEL_TO_PIXEL(gBg3HOFS_NonGameplay) & 0x1FFu;
    sSubLiveBg3Vofs = SUB_PIXEL_TO_PIXEL(gBg3VOFS_NonGameplay) & 0x1FFu;
    sSubOamDirty = 1;

    nds_hal_set_engine(NDS_ENGINE_MAIN);
}

void nds_sub_map_vblank(void)
{
    if (sPauseBannerActive)
    {
        u32 i;
        if (sPauseBannerPendingUpload)
        {
            u32 *vramDst = (u32 *)(0x06400000u + (u32)sPauseBannerSlot * 0x800u);
            u16 *palDst = (u16 *)(0x05000200u + (u32)sPauseBannerPalRow * 32u);
            for (i = 0; i < (0x800u / sizeof(u32)); i++)
                vramDst[i] = sPauseBannerTiles[i];
            for (i = 0; i < 16u; i++)
                palDst[i] = sPauseBannerPalBuf[i];

            nds_hal_set_engine(NDS_ENGINE_MAIN);
            nds_oam_copy(sMainPauseOamData, sizeof(sMainPauseOamData));
            nds_main_screen_set_undim_scanline((u16)(sPauseBannerSlideY[0] - (NDS_TOP_IS_GBA() ? NDS_SCREEN_OFFSET_Y : 0u)));
            sPauseBannerPendingUpload = 0;
            sPauseBannerAnimStep = 1;
        }
        else if (sPauseBannerAnimStep < ARRAY_SIZE(sPauseBannerSlideY))
        {
            u8 y = (u8)(sPauseBannerSlideY[sPauseBannerAnimStep++] - (NDS_TOP_IS_GBA() ? NDS_SCREEN_OFFSET_Y : 0u));
            u32 baseIdx = nds_border_oam_count(NDS_ENGINE_MAIN);
            vu16 *mainOam = (vu16 *)0x07000000u;
            for (i = 0; i < NDS_PAUSE_BANNER_OAM_COUNT; i++)
            {
                u16 attr0 = (u16)((sMainPauseOamData[i].all.attr0 & 0xFF00u) | y);
                sMainPauseOamData[i].all.attr0 = attr0;
                mainOam[(baseIdx + i) * 4u] = attr0;
            }
            nds_main_screen_set_undim_scanline(y);
        }
    }

    if (!sSubLiveActive || !sSubOamDirty)
        return;

    nds_hal_set_engine(NDS_ENGINE_SUB);
    nds_oam_copy(sSubOamData, sizeof(sSubOamData));
    nds_io_write16((void *)0x0400001Cu, sSubLiveBg3Hofs);
    nds_io_write16((void *)0x0400001Eu, sSubLiveBg3Vofs);
    sSubOamDirty = 0;
}

void nds_sub_map_enter_pause(void)
{
    sSubLiveActive = 0;
    sSubOamDirty = 0;
    sSeamlessPause = 1;

    sSavedSubGameMode1 = gSubGameMode1;
    sSavedSubGameMode3 = gSubGameMode3;
    sSavedMessage = gCurrentMessage;
    sSavedSuitMiscActivation = gEquipment.suitMiscActivation;
    memcpy(sSavedMainOamData, gOamData, sizeof(sSavedMainOamData));
    sSavedMainNextOamSlot = gNextOamSlot;

    /* Show the "PAUSE" bottom banner (area banner style) when pausing gameplay */
    if (gPauseScreenFlag == PAUSE_SCREEN_PAUSE_OR_CUTSCENE)
        pause_banner_prepare();

    /* Smoothly dim the Top Screen (gameplay remains visible & frozen in place) */
    nds_main_screen_set_dim(NDS_PAUSE_DIM_LEVEL);

    gSubGameModeStage = 0;
    gMainGameMode = GM_MAP_SCREEN;
}

void nds_sub_map_exit_pause(u8 prevPauseFlag)
{
    /* Restore Main Engine OAM buffer BEFORE re-enabling VBlankCodeInGame so the first
     * VBlank after unpausing never copies Pause Screen OAM sprites to the Top Screen. */
    memcpy(gOamData, sSavedMainOamData, sizeof(sSavedMainOamData));
    gNextOamSlot = sSavedMainNextOamSlot;

    if (sPauseBannerActive)
    {
        u32 i;
        u32 *vramDst = (u32 *)(0x06400000u + (u32)sPauseBannerSlot * 0x800u);
        const u32 *vramSrc = (const u32 *)sSavedPauseBannerVram;
        u16 *palDst = (u16 *)(0x05000200u + (u32)sPauseBannerPalRow * 32u);

        sPauseBannerActive = 0;
        sPauseBannerPendingUpload = 0;
        nds_main_screen_set_undim_scanline(NDS_SCREEN_HEIGHT);

        /* Restore Main OAM first so banner entries disappear before VRAM/palette restore */
        nds_hal_set_engine(NDS_ENGINE_MAIN);
        nds_oam_copy(sSavedMainOamData, sizeof(sSavedMainOamData));

        for (i = 0; i < (0x800u / sizeof(u32)); i++)
            vramDst[i] = vramSrc[i];
        for (i = 0; i < 16u; i++)
            palDst[i] = sSavedPauseBannerPal[i];
    }

    gSubGameMode1 = sSavedSubGameMode1;
    gSubGameMode3 = sSavedSubGameMode3;
    gCurrentMessage = sSavedMessage;
    gPauseScreenFlag = PAUSE_SCREEN_NONE;
    gMainGameMode = GM_INGAME;
    sSeamlessPause = 0;

    /* Restore Main Engine VBlank callback immediately now that gOamData is restored,
     * so PauseScreenVBlank cannot fire with gameplay OAM during nds_sub_map_init_live(). */
    nds_hal_set_engine(NDS_ENGINE_MAIN);
    CallbackSetVblank(VBlankCodeInGame);
    UpdateMusicAfterPause();

    /* Immediately restore the borderless live map on the Bottom Screen */
    nds_sub_map_init_live();

    /* If Samus's suit activation changed on the Status Screen, refresh Samus's palette */
    if (gEquipment.suitMiscActivation != sSavedSuitMiscActivation)
    {
        SamusCallGfxFunctions();
        DMA3_COPY_16(gSamusPalette, PALRAM_OBJ, gSamusPaletteSize / sizeof(u16));
    }

    /* If a map was just downloaded at a Map Station, refresh the 3x3 top-right HUD minimap too */
    if (prevPauseFlag == PAUSE_SCREEN_MAP_DOWNLOAD)
    {
        MinimapCheckOnTransition();
    }

    /* Preserve the special in-game Varia Suit transformation cutscene after Varia acquisition */
    if (prevPauseFlag == PAUSE_SCREEN_ITEM_ACQUISITION &&
        gCurrentItemBeingAcquired == ITEM_ACQUISITION_VARIA)
    {
        gEquipment.suitMiscActivation &= ~SMF_VARIA_SUIT;
        SamusSetPose(SPOSE_FACING_THE_FOREGROUND);

        gSamusData.xPosition = BLOCK_SIZE * 10 - EIGHTH_BLOCK_SIZE;
        gSamusData.yPosition = BLOCK_SIZE * 8 - ONE_SUB_PIXEL;

        gInGameCutscene.stage = 0;
        gInGameCutscene.queuedCutscene = IGC_GETTING_VARIA;
        InGameCutsceneStart(IGC_GETTING_VARIA);

        gDisablePause = TRUE;
        gSamusWeaponInfo.chargeCounter = 0;
        gSamusData.lastWallTouchedMidAir = TRUE;
        InGameCutsceneCheckStartQueued();
    }

    /* Smoothly undim the Top Screen back to full brightness */
    nds_main_screen_set_dim(0u);
}

#ifdef DUAL_MODE
u8 nds_sub_map_is_seamless_pause_impl(void)
#else
u8 nds_sub_map_is_seamless_pause(void)
#endif
{
    return sSeamlessPause;
}
