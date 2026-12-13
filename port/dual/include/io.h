#ifndef IO_H
#define IO_H

#include "types.h"
#include "dual_mode.h"
#include "nds_hal.h"

#ifdef DUAL_MODE
/* Runtime-dispatched GBA/NDS I/O accessors (in IWRAM/DTCM for low GBA overhead) */
u8 dual_io_write8(void *addr, u8 val);
u16 dual_io_write16(void *addr, u16 val);
u32 dual_io_write32(void *addr, u32 val);
u64 dual_io_write64(void *addr, u64 val);

u8 dual_io_read8(const void *addr);
u16 dual_io_read16(const void *addr);
u32 dual_io_read32(const void *addr);
u64 dual_io_read64(const void *addr);

#define WRITE_64(addr, val) dual_io_write64((void *)(addr), (u64)(val))
#define WRITE_32(addr, val) dual_io_write32((void *)(addr), (u32)(val))
#define WRITE_16(addr, val) dual_io_write16((void *)(addr), (u16)(val))
#define WRITE_8(addr, val)  dual_io_write8((void *)(addr), (u8)(val))

#define READ_64(addr) dual_io_read64((const void *)(addr))
#define READ_32(addr) dual_io_read32((const void *)(addr))
#define READ_16(addr) dual_io_read16((const void *)(addr))
#define READ_8(addr)  dual_io_read8((const void *)(addr))
#else
#define WRITE_64(addr, val) nds_io_write64((void *)(addr), (u64)(val))
#define WRITE_32(addr, val) nds_io_write32((void *)(addr), (u32)(val))
#define WRITE_16(addr, val) nds_io_write16((void *)(addr), (u16)(val))
#define WRITE_8(addr, val)  nds_io_write8((void *)(addr), (u8)(val))

#define READ_64(addr) nds_io_read64((const void *)(addr))
#define READ_32(addr) nds_io_read32((const void *)(addr))
#define READ_16(addr) nds_io_read16((const void *)(addr))
#define READ_8(addr)  nds_io_read8((const void *)(addr))
#endif

#endif /* IO_H */
