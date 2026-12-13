#ifndef NDS_NES_BRIDGE_H
#define NDS_NES_BRIDGE_H

#include "types.h"

typedef struct NdsNesHost {
    void (*audio_start)(void);
    void (*audio_stop)(void);
    void (*audio_vblank_pump)(void);
    void (*sram_read)(u32 offset, void *dst, u32 size);
    void (*sram_write)(u32 offset, const void *src, u32 size);
    void *nes_metroid_blob;
    void (*emu_mix_chunk)(s8 *dst, u32 count);
} NdsNesHost;

#define NDS_NES_HOST_ADDR 0x022A7F00u
#define gNdsNesHost ((NdsNesHost *)NDS_NES_HOST_ADDR)

#endif /* NDS_NES_BRIDGE_H */
