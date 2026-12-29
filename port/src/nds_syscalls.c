#include "syscalls.h"
#include "nds_hal.h"
#include <nds_vrom.h>
#include "dma.h"
#include "gba/dma.h"

#ifdef DUAL_MODE
#define VBlankIntrWait  nds_VBlankIntrWait
#define DivarmDiv       nds_DivarmDiv
#define DivarmMod       nds_DivarmMod
#define Sqrt            nds_Sqrt
#define CpuSet          nds_CpuSet
#define CpuFastSet      nds_CpuFastSet
#define LZ77UncompWram  nds_LZ77UncompWram
#define LZ77UncompVram  nds_LZ77UncompVram
#define MidiKey2Freq    nds_MidiKey2Freq
#define Multiboot       nds_Multiboot
#define SoundBias0      nds_SoundBias0
#define SoundBias200    nds_SoundBias200
#endif

void nds_syscall(u32 num)
{
    if (num == SYSCALL_Halt || num == SYSCALL_VBlankIntrWait)
    {
        nds_halt_vblank();
    }
}

void VBlankIntrWait(void)
{
    nds_halt_vblank();
}

s32 DivarmDiv(s32 number, s32 denom)
{
    if (denom == 0)
        return 0;
    return number / denom;
}

s32 DivarmMod(s32 denom, s32 number)
{
    if (denom == 0)
        return 0;
    return number % denom;
}

u16 Sqrt(u32 number)
{
    u32 res = 0;
    u32 bit = 1u << 30;

    while (bit > number)
        bit >>= 2;

    while (bit != 0)
    {
        if (number >= res + bit)
        {
            number -= res + bit;
            res = (res >> 1) + bit;
        }
        else
        {
            res >>= 1;
        }
        bit >>= 2;
    }

    return (u16)res;
}

void CpuSet(void *src, void *dst, u32 size)
{
    u32 count = size & 0x1FFFFFu;
    boolu8 is32 = (size & (1u << 26)) ? TRUE : FALSE;
    boolu8 srcFixed = (size & (1u << 24)) ? TRUE : FALSE;
    u32 byteLen = count * (is32 ? 4u : 2u);

    if (srcFixed)
    {
        u32 val = is32 ? *(const u32 *)src : (u32)(*(const u16 *)src);
        BitFill(3, val, dst, byteLen, is32 ? 32 : 16);
    }
    else
    {
        DmaTransfer(3, src, dst, byteLen, is32 ? 32 : 16);
    }
}

void CpuFastSet(void *src, void *dst, u16 size)
{
    /* CpuFastSet takes word count (in 32-bit units) in low 21 bits, bit 24 = fill */
    u32 count = size & 0xFFFFu;
    DmaTransfer(3, src, dst, count * 4u, 32);
}

struct LzStream {
    const u8 *ptr;
    const u8 *end;
    u32 vromAddr;
};

static inline void lz_stream_init(struct LzStream *st, const void *src)
{
    if (nds_is_vrom(src))
    {
        u32 avail = 0;
        st->vromAddr = (u32)src;
        st->ptr = nds_vrom_get_page_ptr(st->vromAddr, &avail);
        st->end = st->ptr + avail;
        st->vromAddr += avail;
    }
    else
    {
        st->vromAddr = 0;
        st->ptr = (const u8 *)src;
        st->end = (const u8 *)0;
    }
}

static inline u8 lz_stream_next(struct LzStream *st)
{
    if (__builtin_expect(st->ptr == st->end, 0))
    {
        u32 avail = 0;
        nds_audio_pump();
        st->ptr = nds_vrom_get_page_ptr(st->vromAddr, &avail);
        st->end = st->ptr + avail;
        st->vromAddr += avail;
    }
    return *st->ptr++;
}

static inline void lz_stream_pump_audio(struct LzStream *st)
{
    if (nds_audio_pump() && st->end != (const u8 *)0)
    {
        u32 curVrom = st->vromAddr - (u32)(st->end - st->ptr);
        u32 avail = 0;
        st->ptr = nds_vrom_get_page_ptr(curVrom, &avail);
        st->end = st->ptr + avail;
        st->vromAddr = curVrom + avail;
    }
}

