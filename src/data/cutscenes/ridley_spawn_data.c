#include "data/cutscenes/ridley_spawn_data.h"
#include "cutscenes/ridley_spawn.h"
#include "gba.h"
#include "macros.h"

const struct CutscenePageData sRidleySpawnPageData[4] = {
    [0] = {
        .graphicsPage = 2,
        .tiletablePage = 0x1F,
        .priority = 3,
        .bg = DCNT_BG3,
        .screenSize = 0
    },
    [1] = {
        .graphicsPage = 0,
        .tiletablePage = 0x1D,
        .priority = 1,
        .bg = DCNT_BG1,
        .screenSize = 0
    },
    [2] = {
        .graphicsPage = 0,
        .tiletablePage = 0x1E,
        .priority = 2,
        .bg = DCNT_BG2,
        .screenSize = 0
    },
    [3] = {
        .graphicsPage = 2,
        .tiletablePage = 0x1F,
        .priority = 3,
        .bg = DCNT_BG3,
        .screenSize = 0
    }
};

const struct FrameData sRidleySpawnOam_RidleyFlyingReflection[2] = {
    [0] = {
        .pFrame = sRidleySpawnOam_RidleyFlyingReflection_Frame0,
        .timer = CONVERT_SECONDS(2.f) + CONVERT_SECONDS(2.f / 15)
    },
    [1] = FRAME_DATA_TERMINATOR
};

const struct FrameData sRidleySpawnOam_RidleyFlying[2] = {
    [0] = {
        .pFrame = sRidleySpawnOam_RidleyFlying_Frame0,
        .timer = CONVERT_SECONDS(2.f) + CONVERT_SECONDS(2.f / 15)
    },
    [1] = FRAME_DATA_TERMINATOR
};

const struct FrameData sRidleySpawnOam_RidleyScreaming[2] = {
    [0] = {
        .pFrame = sRidleySpawnOam_RidleyScreaming_Frame0,
        .timer = CONVERT_SECONDS(2.f) + CONVERT_SECONDS(2.f / 15)
    },
    [1] = FRAME_DATA_TERMINATOR
};

const struct OamArray sRidleySpawnOam[RIDLEY_SPAWN_OAM_ID_COUNT] = {
    [RIDLEY_SPAWN_OAM_ID_NONE] = {
        .pOam = sRidleySpawnOam_RidleyFlyingReflection,
        .preAction = OAM_ARRAY_PRE_ACTION_NONE
    },
    [RIDLEY_SPAWN_OAM_ID_RIDLEY_FLYING_REFLECTION] = {
        .pOam = sRidleySpawnOam_RidleyFlyingReflection,
        .preAction = OAM_ARRAY_PRE_ACTION_RESET_FRAME
    },
    [RIDLEY_SPAWN_OAM_ID_RIDLEY_FLYING] = {
        .pOam = sRidleySpawnOam_RidleyFlying,
        .preAction = OAM_ARRAY_PRE_ACTION_RESET_FRAME
    },
    [RIDLEY_SPAWN_OAM_ID_RIDLEY_SCREAMING] = {
        .pOam = sRidleySpawnOam_RidleyScreaming,
        .preAction = OAM_ARRAY_PRE_ACTION_RESET_FRAME
    },
    [RIDLEY_SPAWN_OAM_ID_SAMUS] = {
        .pOam = sRidleySpawnOam_Samus,
        .preAction = OAM_ARRAY_PRE_ACTION_RESET_FRAME
    },
#if defined(NDS) || defined(DUAL_MODE)
    [RIDLEY_SPAWN_OAM_ID_SAMUS_NDS] = {
        .pOam = sRidleySpawnOam_SamusNds,
        .preAction = OAM_ARRAY_PRE_ACTION_RESET_FRAME
    }
#endif
};

