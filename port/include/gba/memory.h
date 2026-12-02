#ifndef GBA_MEMORY_H
#define GBA_MEMORY_H

#include "types.h"

/* Virtual GBA RAM buffers in NDS Main RAM */
extern u8 gNdsEwram[256 * 1024];
extern u8 gNdsIwram[32 * 1024];
extern u8 gNdsSram[32 * 1024];

#define EWRAM_BASE ((u8 *)gNdsEwram)
#define EWRAM_SIZE (256 * 0x400)

#define IWRAM_BASE ((u8 *)gNdsIwram)
#define IWRAM_SIZE (32 * 0x400)

#define REG_BASE ((u8 *)0x04000000)

#define PALRAM_BASE ((u8 *)0x05000000)
#define PALRAM_OBJ  ((u8 *)0x05000200)
#define PAL_ROW (16)
#define PAL_ROW_SIZE (PAL_ROW * 2)
#define COLORS_IN_PAL (16 * PAL_ROW)
#define PAL_SIZE (COLORS_IN_PAL * 2)
#define PALRAM_SIZE (PAL_SIZE * 2)

/* NDS Main Engine: BG VRAM = 0x06000000 (VRAM_A), OBJ VRAM = 0x06400000 (VRAM_B) */
#define VRAM_BASE ((u8 *)0x06000000)
#define VRAM_OBJ  ((u8 *)0x06400000)
#define VRAM_SIZE (96 * 0x400)
#define VRAM_BG_SIZE (0x10000)
#define VRAM_OBJ_SIZE (0x8000)

#define OAM_BASE ((u8 *)0x07000000)
#define OAM_SIZE 0x400

#define ROM_BASE ((u8 *)0x08000000)
#define ROM_SIZE (32 * 0x100000)

#define SRAM_BASE ((u8 *)gNdsSram)
#define SRAM_SIZE (32 * 0x400)

#endif /* GBA_MEMORY_H */
