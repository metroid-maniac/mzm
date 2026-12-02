#ifndef NDS_HAL_H
#define NDS_HAL_H

#include "types.h"
#include "nds_vrom.h"

/* Virtual GBA RAM buffers allocated in NDS Main RAM */
extern u8 gNdsEwram[256 * 1024];
extern u8 gNdsIwram[32 * 1024];
extern u8 gNdsSram[32 * 1024];

/* Display centering offsets for 240x160 GBA inside 256x192 NDS */
#define NDS_SCREEN_OFFSET_X 8
#define NDS_SCREEN_OFFSET_Y 16

void nds_hal_init(const char *romPath);
void nds_halt_vblank(void);

/* GBA I/O register translation layer (return val to match assignment expression semantics) */
u8 nds_io_write8(void *addr, u8 val);
u16 nds_io_write16(void *addr, u16 val);
u32 nds_io_write32(void *addr, u32 val);
u64 nds_io_write64(void *addr, u64 val);

u8 nds_io_read8(const void *addr);
u16 nds_io_read16(const void *addr);
u32 nds_io_read32(const void *addr);
u64 nds_io_read64(const void *addr);

/* GBA DMA / OAM / VRAM translation */
void nds_dma_set(u8 channel, const void *src, void *dst, u32 cnt);
void nds_oam_copy(const void *src, u32 byteLen);
void *nds_translate_vram_ptr(void *ptr);
const void *nds_translate_vram_cptr(const void *ptr);
boolu8 nds_hdma_is_active(void);
void nds_hal_update_hblank_irq(void);

/* NDS Cartridge / DLDI Save Memory */
void nds_sram_init(const char *romPath, u8 useDldi);
void nds_sram_flush(u32 offset, u32 size);
unsigned int nds_sram_is_busy(void);

/* Cooperative main-thread audio catch-up for missed VBlanks during long I/O / room loads */
unsigned int nds_audio_pump(void);

#endif /* NDS_HAL_H */