const u16 sRidleySpawnOam_Samus_Frame0[OAM_DATA_SIZE(4)] = {
    4,
    OAM_ENTRY(-64, -48, OAM_DIMS_64x64, OAM_NO_FLIP, 0x0, 0, 0),
    OAM_ENTRY(0, -48, OAM_DIMS_64x64, OAM_NO_FLIP, 0x8, 0, 0),
    OAM_ENTRY(-64, 16, OAM_DIMS_64x64, OAM_NO_FLIP, 0x10, 1, 0),
    OAM_ENTRY(0, 16, OAM_DIMS_64x64, OAM_NO_FLIP, 0x18, 1, 0)
};

const u16 sRidleySpawnOam_RidleyFlyingReflection_Frame0[OAM_DATA_SIZE(7)] = {
    7,
    OAM_ENTRY(-96, -64, OAM_DIMS_64x64, OAM_NO_FLIP, 0x100, 2, 0),
    OAM_ENTRY(-32, -64, OAM_DIMS_64x64, OAM_NO_FLIP, 0x108, 2, 0),
    OAM_ENTRY(-96, 0, OAM_DIMS_64x32, OAM_NO_FLIP, 0x200, 2, 0),
    OAM_ENTRY(-32, 0, OAM_DIMS_64x32, OAM_NO_FLIP, 0x208, 2, 0),
    OAM_ENTRY(32, -64, OAM_DIMS_64x64, OAM_NO_FLIP, 0x110, 2, 0),
    OAM_ENTRY(32, 0, OAM_DIMS_64x32, OAM_NO_FLIP, 0x210, 2, 0),
    OAM_ENTRY(96, -48, OAM_DIMS_16x16, OAM_NO_FLIP, 0x158, 1, 0)
};

const struct FrameData sRidleySpawnOam_Samus[2] = {
    [0] = {
        .pFrame = sRidleySpawnOam_Samus_Frame0,
        .timer = CONVERT_SECONDS(1.f / 15)
    },
    [1] = FRAME_DATA_TERMINATOR
};

#if defined(NDS) || defined(DUAL_MODE)
const u16 sRidleySpawnOam_SamusNds_Frame0[OAM_DATA_SIZE(10)] = {
    10,
    OAM_ENTRY(-64, -48, OAM_DIMS_64x64, OAM_NO_FLIP, 0x0, 0, 0),
    OAM_ENTRY(0, -48, OAM_DIMS_64x64, OAM_NO_FLIP, 0x8, 0, 0),
    /* Split bottom 64x64 pair into 64x32 rows so double-sized affine zoom never wraps past Y=256 */
    OAM_ENTRY(-64, 16, OAM_DIMS_64x32, OAM_NO_FLIP, 0x10, 1, 0),
    OAM_ENTRY(0, 16, OAM_DIMS_64x32, OAM_NO_FLIP, 0x18, 1, 0),
    OAM_ENTRY(-64, 48, OAM_DIMS_64x32, OAM_NO_FLIP, 0x90, 1, 0),
    OAM_ENTRY(0, 48, OAM_DIMS_64x32, OAM_NO_FLIP, 0x98, 1, 0),
    /* Extended bottom 128x8 border for 256x192 NDS viewport (VRAM row 20, 0x280..0x28F) */
    OAM_ENTRY(-64, 80, OAM_DIMS_32x8, OAM_NO_FLIP, 0x280, 1, 0),
    OAM_ENTRY(-32, 80, OAM_DIMS_32x8, OAM_NO_FLIP, 0x284, 1, 0),
    OAM_ENTRY(0, 80, OAM_DIMS_32x8, OAM_NO_FLIP, 0x288, 1, 0),
    OAM_ENTRY(32, 80, OAM_DIMS_32x8, OAM_NO_FLIP, 0x28c, 1, 0)
};

const struct FrameData sRidleySpawnOam_SamusNds[2] = {
    [0] = {
        .pFrame = sRidleySpawnOam_SamusNds_Frame0,
        .timer = CONVERT_SECONDS(1.f / 15)
    },
    [1] = FRAME_DATA_TERMINATOR
};
#endif

