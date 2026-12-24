#ifndef TILESETS_SET_5_DATA_H
#define TILESETS_SET_5_DATA_H

#include "types.h"

extern const u32 sTileset_26_Gfx[2843];
#if defined(NDS) || defined(DUAL_MODE)
extern const u32 sTileset_69_Gfx[];
#else
extern const u32 sTileset_69_Gfx[3143];
#endif
extern const u32 sTileset_40_Gfx[1558];
#if defined(NDS) || defined(DUAL_MODE)
extern const u32 sTileset_35_Gfx[];
#else
extern const u32 sTileset_35_Gfx[3095];
#endif

extern const u32 sTileset_69_Bg_Gfx[2287];
extern const u32 sTileset_26_Bg_Gfx[2281];
extern const u32 sTileset_35_Bg_Gfx[920];
extern const u32 sTileset_40_Bg_Gfx[709];

extern const u8 sTileset_26_Tilemap[4868];
#if defined(NDS) || defined(DUAL_MODE)
extern const u8 sTileset_69_Tilemap[];
#else
extern const u8 sTileset_69_Tilemap[3332];
#endif
extern const u8 sTileset_40_Tilemap[3972];
#if defined(NDS) || defined(DUAL_MODE)
extern const u8 sTileset_35_Tilemap[];
#else
extern const u8 sTileset_35_Tilemap[4484];
#endif

extern const u16 sTileset_26_Pal[14 * 16];
extern const u16 sTileset_69_Pal[14 * 16];
extern const u16 sTileset_40_Pal[14 * 16];
extern const u16 sAnimatedPal_13[8 * 16];
extern const u16 sTileset_35_Pal[14 * 16];

#endif /* TILESETS_SET_5_DATA_H */
