#include "room.h"
#include "dma.h"
#include "gba.h"
#include "event.h"

#include "data/empty_datatypes.h"
#include "data/common_pals.h"
#include "data/clipdata_types.h"
#include "data/clipdata_types_tilemap.h"
#include "data/rooms_data.h"

#include "constants/audio.h"
#include "constants/haze.h"
#include "constants/connection.h"
#include "constants/clipdata.h"
#include "constants/event.h"
#include "constants/game_state.h"
#include "constants/samus.h"
#include "constants/room.h"
#include "constants/in_game_cutscene.h"
#include "constants/power_bomb_explosion.h"
#include "constants/menus/pause_screen.h"

#include "structs/audio.h"
#include "structs/haze.h"
#include "structs/animated_graphics.h"
#include "structs/bg_clip.h"
#include "structs/in_game_cutscene.h"
#include "structs/color_effects.h"
#include "structs/clipdata.h"
#include "structs/cutscene.h"
#include "structs/display.h"
#include "structs/demo.h"
#include "structs/game_state.h"
#include "structs/scroll.h"
#include "structs/room.h"
#include "structs/samus.h"
#include "structs/save_file.h"
#include "structs/text.h"
#include "structs/screen_shake.h"
#include "structs/visual_effects.h"

const struct Door* sAreaDoorsPointers[AREA_ENTRY_COUNT] = {
    [AREA_BRINSTAR] = sBrinstarDoors,
    [AREA_KRAID] = sKraidDoors,
    [AREA_NORFAIR] = sNorfairDoors,
    [AREA_RIDLEY] = sRidleyDoors,
    [AREA_TOURIAN] = sTourianDoors,
    [AREA_CRATERIA] = sCrateriaDoors,
    [AREA_CHOZODIA] = sChozodiaDoors,
#ifdef DEBUG
    [AREA_TEST] = sTestDoors,
    [AREA_TEST_1] = sTest123Doors,
    [AREA_TEST_2] = sTest123Doors,
    [AREA_TEST_3] = sTest123Doors
#endif // DEBUG
};

const struct RoomEntryRom* sAreaRoomEntryPointers[AREA_ENTRY_COUNT] = {
    [AREA_BRINSTAR] = sBrinstarRoomEntries,
    [AREA_KRAID] = sKraidRoomEntries,
    [AREA_NORFAIR] = sNorfairRoomEntries,
    [AREA_RIDLEY] = sRidleyRoomEntries,
    [AREA_TOURIAN] = sTourianRoomEntries,
    [AREA_CRATERIA] = sCrateriaRoomEntries,
    [AREA_CHOZODIA] = sChozodiaRoomEntries,
#ifdef DEBUG
    [AREA_TEST] = sTestRoomEntries,
    [AREA_TEST_1] = sTest1RoomEntries,
    [AREA_TEST_2] = sTest2RoomEntries,
    [AREA_TEST_3] = sTest3RoomEntries
#endif // DEBUG
};

/**
 * @brief 55f7c | 26c | Loads the current room
 * 
 */
void RoomLoad(void)
{
#if NDS_DIAGNOSTIC
    if (gMainGameMode == GM_DEMO)
        nds_diagnostic_checkpoint(0xD300u);
#endif
    ClipdataSetupCode();
    RoomReset();

    // Check for PSF
    if (gPauseScreenFlag == PAUSE_SCREEN_NONE)
    {
        // No PSF, fully load room
        RoomLoadEntry();
        ScrollLoad();
        RoomSetBackgroundScrolling();
    }
    // Getting an item, init cutscene
    else if (gPauseScreenFlag == PAUSE_SCREEN_ITEM_ACQUISITION)
    {
        if (gCurrentItemBeingAcquired == ITEM_ACQUISITION_VARIA)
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
        }
    }
    else if (gPauseScreenFlag == PAUSE_SCREEN_FULLY_POWERED_SUIT_ITEMS)
    {
        gEquipment.suitMiscActivation &= ~SMF_GRAVITY_SUIT;
        SamusSetPose(SPOSE_FACING_THE_FOREGROUND);

        gSamusData.xPosition = BLOCK_SIZE * 24 + HALF_BLOCK_SIZE;
        gSamusData.yPosition = BLOCK_SIZE * 31 - ONE_SUB_PIXEL;

        gInGameCutscene.stage = 0;
        gInGameCutscene.queuedCutscene = IGC_GETTING_FULLY_POWERED;
        InGameCutsceneStart(IGC_GETTING_FULLY_POWERED);

        gDisablePause = TRUE;
        gSamusData.lastWallTouchedMidAir = TRUE;
        gCurrentItemBeingAcquired = ITEM_ACQUISITION_GRAVITY;
        gSamusWeaponInfo.chargeCounter = 0;
    }
    else if (gPauseScreenFlag == PAUSE_SCREEN_SUITLESS_ITEMS)
        PlayMusic(MUSIC_CHOZO_RUINS, 0x10);

    // Load graphics
#if NDS_DIAGNOSTIC
    if (gMainGameMode == GM_DEMO)
        nds_diagnostic_checkpoint(0xD310u);
#endif
    RoomLoadTileset();
#if NDS_DIAGNOSTIC
    if (gMainGameMode == GM_DEMO)
        nds_diagnostic_checkpoint(0xD311u);
#endif
    RoomLoadBackgrounds();
#if NDS_DIAGNOSTIC
    if (gMainGameMode == GM_DEMO)
        nds_diagnostic_checkpoint(0xD312u);
#endif
    RoomRemoveNeverReformBlocksAndCollectedTanks();
    gPreviousXPosition = gSamusData.xPosition;
    gPreviousYPosition = gSamusData.yPosition;
    TransparencySetRoomEffectsTransparency();
    InGameCutsceneCheckPlayOnTransition();

    if (gPauseScreenFlag == PAUSE_SCREEN_NONE && !gIsLoadingFile)
    {
        ScrollProcessGeneral();
        gBg1YPosition = gCamera.yPosition;
        gBg1XPosition = gCamera.xPosition;
        ScrollBg3Related();
        ScrollProcessGeneral();
    }

    // Load states, entities
    AnimatedGraphicsCheckPlayLightningEffect();
    RoomUpdateBackgroundsPosition();
    ConnectionLoadDoors();
    ConnectionCheckHatchLockEvents();
    RoomSetInitialTilemap(0);
    RoomSetInitialTilemap(1);
    RoomSetInitialTilemap(2);
    AnimatedGraphicsLoad();
    AnimatedGraphicsTanksAnimationReset();
    HazeSetBackgroundEffect();
    HazeProcess();
    MinimapCheckOnTransition();

    // Check using elevator
    if (!gIsLoadingFile && gSubGameMode3 != 0 && gPauseScreenFlag == PAUSE_SCREEN_NONE && gSamusData.pose == SPOSE_USING_AN_ELEVATOR)
    {
        if (gSamusData.elevatorDirection == KEY_UP)
            gSamusData.yPosition += BLOCK_SIZE * 3;
        else
            gSamusData.yPosition -= BLOCK_SIZE * 3;
        gPreviousYPosition = gSamusData.yPosition;
    }

    InGameCutsceneCheckStartQueued();

    // Update rain sound effect
    if (gRainSoundEffect != RAIN_SOUND_NONE)
    {
        if (gPauseScreenFlag == PAUSE_SCREEN_NONE)
        {
            if (gRainSoundEffect & RAIN_SOUND_PLAYING)
            {
                if (!(gRainSoundEffect & RAIN_SOUND_ENABLED))
                {
                    SoundFade(SOUND_RAIN, CONVERT_SECONDS(1.f / 6));
                    gRainSoundEffect &= ~RAIN_SOUND_PLAYING;
                }
            }
            else if (gRainSoundEffect & RAIN_SOUND_ENABLED)
            {
                SoundPlayNotAlreadyPlaying(SOUND_RAIN);
                gRainSoundEffect |= RAIN_SOUND_PLAYING;
            }
        }
        gRainSoundEffect &= ~RAIN_SOUND_ENABLED;
    }
}

