/*
 * NDS Host Wrapper for Nintendo's Ported GBA NES Metroid Emulator
 *
 * Works identically in both standalone mzm_nds.nds and dual-mode mzm_dual.gba:
 *   - Decompresses M1_NES_MZM.nes.lz from sNesMetroid into 0x02280000 (128 KB).
 *   - Unpacks the embedded nes_emu_nds.bin overlay (~32 KB) into VRAM A, WRAM, Main RAM.
 *   - Streams Nintendo's exact 32,768 Hz 8-bit mono APU output via a drift-locked
 *     NDS hardware PCM channel.
 *   - Bridges NES Metroid's password SRAM auto-save (0x7FB0 / 0x7FD8) to NDS SRAM.
 *   - Cleanly backs up & restores all MZM VRAM/RAM/OAM/Palette/Display/IRQ state
 *     so quitting NES Metroid returns directly to the MZM Options menu.
 */
#include <stdint.h>
#include <string.h>
#include <nds/arm9/cache.h>
#include <nds/arm9/sound.h>

#ifdef DUAL_MODE
extern int dual_play_sample(const void *data, uint8_t format, uint32_t dataSize,
                            uint16_t freq, uint8_t volume, uint8_t pan,
                            bool loop, uint16_t loopPoint);
#else
extern void nds_vrom_read(unsigned int vrom_addr, void *dst, unsigned int len);
extern void nds_sram_flush_pending(void);
extern uint8_t gNdsSram[0x8000];
#endif

extern void SramWriteUnchecked(uint8_t *src, uint8_t *dest, uint32_t size);
extern void nds_audio_clear_ring(void);

/* Embedded overlay binary (assembled via port/src/nds_nes_overlay_data.s) */
extern const uint8_t gNdsNesOverlayBin[];

/* ARM9 trampoline (port/src/nds_nes_trampoline.s) */
extern void nds_nes_enter_asm(uint32_t entry_addr, uint32_t blob_plus_4,
                              const void *iwram_src, uint32_t iwram_size,
                              uint32_t is_dual_mode);

/* Shared host bridge struct (must match port/nes_emu/include/nds_nes_bridge.h) */
typedef struct NdsNesHost {
    void (*audio_start)(void);
    void (*audio_stop)(void);
    void (*audio_vblank_pump)(void);
    void (*sram_read)(uint32_t offset, void *dst, uint32_t size);
    void (*sram_write)(uint32_t offset, const void *src, uint32_t size);
    void *nes_metroid_blob;
    void (*emu_mix_chunk)(int8_t *dst, uint32_t count);
} NdsNesHost;

#define NDS_NES_HOST_ADDR      0x022A7F00u
#define NDS_NES_ROM_ADDR       0x02280000u
#define NDS_NES_ROM_SIZE       0x00020000u
#define NDS_NES_EWRAM_BASE     0x02280000u
#define NDS_NES_EWRAM_SIZE     0x00028000u /* 160 KB: ROM + WRAM + part6 + patches + host */
#define NDS_NES_PATCH_RAM_ADDR 0x022A3000u /* Standalone NDS copy of header + GFX/pal patches */

/* Offsets inside retail EU sNesMetroid (0x087D8000, size 0x1F734) */
#define NES_BLOB_GBA_BASE      0x087D8000u
#define NES_BLOB_ROM_LZ_OFF    0x00004F60u /* 0x087DCF60 - 0x087D8000 */
#define NES_BLOB_ROM_LZ_SIZE   0x00016438u /* 0x087F3398 - 0x087DCF60 */
#define NES_BLOB_PATCH_OFF     0x0001B398u /* 0x087F3398 - 0x087D8000 */
#define NES_BLOB_PATCH_SIZE    0x0000439Cu /* 0x087F7734 - 0x087F3398 */

/* Overlay header */
typedef struct NdsNesOverlaySeg {
    uint32_t vma;
    uint32_t size;
    uint32_t offset;
} NdsNesOverlaySeg;

typedef struct NdsNesOverlayHeader {
    uint32_t magic;
    uint32_t num_segs;
    uint32_t entry_addr;
    uint32_t reserved;
    NdsNesOverlaySeg segs[6];
} NdsNesOverlayHeader;

