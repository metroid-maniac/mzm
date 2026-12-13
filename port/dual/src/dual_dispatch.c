/*
 * Runtime GBA / NDS Dispatchers for Dual-Mode Metroid: Zero Mission
 */
#include <stddef.h>
#include <string.h>
#include "types.h"
#include "dual_mode.h"
#include "nds_hal.h"

/* Runtime platform state in iwram_hi (GBA IWRAM / NDS 1-cycle DTCM) */
volatile u8 gIsNds __attribute__((section(".dual_iwram_hi"))) = 0;
u16 gDualViewportSizeX __attribute__((section(".dual_iwram_hi"))) = 240;
u16 gDualViewportSizeY __attribute__((section(".dual_iwram_hi"))) = 160;

/* GBA Flashcart save-type autodetection signature */
static const char sSramVersion[] __attribute__((used)) = "SRAM_V113";

/* GBA BIOS SWI wrappers (dual_gba_syscalls.s) */
extern void gba_CpuFastSet(void *src, void *dst, u16 size);
extern void gba_CpuSet(void *src, void *dst, u32 size);
extern s32  gba_DivarmDiv(s32 number, s32 denom);
extern s32  gba_DivarmMod(s32 denom, s32 number);
extern void gba_LZ77UncompVram(const void *src, void *dst);
extern void gba_LZ77UncompWram(const void *src, void *dst);
extern u32  gba_MidiKey2Freq(u32 *wd, u8 mk, u8 fp);
extern int  gba_Multiboot(void *mbp);
extern void gba_SoundBias0(void);
extern void gba_SoundBias200(void);
extern u16  gba_Sqrt(u32 number);
extern void gba_VBlankIntrWait(void);
extern void gba_SoftReset(void);
extern void gba_Halt(void);
extern void gba_Stop(void);
extern void gba_UploadSampleToWaveRam(const u32 *pSample);
extern void gba_unk_5104(void *pSoundVoid);

/* NDS HAL implementations (prefixed with nds_ under DUAL_MODE) */
extern void nds_syscall(u32 num);
extern void nds_VBlankIntrWait(void);
extern s32  nds_DivarmDiv(s32 number, s32 denom);
extern s32  nds_DivarmMod(s32 denom, s32 number);
extern u16  nds_Sqrt(u32 number);
extern void nds_CpuSet(void *src, void *dst, u32 size);
extern void nds_CpuFastSet(void *src, void *dst, u16 size);
extern void nds_LZ77UncompWram(const void *src, void *dst);
extern void nds_LZ77UncompVram(const void *src, void *dst);
extern u32  nds_MidiKey2Freq(u32 *wd, u8 mk, u8 fp);
extern void nds_DmaTransfer(u8 channel, const void *src, void *dst, u32 len, u8 bitSize);
extern void nds_BitFill(u8 channel, u32 value, void *dst, u32 len, u8 bitSize);
extern void nds_audio_psg_upload_wave(const u32 *pSample);
extern void nds_audio_psg_unk_5104(void *pSoundVoid);

/* GBA DMA implementations (from upstream/mzm/src/dma.c) */
extern void gba_DmaTransfer(u8 channel, const void *src, void *dst, u32 len, u8 bitSize);
extern void gba_BitFill(u8 channel, u32 value, void *dst, u32 len, u8 bitSize);

/* ===== I/O Register Dispatchers ===== */
u8 dual_io_write8(void *addr, u8 val)
{
    if (!gIsNds)
        return (*(vu8 *)addr = val);
    return nds_io_write8(addr, val);
}

u16 dual_io_write16(void *addr, u16 val)
{
    if (!gIsNds)
        return (*(vu16 *)addr = val);
    return nds_io_write16(addr, val);
}

u32 dual_io_write32(void *addr, u32 val)
{
    if (!gIsNds)
        return (*(vu32 *)addr = val);
    return nds_io_write32(addr, val);
}

u64 dual_io_write64(void *addr, u64 val)
{
    if (!gIsNds)
        return (*(vu64 *)addr = val);
    return nds_io_write64(addr, val);
}

u8 dual_io_read8(const void *addr)
{
    if (!gIsNds)
        return *(const vu8 *)addr;
    return nds_io_read8(addr);
}