/**
 * @brief 561e8 | 21c | Loads the tileset of the current room
 * 
 */
void RoomLoadTileset(void)
{
    struct TilesetEntry entry;
    u32 backgroundGfxSize;

    entry = sTilesetEntries[gCurrentRoomEntry.tileset];

    gTilemapAndClipPointers.pTilemap = gTilemap;
    gTilemapAndClipPointers.pClipCollisions = gClipdataCollisionTypes;
    gTilemapAndClipPointers.pClipBehaviors = gClipdataBehaviorTypes;

    DmaTransfer(3, entry.pTilemap + 2, gTilemap, sizeof(gTilemap) * 2 * sizeof(u16), 16); // write past?

    if (gCurrentArea > AREA_TEST)
    {
        DmaTransfer(3, sClipdataCollisionTypes_Test, gClipdataCollisionTypes, sizeof(gClipdataCollisionTypes), 16);
        DmaTransfer(3, sClipdataBehaviorTypes_Test, gClipdataBehaviorTypes, sizeof(gClipdataBehaviorTypes), 16);
    }
    else
    {
        DmaTransfer(3, sClipdataCollisionTypes, gClipdataCollisionTypes, sizeof(gClipdataCollisionTypes), 16);
        DmaTransfer(3, sClipdataBehaviorTypes, gClipdataBehaviorTypes, sizeof(gClipdataBehaviorTypes), 16);
    }

    DmaTransfer(3, sCommonTilemap, gCommonTilemap, sizeof(gCommonTilemap) * 2, 16); // write past?
    DmaTransfer(3, sClipdataCollisionTypes_Tilemap, gClipdataCollisionTypes_Tilemap, sizeof(gClipdataCollisionTypes_Tilemap), 16);
    DmaTransfer(3, sClipdataBehaviorTypes_Tilemap, gClipdataBehaviorTypes_Tilemap, sizeof(gClipdataBehaviorTypes_Tilemap), 16);

    CallLZ77UncompVram(entry.pTileGraphics, VRAM_BASE + 0x5800);
    DmaTransfer(3, entry.pPalette + 1 * PAL_ROW, PALRAM_BASE + 3 * PAL_ROW_SIZE, PAL_SIZE - 3 * PAL_ROW_SIZE, 16);
    SET_BACKDROP_COLOR(COLOR_BLACK);

    if (gUseMotherShipDoors == TRUE)
    {
        DmaTransfer(3, sCommonTilesMothershipGfx, VRAM_BASE + 0x4800, sizeof(sCommonTilesMothershipGfx), 16);
        // Don't overwrite first color in PALRAM
        DmaTransfer(3, sCommonTilesMotherShipPal + 1, PALRAM_BASE + 2, 3 * PAL_ROW_SIZE - 1 * sizeof(u16), 16);
    }
    else
    {
        DmaTransfer(3, sCommonTilesGfx, VRAM_BASE + 0x4800, sizeof(sCommonTilesGfx), 16);
        // Don't overwrite first color in PALRAM
        DmaTransfer(3, sCommonTilesPal + 1, PALRAM_BASE + 2, 3 * PAL_ROW_SIZE - 1 * sizeof(u16), 16);
    }

    gTilesetTransparentColor.transparentColor = *entry.pPalette;
    gTilesetTransparentColor.field_2 = 0;

#ifdef NDS
    backgroundGfxSize = nds_read_rom_u8(entry.pBackgroundGraphics, 2) << 8 | nds_read_rom_u8(entry.pBackgroundGraphics, 1);
#else
    backgroundGfxSize = ((u8*)entry.pBackgroundGraphics)[2] << 8 | ((u8*)entry.pBackgroundGraphics)[1];
#endif
    CallLZ77UncompVram(entry.pBackgroundGraphics, VRAM_BASE + 0xfde0 - backgroundGfxSize);
    BitFill(3, 0, VRAM_BASE + 0xFFE0, 0x20, 32);

    if (gPauseScreenFlag != PAUSE_SCREEN_NONE)
        return;

    gCurrentRoomEntry.animatedTileset = gAnimatedGraphicsEntry.tileset = entry.animatedTileset;
    gCurrentRoomEntry.animatedPalette = gAnimatedGraphicsEntry.palette = entry.animatedPalette;

    if (gCurrentRoomEntry.bg2Prop == BG_PROP_MOVING)
        BitFill(3, 0x40, VRAM_BASE + 0x2000, 0x1000, 16);
}

/**
 * 56404 | 168 | Load the current room entry
 * 
 */
void RoomLoadEntry(void)
{
    struct RoomEntryRom entry;

    entry = sAreaRoomEntryPointers[gCurrentArea][gCurrentRoom];

    gCurrentRoomEntry.tileset = entry.tileset;

    gCurrentRoomEntry.bg0Prop = entry.bg0Prop;
    gCurrentRoomEntry.bg1Prop = entry.bg1Prop;
    gCurrentRoomEntry.bg2Prop = entry.bg2Prop;
    gCurrentRoomEntry.bg3Prop = entry.bg3Prop;

    gCurrentRoomEntry.bg3Scrolling = entry.bg3Scrolling;
    gCurrentRoomEntry.transparency = entry.transparency;

    gCurrentRoomEntry.mapX = entry.mapX;
    gCurrentRoomEntry.mapY = entry.mapY;

    gCurrentRoomEntry.visualEffect = entry.effect;
    gCurrentRoomEntry.musicTrack = entry.musicTrack;

    gCurrentRoomEntry.effectY = (entry.effectY != UCHAR_MAX) ? entry.effectY * BLOCK_SIZE : USHORT_MAX;

    gSpritesetEntryUsed = 0;
    gCurrentRoomEntry.firstSpriteLayerEvent = entry.firstSpriteLayerEvent;
    gCurrentRoomEntry.secondSpriteLayerEvent = entry.secondSpriteLayerEvent;

    if (gCurrentRoomEntry.secondSpriteLayerEvent != EVENT_NONE && CHECK_EVENT(gCurrentRoomEntry.secondSpriteLayerEvent))
    {
        gCurrentRoomEntry.pSpriteLayer = entry.pSecondSpriteLayer;
        gSpriteset = entry.secondSpriteset;
        gSpritesetEntryUsed = 2;
    }

    if (gCurrentRoomEntry.firstSpriteLayerEvent != EVENT_NONE && gSpritesetEntryUsed == 0
        && CHECK_EVENT(gCurrentRoomEntry.firstSpriteLayerEvent))
    {
        gCurrentRoomEntry.pSpriteLayer = entry.pFirstSpriteLayer;
        gSpriteset = entry.firstSpriteset;
        gSpritesetEntryUsed = 1;
    }

    if (gSpritesetEntryUsed == 0)
    {
        gCurrentRoomEntry.pSpriteLayer = entry.pDefaultSpriteLayer;
        gSpriteset = entry.defaultSpriteset;
    }

    gCurrentRoomEntry.scrollsFlag = ROOM_SCROLLS_FLAG_NO_SCROLLS;
    gCurrentRoomEntry.damageEffect = EFFECT_NONE;
    gCurrentRoomEntry.bg0Size = 0;
    gCurrentRoomEntry.bg3Size = 0;

    if (gSpritesetEntryUsed != 0 && gCurrentRoomEntry.bg0Prop == 0x44)
    {
        gWaitingSpacePiratesPosition.x = 0x8000;
        gWaitingSpacePiratesPosition.y = 0x8000;
    }

    gCurrentRoomEntry.bg3FromBottomFlag = FALSE;

    if (gCurrentRoomEntry.bg3Prop == BG_PROP_STARTS_FROM_BOTTOM)
    {
        gCurrentRoomEntry.bg3FromBottomFlag = TRUE;
        gBg0Movement.type = BG0_MOVEMENT_WATER_CLOUDS;
    }
}

#if defined(NDS) || defined(DUAL_MODE)
static u8 RoomIsSolidClip(u16 clip)
{
    return clip < CLIPDATA_COUNT && gClipdataCollisionTypes[clip] == CLIPDATA_TYPE_SOLID;
}

#define NDS_FLOOR_POOL_MAX 16