/* Hardware registers */
#define REG_DISPCNT_A    (*(volatile uint32_t *)0x04000000)
#define REG_DISPSTAT_9   (*(volatile uint16_t *)0x04000004)
#define REG_BG0CNT_A     (*(volatile uint16_t *)0x04000008)
#define REG_BG3CNT_A     (*(volatile uint16_t *)0x0400000E)
#define REG_BG0OFS_A     (*(volatile uint32_t *)0x04000010)
#define REG_BG3OFS_A     (*(volatile uint32_t *)0x0400001C)
#define REG_BLDCNT_A     (*(volatile uint16_t *)0x04000050)
#define REG_BLDALPHA_A   (*(volatile uint16_t *)0x04000052)
#define REG_BLDY_A       (*(volatile uint16_t *)0x04000054)
#define REG_IME_9        (*(volatile uint32_t *)0x04000208)
#define REG_IE_9         (*(volatile uint32_t *)0x04000210)
#define REG_IF_9         (*(volatile uint32_t *)0x04000214)
#define REG_VRAMCNT_A    (*(volatile uint8_t  *)0x04000240)
#define REG_VRAMCNT_B    (*(volatile uint8_t  *)0x04000241)
#define REG_VRAMCNT_C    (*(volatile uint8_t  *)0x04000242)
#define REG_VRAMCNT_D    (*(volatile uint8_t  *)0x04000243)
#define REG_VRAMCNT_E    (*(volatile uint8_t  *)0x04000244)
#define REG_VRAMCNT_F    (*(volatile uint8_t  *)0x04000245)
#define REG_EXMEMCNT_9   (*(volatile uint16_t *)0x04000204)

/* LCDC VRAM backup addresses */
#define LCDC_BANK_C      0x06840000u /* 128 KB */
#define LCDC_BANK_D      0x06860000u /* 128 KB (low 64 KB = MZM BG VRAM, high 32 KB = standalone EWRAM tail) */
#define LCDC_BANK_F      0x06890000u /* 16 KB (Palettes + OAM + trampoline save area at +0x800) */

/*
 * Audio streaming state — ALL zero-initialized so they live in .nds_bss (Main RAM)
 * and NEVER touch 0x03004000 DTCM in dual mode!
 */
#define NES_AUDIO_RING_SIZE    4096u
#define NES_AUDIO_CHUNK_SIZE   160u
#define NDS_SOUND_TICKS_VBLANK 280095u
#define NES_AUDIO_TIMER_PERIOD 512u /* 16.757 MHz / 512 = 32,728 Hz (matches GBA 32,768 Hz) */

static int8_t   sNesAudioRing[NES_AUDIO_RING_SIZE] __attribute__((aligned(32)));
static int8_t   sNesAudioTmp[NES_AUDIO_CHUNK_SIZE];
static int32_t  sNesAudioChPlusOne; /* 0 = stopped, ch+1 = active NDS hardware channel */
static uint32_t sNesAudioWritePos;
static uint32_t sNesAudioAccum;
static uint8_t  sNesAudioRunning;
static uint8_t  sNesSramDirty;

/* Temporary compressed ROM read buffer for standalone NDS (uses unused LCDC Bank D high 96 KB?
 * Wait: during boot, before we overwrite Bank A, we can read M1_NES_MZM.nes.lz into Bank B 0x06820000!) */

static void host_audio_stop(void)
{
#ifdef DUAL_MODE
    if (sNesAudioChPlusOne > 0)
    {
        soundKill(sNesAudioChPlusOne - 1);
        sNesAudioChPlusOne = 0;
    }
    sNesAudioRunning = 0;
#else
    /* Standalone NDS: do not call libnds FIFO (soundKill) while NES IRQ handler is active.
     * Silence the looping ring buffer; the SPU channel is killed after IRQs are restored. */
    sNesAudioRunning = 0;
    memset(sNesAudioRing, 0, sizeof(sNesAudioRing));
    DC_FlushRange(sNesAudioRing, sizeof(sNesAudioRing));
#endif
}

