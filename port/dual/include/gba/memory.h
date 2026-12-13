#ifndef GBA_MEMORY_H
#define GBA_MEMORY_H

#include "types.h"
#include "dual_mode.h"

/*
 * Dual-mode memory map:
 *   EWRAM_BASE  = 0x02000000 (GBA 256 KB EWRAM / NDS Main RAM first 256 KB)
 *   IWRAM_BASE  = 0x03000000 (GBA 32 KB IWRAM / NDS 16 KB Shared WRAM + 16 KB DTCM at 0x03004000)
 *   VRAM_BASE   = 0x06000000 (GBA BG VRAM / NDS Main BG VRAM_A)
 *   VRAM_OBJ    = 0x06010000 (compile-time GBA address; translated to 0x06400000/0x06600000 on NDS)
 *   SRAM_BASE   = 0x0E000000 on GBA, 0x0A000000 on NDS (8-bit Slot-2 SRAM)
 */
#define EWRAM_BASE ((u8 *)0x02000000)
#define EWRAM_SIZE (256 * 0x400)

#define IWRAM_BASE ((u8 *)0x03000000)
#define IWRAM_SIZE (32 * 0x400)

#define REG_BASE ((u8 *)0x04000000)

#define PALRAM_BASE ((u8 *)0x05000000)
#define PALRAM_OBJ  ((u8 *)0x05000200)
#define PAL_ROW (16)
#define PAL_ROW_SIZE (PAL_ROW * 2)
#define COLORS_IN_PAL (16 * PAL_ROW)
#define PAL_SIZE (COLORS_IN_PAL * 2)
#define PALRAM_SIZE (PAL_SIZE * 2)

#define VRAM_BASE ((u8 *)0x06000000)
#define VRAM_OBJ  ((u8 *)0x06010000)
#define VRAM_SIZE (96 * 0x400)
#define VRAM_BG_SIZE (0x10000)
#define VRAM_OBJ_SIZE (0x8000)

#define OAM_BASE ((u8 *)0x07000000)
#define OAM_SIZE 0x400

#define ROM_BASE ((u8 *)0x08000000)
#define ROM_SIZE (32 * 0x100000)

#define GBA_SRAM_BASE ((u8 *)0x0E000000)
#define NDS_SRAM_BASE ((u8 *)0x0A000000)
#define SRAM_BASE GBA_SRAM_BASE
#define SRAM_SIZE (32 * 0x400)

#endif /* GBA_MEMORY_H */