static u8 RoomIsStrictFlatFloor(const u16* clip, const u16* bg1, u16 w, s32 x, s32 y)
{
    return RoomIsSolidClip(clip[y * w + x]) &&
           clip[(y - 1) * w + x] == 0 &&
           RoomIsSolidClip(clip[y * w + (x - 1)]) &&
           RoomIsSolidClip(clip[y * w + (x + 1)]) &&
           clip[(y - 1) * w + (x - 1)] == 0 &&
           clip[(y - 1) * w + (x + 1)] == 0 &&
           bg1[y * w + x] >= 0x60;
}

static s32 RoomBuildFloorTilePool(const u16* clip, const u16* bg1, u16 w, u16 h, u16* pool)
{
    u16 rowIds[16];
    u16 rowCounts[16];
    s32 numRows = 0;
    u16 domRow = 0;
    u16 bestRowCount = 0;
    s32 bestLen = 0;
    s32 bestStartX = 0;
    s32 bestY = 0;
    s32 x, y, i;

    // 1. Find the dominant tileset row (tile & 0xFFF0) among strict flat walkable interior floors
    // (pure air above tile and both horizontal neighbors, excluding slopes and wall corners).
    for (y = 2; y < h - 2; y++)
    {
        for (x = 2; x < w - 2; x++)
        {
            u16 rowId;

            if (!RoomIsStrictFlatFloor(clip, bg1, w, x, y))
                continue;

            rowId = bg1[y * w + x] & 0xFFF0;
            for (i = 0; i < numRows; i++)
            {
                if (rowIds[i] == rowId)
                {
                    rowCounts[i]++;
                    break;
                }
            }
            if (i == numRows && numRows < 16)
            {
                rowIds[numRows] = rowId;
                rowCounts[numRows] = 1;
                numRows++;
            }
        }
    }

    for (i = 0; i < numRows; i++)
    {
        if (rowCounts[i] > bestRowCount)
        {
            bestRowCount = rowCounts[i];
            domRow = rowIds[i];
        }
    }

    if (bestRowCount > 0)
    {
        // 2. Extract the longest contiguous strict-flat floor run restricted to the dominant row
        for (y = 2; y < h - 2; y++)
        {
            s32 runStart = -1;

            for (x = 2; x <= w - 2; x++)
            {
                u8 match = (x < w - 2) &&
                           RoomIsStrictFlatFloor(clip, bg1, w, x, y) &&
                           ((bg1[y * w + x] & 0xFFF0) == domRow);

                if (match)
                {
                    if (runStart < 0)
                        runStart = x;
                }
                else if (runStart >= 0)
                {
                    s32 runLen = x - runStart;
                    if (runLen > bestLen)
                    {
                        bestLen = runLen;
                        bestStartX = runStart;
                        bestY = y;
                    }
                    runStart = -1;
                }
            }
        }

        if (bestLen >= 2)
        {
            s32 startOffset = 0;
            s32 outLen = bestLen;

            if (outLen > NDS_FLOOR_POOL_MAX)
            {
                startOffset = (bestLen - NDS_FLOOR_POOL_MAX) / 2;
                outLen = NDS_FLOOR_POOL_MAX;
            }

            for (i = 0; i < outLen; i++)
                pool[i] = bg1[bestY * w + (bestStartX + startOffset + i)];

            return outLen;
        }

        // 3. If contiguous runs in domRow are only 1 tile wide, collect distinct domRow flat-floor tiles
        bestLen = 0;
        for (y = 2; y < h - 2 && bestLen < 8; y++)
        {
            for (x = 2; x < w - 2 && bestLen < 8; x++)
            {
                u16 tile;

                if (!RoomIsStrictFlatFloor(clip, bg1, w, x, y))
                    continue;

                tile = bg1[y * w + x];
                if ((tile & 0xFFF0) != domRow)
                    continue;

                for (i = 0; i < bestLen; i++)
                {
                    if (pool[i] == tile)
                        break;
                }
                if (i == bestLen)
                    pool[bestLen++] = tile;
            }
        }

        if (bestLen > 0)
            return bestLen;
    }

    // 4. Fallback: collect up to 8 distinct walkable interior floor tiles
    bestLen = 0;
    for (y = 2; y < h - 2 && bestLen < 8; y++)
    {
        for (x = 2; x < w - 2 && bestLen < 8; x++)
        {
            u16 tile;

            if (!RoomIsSolidClip(clip[y * w + x]) || clip[(y - 1) * w + x] != 0)
                continue;

            tile = bg1[y * w + x];
            if (tile < 0x60)
                continue;

            for (i = 0; i < bestLen; i++)
            {
                if (pool[i] == tile)
                    break;
            }
            if (i == bestLen)
                pool[bestLen++] = tile;
        }
    }

    if (bestLen > 0)
        return bestLen;

    pool[0] = 0x005F;
    return 1;
}

/**
 * @brief Sanitizes room border padding (x=0..1, w-2..w-1, y=0..1, h-2..h-1)
 * exposed by the 256x192 NDS viewport.
 */