const u16 sRidleySpawnOam_RidleyFlying_Frame0[OAM_DATA_SIZE(4)] = {
    4,
    OAM_ENTRY(-64, -64, OAM_DIMS_64x64, OAM_NO_FLIP, 0x0, 0, 0),
    OAM_ENTRY(0, -64, OAM_DIMS_64x64, OAM_NO_FLIP, 0x8, 0, 0),
    OAM_ENTRY(-64, 0, OAM_DIMS_64x64, OAM_NO_FLIP, 0x100, 0, 0),
    OAM_ENTRY(0, 0, OAM_DIMS_64x64, OAM_NO_FLIP, 0x108, 0, 0)
};

const u16 sRidleySpawnOam_RidleyScreaming_Frame0[OAM_DATA_SIZE(4)] = {
    4,
    OAM_ENTRY(-64, -64, OAM_DIMS_64x64, OAM_NO_FLIP, 0x10, 0, 0),
    OAM_ENTRY(0, -64, OAM_DIMS_64x64, OAM_NO_FLIP, 0x18, 0, 0),
    OAM_ENTRY(-64, 0, OAM_DIMS_64x64, OAM_NO_FLIP, 0x110, 0, 0),
    OAM_ENTRY(0, 0, OAM_DIMS_64x64, OAM_NO_FLIP, 0x118, 0, 0)
};

const struct FrameData sRidleySpawnOam_RidleyFlyingAndScreaming_Unused[3] = {
    [0] = {
        .pFrame = sRidleySpawnOam_RidleyFlying_Frame0,
        .timer = CONVERT_SECONDS(5.f / 6)
    },
    [1] = {
        .pFrame = sRidleySpawnOam_RidleyScreaming_Frame0,
        .timer = CONVERT_SECONDS(5.f / 6)
    },
    [2] = FRAME_DATA_TERMINATOR
};


const u16 sRidleySpawnSamusPal[3 * 16] = {
    #include "extracted/data/cutscenes/ridley_spawn/samus.pal.inc"
};
const u16 sRidleySpawnSamusVariaPal[3 * 16] = {
    #include "extracted/data/cutscenes/ridley_spawn/samus_varia.pal.inc"
};
const u16 sRidleySpawnBackgroundPal[13 * 16] = {
    #include "extracted/data/cutscenes/ridley_spawn/background.pal.inc"
};
const u16 sRidleySpawnRidleyScreamingPal[1 * 16] = {
    #include "extracted/data/cutscenes/ridley_spawn/ridley_screaming.pal.inc"
};
const u32 sRidleySpawnBackgroundGfx[] = {
    #include "extracted/data/cutscenes/ridley_spawn/background.gfx.lz.inc"
};
const u32 sRidleySpawnSamusAndRidleyGfx[] = {
    #include "extracted/data/cutscenes/ridley_spawn/samus_and_ridley.gfx.lz.inc"
};
const u32 sRidleySpawnSamusHelmetFaceGfx[] = {
    #include "extracted/data/cutscenes/ridley_spawn/samus_helmet_face.gfx.lz.inc"
};
const u32 sRidleySpawnScreamingGfx[] = {
    #include "extracted/data/cutscenes/ridley_spawn/ridley_screaming.gfx.lz.inc"
};
const u32 sRidleySpawnBackgroundTileTable[] = {
    #include "extracted/data/cutscenes/ridley_spawn/background.tt.inc"
};
const u32 sRidleySpawnSamusHelmetTileTable[] = {
    #include "extracted/data/cutscenes/ridley_spawn/samus_helmet.tt.inc"
};
const u32 sRidleySpawnSamusFaceTileTable[] = {
    #include "extracted/data/cutscenes/ridley_spawn/samus_face.tt.inc"
};
