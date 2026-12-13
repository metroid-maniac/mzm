#ifndef MOTHER_BRAIN_CLOSE_UP_DATA_H
#define MOTHER_BRAIN_CLOSE_UP_DATA_H

#include "macros.h"
#include "types.h"

#include "structs/cutscene.h"
#include "cutscenes/mother_brain_close_up.h"

extern const struct CutscenePageData sMotherBrainCloseUpPageData[5];
extern const struct CutsceneScreenShakeInfo sMotherBrainCloseUpScreenShakeInfo;

extern const struct OamArray sMotherBrainCloseUpCutsceneOam[MOTHER_BRAIN_CLOSE_UP_OAM_ID_COUNT];

extern const struct FrameData sMotherBrainCloseUpOam_Bubble[6];
extern const struct FrameData sMotherBrainCloseUpOam_EyeOpening[11];
extern const struct FrameData sMotherBrainCloseUpOam_EyeOpened[4];
extern const struct FrameData sMotherBrainCloseUpOam_ElevatorAnimation[4];

extern const u16 sMotherBrainCloseUpPal[6 * 16];
extern const u16 sMotherBrainCloseUpBackgroundPal[5 * 16];
extern const u16 sMotherBrainCloseUpSamusPal[5 * 16];
extern const u16 sMotherBrainCloseUpSamusVariaPal[5 * 16];
extern const u16 sMotherBrainCloseUpEyePal[2 * 16];
extern const u16 sMotherBrainCloseUpBigEyePal[2 * 16];

extern const u32 sMotherBrainCloseUpMotherBrainGfx[];
extern const u32 sMotherBrainCloseUpBackgroundGfx[];
extern const u32 sMotherBrainCloseUpSamusGfx[];
extern const u32 sMotherBrainCloseUpEyeGfx[];
extern const u32 sMotherBrainCloseUpBigEyeGfx[];

extern const u32 sMotherBrainCloseUpMotherBrainTileTable[];
extern const u32 sMotherBrainCloseUpBackgroundTileTable[];
extern const u32 sMotherBrainCloseUpSamusTileTable[];
extern const u32 sMotherBrainCloseUpGlassTileTable[];

extern const u32 sMotherBrainCloseUpTankViewGfx[];
extern const u32 sMotherBrainCloseUpTankViewTileTable[];
extern const u16 sMotherBrainCloseUpTankViewPal[8 * 16];

#endif /* MOTHER_BRAIN_CLOSE_UP_DATA_H */