static void RoomSanitizeNdsBorders(void)
{
    u16 w = gBgPointersAndDimensions.clipdataWidth;
    u16 h = gBgPointersAndDimensions.clipdataHeight;
    u16* clip = gBgPointersAndDimensions.pClipDecomp;
    u16* bg1 = gBgPointersAndDimensions.backgrounds[1].pDecomp;
    u16* bg2 = gBgPointersAndDimensions.backgrounds[2].pDecomp;
    u16* bg0 = gBgPointersAndDimensions.backgrounds[0].pDecomp;
    u8 hasBg2;
    u8 canUseBg2;
    u8 hasBg0;
    u16 floorPool[NDS_FLOOR_POOL_MAX];
    s32 floorPoolLen;
    s32 x, y;

    // Skip the large speed-booster ramp room before Kraid (AREA_KRAID, room 28)
    if (gCurrentArea == AREA_KRAID && gCurrentRoom == 28)
        return;

    if (w < 6 || h < 6)
        return;

    if (gBgPointersAndDimensions.backgrounds[1].width != w ||
        gBgPointersAndDimensions.backgrounds[1].height != h)
        return;

    hasBg2 = (gCurrentRoomEntry.bg2Prop & BG_PROP_RLE_COMPRESSED) &&
             gBgPointersAndDimensions.backgrounds[2].width == w &&
             gBgPointersAndDimensions.backgrounds[2].height == h;
    canUseBg2 = hasBg2 && !(gCurrentRoomEntry.bg2Prop & BG_PROP_CAN_SCROLL);

    hasBg0 = (gCurrentRoomEntry.bg0Prop & BG_PROP_RLE_COMPRESSED) &&
             gBgPointersAndDimensions.backgrounds[0].width == w &&
             gBgPointersAndDimensions.backgrounds[0].height == h;

    // 1. Extend edge hatch tunnels and open door transitions into x=0..1 and x=w-2..w-1
    for (y = 1; y < h - 1; y++)
    {
        s32 row = y * w;

        // Left edge door transition (x = 2)
        if (clip[row + 2] == 0x20)
        {
            u16 t2 = bg1[row + 2];
            u16 t1 = bg1[row + 1];

            if ((t2 & 0xFFCF) == 0x0002)
            {
                u16 tunnel = t2 + 1; // 0x0003, 0x0013, 0x0023, 0x0033
                if (t1 != tunnel)
                {
                    bg1[row + 1] = tunnel;
                    bg1[row + 0] = tunnel;
                }
            }
            else if (t1 == 0x005F && t2 != 0x005F)
            {
                bg1[row + 1] = t2;
                bg1[row + 0] = t2;
            }

            if (hasBg2 && bg2[row + 1] == 0 && bg2[row + 2] != 0)
            {
                bg2[row + 1] = bg2[row + 2];
                if (bg2[row + 0] == 0)
                    bg2[row + 0] = bg2[row + 2];
            }
        }

        // Right edge door transition (x = w - 3)
        if (clip[row + (w - 3)] == 0x20)
        {
            u16 t2 = bg1[row + (w - 3)];
            u16 t1 = bg1[row + (w - 2)];

            if ((t2 & 0xFFCF) == 0x0001)
            {
                u16 tunnel = t2 + 2; // 0x0003, 0x0013, 0x0023, 0x0033
                if (t1 != tunnel)
                {
                    bg1[row + (w - 2)] = tunnel;
                    bg1[row + (w - 1)] = tunnel;
                }
            }
            else if (t1 == 0x005F && t2 != 0x005F)
            {
                bg1[row + (w - 2)] = t2;
                bg1[row + (w - 1)] = t2;
            }

            if (hasBg2 && bg2[row + (w - 2)] == 0 && bg2[row + (w - 3)] != 0)
            {
                bg2[row + (w - 2)] = bg2[row + (w - 3)];
                if (bg2[row + (w - 1)] == 0)
                    bg2[row + (w - 1)] = bg2[row + (w - 3)];
            }
        }
    }

    // 2. Backfill solid border tiles onto BG2 (behind BG1) when available,
    // so partially transparent BG1 foreground art renders in front with no holes.
    floorPoolLen = 0;

    // Bottom border row (y = h - 2)
    for (x = 1; x < w - 1; x++)
    {
        s32 idx = (h - 2) * w + x;
        s32 above = (h - 3) * w + x;
        s32 below = (h - 1) * w + x;
        u16 fillTile;

        if (!RoomIsSolidClip(clip[idx]))
            continue;

        if (!RoomIsSolidClip(clip[above]))
        {
            // Walkable bottom floor (e.g. submerged liquid floor)
            if (floorPoolLen == 0)
                floorPoolLen = RoomBuildFloorTilePool(clip, bg1, w, h, floorPool);
            fillTile = floorPool[x % floorPoolLen];
        }
        else if (bg1[above] != 0)
        {
            // Sub-floor behind visually solid ground (skip open under-bridge chasms/shafts)
            fillTile = 0x005F;
        }
        else
        {
            continue;
        }

        if (canUseBg2)
        {
            if (bg2[idx] == 0)
                bg2[idx] = fillTile;
            if (bg2[below] == 0)
                bg2[below] = 0x005F;
        }
        else
        {
            if (bg1[idx] == 0)
                bg1[idx] = fillTile;
            if (bg1[below] == 0)
                bg1[below] = 0x005F;
        }
    }

    // Top border row (y = 1) — only when y = 2 is both solid and visually painted
    for (x = 1; x < w - 1; x++)
    {
        s32 idx = 1 * w + x;
        s32 below = 2 * w + x;
        s32 above = 0 * w + x;

        if (!RoomIsSolidClip(clip[idx]) || !RoomIsSolidClip(clip[below]) || bg1[below] == 0)
            continue;

        if (canUseBg2)
        {
            if (bg2[idx] == 0)
                bg2[idx] = 0x005F;
            if (bg2[above] == 0)
                bg2[above] = 0x005F;
        }
        else
        {
            if (bg1[idx] == 0)
                bg1[idx] = 0x005F;
            if (bg1[above] == 0)
                bg1[above] = 0x005F;
        }
    }

    // Left/Right side walls (x = 1 and x = w - 2) — only when interior neighbor is solid and visually painted
    for (y = 1; y < h - 1; y++)
    {
        s32 row = y * w;

        if (RoomIsSolidClip(clip[row + 1]) && RoomIsSolidClip(clip[row + 2]) && bg1[row + 2] != 0)
        {
            if (canUseBg2)
            {
                if (bg2[row + 1] == 0)
                    bg2[row + 1] = 0x005F;
                if (bg2[row + 0] == 0)
                    bg2[row + 0] = 0x005F;
            }
            else
            {
                if (bg1[row + 1] == 0)
                    bg1[row + 1] = 0x005F;
                if (bg1[row + 0] == 0)
                    bg1[row + 0] = 0x005F;
            }
        }

        if (RoomIsSolidClip(clip[row + (w - 2)]) && RoomIsSolidClip(clip[row + (w - 3)]) && bg1[row + (w - 3)] != 0)
        {
            if (canUseBg2)
            {
                if (bg2[row + (w - 2)] == 0)
                    bg2[row + (w - 2)] = 0x005F;
                if (bg2[row + (w - 1)] == 0)
                    bg2[row + (w - 1)] = 0x005F;
            }
            else
            {
                if (bg1[row + (w - 2)] == 0)
                    bg1[row + (w - 2)] = 0x005F;
                if (bg1[row + (w - 1)] == 0)
                    bg1[row + (w - 1)] = 0x005F;
            }
        }
    }

    // 3. Clamp RLE BG0 (liquid / foreground) outward into exposed border ring
    if (hasBg0)
    {
        for (x = 2; x < w - 2; x++)
        {
            if (bg0[1 * w + x] == 0 && bg0[2 * w + x] != 0)
            {
                bg0[1 * w + x] = bg0[2 * w + x];
                if (bg0[0 * w + x] == 0)
                    bg0[0 * w + x] = bg0[2 * w + x];
            }
            if (bg0[(h - 2) * w + x] == 0 && bg0[(h - 3) * w + x] != 0)
            {
                bg0[(h - 2) * w + x] = bg0[(h - 3) * w + x];
                if (bg0[(h - 1) * w + x] == 0)
                    bg0[(h - 1) * w + x] = bg0[(h - 3) * w + x];
            }
        }

        for (y = 1; y < h - 1; y++)
        {
            s32 row = y * w;

            if (bg0[row + 1] == 0 && bg0[row + 2] != 0)
            {
                bg0[row + 1] = bg0[row + 2];
                if (bg0[row + 0] == 0)
                    bg0[row + 0] = bg0[row + 2];
            }
            if (bg0[row + (w - 2)] == 0 && bg0[row + (w - 3)] != 0)
            {
                bg0[row + (w - 2)] = bg0[row + (w - 3)];
                if (bg0[row + (w - 1)] == 0)
                    bg0[row + (w - 1)] = bg0[row + (w - 3)];
            }
        }
    }
}
#endif

/**
 * @brief 5656c | 158 | Loads the backgrounds of the current room
 * 
 */
void RoomLoadBackgrounds(void)
{
    struct RoomEntryRom entry;
    const u8* src;

    // Why
    entry = sAreaRoomEntryPointers[gCurrentArea][gCurrentRoom];

    // Load BG3, always LZ77
#ifdef NDS
    gCurrentRoomEntry.bg3Size = nds_read_rom_u8(entry.pBg3Data, 0);
#else
    gCurrentRoomEntry.bg3Size = *entry.pBg3Data;
#endif
    src = entry.pBg3Data + 4;
    CallLZ77UncompWram(src, gDecompBg3Map);

    if (gPauseScreenFlag == 0)
    {
        if (gSubGameMode3 == 0 || gTourianEscapeCutsceneStage != 0)
            BitFill(3, 0x40, VRAM_BASE + 0x3000, 0x1000, 0x10);

        // Load BG0, either RLE or LZ77
        if (gCurrentRoomEntry.bg0Prop & BG_PROP_RLE_COMPRESSED)
        {
            src = entry.pBg0Data;
            gBgPointersAndDimensions.backgrounds[0].pDecomp = gDecompBg0Map;
            gBgPointersAndDimensions.backgrounds[0].width = *src++;
            gBgPointersAndDimensions.backgrounds[0].height = *src++;
            RoomRleDecompress(TRUE, src, (u8*)gDecompBg0Map);
        }
        else if (gCurrentRoomEntry.bg0Prop & BG_PROP_LZ77_COMPRESSED)
        {
            src = entry.pBg0Data;
            gCurrentRoomEntry.bg0Size = *src;

            src += 4;
            CallLZ77UncompWram(src, gDecompBg0Map);
        }
        
        // Load clipdata, assume RLE
        src = entry.pClipData;
        gBgPointersAndDimensions.pClipDecomp = gDecompClipdataMap;
        gBgPointersAndDimensions.clipdataWidth = *src++;
        gBgPointersAndDimensions.clipdataHeight = *src++;
        RoomRleDecompress(TRUE, src, (u8*)gDecompClipdataMap);

        // Load BG1, assume RLE
        src = entry.pBg1Data;
        gBgPointersAndDimensions.backgrounds[1].pDecomp = gDecompBg1Map;
        gBgPointersAndDimensions.backgrounds[1].width = *src++;
        gBgPointersAndDimensions.backgrounds[1].height = *src++;
        RoomRleDecompress(TRUE, src, (u8*)gDecompBg1Map);

        // Load BG2, force RLE
        if (gCurrentRoomEntry.bg2Prop & BG_PROP_RLE_COMPRESSED)
        {
            src = entry.pBg2Data;
            gBgPointersAndDimensions.backgrounds[2].pDecomp = gDecompBg2Map;
            gBgPointersAndDimensions.backgrounds[2].width = *src++;
            gBgPointersAndDimensions.backgrounds[2].height = *src++;

            RoomRleDecompress(TRUE, src, (u8*)gDecompBg2Map);
        }

#if defined(NDS) || defined(DUAL_MODE)
        if (IS_NDS())
            RoomSanitizeNdsBorders();
#endif
    }
}

