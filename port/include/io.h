#ifndef IO_H
#define IO_H

#include "types.h"
#include "nds_hal.h"

#define WRITE_64(addr, val) nds_io_write64((void *)(addr), (u64)(val))
#define WRITE_32(addr, val) nds_io_write32((void *)(addr), (u32)(val))
#define WRITE_16(addr, val) nds_io_write16((void *)(addr), (u16)(val))
#define WRITE_8(addr, val)  nds_io_write8((void *)(addr), (u8)(val))

#define READ_64(addr) nds_io_read64((const void *)(addr))
#define READ_32(addr) nds_io_read32((const void *)(addr))
#define READ_16(addr) nds_io_read16((const void *)(addr))
#define READ_8(addr)  nds_io_read8((const void *)(addr))

#endif /* IO_H */
