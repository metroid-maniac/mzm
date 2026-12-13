#ifndef NDS_VROM_H
#define NDS_VROM_H

#include "types.h"
#include <string.h>

/*
 * Dual-mode: All ROM assets live directly in memory-mapped Slot-2 ROM (0x08000000-0x087FFFFF)
 * with ARM9 MPU D-cache enabled, so no software VROM page cache is needed.
 */
#define NDS_VROM_BASE 0x08000000u
#define NDS_VROM_END  0x09000000u

static inline boolu8 nds_is_vrom(const void *ptr)
{
    (void)ptr;
    return FALSE;
}

static inline u8 nds_read_rom_u8(const void *ptr, u32 offset)
{
    return ((const u8 *)ptr)[offset];
}

static inline u32 nds_read_rom_u32(const void *ptr, u32 offset)
{
    return *(const u32 *)((const u8 *)ptr + offset);
}

static inline void nds_vrom_read(u32 vrom_addr, void *dst, u32 len)
{
    memcpy(dst, (const void *)vrom_addr, len);
}

static inline void nds_vrom_read_uncached(u32 vrom_addr, void *dst, u32 len)
{
    memcpy(dst, (const void *)vrom_addr, len);
}

static inline const u8 *nds_vrom_get_page_ptr(u32 vrom_addr, u32 *avail_out)
{
    if (avail_out != (void *)0)
        *avail_out = 0x100000u;
    return (const u8 *)vrom_addr;
}

#endif /* NDS_VROM_H */