void RoomRemoveNeverReformBlocksAndCollectedTanks(void)
{
	BlockRemoveNeverReformBlocks();
	BgClipRemoveCollectedTanks();
}

/**
 * @brief 566d4 | 3f4 | Resets all the room related info during a transition
 * 
 */
void RoomReset(void)
{
    const struct Door* pDoor;
    s32 i;
    s32 yOffset;
    u16 xOffset;
    u16 count;
    u16* ptr;
    s32 temp;
    
    gColorFading.unk_3 = 0;
    gColorFading.fadeTimer = 0;
    gColorFading.status = 0;
    gColorFading.stage = 0;
    gColorFading.workTimer = 0;

    if (gCurrentPowerBomb.animationState != PB_STATE_NONE)
        gScreenShakeX = sScreenShake_Empty;

    gCurrentPowerBomb = sPowerBomb_Empty;
    gWrittenToBldcnt_Internal = 0;
    gScrollCounter = 0;
    gMusicTrackInfo.takingNormalTransition = FALSE;

    if (gSubGameMode3 == 0)
    {
        gMusicTrackInfo.currentRoomTrack = MUSIC_NONE;
        gMusicTrackInfo.unk = FALSE;
        gMusicTrackInfo.pauseScreenFlag = PAUSE_SCREEN_NONE;

        gCurrentClipdataAffectingAction = CAA_NONE;
        gAreaBeforeTransition = UCHAR_MAX;
        gDisableDoorAndTanks = FALSE;
        gCurrentCutscene = 0;

        gLastElevatorUsed = sLastElevatorUsed_Empty;
        gRainSoundEffect = RAIN_SOUND_NONE;

        if (!gIsLoadingFile)
        {
#ifdef DEBUG
            if (gDebugMode)
                gEquipment.downloadedMapStatus = gSectionInfo.downloadedMaps;
#endif // DEBUG
            if (gCurrentDemo.loading)
                unk_60cbc(FALSE);
        }
    
        gDoorPositionStart.x = 0;
        gDoorPositionStart.y = 0;
        gCurrentItemBeingAcquired = 0;

        SramWrite_MostRecentSaveFile();
    }

    ColorFadingSetBg3Position(); // Undefined

    if (gPauseScreenFlag != PAUSE_SCREEN_NONE)
        return;

    gDisableScrolling = FALSE;
    gSlowScrollingTimer = 0;
    gCollectingTank = FALSE;

    gScreenShakeRelated = 0;
    gDisablePause = FALSE;
    gDisableClipdataChangingTransparency = FALSE;
    
    gBackdropColor = 0;
    gScreenYOffset = 0;
    gScreenXOffset = 0;

    gDispcntBackup = 0;
    gInGameCutscene.cutsceneNumber = 0;
    gInGameCutscene.queuedCutscene = 0;

    gEffectYPosition = 0;
    gHatchesState.unlocking = FALSE;
    gHatchesState.hatchesLockedWithTimer = 0;
    gHatchesState.navigationDoorsUnlocking = FALSE;
    gHatchesState.hatchesLockedWithEvent = 0;
    gHatchesState.hatchesLockedWithEventUnlockable = 0;
    gDoorUnlockTimer = 0;

    pDoor = &sAreaDoorsPointers[gCurrentArea][0];
    pDoor += gLastDoorUsed;
    gCurrentRoom = pDoor->sourceRoom;
    gLastDoorProperties = pDoor->type;
    gDisplayLocationText = (pDoor->type >> 6) & 1;

    gDoorPositionStart.x = pDoor->xStart;
    gDoorPositionStart.y = pDoor->yStart;

    gWaitingSpacePiratesPosition = sCoordsX_Empty;
    gLockScreen = sLockScreen_Empty;
    gBackgroundEffect = sBackgroundEffect_Empty;
    gWaterMovement = sWaterMovement_Empty;

    gEffectYPositionOffset = 0;
    gUnusedStruct_3005504 = sUnusedStruct_3005504_Empty;

    gBg0Movement = sBg0Movement_Empty;
    gBg2Movement.xOffset = 0;
    gBg2Movement.yOffset = 0;

    for (i = 0; i < MAX_AMOUNT_OF_BROKEN_BLOCKS; i++)
        gBrokenBlocks[i] = sBrokenBlock_Empty;

    for (i = 0; i < MAX_AMOUNT_OF_BOMB_CHAINS; i++)
        gBombChains[i] = sBombChain_Empty;

    gActiveBombChainTypes = 0;
    gDisableAnimatedGraphicsTimer = 0;

    ptr = EWRAM_BASE + 0x27780;
    for (xOffset = 64; xOffset != 0; xOffset--)
    {
        ptr[xOffset - 1] = 0;
    }

    gScreenShakeY = sScreenShake_Empty;
    gScreenShakeX = sScreenShake_Empty;
    gScreenShakeXOffset = 0;
    gScreenShakeYOffset = 0;

    if (gIsLoadingFile)
        return;

    gCamera.xPosition = 0;
    gCamera.yPosition = 0;
    gCamera.xVelocity = 0;
    gCamera.yVelocity = 0;

    xOffset = pDoor->xStart;
    yOffset = pDoor->yEnd + 1;
    gSamusData.xPosition = xOffset * BLOCK_SIZE + (pDoor->xExit + 8) * 4;
    gSamusData.yPosition = yOffset * BLOCK_SIZE + pDoor->yExit * 4 - 1;

    if (gCurrentDemo.loading)
        unk_60cbc(TRUE);

    gWaitingSpacePiratesPosition.x = gSamusData.xPosition;
    gWaitingSpacePiratesPosition.y = gSamusData.yPosition;

    if (pDoor->xExit > 0)
        gWaitingSpacePiratesPosition.x -= HALF_BLOCK_SIZE;
    else if (pDoor->xExit < 0)
        gWaitingSpacePiratesPosition.x += HALF_BLOCK_SIZE;
    
    if (gSamusDoorPositionOffset != 0)
    {
        if (gSamusDoorPositionOffset < 0)
            gSamusDoorPositionOffset = 0;
        else
        {
            temp = gSamusPhysics.hitboxTop;
            yOffset = (u16)-temp;
            temp = (u16)yOffset;
            if (temp + gSamusDoorPositionOffset > UCHAR_MAX)
                gSamusDoorPositionOffset = UCHAR_MAX - yOffset;
        }

        gSamusData.yPosition -= gSamusDoorPositionOffset;
        gSamusDoorPositionOffset = 0;
    }

    if (gSamusData.standingStatus == STANDING_ENEMY)
        gSamusData.standingStatus = STANDING_MIDAIR;

    gBg1YPosition = 0;
    gBg1XPosition = 0;
    gBg0XPosition = 0;
    gBg0YPosition = 0;
}

/**
 * @brief 56ac8 | 60 | Sets the automatic background scrolling (BG0 and BG3)
 * 
 */