void LZ77UncompWram(const void *src, void *dst)
{
    struct LzStream st;
    u8 *d = (u8 *)nds_translate_vram_ptr(dst);
    u32 header;
    u32 decompSize;
    u32 dstOff = 0;
    u32 nextPump = 512u;

    lz_stream_init(&st, src);
    header = (u32)lz_stream_next(&st)
           | ((u32)lz_stream_next(&st) << 8)
           | ((u32)lz_stream_next(&st) << 16)
           | ((u32)lz_stream_next(&st) << 24);
    decompSize = header >> 8;

    while (dstOff < decompSize)
    {
        u8 flags = lz_stream_next(&st);
        s32 i;
        if (dstOff >= nextPump)
        {
            lz_stream_pump_audio(&st);
            nextPump = dstOff + 512u;
        }
        for (i = 0; i < 8 && dstOff < decompSize; i++)
        {
            if (flags & 0x80u)
            {
                u8 b1 = lz_stream_next(&st);
                u8 b2 = lz_stream_next(&st);
                u32 length = ((b1 >> 4) & 0x0Fu) + 3u;
                u32 disp = (((u32)(b1 & 0x0Fu) << 8) | b2) + 1u;
                while (length-- > 0 && dstOff < decompSize)
                {
                    d[dstOff] = d[dstOff - disp];
                    dstOff++;
                }
            }
            else
            {
                d[dstOff++] = lz_stream_next(&st);
            }
            flags <<= 1;
        }
    }
    nds_audio_pump();
}

/*
 * 16-bit VRAM-safe LZ77 decompression (matches GBA BIOS SWI 0x12).
 * Uses a 4 KB ring window in RAM so back-references never need 8-bit VRAM reads,
 * and writes strictly 16-bit halfwords to VRAM.
 */
void LZ77UncompVram(const void *src, void *dst)
{
    static u8 window[4096];
    struct LzStream st;
    vu16 *d16 = (vu16 *)nds_translate_vram_ptr(dst);
    u32 header;
    u32 decompSize;
    u32 dstOff = 0;
    u32 nextPump = 512u;
    u16 half = 0;

    lz_stream_init(&st, src);
    header = (u32)lz_stream_next(&st)
           | ((u32)lz_stream_next(&st) << 8)
           | ((u32)lz_stream_next(&st) << 16)
           | ((u32)lz_stream_next(&st) << 24);
    decompSize = header >> 8;

    while (dstOff < decompSize)
    {
        u8 flags = lz_stream_next(&st);
        s32 i;
        if (dstOff >= nextPump)
        {
            lz_stream_pump_audio(&st);
            nextPump = dstOff + 512u;
        }
        for (i = 0; i < 8 && dstOff < decompSize; i++)
        {
            if (flags & 0x80u)
            {
                u8 b1 = lz_stream_next(&st);
                u8 b2 = lz_stream_next(&st);
                u32 length = ((b1 >> 4) & 0x0Fu) + 3u;
                u32 disp = (((u32)(b1 & 0x0Fu) << 8) | b2) + 1u;
                while (length-- > 0 && dstOff < decompSize)
                {
                    u8 val = window[(dstOff - disp) & 0xFFFu];
                    window[dstOff & 0xFFFu] = val;
                    if (dstOff & 1u)
                        *d16++ = half | ((u16)val << 8);
                    else
                        half = val;
                    dstOff++;
                }
            }
            else
            {
                u8 val = lz_stream_next(&st);
                window[dstOff & 0xFFFu] = val;
                if (dstOff & 1u)
                    *d16++ = half | ((u16)val << 8);
                else
                    half = val;
                dstOff++;
            }
            flags <<= 1;
        }
    }

    if (dstOff & 1u)
        *d16++ = half;
    nds_audio_pump();
}

/* Exact GBA BIOS SWI 0x1F (MidiKey2Freq) reading WaveData.freq from VROM or RAM */
u32 MidiKey2Freq(u32 *wd, u8 mk, u8 fp)
{
    /* 2^(i/12) in 16.16 fixed point for semitones 0..12 */
    static const u32 kSemiTable[13] = {
        65536u, 69433u, 73562u, 77936u, 82570u, 87480u,
        92682u, 98193u, 104032u, 110218u, 116772u, 123715u, 131072u
    };
    u32 rawFreq;
    s32 keyDiff;
    s32 octaves;
    s32 semi;
    u32 scale;
    u64 freq;

    if (!wd)
        return 13379u;

    rawFreq = nds_read_rom_u32(wd, 4); /* WaveData.freq (Hz * 1024 at MIDI key 60) */
    if (rawFreq == 0)
        return 13379u;

    keyDiff = (s32)mk - 60;
    octaves = keyDiff / 12;
    semi = keyDiff % 12;
    if (semi < 0)
    {
        semi += 12;
        octaves--;
    }

    /* Linear interpolation between semitone[semi] and semitone[semi+1] by fp/256 */
    scale = kSemiTable[semi] + (((kSemiTable[semi + 1] - kSemiTable[semi]) * (u32)fp) >> 8);
    freq = ((u64)rawFreq * (u64)scale) >> 16;

    if (octaves > 0)
        freq <<= octaves;
    else if (octaves < 0)
        freq >>= (-octaves);

    return (u32)((freq + 512u) >> 10);
}

int Multiboot(void *mbp)
{
    (void)mbp;
    return 1;
}

void SoundBias0(void) {}
void SoundBias200(void) {}
