#ifndef ENTER_TOURIAN_DATA_H
#define ENTER_TOURIAN_DATA_H

#include "structs/cutscene.h"

extern const struct CutscenePageData sEnterTourianPageData[2];
extern const struct OamArray sEnterTourianOam[7];

extern const u16 sEnterTourianOam_SpacePirate_Frame0[16];

extern const struct FrameData sEnterTourianOam_Empty[1];

extern const u16 sEnterTourianBackgroundPal[10 * 16];
extern const u16 sEnterTourianMetroidPal[6 * 16];
extern const u32 sEnterTourianBackgroundGfx[];
extern const u32 sEnterTourianForegroundGfx[];
extern const u32 sEnterTourianDeadSpacePirateGfx_1[55];
extern const u32 sEnterTourianDeadSpacePirateGfx_2[77];
extern const u32 sEnterTourianDeadSpacePirateGfx_3[32];
extern const u32 sEnterTourianBackgroundTileTable[];
extern const u32 sEnterTourianForegroundTileTable[];

#endif /* ENTER_TOURIAN_DATA_H */