static void host_audio_start(void)
{
#ifdef DUAL_MODE
    int ch;
    host_audio_stop();
    memset(sNesAudioRing, 0, sizeof(sNesAudioRing));
    DC_FlushRange(sNesAudioRing, sizeof(sNesAudioRing));
    sNesAudioWritePos = NES_AUDIO_RING_SIZE / 2u; /* ~31 ms lead ahead of playback head */
    sNesAudioAccum = 0;
    sNesAudioRunning = 1;
    ch = dual_play_sample(sNesAudioRing, SoundFormat_8Bit, NES_AUDIO_RING_SIZE,
                          32728, 127, 64, true, 0);
    if (ch >= 0)
        sNesAudioChPlusOne = ch + 1;
#else
    /* Standalone NDS: SPU channel was started right before entering NES emulator and
     * sNesAudioWritePos has been advancing every VBlank to stay phase-locked ~31 ms ahead
     * of the playback head. Do NOT reset writePos/accum here (that would cause a phase collision). */
    sNesAudioRunning = 1;
#endif
}

static void host_audio_vblank_pump(void)
{
    NdsNesHost *host = (NdsNesHost *)NDS_NES_HOST_ADDR;
#ifdef DUAL_MODE
    if (!sNesAudioRunning || !host->emu_mix_chunk)
        return;
#else
    if (sNesAudioChPlusOne <= 0)
        return;
#endif

    sNesAudioAccum += NDS_SOUND_TICKS_VBLANK;
    while (sNesAudioAccum >= (NES_AUDIO_TIMER_PERIOD * NES_AUDIO_CHUNK_SIZE))
    {
        uint32_t i;
        sNesAudioAccum -= (NES_AUDIO_TIMER_PERIOD * NES_AUDIO_CHUNK_SIZE);
        if (sNesAudioRunning && host->emu_mix_chunk)
        {
            host->emu_mix_chunk(sNesAudioTmp, NES_AUDIO_CHUNK_SIZE);
            for (i = 0; i < NES_AUDIO_CHUNK_SIZE; i++)
            {
                sNesAudioRing[sNesAudioWritePos] = sNesAudioTmp[i];
                sNesAudioWritePos = (sNesAudioWritePos + 1u) & (NES_AUDIO_RING_SIZE - 1u);
            }
        }
        else
        {
            for (i = 0; i < NES_AUDIO_CHUNK_SIZE; i++)
            {
                sNesAudioRing[sNesAudioWritePos] = 0;
                sNesAudioWritePos = (sNesAudioWritePos + 1u) & (NES_AUDIO_RING_SIZE - 1u);
            }
        }
    }
    DC_FlushRange(sNesAudioRing, sizeof(sNesAudioRing));
}

static void host_sram_read(uint32_t offset, void *dst, uint32_t size)
{
    uint32_t i;
    uint8_t *d = (uint8_t *)dst;
    if (offset >= 0x8000u)
        return;
    if (offset + size > 0x8000u)
        size = 0x8000u - offset;
#ifdef DUAL_MODE
    {
        const volatile uint8_t *s = (const volatile uint8_t *)(0x0A000000u + offset);
        for (i = 0; i < size; i++)
            d[i] = s[i];
    }
#else
    for (i = 0; i < size; i++)
        d[i] = gNdsSram[offset + i];
#endif
}

static void host_sram_write(uint32_t offset, const void *src, uint32_t size)
{
    uint32_t i;
    const uint8_t *s = (const uint8_t *)src;
    if (offset >= 0x8000u)
        return;
    if (offset + size > 0x8000u)
        size = 0x8000u - offset;
#ifdef DUAL_MODE
    {
        volatile uint8_t *d = (volatile uint8_t *)(0x0A000000u + offset);
        for (i = 0; i < size; i++)
            d[i] = s[i];
    }
#else
    for (i = 0; i < size; i++)
        gNdsSram[offset + i] = s[i];
    sNesSramDirty = 1;
#endif
}

static void copy_words(void *dst, const void *src, uint32_t bytes)
{
    volatile uint32_t *d = (volatile uint32_t *)dst;
    const uint32_t *s = (const uint32_t *)src;
    uint32_t words = bytes >> 2;
    while (words--)
        *d++ = *s++;
}