void RoomSetBackgroundScrolling(void)
{
    gBg3Movement = sBg3Movement_Empty;

    switch (gCurrentRoomEntry.bg3Scrolling)
    {
        case BG3_SCROLLING_X_ONLY_ACTIVE:
        case BG3_SCROLLING_X_ONLY_ACTIVE_AGAIN:
        case BG3_SCROLLING_NORMAL_ACTIVE:
            gBg3Movement.active = TRUE;
    }

    if (gCurrentRoomEntry.visualEffect == EFFECT_WATER)
        gBg0Movement.type = BG0_MOVEMENT_WATER_CLOUDS;
    else if (gCurrentRoomEntry.visualEffect == EFFECT_SNOWFLAKES_COLD_KNOCKBACK)
        gBg0Movement.type = BG0_MOVEMENT_SNOWFLAKES;
    else if (gCurrentRoomEntry.visualEffect == EFFECT_SNOWFLAKES_COLD)
        gBg0Movement.type = BG0_MOVEMENT_SNOWFLAKES;

    gInGameCutscene.queuedCutscene = 0;
}

/**
 * @brief 56b28 | 1f0 | Sets up the initial tilemap for the BG specified
 * 
 * @param bgNumber Background number
 */
void RoomSetInitialTilemap(u8 bgNumber)
{
    s32 properties;
    s32 yPosition;
    u16 xPosition;
    s32 i;
    s32 j;

    u16* pDecomp;
    u16 yPos;
    u16 xPos;

    u16 xSize;
    u16 ySize;

    s32 offset;
    u16 iWidth;

    u16 tmpY;
    u16 tmpX;

    u16* dst;
    u16* pTilemap;

    u32 tmpOffset;

    if (bgNumber == 0)
    {
        properties = gCurrentRoomEntry.bg0Prop;
        do {
            yPosition = SUB_PIXEL_TO_BLOCK(gBg0YPosition);
            xPosition = SUB_PIXEL_TO_BLOCK(gBg0XPosition);
        } while (0);
    }
    else if (bgNumber == 1)
    {
        properties = gCurrentRoomEntry.bg1Prop;
        yPosition = SUB_PIXEL_TO_BLOCK(gBg1YPosition);
        xPosition = SUB_PIXEL_TO_BLOCK(gBg1XPosition);
    }
    else
    {
        properties = gCurrentRoomEntry.bg2Prop;
        yPosition = SUB_PIXEL_TO_BLOCK(gBg2YPosition);
        xPosition = SUB_PIXEL_TO_BLOCK(gBg2XPosition);
    }

    if (properties & BG_PROP_RLE_COMPRESSED)
    {
#if defined(NDS) || defined(DUAL_MODE)
        if (IS_NDS())
        {
            xSize = 0x16;
            offset = xPosition - 2;
        }
        else
        {
            xSize = 0x15;
            offset = xPosition - 3;
        }
#else
        xSize = 0x15;

        offset = xPosition - 3;
#endif
        if (offset < 0)
            offset = 0;

        if (xSize > gBgPointersAndDimensions.backgrounds[bgNumber].width - offset)
            xSize = gBgPointersAndDimensions.backgrounds[bgNumber].width - offset;

        xPos = offset;

        ySize = 0x10;

#if defined(NDS) || defined(DUAL_MODE)
        offset = yPosition - (IS_NDS() ? 2 : 3);
#else
        offset = yPosition - 3;
#endif
        if (offset < 0)
            offset = 0;

        if (ySize > gBgPointersAndDimensions.backgrounds[bgNumber].height - offset)
            ySize = gBgPointersAndDimensions.backgrounds[bgNumber].height - offset;

        pDecomp = &gBgPointersAndDimensions.backgrounds[bgNumber].pDecomp[xPos + gBgPointersAndDimensions.backgrounds[bgNumber].width * (u16)offset];
        yPos = offset;

        for (i = 0; i < ySize; i++, yPos++)
        {
            iWidth = i * gBgPointersAndDimensions.backgrounds[bgNumber].width;

            tmpX = xPos;
            for (yPosition = 0; yPosition < xSize; iWidth++, yPosition++, tmpX++)
            {
                dst = VRAM_BASE + bgNumber * 0x1000;

                tmpOffset = 0x800; // Needed to produce matching ASM.
                if (tmpX & 0x10)
                    dst = VRAM_BASE + tmpOffset + bgNumber * 0x1000;

                dst = &dst[(tmpX & 0xF) * 2 + (yPos & 0xF) * 64];

                offset = pDecomp[iWidth];
                offset *= 4;
                pTilemap = &gTilemapAndClipPointers.pTilemap[offset];

                dst[0] = *pTilemap++;
                dst[1] = *pTilemap++;
                dst[32] = *pTilemap++;
                dst[32 + 1] = *pTilemap++;
            }
        }
    }
    else
    {
        s32 *offsetPtr; // Needed to produce matching ASM.

        if (properties == 0)
        {
            BitFill(3, 0x40, VRAM_BASE + bgNumber * 0x1000, 0x1000, 16);
            return;
        }

        offsetPtr = &offset;
        if (properties & BG_PROP_LZ77_COMPRESSED && bgNumber == 0)
        {
            offset = 0x800;
            if (gCurrentRoomEntry.bg0Size & 1)
                offset *= 2;

            if (gCurrentRoomEntry.bg0Size & 2)
                offset *= 2;

            DmaTransfer(3, gDecompBg0Map, VRAM_BASE, offset, 16);
        }
    }
}

/**
 * @brief 56d18 | 110 | RLE decompression algorithm
 * 
 * @param isBg Is background
 * @param src Source address
 * @param dst Destination address
 * @return u32 Size
 */
u32 RoomRleDecompress(u8 isBg, const u8* src, u8* dst)
{
    u32 size;
    s32 length;
    u8* dest;
    u8 numBytes;
    u32 value;
    u32 sizeType;

    // get decompressed size of data
    size = 0;
    length = 0x3000;
    if (!isBg)
    {
        sizeType = *src;
        size = 0x800;
        if (sizeType != 0)
        {
            size = 0x1000;
            if (sizeType == 3)
                size = 0x2000;
        }
        
        src++;
        length = 0x2000;
    }

    BitFill(3, 0, dst, length, 0x10);
    
    // do 2 passes, one for low byte and one for high byte
    for (length = 0; length < 2; )
    {
        dest = dst;
        if (length != 0)
            dest++;

        numBytes = *src++;
        if (numBytes == 1)
        {
            // read 1 byte at a type
            value = *src++;
            length++;

            while (value)
            {
                if (value & 0x80)
                {
                    // compressed, copy next byte
                    value &= 0x7F;
                    if (*src)
                    {
                        while (value)
                        {
                            *dest = *src;
                            dest += 2;
                            value--;
                        }
                    }
                    else
                        dest += value * 2;

                    src++;  
                }
                else
                {
                    // uncompressed, read next bytes
                    while (value)
                    {
                        *dest = *src++;
                        dest += 2;
                        value--;
                    }
                }

                value = *src++;
            }
        }
        else
        {
            // read 2 bytes at a type
            value = *src++;
            value <<= 8;
            value |= *src++;
            length++;

            while (value)
            {
                if (value & 0x8000)
                {
                    // compressed, copy next byte
                    value &= 0x7FFF;
                    if (*src)
                    {
                        if (value)
                        {
                            while (value)
                            {
                                *dest = *src;
                                dest += 2;
                                value--;
                            }
                        }
                        else
                            dest += value * 2;
                    }
                    else
                        dest += value * 2;

                    src++;
                }
                else
                {
                    // uncompressed, read next bytes
                    while (value)
                    {
                        *dest = *src++;
                        dest += 2;
                        value--;
                    }
                }

                value = *src++;
                value <<= 8;
                value |= *src++;
            }
        }
    }

    return size;
}

/**
 * @brief 56e28 | 4c | Updates the graphics information about a room
 * 
 */
void RoomUpdateGfxInfo(void)
{
    if (gSamusData.pose != SPOSE_USING_AN_ELEVATOR)
        gDisableDoorAndTanks &= 0x7F;
    else
        gDisableDoorAndTanks |= 0x80;

    if (gMonochromeBgFading != MONOCHROME_FADING_NONE)
    {
        ColorFadingApplyMonochrome();
    }
    else
    {
        MinimapUpdate();
        TransparencyApplyNewEffects();
    }
}