u16 dual_io_read16(const void *addr)
{
    if (!gIsNds)
        return *(const vu16 *)addr;
    return nds_io_read16(addr);
}

u32 dual_io_read32(const void *addr)
{
    if (!gIsNds)
        return *(const vu32 *)addr;
    return nds_io_read32(addr);
}

u64 dual_io_read64(const void *addr)
{
    if (!gIsNds)
        return *(const vu64 *)addr;
    return nds_io_read64(addr);
}

/* ===== DMA Dispatchers ===== */
void dual_dma_set(u8 channel, const void *src, void *dst, u32 cnt)
{
    if (!gIsNds)
    {
        vu32 *dma = (vu32 *)(0x040000B0u + (u32)channel * 12u);
        dma[0] = (u32)src;
        dma[1] = (u32)dst;
        dma[2] = cnt;
        (void)dma[2];
        return;
    }
    nds_dma_set(channel, src, dst, cnt);
}

void DmaTransfer(u8 channel, const void *src, void *dst, u32 len, u8 bitSize)
{
    if (!gIsNds)
    {
        gba_DmaTransfer(channel, src, dst, len, bitSize);
        return;
    }
    nds_DmaTransfer(channel, src, dst, len, bitSize);
}

void BitFill(u8 channel, u32 value, void *dst, u32 len, u8 bitSize)
{
    if (!gIsNds)
    {
        gba_BitFill(channel, value, dst, len, bitSize);
        return;
    }
    nds_BitFill(channel, value, dst, len, bitSize);
}

/* ===== Syscall Dispatchers ===== */
void dual_syscall(u32 num)
{
    if (!gIsNds)
    {
        if (num == 0) gba_SoftReset();
        else if (num == 2) gba_Halt();
        else if (num == 3) gba_Stop();
        else if (num == 5) gba_VBlankIntrWait();
        return;
    }
    nds_syscall(num);
}

void CpuFastSet(void *src, void *dst, u16 size)
{
    if (!gIsNds) { gba_CpuFastSet(src, dst, size); return; }
    nds_CpuFastSet(src, dst, size);
}

void CpuSet(void *src, void *dst, u32 size)
{
    if (!gIsNds) { gba_CpuSet(src, dst, size); return; }
    nds_CpuSet(src, dst, size);
}

s32 DivarmDiv(s32 number, s32 denom)
{
    if (!gIsNds) return gba_DivarmDiv(number, denom);
    return nds_DivarmDiv(number, denom);
}

s32 DivarmMod(s32 denom, s32 number)
{
    if (!gIsNds) return gba_DivarmMod(denom, number);
    return nds_DivarmMod(denom, number);
}

void LZ77UncompVram(const void *src, void *dst)
{
    if (!gIsNds) { gba_LZ77UncompVram(src, dst); return; }
    nds_LZ77UncompVram(src, dst);
}

void LZ77UncompWram(const void *src, void *dst)
{
    if (!gIsNds) { gba_LZ77UncompWram(src, dst); return; }
    nds_LZ77UncompWram(src, dst);
}

u32 MidiKey2Freq(u32 *wd, u8 mk, u8 fp)
{
    if (!gIsNds) return gba_MidiKey2Freq(wd, mk, fp);
    return nds_MidiKey2Freq(wd, mk, fp);
}

int Multiboot(void *mbp)
{
    if (!gIsNds) return gba_Multiboot(mbp);
    return 0;
}

void SoundBias0(void)
{
    if (!gIsNds) gba_SoundBias0();
}

void SoundBias200(void)
{
    if (!gIsNds) gba_SoundBias200();
}

u16 Sqrt(u32 number)
{
    if (!gIsNds) return gba_Sqrt(number);
    return nds_Sqrt(number);
}

void VBlankIntrWait(void)
{
    if (!gIsNds) { gba_VBlankIntrWait(); return; }
    nds_VBlankIntrWait();
}

void UploadSampleToWaveRam(const u32 *pSample)
{
    if (!gIsNds) { gba_UploadSampleToWaveRam(pSample); return; }
    nds_audio_psg_upload_wave(pSample);
}

