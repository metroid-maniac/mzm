#ifndef RIDLEY_IN_SPACE_DATA_H
#define RIDLEY_IN_SPACE_DATA_H

#include "macros.h"
#include "types.h"

#include "structs/cutscene.h"
#include "cutscenes/ridley_in_space.h"

extern const struct CutsceneScrollingInfo sRidleyInSpaceScrollingInfo[2];
extern const struct CutscenePageData sRidleyInSpacePageData[6];
extern const struct CutscenePaletteData sRidleyInSpacePaletteData;

extern const u8 sRidleyInSpaceRedAlertPaletteRows[10];

extern const u16 sRidleyInSpaceOam_MotherShipLeavingBack_Frame0[7];
extern const u16 sRidleyInSpaceOam_MotherShipLeavingFront_Frame0[13];
extern const u16 sRidleyInSpaceOam_LeftBlueShip_Frame0[4];
extern const u16 sRidleyInSpaceOam_RightBlueShip_Frame0[4];
extern const u16 sRidleyInSpaceOam_MotherShip_Frame0[25];
#if defined(NDS) || defined(DUAL_MODE)
extern const u16 sRidleyInSpaceOam_MotherShipNds_Frame0[OAM_DATA_SIZE(20)];
#endif
extern const u16 sRidleyInSpaceOam_ViewOfShipParticle_Frame0[4];
extern const u16 sRidleyInSpaceOam_ShipLeavingParticle_Frame2[4];
extern const u16 sRidleyInSpaceOam_ViewOfShipParticleSecond_Frame0[4];
extern const u16 sRidleyInSpaceOam_ShipLeavingParticleSecond_Frame0[4];

extern const struct FrameData sRidleyInSpaceOam_39d7e8[2];
extern const struct FrameData sRidleyInSpaceOam_ShipLeavingParticle[5];
extern const struct FrameData sRidleyInSpaceOam_ShipLeavingParticleSecond[5];

extern const struct OamArray sRidleyInSpaceCutsceneOam[RIDLEY_IN_SPACE_OAM_ID_COUNT];

extern const u32 sRidleyInSpaceShipsGfx[];
extern const u32 sRidleyInSpaceRidleySittingGfx[];
extern const u32 sRidleyInSpaceShipInteriorGfx[];
extern const u32 sRidleyInSpaceRidleySuspiciousGfx[];
extern const u32 sRidleyInSpaceShipInterior2Gfx[];
extern const u32 sRidleyInSpaceMotherShipLeavingGfx[];
extern const u32 sRidleyInSpaceSpaceBackgroundGfx[];

extern const u16 sRidleyInSpaceShipsPal[3 * 16];
extern const u16 sRidleyInSpace_39d910_Pal[6 * 16];
extern const u16 sRidleyInSpaceRedAlertPal[6 * 16];
extern const u16 sRidleyInSpaceShipInteriorPal[15 * 16];
extern const u16 sRidleyInSpace_39dc70_Pal[3 * 16];
extern const u16 sRidleyInSpaceSpaceBackgroundPal[5 * 16];

extern const u32 sRidleyInSpaceRidleySittingTileTable[];
extern const u32 sRidleyInSpaceShipInteriorTileTable[];
extern const u32 sRidleyInSpaceRidleySuspiciousEyesOpenTileTable[];
extern const u32 sRidleyInSpaceRidleySuspiciousEyesSquintedTileTable[];
extern const u32 sRidleyInSpaceShipInteriorTileTable2[];
extern const u32 sRidleyInSpaceSpaceBackgroundTileTable[];

#endif /* RIDLEY_IN_SPACE_DATA_H */