static void zero_words(void *dst, uint32_t bytes)
{
    volatile uint32_t *d = (volatile uint32_t *)dst;
    uint32_t words = bytes >> 2;
    while (words--)
        *d++ = 0;
}

#ifndef DUAL_MODE
static uint8_t sVromStageBuf[4096] __attribute__((aligned(4)));

static void vrom_read_to_vram(uint32_t vrom_addr, uint32_t vram_dst, uint32_t len)
{
    while (len > 0)
    {
        uint32_t chunk = (len > sizeof(sVromStageBuf)) ? sizeof(sVromStageBuf) : len;
        uint32_t aligned = (chunk + 3u) & ~3u;
        nds_vrom_read(vrom_addr, sVromStageBuf, chunk);
        copy_words((void *)vram_dst, sVromStageBuf, aligned);
        vrom_addr += chunk;
        vram_dst += chunk;
        len -= chunk;
    }
}
#endif

/* Custom LZSS decompressor matching nes_metroid/payload/asm/code.s */
static void nes_lzss_decompress(const uint8_t *src, uint8_t *dst, uint32_t out_size)
{
    uint32_t out_pos = 0;
    while (out_pos < out_size)
    {
        uint8_t flags = *src++;
        int bit;
        for (bit = 0; bit < 8 && out_pos < out_size; bit++)
        {
            if (flags & 0x80u)
            {
                dst[out_pos++] = *src++;
            }
            else
            {
                uint8_t b0 = *src++;
                uint8_t b1 = *src++;
                uint32_t length;
                uint32_t dist;
                uint32_t j;
                if (b0 >= 0x10u)
                    length = (uint32_t)(b0 >> 4) + 2u;
                else
                    length = 0x10u + (uint32_t)(*src++) + 2u;
                dist = (((uint32_t)(b0 & 0x0Fu)) << 8) + (uint32_t)b1 + 1u;
                for (j = 0; j < length && out_pos < out_size; j++)
                {
                    dst[out_pos] = dst[out_pos - dist];
                    out_pos++;
                }
            }
            flags <<= 1;
        }
    }
}

