#ifndef NDS_VROM_H
#define NDS_VROM_H

#include "types.h"

#define NDS_VROM_BASE 0x08000000u
#define NDS_VROM_END  0x09000000u

static inline boolu8 nds_is_vrom(const void *ptr)
{
    u32 addr = (u32)ptr;
    return (addr >= NDS_VROM_BASE && addr < NDS_VROM_END) ? TRUE : FALSE;
}

boolu8 nds_vrom_init(void);
void nds_vrom_read(u32 vrom_addr, void *dst, u32 len);
void nds_vrom_read_uncached(u32 vrom_addr, void *dst, u32 len);
const u8 *nds_vrom_get_page_ptr(u32 vrom_addr, u32 *avail_out);
u8 nds_vrom_read8(u32 vrom_addr);
u16 nds_vrom_read16(u32 vrom_addr);
u32 nds_vrom_read32(u32 vrom_addr);

u8 nds_read_rom_u8(const void *ptr, u32 offset);
u32 nds_read_rom_u32(const void *ptr, u32 offset);

#endif /* NDS_VROM_H */
