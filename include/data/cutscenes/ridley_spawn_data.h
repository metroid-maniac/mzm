#ifndef RIDLEY_SPAWN_DATA_H
#define RIDLEY_SPAWN_DATA_H

#include "macros.h"
#include "types.h"

#include "structs/cutscene.h"
#include "cutscenes/ridley_spawn.h"

extern const u16 sRidleySpawnOam_RidleyFlying_Frame0[13];
extern const u16 sRidleySpawnOam_RidleyScreaming_Frame0[13];
extern const u16 sRidleySpawnOam_RidleyFlyingReflection_Frame0[22];

extern const struct CutscenePageData sRidleySpawnPageData[4];
extern const struct OamArray sRidleySpawnOam[RIDLEY_SPAWN_OAM_ID_COUNT];

extern const struct FrameData sRidleySpawnOam_Samus[2];
#if defined(NDS) || defined(DUAL_MODE)
extern const u16 sRidleySpawnOam_SamusNds_Frame0[OAM_DATA_SIZE(10)];
extern const struct FrameData sRidleySpawnOam_SamusNds[2];
#endif

extern const u16 sRidleySpawnSamusPal[3 * 16];
extern const u16 sRidleySpawnSamusVariaPal[3 * 16];
extern const u16 sRidleySpawnBackgroundPal[13 * 16];
extern const u16 sRidleySpawnRidleyScreamingPal[1 * 16];
extern const u32 sRidleySpawnBackgroundGfx[];
extern const u32 sRidleySpawnSamusAndRidleyGfx[];
extern const u32 sRidleySpawnSamusHelmetFaceGfx[];
extern const u32 sRidleySpawnScreamingGfx[];
extern const u32 sRidleySpawnBackgroundTileTable[];
extern const u32 sRidleySpawnSamusHelmetTileTable[];
extern const u32 sRidleySpawnSamusFaceTileTable[];

#endif /* RIDLEY_SPAWN_DATA_H */