void nds_nes_metroid_launch(const void *sNesMetroidPtr)
{
    const NdsNesOverlayHeader *hdr = (const NdsNesOverlayHeader *)gNdsNesOverlayBin;
    const void *iwram_src = NULL;
    uint32_t iwram_size = 0;
    uint32_t blob_base;
    uint32_t i;

    /* Saved MZM hardware registers */
    uint32_t saved_dispcnt = REG_DISPCNT_A;
    uint16_t saved_dispstat = REG_DISPSTAT_9;
    uint16_t saved_bg0cnt = REG_BG0CNT_A;
    uint16_t saved_bg3cnt = REG_BG3CNT_A;
    uint32_t saved_bg0ofs = REG_BG0OFS_A;
    uint32_t saved_bg3ofs = REG_BG3OFS_A;
    uint16_t saved_bldcnt = REG_BLDCNT_A;
    uint16_t saved_bldalpha = REG_BLDALPHA_A;
    uint16_t saved_bldy = REG_BLDY_A;
    uint8_t saved_vram_a = REG_VRAMCNT_A;
    uint8_t saved_vram_b = REG_VRAMCNT_B;
    uint8_t saved_vram_c = REG_VRAMCNT_C;
    uint8_t saved_vram_d = REG_VRAMCNT_D;
    uint8_t saved_vram_e = REG_VRAMCNT_E;
    uint8_t saved_vram_f = REG_VRAMCNT_F;

    if (hdr->magic != 0x4F53454Eu)
        return;

    sNesAudioChPlusOne = 0;
    sNesAudioRunning = 0;
    sNesSramDirty = 0;

    /* Silence MZM audio ring buffer before taking over */
    nds_audio_clear_ring();

    /* Disable IRQs, DMAs, timers, and blend/brightness effects while rearranging VRAM banks */
    REG_IME_9 = 0;
    *(volatile uint32_t *)0x040000B8u = 0; /* DMA0CNT */
    *(volatile uint32_t *)0x040000C4u = 0; /* DMA1CNT */
    *(volatile uint32_t *)0x040000D0u = 0; /* DMA2CNT */
    *(volatile uint32_t *)0x040000DCu = 0; /* DMA3CNT */
    *(volatile uint16_t *)0x04000102u = 0; /* TM0CNT_H */
    *(volatile uint16_t *)0x04000106u = 0; /* TM1CNT_H */
    *(volatile uint16_t *)0x0400010Au = 0; /* TM2CNT_H */
    *(volatile uint16_t *)0x0400010Eu = 0; /* TM3CNT_H */
    REG_BLDCNT_A = 0;
    REG_BLDY_A = 0;
    *(volatile uint16_t *)0x0400006Cu = 0; /* MASTER_BRIGHT_A */
    REG_DISPCNT_A = 0x00010000u; /* Mode 0, all layers off */

    /* Switch Bank B, C, D, E, F to LCDC mode so we can back up MZM state cleanly */
    REG_VRAMCNT_B = 0x80u; /* LCDC at 0x06820000 (128 KB) */
    REG_VRAMCNT_C = 0x80u; /* LCDC at 0x06840000 (128 KB) */
    REG_VRAMCNT_D = 0x80u; /* LCDC at 0x06860000 (128 KB) */
    REG_VRAMCNT_E = 0x80u; /* LCDC at 0x06880000 (preserves MZM Main OBJ VRAM untouched!) */
    REG_VRAMCNT_F = 0x80u; /* LCDC at 0x06890000 (16 KB) */

    /* Back up MZM Main BG VRAM (64 KB from Bank A) -> Bank D low 64 KB */
    copy_words((void *)LCDC_BANK_D, (const void *)0x06000000u, 0x10000u);

    /* Back up MZM Palettes (1 KB) + OAM (1 KB) -> Bank F */
    copy_words((void *)(LCDC_BANK_F + 0x000u), (const void *)0x05000000u, 0x400u);
    copy_words((void *)(LCDC_BANK_F + 0x400u), (const void *)0x07000000u, 0x400u);

#ifndef DUAL_MODE
    /*
     * Standalone mzm_nds.nds:
     * 1. Read compressed M1_NES_MZM.nes.lz (~91 KB) from .vrom into Bank B (0x06820000)
     *    BEFORE backing up 0x02280000..0x022A7FFF (since nds_vrom_read uses normal RAM/cache).
     * 2. Also read the 0xD4-byte header and 17 KB GFX/palette patch table into Bank B (+0x18000).
     */
    {
        uint32_t vrom_base = (uint32_t)sNesMetroidPtr;
        vrom_read_to_vram(vrom_base + NES_BLOB_ROM_LZ_OFF, 0x06820000u, NES_BLOB_ROM_LZ_SIZE);
        vrom_read_to_vram(vrom_base, 0x06838000u, 0xD4u);
        vrom_read_to_vram(vrom_base + NES_BLOB_PATCH_OFF, 0x06838100u, NES_BLOB_PATCH_SIZE);
    }

    /* Back up MZM Main RAM 0x02280000..0x022A7FFF (160 KB) -> Bank C (128 KB) + Bank D high (32 KB) */
    copy_words((void *)LCDC_BANK_C, (const void *)NDS_NES_EWRAM_BASE, 0x20000u);
    copy_words((void *)(LCDC_BANK_D + 0x10000u), (const void *)(NDS_NES_EWRAM_BASE + 0x20000u), 0x8000u);
#endif

    /* Zero the emulator's 160 KB Main RAM region */
    memset((void *)NDS_NES_EWRAM_BASE, 0, NDS_NES_EWRAM_SIZE);

    /* Decompress 128 KB Metroid NES PRG-ROM into 0x02280000 */
#ifdef DUAL_MODE
    {
        const uint8_t *blob = (const uint8_t *)sNesMetroidPtr;
        nes_lzss_decompress(blob + NES_BLOB_ROM_LZ_OFF, (uint8_t *)NDS_NES_ROM_ADDR, NDS_NES_ROM_SIZE);
        blob_base = (uint32_t)sNesMetroidPtr;
    }
#else
    {
        uint8_t *patch_hdr = (uint8_t *)NDS_NES_PATCH_RAM_ADDR;
        uint8_t *patch_tbl = patch_hdr + 0x100u;
        uint32_t *hdr_words = (uint32_t *)patch_hdr;
        uint32_t orig_tbl_ptr, orig_pal_ptr;

        nes_lzss_decompress((const uint8_t *)0x06820000u, (uint8_t *)NDS_NES_ROM_ADDR, NDS_NES_ROM_SIZE);

        /* Copy 0xD4-byte header and 17 KB GFX/palette patches into 0x022A3000..0x022A7500
         * and relocate the two ROM pointers at +0xCC (patch table) and +0xD0 (palette). */
        memcpy(patch_hdr, (const void *)0x06838000u, 0xD4u);
        memcpy(patch_tbl, (const void *)0x06838100u, NES_BLOB_PATCH_SIZE);
        orig_tbl_ptr = hdr_words[0xCCu / 4u];
        orig_pal_ptr = hdr_words[0xD0u / 4u];
        hdr_words[0xCCu / 4u] = (uint32_t)patch_tbl;
        hdr_words[0xD0u / 4u] = (uint32_t)patch_tbl + (orig_pal_ptr - orig_tbl_ptr);
        blob_base = (uint32_t)patch_hdr;
    }
#endif

    /* Map VRAM Bank A = Main BG (0x06000000, 128 KB), Bank B = Main OBJ (0x06400000, 128 KB) */
    REG_VRAMCNT_A = 0x81u; /* VRAM_ENABLE | VRAM_A_MAIN_BG_0x06000000 */
    REG_VRAMCNT_B = 0x82u; /* VRAM_ENABLE | VRAM_B_MAIN_SPRITE_0x06400000 */

    /* Clear NES BG & OBJ VRAM, Palettes, OAM (32-bit word writes) */
    zero_words((void *)0x06000000u, 0x20000u);
    zero_words((void *)0x06400000u, 0x08000u);
    zero_words((void *)0x05000000u, 0x400u);
    {
        volatile uint32_t *oam = (volatile uint32_t *)0x07000000u;
        for (i = 0; i < 256u; i++)
            oam[i] = 0x000000C0u;
    }

    /* Unpack overlay segments (all except .iwram_text, which the trampoline copies) */
    for (i = 0; i < hdr->num_segs; i++)
    {
        const NdsNesOverlaySeg *seg = &hdr->segs[i];
        const void *src = gNdsNesOverlayBin + seg->offset;
        if (seg->vma == 0x03000000u)
        {
            iwram_src = src;
            iwram_size = seg->size;
        }
        else
        {
            copy_words((void *)seg->vma, src, seg->size);
        }
    }

    /* Populate shared NDS host bridge at 0x022A7F00 */
    {
        NdsNesHost *host = (NdsNesHost *)NDS_NES_HOST_ADDR;
        host->audio_start       = host_audio_start;
        host->audio_stop        = host_audio_stop;
        host->audio_vblank_pump = host_audio_vblank_pump;
        host->sram_read         = host_sram_read;
        host->sram_write        = host_sram_write;
        host->nes_metroid_blob  = (void *)blob_base;
        host->emu_mix_chunk     = NULL;
    }

    /* Flush D-cache for all Main RAM emulator regions before entering */
    DC_FlushRange((void *)NDS_NES_EWRAM_BASE, NDS_NES_EWRAM_SIZE);

#ifndef DUAL_MODE
    /* Start the looping silent NES PCM channel right before entering the emulator so its
     * playback head starts at 0 (aligned with sNesAudioWritePos = RING_SIZE / 2).
     * Wait for start of VBlank (VCOUNT == 192) so phase is deterministic on every run. */
    {
        uint32_t saved_ie = REG_IE_9;
        int ch;
        memset(sNesAudioRing, 0, sizeof(sNesAudioRing));
        DC_FlushRange(sNesAudioRing, sizeof(sNesAudioRing));
        sNesAudioWritePos = NES_AUDIO_RING_SIZE / 2u; /* ~62.5 ms lead ahead of playback head */
        sNesAudioAccum = 0;
        while (*(volatile uint16_t *)0x04000006u != 192u) { }
        REG_IE_9 = (1u << 17) | (1u << 18); /* IRQ_FIFO_EMPTY | IRQ_FIFO_NOT_EMPTY */
        REG_IME_9 = 1;
        ch = soundPlaySample(sNesAudioRing, SoundFormat_8Bit, NES_AUDIO_RING_SIZE,
                             32728, 127, 64, true, 0);
        REG_IME_9 = 0;
        REG_IE_9 = saved_ie;
        if (ch >= 0)
            sNesAudioChPlusOne = ch + 1;
    }
#endif

    /* Run Nintendo's GBA NES emulator until the user selects Quit! */
#ifdef DUAL_MODE
    nds_nes_enter_asm(hdr->entry_addr, blob_base + 4u, iwram_src, iwram_size, 1u);
#else
    nds_nes_enter_asm(hdr->entry_addr, blob_base + 4u, iwram_src, iwram_size, 0u);
#endif

    /* Stop NES audio channel and keep MZM audio ring clean */
    host_audio_stop();
    nds_audio_clear_ring();

    /* Restore MZM state */
    REG_IME_9 = 0;
    REG_DISPCNT_A = 0x00010000u;

#ifndef DUAL_MODE
    /* Restore MZM Main RAM 0x02280000..0x022A7FFF from Bank C + Bank D high */
    copy_words((void *)NDS_NES_EWRAM_BASE, (const void *)LCDC_BANK_C, 0x20000u);
    copy_words((void *)(NDS_NES_EWRAM_BASE + 0x20000u), (const void *)(LCDC_BANK_D + 0x10000u), 0x8000u);
    DC_FlushRange((void *)NDS_NES_EWRAM_BASE, NDS_NES_EWRAM_SIZE);
#endif

    /* Restore MZM Main BG VRAM (64 KB), Palettes, and OAM */
    copy_words((void *)0x06000000u, (const void *)LCDC_BANK_D, 0x10000u);
    copy_words((void *)0x05000000u, (const void *)(LCDC_BANK_F + 0x000u), 0x400u);
    copy_words((void *)0x07000000u, (const void *)(LCDC_BANK_F + 0x400u), 0x400u);

    /* Restore VRAM bank mappings (Bank E automatically restores MZM Main OBJ VRAM!) */
    REG_VRAMCNT_A = saved_vram_a;
    REG_VRAMCNT_B = saved_vram_b;
    REG_VRAMCNT_C = saved_vram_c;
    REG_VRAMCNT_D = saved_vram_d;
    REG_VRAMCNT_E = saved_vram_e;
    REG_VRAMCNT_F = saved_vram_f;

    /* Restore display registers */
    REG_BG0CNT_A   = saved_bg0cnt;
    REG_BG3CNT_A   = saved_bg3cnt;
    REG_BG0OFS_A   = saved_bg0ofs;
    REG_BG3OFS_A   = saved_bg3ofs;
    REG_BLDCNT_A   = saved_bldcnt;
    REG_BLDALPHA_A = saved_bldalpha;
    REG_BLDY_A     = saved_bldy;
    REG_DISPSTAT_9 = saved_dispstat;
    REG_DISPCNT_A  = saved_dispcnt;

    /* Acknowledge pending IRQs and re-enable IME */
    REG_IF_9 = 0xFFFFFFFFu;
    REG_IME_9 = 1;

#ifndef DUAL_MODE
    /* Now that libnds IRQs/FIFO are restored, release the NES SPU channel */
    if (sNesAudioChPlusOne > 0)
    {
        soundKill(sNesAudioChPlusOne - 1);
        sNesAudioChPlusOne = 0;
    }

    /* Flush any NES Metroid password saved to gNdsSram out to .sav / EEPROM */
    if (sNesSramDirty)
    {
        SramWriteUnchecked(gNdsSram + 0x7FB0u, gNdsSram + 0x7FB0u, 0x50u);
        nds_sram_flush_pending();
    }
#endif
}