void unk_5104(void *pSoundVoid)
{
    if (!gIsNds) { gba_unk_5104(pSoundVoid); return; }
    nds_audio_psg_unk_5104(pSoundVoid);
}

/* ===== Shared 8-Bit Slot-2 / GBA SRAM Accessors ===== */
/* Strictly byte-by-byte volatile access: works natively on GBA (0x0E000000) and NDS Slot-2 (0x0A000000) */
static void sram_prepare_waitstates(void)
{
    if (!gIsNds)
    {
        vu16 *waitcnt = (vu16 *)0x04000204u;
        *waitcnt = (*waitcnt & (u16)~3u) | 3u; /* 8-cycle SRAM wait on GBA */
    }
    else
    {
        vu16 *exmemcnt = (vu16 *)0x04000204u;
        *exmemcnt = (*exmemcnt & (u16)~0x83u) | 3u; /* ARM9 owns Slot-2 + 18-cycle SRAM wait */
    }
}

static inline u8 *sram_translate_ptr(u8 *ptr)
{
    u32 a = (u32)ptr;
    if (gIsNds && a >= 0x0E000000u && a < 0x0E008000u)
        return (u8 *)(0x0A000000u + (a - 0x0E000000u));
    return ptr;
}

void SramWriteUnchecked(u8 *src, u8 *dest, u32 size)
{
    const vu8 *s = (const vu8 *)sram_translate_ptr(src);
    vu8 *d = (vu8 *)sram_translate_ptr(dest);
    sram_prepare_waitstates();
    while (size-- != 0)
        *d++ = *s++;
}

void SramWrite(u8 *src, u8 *dest, u32 size)
{
    const vu8 *s = (const vu8 *)sram_translate_ptr(src);
    vu8 *d = (vu8 *)sram_translate_ptr(dest);
    sram_prepare_waitstates();
    while (size-- != 0)
        *d++ = *s++;
}

u8 *SramCheck(u8 *src, u8 *dest, u32 size)
{
    const vu8 *s = (const vu8 *)sram_translate_ptr(src);
    vu8 *d = (vu8 *)sram_translate_ptr(dest);
    sram_prepare_waitstates();
    while (size-- != 0)
    {
        if (*d++ != *s++)
            return (u8 *)(d - 1);
    }
    return NULL;
}

u8 *SramWriteChecked(u8 *src, u8 *dest, u32 size)
{
    u8 *diff = NULL;
    u8 i;
    for (i = 0; i < 3; ++i)
    {
        SramWrite(src, dest, size);
        diff = SramCheck(src, dest, size);
        if (!diff)
            break;
    }
    return diff;
}

/* Direct Slot-2 ROM pass-through for nds_vrom_* symbols (no software cache needed in dual mode) */
void nds_vrom_read(u32 vrom_addr, void *dst, u32 len)
{
    memcpy(dst, (const void *)vrom_addr, len);
}

void nds_vrom_read_uncached(u32 vrom_addr, void *dst, u32 len)
{
    memcpy(dst, (const void *)vrom_addr, len);
}

const u8 *nds_vrom_get_page_ptr(u32 vrom_addr, u32 *avail_out)
{
    if (avail_out != NULL)
        *avail_out = 0x100000u;
    return (const u8 *)vrom_addr;
}

u8 nds_read_rom_u8(const void *ptr, u32 offset)
{
    return ((const u8 *)ptr)[offset];
}

u32 nds_read_rom_u32(const void *ptr, u32 offset)
{
    return *(const u32 *)((const u8 *)ptr + offset);
}

/* Stub for nds_sram_init / nds_sram_flush_pending (direct 8-bit Slot-2 SRAM needs no RAM mirror) */
void nds_sram_init(const char *romPath, u8 useDldi)
{
    (void)romPath;
    (void)useDldi;
    sram_prepare_waitstates();
}

void nds_sram_flush_pending(void) {}
void nds_sram_flush(u32 offset, u32 size) { (void)offset; (void)size; }
unsigned int nds_sram_is_busy(void) { return 0; }
int nds_sram_get_type(void) { return 0; }
unsigned int nds_sram_get_size(void) { return 32 * 1024; }
unsigned int nds_sram_is_dldi(void) { return 0; }
