#include "sram/sram.h"
#include "nds_nes_bridge.h"

#define GBA_SRAM_START 0x0E000000u
#define GBA_SRAM_END   0x0E010000u

static int is_sram_addr(const void *ptr)
{
    u32 a = (u32)ptr;
    return (a >= GBA_SRAM_START && a < GBA_SRAM_END);
}

void SramWriteUnchecked(u8 *src, u8 *dest, u32 size)
{
    if (is_sram_addr(src))
    {
        gNdsNesHost->sram_read((u32)src - GBA_SRAM_START, dest, size);
    }
    else if (is_sram_addr(dest))
    {
        gNdsNesHost->sram_write((u32)dest - GBA_SRAM_START, src, size);
    }
    else
    {
        while (size-- != 0)
            *dest++ = *src++;
    }
}

void SramWrite(u8 *src, u8 *dest, u32 size)
{
    SramWriteUnchecked(src, dest, size);
}

u8 *SramCheck(u8 *src, u8 *dest, u32 size)
{
    (void)src;
    (void)dest;
    (void)size;
    return NULL;
}

u8 *SramWriteChecked(u8 *src, u8 *dest, u32 size)
{
    SramWriteUnchecked(src, dest, size);
    return NULL;
}