/**
 * @brief 56e74 | 80 | Checks if the animated graphics, palette and effects should be updated
 * 
 */
void RoomUpdateAnimatedGraphicsAndPalettes(void)
{
    u8 dontUpdateBgEffect;
    u8 dontUpdateGraphics;

    dontUpdateBgEffect = FALSE;
    dontUpdateGraphics = FALSE;

    if (gSubGameMode1 == SUB_GAME_MODE_DOOR_TRANSITION || gSubGameMode1 == SUB_GAME_MODE_LOADING_ROOM)
        dontUpdateBgEffect = TRUE;
    else if (gSubGameMode1 != SUB_GAME_MODE_PLAYING)
    {
        dontUpdateBgEffect = TRUE;
        dontUpdateGraphics = TRUE;
    }

    if (gPreventMovementTimer != 0)
        dontUpdateGraphics = TRUE;

    // Always zero?
    if (gDisableAnimatedGraphicsTimer != 0)
    {
        APPLY_DELTA_TIME_DEC(gDisableAnimatedGraphicsTimer);
        dontUpdateBgEffect = TRUE;
        dontUpdateGraphics = TRUE;
    }

    if (!dontUpdateBgEffect && gBackgroundEffect.type != 0 && gCurrentPowerBomb.animationState == PB_STATE_NONE)
        BackgroundEffectUpdate();

    if (!dontUpdateGraphics)
    {
        AnimatedGraphicsUpdate();
        AnimatedGraphicsTanksAnimationUpdate();
        AnimatedPaletteUpdate();
        RoomUpdateHatchFlashingAnimation();
    }
}

/**
 * @brief 56ef4 | dc | Updates the hatches flashing animation
 * 
 */
void RoomUpdateHatchFlashingAnimation(void)
{
    const u16* pPalette;
    
    if (gSubGameMode1 != SUB_GAME_MODE_PLAYING)
        return;

    // Get palette pointer
    if (gUseMotherShipDoors)
        pPalette = sHatchFlashingMotherShipPal;
    else
        pPalette = sHatchFlashingPal;

    // Update hatches that unlocked
    if (gHatchesState.unlocking)
    {
        APPLY_DELTA_TIME_INC(gHatchFlashingAnimation.timer1);
        if (gHatchFlashingAnimation.timer1 >= CONVERT_SECONDS(2.f / 15))
        {
            gHatchFlashingAnimation.timer1 = 0;
            gHatchFlashingAnimation.row1++;

            if (gHatchFlashingAnimation.row1 >= 6)
                gHatchFlashingAnimation.row1 = 0;

            DmaTransfer(3, &pPalette[gHatchFlashingAnimation.row1 * PAL_ROW + 6], PALRAM_BASE + 1 * PAL_ROW_SIZE + 6 * sizeof(u16), 2 * sizeof(u16), 16);
        }
    }

    // Left over code from fusion
    if (gHatchesState.navigationDoorsUnlocking)
    {
        APPLY_DELTA_TIME_INC(gHatchFlashingAnimation.timer2);
        if (gHatchFlashingAnimation.timer2 >= CONVERT_SECONDS(2.f / 15))
        {
            gHatchFlashingAnimation.timer2 = 0;
            gHatchFlashingAnimation.row2++;

            if (gHatchFlashingAnimation.row2 >= 6)
                gHatchFlashingAnimation.row2 = 0;

#ifdef REGION_EU
            DmaTransfer(3, &pPalette[gHatchFlashingAnimation.row2 * PAL_ROW + 6], PALRAM_BASE + 2 * PAL_ROW_SIZE + 6 * sizeof(u16), 2 * sizeof(u16), 16);
#else // !REGION_EU
            DMA3_COPY_16(&pPalette[gHatchFlashingAnimation.row2 * PAL_ROW + 6], PALRAM_BASE + 2 * PAL_ROW_SIZE + 6 * sizeof(u16), 2);
#endif // REGION_EU
        }
    }
}

/**
 * @brief 56fd0 | dc | Updates the current room
 * 
 */
void RoomUpdate(void)
{
    if (!gDisableScrolling && gColorFading.stage == 0)
    {
        // Update tilemaps
        RoomUpdateBackgroundsPosition();
        gScrollCounter++;

        // Horizontal
        if (gScrollCounter & 1 || gCamera.xVelocity < -(HALF_BLOCK_SIZE - PIXEL_SIZE) || gCamera.xVelocity > (HALF_BLOCK_SIZE - PIXEL_SIZE))
        {
#if defined(NDS) || defined(DUAL_MODE)
            RoomUpdateHorizontalTilemap(IS_NDS() ? (QUARTER_BLOCK_SIZE + 1) : QUARTER_BLOCK_SIZE);
#else
            RoomUpdateHorizontalTilemap(QUARTER_BLOCK_SIZE);
#endif
            RoomUpdateHorizontalTilemap(-(PIXEL_SIZE / 2));
        }

        // Vertical
        if (!(gScrollCounter & 1) || gCamera.yVelocity < -(HALF_BLOCK_SIZE - PIXEL_SIZE) || gCamera.yVelocity > (HALF_BLOCK_SIZE - PIXEL_SIZE))
        {
#if defined(NDS) || defined(DUAL_MODE)
            RoomUpdateVerticalTilemap(EIGHTH_BLOCK_SIZE + (IS_NDS() ? 5 : 3) * ONE_SUB_PIXEL);
#else
            RoomUpdateVerticalTilemap(EIGHTH_BLOCK_SIZE + 3 * ONE_SUB_PIXEL);
#endif
            RoomUpdateVerticalTilemap(-(PIXEL_SIZE / 2));
        }
    }

#ifdef DEBUG
    if (gSubGameMode1 == SUB_GAME_MODE_PLAYING || gSubGameMode1 == SUB_GAME_MODE_NO_CLIP)
    {
        BgClipCheckTouchingSpecialClipdata();
    }
    // Check still in "playing" mode
    if (gSubGameMode1 == SUB_GAME_MODE_PLAYING || gSubGameMode1 == SUB_GAME_MODE_NO_CLIP)
    {
        BlockUpdateBrokenBlocks();
        BlockProcessBombChains();
        InGameCutsceneProcess();
        ConnectionCheckUnlockDoors();
        ConnectionUpdateHatches();
    }
#else // !DEBUG
    if (gSubGameMode1 == SUB_GAME_MODE_PLAYING)
    {
        BgClipCheckTouchingSpecialClipdata();

        // Check still in "playing" mode
        if (gSubGameMode1 == SUB_GAME_MODE_PLAYING)
        {
            BlockUpdateBrokenBlocks();
            BlockProcessBombChains();
            InGameCutsceneProcess();
            ConnectionCheckUnlockDoors();
            ConnectionUpdateHatches();
        }
    }
#endif // DEBUG

    if (HazeProcess())
    {
        HazeProcess();
        if (gHazeInfo.enabled)
            gHazeInfo.active = TRUE;
    }

    PowerBombExplosionProcess();
}

/**
 * @brief 570ac | 128 | Updates the positions of the backgrounds
 * 
 */
