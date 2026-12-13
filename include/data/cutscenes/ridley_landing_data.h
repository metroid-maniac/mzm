#ifndef RIDLEY_LANDING_DATA_H
#define RIDLEY_LANDING_DATA_H

#include "macros.h"
#include "types.h"

#include "structs/cutscene.h"
#include "cutscenes/ridley_landing.h"

extern const struct CutscenePageData sRidleyLandingPageData[5];

extern const struct CutsceneScrollingInfo sRidleyLandingScrollingInfo[3];

extern const u16 sRidleyLandingOam_ShipBottomPart_Frame0[13];
extern const u16 sRidleyLandingOam_ShipMiddlePart_Frame0[13];
extern const u16 sRidleyLandingOam_ShipTopPart_Frame0[7];
extern const u16 sRidleyLandingOam_Ridley_Frame0[7];
extern const struct FrameData sRidleyLandingOam_ShipInSpace[2];
extern const struct FrameData sRidleyLandingOam_SmokeParticles[7];
extern const struct FrameData sRidleyLandingOam_Rocks[5];

extern const struct OamArray sRidleyLandingCutsceneOam[RIDLEY_LANDING_OAM_ID_COUNT];

extern const u16 sCutscene_3a09d4_Pal[9 * 16];
extern const u16 sCutsceneZebesPal[13 * 16];
extern const u16 sCutsceneMotherShipPal[5 * 16];
extern const u16 sRidleyLandingRidleyAndRocksPal[2 * 16];
extern const u16 sRidleyLandingSkyBackgroundPal[5 * 16];

extern const u32 sRidleyLandingZebesBackgroundGfx[];
extern const u32 sRidleyLandingMotherShipGfx_1[];
extern const u32 sRidleyLandingMotherShipGfx_2[];
extern const u32 sRidleyLandingMotherShipGfx_3[];
extern const u32 sRidleyLandingMotherShipGfx_4[];
extern const u32 sRidleyLandingMotherShipGfx_5[];
extern const u32 sRidleyLandingMotherShipGfx_6[];
extern const u32 sRidleyLandingMotherShipGfx_7[];
extern const u32 sRidleyLandingMotherShipGfx_8[];
extern const u32 sRidleyLandingMotherShipGfx_9[];
extern const u32 sCutsceneZebesMotherShipBackgroundGfx[];
extern const u32 sCutsceneZebesGroundGfx[];
extern const u32 sCutsceneZebesRockyBackgroundGfx[];
extern const u32 sCutsceneMotherShipEscapeShipParticlesGfx[];
extern const u32 sRidleyLandingRidleyAndRockShadowGfx[];
extern const u32 sRidleyLandingRidleyFlyingBackgroundGfx[];
extern const u32 sRidleyLandingZebesBackgroundTileTable[];
extern const u32 sCutsceneZebesMotherShipBackgroundTileTable[];
extern const u32 sCutscene_3b5168_TileTable[];
extern const u32 sCutsceneZebesGroundTileTable[];
extern const u32 sRidleyLandingRidleyFlyingBackgroundTileTable[];

#endif /* RIDLEY_LANDING_DATA_H */