void RoomUpdateBackgroundsPosition(void)
{
    s32 yOffset;
    s32 xOffset;
    u16 xPosition;
    u16 yPosition;
    u16 bg3X;
    u16 bg3Y;

    yOffset = ScreenShakeUpdateVertical();
    xOffset = ScreenShakeUpdateHorizontal();

    xPosition = MOD_AND(gBg1XPosition / PIXEL_SIZE, 0x200);
    yPosition = MOD_AND(gBg1YPosition / PIXEL_SIZE, 0x200);
    gBackgroundPositions.bg[1].x = xPosition + xOffset;
    gBackgroundPositions.bg[1].y = yPosition + yOffset;
    xPosition = MOD_AND(gBg2XPosition / PIXEL_SIZE, 0x200);
    gBackgroundPositions.bg[2].x = xPosition + xOffset;
    yPosition = MOD_AND(gBg2YPosition / PIXEL_SIZE, 0x200);
    gBackgroundPositions.bg[2].y = yPosition + yOffset;

    if (gScreenShakeRelated & 0x100) // never true?
    {
        gBackgroundPositions.bg[0].x = (gBg0XPosition / PIXEL_SIZE) + gBg0Movement.xOffset & 0x1FF; // MOD_AND stops matching here
        gBackgroundPositions.bg[0].y = (gBg0YPosition / PIXEL_SIZE) + gBg0Movement.yOffset & 0x1FF;
    }
    else
    {
        gBackgroundPositions.bg[0].x = ((gBg0XPosition / PIXEL_SIZE) + gBg0Movement.xOffset & 0x1FF) + xOffset;
        gBackgroundPositions.bg[0].y = ((gBg0YPosition / PIXEL_SIZE) + gBg0Movement.yOffset & 0x1FF) + yOffset;
    }

    bg3X = (gBg3XPosition / PIXEL_SIZE) + gBg3Movement.xOffset & 0x1FF;
    bg3Y = (gBg3YPosition / PIXEL_SIZE) & 0x1FF;

    if (gScreenShakeRelated & 0x800) // never true?
    {
        gBackgroundPositions.bg[3].x = bg3X;
        gBackgroundPositions.bg[3].y = bg3Y;
    }
    else
    {
        gBackgroundPositions.bg[3].x = bg3X + (xOffset >> 0x1);
        gBackgroundPositions.bg[3].y = bg3Y + (yOffset >> 0x1);
    }
}

/**
 * @brief 571d4 | 124 | Updates the vertical tilemap of the room
 * 
 * @param offset Movement offset
 */
void RoomUpdateVerticalTilemap(s32 offset)
{
    s32 properties;
    u16 yPosition;
    u16 xPosition;
    s32 i;
    u16* pTilemap;
    u32 unk;
    u32* dst;
    u32 tilemapOffset;
    s32 size;

    s32 offset_ = (s8)offset;

    for (i = 0; i < 3; i++)
    {
        if (i == 0)
        {
            properties = gCurrentRoomEntry.bg0Prop;
            yPosition = gBg0YPosition / BLOCK_SIZE;
            xPosition = gBg0XPosition / BLOCK_SIZE;
        }
        else if (i == 1)
        {
            properties = gCurrentRoomEntry.bg1Prop;
            yPosition = gBg1YPosition / BLOCK_SIZE;
            xPosition = gBg1XPosition / BLOCK_SIZE;
        }
        else
        {
            properties = gCurrentRoomEntry.bg2Prop;
            yPosition = gBg2YPosition / BLOCK_SIZE;
            xPosition = gBg2XPosition / BLOCK_SIZE;
        }

        if (!(properties & BG_PROP_RLE_COMPRESSED))
            continue;

        properties = yPosition + offset_;
        if (properties < 0)
            continue;

#if defined(NDS) || defined(DUAL_MODE)
        if (properties >= gBgPointersAndDimensions.backgrounds[i].height)
            continue;
#else
        if (properties > gBgPointersAndDimensions.backgrounds[i].height)
            continue;
#endif
            
        yPosition = properties;

        properties = xPosition - 2;
        if (properties < 0)
            properties = 0;

        xPosition = properties;

#if defined(NDS) || defined(DUAL_MODE)
        if (IS_NDS())
        {
            size = 0x14;
            if (size > gBgPointersAndDimensions.backgrounds[i].width - xPosition)
                size = gBgPointersAndDimensions.backgrounds[i].width - xPosition;
        }
        else
        {
            size = 0x13;
            if (gBgPointersAndDimensions.backgrounds[i].width < size)
                size = gBgPointersAndDimensions.backgrounds[i].width;
        }
#else
        size = 0x13;
        if (gBgPointersAndDimensions.backgrounds[i].width < size)
            size = gBgPointersAndDimensions.backgrounds[i].width;
#endif

        tilemapOffset = yPosition * gBgPointersAndDimensions.backgrounds[i].width + xPosition;
        
        dst = VRAM_BASE + i * 4096;
        dst += (yPosition & 0xF) * 32;

        for (properties = 0; properties < size; properties++, xPosition++, tilemapOffset++)
        {
            pTilemap = &gTilemapAndClipPointers.pTilemap[gBgPointersAndDimensions.backgrounds[i].pDecomp[tilemapOffset] * 4];

            unk = xPosition & 0xF;
            if (xPosition & 0x10)
                unk += 0x200;

            dst[unk] = pTilemap[0] | pTilemap[1] << 0x10;
            dst[unk + 0x10] = pTilemap[2] | pTilemap[3] << 0x10;
        }
    }
}

/**
 * @brief 572f8 | 144 | Updates the horizontal tilemap of the room
 * 
 * @param offset Movement offset
 */
void RoomUpdateHorizontalTilemap(s32 offset)
{
    s32 properties;
    u16 yPosition;
    u16 xPosition;
    s32 i;
    u16* pTilemap;
    u32 unk;
    u32* dst;
    u32 tilemapOffset;
    s32 size;

    s32 offset_ = (s8)offset;

    for (i = 0; i < 3; i++)
    {
        if (i == 0)
        {
            properties = gCurrentRoomEntry.bg0Prop;
            yPosition = gBg0YPosition / BLOCK_SIZE;
            xPosition = gBg0XPosition / BLOCK_SIZE;
        }
        else if (i == 1)
        {
            properties = gCurrentRoomEntry.bg1Prop;
            yPosition = gBg1YPosition / BLOCK_SIZE;
            xPosition = gBg1XPosition / BLOCK_SIZE;
        }
        else
        {
            properties = gCurrentRoomEntry.bg2Prop;
            yPosition = gBg2YPosition / BLOCK_SIZE;
            xPosition = gBg2XPosition / BLOCK_SIZE;
        }

        if (!(properties & BG_PROP_RLE_COMPRESSED))
            continue;

        properties = xPosition + offset_;
        if (properties < 0)
            continue;

#if defined(NDS) || defined(DUAL_MODE)
        if (properties >= gBgPointersAndDimensions.backgrounds[i].width)
            continue;
#else
        if (properties > gBgPointersAndDimensions.backgrounds[i].width)
            continue;
#endif
            
        xPosition = properties;

        properties = yPosition - 2;
        if (properties < 0)
            properties = 0;

        yPosition = properties;

#if defined(NDS) || defined(DUAL_MODE)
        if (IS_NDS())
        {
            size = 0x10;
            if (size > gBgPointersAndDimensions.backgrounds[i].height - yPosition)
                size = gBgPointersAndDimensions.backgrounds[i].height - yPosition;
        }
        else
        {
            size = 0xE;
            if (gBgPointersAndDimensions.backgrounds[i].height < size)
                size = gBgPointersAndDimensions.backgrounds[i].height;
        }
#else
        size = 0xE;
        if (gBgPointersAndDimensions.backgrounds[i].height < size)
            size = gBgPointersAndDimensions.backgrounds[i].height;
#endif

        tilemapOffset = gBgPointersAndDimensions.backgrounds[i].width * yPosition + xPosition;
        
        dst = VRAM_BASE + i * 4096;
        if (xPosition & 0x10)
            dst = VRAM_BASE + 0x800 + i * 4096;
        dst += (xPosition & 0xF);

        for (properties = 0; properties < size; properties++)
        {
            pTilemap = &gTilemapAndClipPointers.pTilemap[gBgPointersAndDimensions.backgrounds[i].pDecomp[tilemapOffset] * 4];

            unk = (yPosition & 0xF) * 32;

            dst[unk] = pTilemap[0] | pTilemap[1] << 0x10;
            dst[unk + 0x10] = pTilemap[2] | pTilemap[3] << 0x10;

            tilemapOffset += gBgPointersAndDimensions.backgrounds[i].width;
            yPosition++;
        }
    }
}

/**
 * @brief 5743c | 20 | Checks if DMA 3 has ended
 * 
 */
static void RoomCheckDma3Ended(void)
{
    vu32* pDma;

    pDma = (vu32*)REG_DMA3;

    while (pDma[2] & (DMA_ENABLE << 16));
}
