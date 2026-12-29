#include <nds/arm9/sound.h>
#include <nds/arm9/cache.h>
#ifndef DUAL_MODE
#include <nds/system.h>
#include <nds/fifocommon.h>
#include <nds/fifomessages.h>
#endif
#include <string.h>

#ifndef NDS_HIRES_AUDIO
#define NDS_HIRES_AUDIO 1
#endif

/*
 * GBA DirectSound Software Mixer + 2-Channel Drift-Locked NDS PCM Stream
 * for Metroid: Zero Mission.
 *
 * Build-time configurable via Makefile:
 * - NDS_HIRES_AUDIO=1 (default): 26,758 Hz (2x GBA rate), 16-bit stereo PCM stream
 *   into dedicated sHiresRingR/L buffers with full 16-bit reverb & linear interpolation.
 * - NDS_HIRES_AUDIO=0: Original GBA 13,379 Hz, 8-bit stereo PCM stream into
 *   gMusicInfo.soundRawData[0..bufBytes-1] (Right) and [+0x600..] (Left).
 * - NDS_ORIGINAL_CHANNELS=0 (default): 12 DirectSound voices + 4 PSG.
 * - NDS_ORIGINAL_CHANNELS=1: Original GBA 7 DirectSound voices + 4 PSG.
 *
 * - Streams the stereo ring buffer continuously via 2 permanently looping NDS hardware
 *   PCM channels (Right pan=127, Left pan=0, vol=127), Bresenham-locked to NDS VBlank
 *   (280,095 sound-clock ticks/frame) for zero clock drift.
 * - Uses a 256 KB Main RAM PCM sample cache backed by NitroFS .vrom (evicting samples
 *   never kills any playing voice because ARM7 only reads the ring buffer).
 * - Delegates GBA PSG channels 1-4 to port/src/nds_audio_psg.c.
 */

#define NDS_VROM_BASE 0x08000000u
#define NDS_VROM_END  0x09000000u

/* NDS ARM7 sound clock ticks per NDS VBlank: (355 * 263 * 6) / 2 = 280,095 */
#define NDS_SOUND_TICKS_PER_VBLANK 280095u

extern volatile u8 gNdsInIrq;
extern volatile u8 gNdsInVblankWait;
#ifndef DUAL_MODE
extern void nds_vrom_read(unsigned int vrom_addr, void *dst, unsigned int len);
extern void nds_vrom_read_uncached(unsigned int vrom_addr, void *dst, unsigned int len);
#else
static inline void nds_vrom_read(unsigned int vrom_addr, void *dst, unsigned int len)
{
    memcpy(dst, (const void *)vrom_addr, len);
}
static inline void nds_vrom_read_uncached(unsigned int vrom_addr, void *dst, unsigned int len)
{
    memcpy(dst, (const void *)vrom_addr, len);
}
extern int dual_play_sample(const void *data, u8 format, u32 dataSize,
                            u16 freq, u8 volume, u8 pan, bool loop, u16 loopPoint);
extern int dual_play_psg(u8 cycle, u16 freq, u8 volume, u8 pan);
extern int dual_play_noise(u16 freq, u8 volume, u8 pan);
extern int dual_stream_start(const void *bufR, const void *bufL, u8 format,
                             u32 dataSize, u16 timerTicks, u16 spf);
extern void dual_stream_stop(void);
extern u32 dual_stream_get_frames(void);
#endif

/* PSG driver hooks implemented in port/src/nds_audio_psg.c */
extern void nds_audio_psg_init(void);
extern void nds_audio_psg_tick(void);

/* Minimal mirror of upstream structs/audio.h fields we need (avoids libnds vs mzm types.h clash) */
struct MzmEnvelope {
    u8 attack;
    u8 decay;
    u8 sustain;
    u8 release;
};

struct MzmSoundChannel {
    u8 unk_0;
    u8 unk_1;
    u8 unk_2;
    u8 unk_3;
    u8 unk_4;
    u8 unk_5;
    u8 unk_6;
    u8 unk_7;
    struct MzmEnvelope envelope;
    u8 unk_C;
    u8 unk_D;
    u8 unk_E;
    u8 unk_F;
    u8 unk_10;
    u8 unk_11; /* final right volume */
    u8 unk_12; /* final left volume */
    u8 unk_13;
    u32 *pSize;
    u32 unk_18; /* fixed-point sample position (<< 14), or sample index for unk_1 == 0x08 */
    u32 unk_1C; /* fixed-point pitch step (0x4000 = 1.0 * sampleRate) */
    u32 *pSample;
    u8 *pData;
    void *pVariables;
    struct MzmSoundChannel *pChannel1;
    struct MzmSoundChannel *pChannel2;
};

struct MzmWaveHeader {
    u16 type;
    u16 stat; /* 0x4000 = loop */
    u32 freq;
    u32 loop;
    u32 size;
};

/* Upstream MZM globals/functions (via nds_audio_bridge.c, zero hardcoded offsets) */
extern void UpdateAudio(void);
extern void unk_20a4(void *pChannel);
extern unsigned short mzm_audio_get_sample_rate(void);
extern unsigned char mzm_audio_get_reverb(void);
extern unsigned short mzm_audio_get_samples_per_frame(void);
extern unsigned char mzm_audio_get_ring_blocks(void);
extern unsigned char mzm_audio_get_blocks_per_frame(void);
extern void mzm_audio_set_play_block(unsigned char blk);
extern unsigned char *mzm_audio_get_sound_raw_data(void);
extern unsigned int *mzm_audio_get_music_raw_data(void);
extern void mzm_audio_advance_vblank(void);
extern unsigned char mzm_audio_is_vblank_active(void);
extern unsigned char mzm_audio_is_occupied(void);

/* Monotonic VBlank catch-up counters for stutter-free audio during long I/O or room loads */
static volatile u32 sAudioVblankNeed __attribute__((section(".dtcm"))) = 0;
static u32 sAudioVblankDone __attribute__((section(".dtcm"))) = 0;
static u32 sAudioPumpCount __attribute__((section(".dtcm"))) = 0;
static u32 sAudioMaxLag __attribute__((section(".dtcm"))) = 0;
static u8 sInAudioPump __attribute__((section(".dtcm"))) = 0;

/*
 * Dedicated NDS 32-bit stereo mix buffer (replaces GBA's 768-word gMusicInfo.musicRawData).
 * - NDS_HIRES_AUDIO=1 (26,758 Hz, 448 smp/frame): 6144 words = 3072 stereo samples = 192 blocks (6+ frames).
 * - NDS_HIRES_AUDIO=0 (13,379 Hz, 224 smp/frame): 3072 words = 1536 stereo samples =  96 blocks (6+ frames).
 */
#if NDS_HIRES_AUDIO
#define HIRES_RING_SAMPLES 3072u
u32 gNdsMusicMixBuf[6144] __attribute__((aligned(32)));
static s16 sHiresRingR[HIRES_RING_SAMPLES] __attribute__((aligned(32)));
static s16 sHiresRingL[HIRES_RING_SAMPLES] __attribute__((aligned(32)));
#else
u32 gNdsMusicMixBuf[3072] __attribute__((aligned(32)));
#endif

unsigned int nds_audio_get_pump_count(void) { return (unsigned int)sAudioPumpCount; }
unsigned int nds_audio_get_max_lag(void)    { return (unsigned int)sAudioMaxLag; }

/* --- 256 KB Main RAM Raw PCM Sample Cache (VROM -> ARM9 RAM for fast ITCM mixing) --- */
#define PCM_POOL_SIZE   (256 * 1024)
#define PCM_MAX_ENTRIES 96

struct PcmCacheEntry {
    u32 srcAddr;
    u32 ramOffset;
    u32 size;
    u32 loop;
    u16 stat;
    u16 pad;
};

static s8 sPcmPool[PCM_POOL_SIZE] __attribute__((aligned(4)));
static struct PcmCacheEntry sPcmEntries[PCM_MAX_ENTRIES];
static u32 sPcmEntryCount __attribute__((section(".dtcm"))) = 0;
static u32 sPcmPoolUsed __attribute__((section(".dtcm"))) = 0;

/* 2-channel NDS hardware PCM stereo ring stream state (closed-loop ARM7 Timer3 paced) */
static u8  sStreamActive    __attribute__((section(".dtcm"))) = 0;
static u32 sStreamBufBytes  __attribute__((section(".dtcm"))) = 0;
static u16 sStreamSpf       __attribute__((section(".dtcm"))) = 0;
static u32 sStreamLastFrame __attribute__((section(".dtcm"))) = 0;
static volatile u8 sAudioFrameReady __attribute__((section(".dtcm"))) = 1;
static u8  sAudioInitialized __attribute__((section(".dtcm"))) = 0;

#ifndef DUAL_MODE
/* Dedicated 32-byte cache line in Main RAM for ARM7 Timer3 monotonic frame counter;
 * ARM9 reads exclusively through memUncached(&sStreamFrameBuf[0]). */
static volatile u32 sStreamFrameBuf[8] __attribute__((aligned(32)));

#define STREAM_FIFO_CH      FIFO_USER_01
#define STREAM_CMD_START    1u
#define STREAM_CMD_STOP     2u

struct NdsStreamCmd {
    u32 cmd;
    u32 bufR;
    u32 bufL;
    u32 lenWords;
    u32 framePtr;
    u16 timerTicks;
    u16 spf;
    u8  format;
    u8  pad[3];
};
#endif

u8 nds_audio_is_initialized(void)
{
    return sAudioInitialized;
}

#if NDS_HIRES_AUDIO
void nds_audio_clear_ring(void)
{
    memset(sHiresRingR, 0, sizeof(sHiresRingR));
    memset(sHiresRingL, 0, sizeof(sHiresRingL));
    DC_FlushRange(sHiresRingR, sizeof(sHiresRingR));
    DC_FlushRange(sHiresRingL, sizeof(sHiresRingL));
}
#endif

#ifdef DUAL_MODE
int nds_safe_play_sample(const void *data, SoundFormat format, u32 dataSize,
                         u16 freq, u8 volume, u8 pan, bool loop, u16 loopPoint)
{
    return dual_play_sample(data, (u8)format, dataSize, freq, volume, pan, loop, loopPoint);
}

int nds_safe_play_psg(DutyCycle cycle, u16 freq, u8 volume, u8 pan)
{
    return dual_play_psg((u8)cycle, freq, volume, pan);
}

int nds_safe_play_noise(u16 freq, u8 volume, u8 pan)
{
    return dual_play_noise(freq, volume, pan);
}
#else
/* Safe non-deadlocking wrappers around libnds FIFO_SOUND play commands */
static int __attribute__((noinline)) nds_fifo_sound_play(FifoMessage *msg)
{
    u32 timeout = 200000;

    /* Drain any stale reply from FIFO_SOUND and kill leaked channel IDs */
    while (fifoCheckValue32(FIFO_SOUND))
    {
        int stale = (int)fifoGetValue32(FIFO_SOUND);
        if (stale >= 0 && stale < 16)
            soundKill(stale);
    }

    if (!fifoSendDatamsg(FIFO_SOUND, sizeof(*msg), (u8 *)msg))
        return -1;

    while (!fifoCheckValue32(FIFO_SOUND))
    {
        if (--timeout == 0)
            return -1;
    }

    return (int)fifoGetValue32(FIFO_SOUND);
}

int nds_safe_play_sample(const void *data, SoundFormat format, u32 dataSize,
                         u16 freq, u8 volume, u8 pan, bool loop, u16 loopPoint)
{
    FifoMessage msg;
    u32 totalWords = dataSize >> 2;
    if (totalWords == 0)
        return -1;
    msg.type = SOUND_PLAY_MESSAGE;
    msg.SoundPlay.data = data;
    msg.SoundPlay.freq = freq;
    msg.SoundPlay.volume = volume;
    msg.SoundPlay.pan = pan;
    msg.SoundPlay.loop = loop;
    msg.SoundPlay.format = format;
    msg.SoundPlay.loopPoint = loop ? loopPoint : 0;
    /*
     * libnds ARM7 writes msg.SoundPlay.dataSize directly to SCHANNEL_LENGTH(ch).
     * On NDS hardware, total played words = SOUNDxPNT + SOUNDxLEN, so SOUNDxLEN
     * must be the loop length (totalWords - loopPoint), NOT totalWords.
     */
    msg.SoundPlay.dataSize = (loop && loopPoint < totalWords) ? (totalWords - loopPoint) : totalWords;
    return nds_fifo_sound_play(&msg);
}

int nds_safe_play_psg(DutyCycle cycle, u16 freq, u8 volume, u8 pan)
{
    FifoMessage msg;
    msg.type = SOUND_PSG_MESSAGE;
    msg.SoundPsg.freq = freq;
    msg.SoundPsg.volume = volume;
    msg.SoundPsg.pan = pan;
    msg.SoundPsg.dutyCycle = cycle;
    return nds_fifo_sound_play(&msg);
}

int nds_safe_play_noise(u16 freq, u8 volume, u8 pan)
{
    FifoMessage msg;
    msg.type = SOUND_NOISE_MESSAGE;
    msg.SoundPsg.freq = freq;
    msg.SoundPsg.volume = volume;
    msg.SoundPsg.pan = pan;
    return nds_fifo_sound_play(&msg);
}
#endif

static struct PcmCacheEntry *pcm_cache_get(const void *pSample)
{
    u32 addr = (u32)pSample;
    u32 i;
    struct MzmWaveHeader hdr;
    u32 allocSize;

    if (addr == 0)
        return NULL;

    for (i = 0; i < sPcmEntryCount; i++)
    {
        if (sPcmEntries[i].srcAddr == addr)
            return &sPcmEntries[i];
    }

    if (addr >= NDS_VROM_BASE && addr < NDS_VROM_END)
        nds_vrom_read(addr, &hdr, sizeof(hdr));
    else
        memcpy(&hdr, pSample, sizeof(hdr));

    if (hdr.size == 0 || hdr.size > (PCM_POOL_SIZE - 4096u))
        return NULL;

    /* Reserve +1 guard byte for branchless linear interpolation at sample end, aligned to 4 */
    allocSize = (hdr.size + 1u + 3u) & ~3u;

    /* Cache reset is completely glitch-free: ARM7 never reads sPcmPool directly */
    if (sPcmEntryCount >= PCM_MAX_ENTRIES || (sPcmPoolUsed + allocSize) > PCM_POOL_SIZE)
    {
        sPcmEntryCount = 0;
        sPcmPoolUsed = 0;
    }

    s8 *dst = sPcmPool + sPcmPoolUsed;
    if (addr >= NDS_VROM_BASE && addr < NDS_VROM_END)
        nds_vrom_read_uncached(addr + 16u, dst, hdr.size);
    else
        memcpy(dst, (const u8 *)pSample + 16u, hdr.size);

    /* Guard byte for s1 = data[idx + 1] at idx == size - 1 */
    if ((hdr.stat & 0x4000u) && hdr.loop < hdr.size)
        dst[hdr.size] = dst[hdr.loop];
    else
        dst[hdr.size] = 0;

    struct PcmCacheEntry *e = &sPcmEntries[sPcmEntryCount++];
    e->srcAddr   = addr;
    e->ramOffset = sPcmPoolUsed;
    e->size      = hdr.size;
    e->loop      = hdr.loop;
    e->stat      = hdr.stat;
    sPcmPoolUsed += allocSize;
    return e;
}

#ifdef DUAL_MODE
static inline u32 nds_stream_get_frames(void)
{
    return dual_stream_get_frames();
}

static int nds_stream_start_hw(const void *bufR, const void *bufL, SoundFormat format,
                               u32 dataSize, u16 timerTicks, u16 spf)
{
    return dual_stream_start(bufR, bufL, (u8)format, dataSize, timerTicks, spf);
}

static void nds_stream_stop_hw(void)
{
    dual_stream_stop();
}
#else
static inline u32 nds_stream_get_frames(void)
{
    return *(volatile u32 *)memUncached((void *)&sStreamFrameBuf[0]);
}

static int __attribute__((noinline)) nds_stream_fifo_send(const struct NdsStreamCmd *cmd)
{
    u32 timeout = 200000;

    while (fifoCheckValue32(STREAM_FIFO_CH))
        (void)fifoGetValue32(STREAM_FIFO_CH);

    if (!fifoSendDatamsg(STREAM_FIFO_CH, sizeof(*cmd), (u8 *)cmd))
        return -1;

    while (!fifoCheckValue32(STREAM_FIFO_CH))
    {
        if (--timeout == 0)
            return -1;
    }

    return (int)fifoGetValue32(STREAM_FIFO_CH);
}

static int nds_stream_start_hw(const void *bufR, const void *bufL, SoundFormat format,
                               u32 dataSize, u16 timerTicks, u16 spf)
{
    struct NdsStreamCmd cmd;
    u32 totalWords = dataSize >> 2;
    if (totalWords == 0 || timerTicks == 0 || spf == 0)
        return -1;

    *(volatile u32 *)memUncached((void *)&sStreamFrameBuf[0]) = 0u;

    cmd.cmd        = STREAM_CMD_START;
    cmd.bufR       = (u32)bufR;
    cmd.bufL       = (u32)bufL;
    cmd.lenWords   = totalWords;
    cmd.framePtr   = (u32)&sStreamFrameBuf[0];
    cmd.timerTicks = timerTicks;
    cmd.spf        = spf;
    cmd.format     = (u8)format;
    cmd.pad[0]     = 0;
    cmd.pad[1]     = 0;
    cmd.pad[2]     = 0;

    return nds_stream_fifo_send(&cmd);
}

static void nds_stream_stop_hw(void)
{
    struct NdsStreamCmd cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.cmd = STREAM_CMD_STOP;
    (void)nds_stream_fifo_send(&cmd);
}
#endif

static void __attribute__((noinline)) nds_audio_stream_stop(void)
{
    if (sStreamActive)
    {
        nds_stream_stop_hw();
        sStreamActive = 0;
    }
    sStreamBufBytes  = 0;
    sStreamSpf       = 0;
    sStreamLastFrame = 0;
}

static void nds_audio_stream_sync(void)
{
    u8 ringBlocks = mzm_audio_get_ring_blocks();
    u16 spf = mzm_audio_get_samples_per_frame();
    u32 bufSamples = (u32)ringBlocks * 16u;
#if NDS_HIRES_AUDIO
    u32 bufBytes = bufSamples * sizeof(s16);
    if (bufSamples < 16u || spf == 0u || bufSamples > HIRES_RING_SAMPLES)
        return;
#else
    u32 bufBytes = bufSamples;
    if (bufBytes < 16u || spf == 0u || bufBytes > 0x600u)
        return;
#endif

    if (sStreamActive && bufBytes == sStreamBufBytes && spf == sStreamSpf)
        return;

    nds_audio_stream_stop();

    /* Fixed SPU timer period (no per-frame SOUNDxTMR dithering); ARM7 starts
     * both channels and cascaded Timer2->Timer3 atomically so L/R stay sample-locked
     * and ring pacing tracks the real SPU sample clock. */
    u16 timerTicks = (u16)(NDS_SOUND_TICKS_PER_VBLANK / spf);
    int res;

#if NDS_HIRES_AUDIO
    DC_FlushRange(sHiresRingR, bufBytes);
    DC_FlushRange(sHiresRingL, bufBytes);
    res = nds_stream_start_hw(sHiresRingR, sHiresRingL, SoundFormat_16Bit, bufBytes, timerTicks, spf);
#else
    u8 *rawBuf = mzm_audio_get_sound_raw_data();
    DC_FlushRange(rawBuf, 0xC00u);
    res = nds_stream_start_hw(rawBuf, rawBuf + 0x600u, SoundFormat_8Bit, bufBytes, timerTicks, spf);
#endif
    if (res >= 0)
    {
        u8 unk_c = mzm_audio_get_blocks_per_frame();
        u8 unk_e = mzm_audio_get_ring_blocks();
        u8 playBlk = (unk_c != 0u && unk_e != 0u && (u32)unk_c < (u32)unk_e)
                   ? unk_c : 0u;
        sStreamActive    = 1;
        sStreamBufBytes  = bufBytes;
        sStreamSpf       = spf;
        sStreamLastFrame = 0;
        /* Keep unk_11 ~1-2 frames ahead of the SPU cursor before VBlank
         * (GBA latency parity, while staying clear of 1-frame SPU chunks). */
        mzm_audio_set_play_block(playBlk);
    }
}

void nds_audio_init(void)
{
    if (!sAudioInitialized)
    {
        soundEnable();
        sAudioInitialized = 1;
    }

    nds_audio_stream_stop();
#if NDS_HIRES_AUDIO
    nds_audio_clear_ring();
#endif

    sPcmEntryCount = 0;
    sPcmPoolUsed = 0;
    sAudioVblankNeed = 0;
    sAudioVblankDone = 0;
    sAudioFrameReady = 1;
    sInAudioPump = 0;

    nds_audio_psg_init();
}

/* Returns 1 if agbmain() should run UpdateAudio() on this VBlank, 0 if SPU hasn't consumed a frame yet */
unsigned char nds_audio_should_update(void)
{
    if (!sAudioInitialized || !sStreamActive)
        return 1u;
    if (sAudioFrameReady)
    {
        sAudioFrameReady = 0u;
        return 1u;
    }
    return 0u;
}

static void __attribute__((noinline)) nds_audio_snap_to_frame(u32 curFrame)
{
    u8 unk_c = mzm_audio_get_blocks_per_frame();
    u8 unk_e = mzm_audio_get_ring_blocks();
    sStreamLastFrame = curFrame;
    if (unk_c != 0u && unk_e != 0u)
    {
        u32 ringFrames = (u32)unk_e / (u32)unk_c;
        if (ringFrames != 0u)
            mzm_audio_set_play_block((u8)(((curFrame + 1u) % ringFrames) * (u32)unk_c));
    }
    sAudioVblankNeed = sAudioVblankDone;
}

/* Advance MZM's audio frame counter from ARM7 Timer3 (closed-loop SPU pacing) */
void nds_audio_vblank_tick(void)
{
    if (!sAudioInitialized)
        return;

    if (!sStreamActive)
    {
        mzm_audio_advance_vblank();
        sAudioFrameReady = 1u;
        if (!mzm_audio_is_vblank_active() || !gNdsInVblankWait)
            sAudioVblankNeed++;
        return;
    }

    u32 curFrame = nds_stream_get_frames();
    u32 pending  = curFrame - sStreamLastFrame;
    if (pending == 0u)
    {
        /* SPU hasn't finished another full frame yet: don't let agbmain() overwrite the same ring slot */
        sAudioFrameReady = 0u;
        return;
    }

    if (pending > 4u)
    {
        /* Large stall (e.g. returning from NES emulator): snap directly to SPU block */
        nds_audio_snap_to_frame(curFrame);
        sAudioFrameReady = 1u;
        return;
    }

    if (mzm_audio_is_vblank_active() && gNdsInVblankWait)
    {
        /* Main thread will run UpdateAudio() right after VBlank for 1 frame;
         * any remaining pending frames stay visible via curFrame - sStreamLastFrame. */
        sStreamLastFrame++;
        mzm_audio_advance_vblank();
        sAudioFrameReady = 1u;
    }
}

/*
 * Cooperative main-thread audio pump called at safe checkpoints during I/O,
 * LZ77/RLE decompression, and DMA transfers. Returns 1 if UpdateAudio() ran.
 */
unsigned int nds_audio_pump(void)
{
    unsigned int ran = 0u;

    if (!sAudioInitialized || sInAudioPump || gNdsInIrq || mzm_audio_is_occupied())
        return 0;
    if (__builtin_expect(sStreamActive
            ? (sStreamLastFrame == nds_stream_get_frames())
            : (sAudioVblankDone == sAudioVblankNeed), 1))
        return 0;

    sInAudioPump = 1;
    for (;;)
    {
        u32 oldIme = *(vu32 *)0x04000208u;
        *(vu32 *)0x04000208u = 0u;
        if (sStreamActive)
        {
            u32 curFrame = nds_stream_get_frames();
            u32 pending  = curFrame - sStreamLastFrame;
            if (pending == 0u)
            {
                *(vu32 *)0x04000208u = oldIme;
                break;
            }
            if (pending > sAudioMaxLag)
                sAudioMaxLag = pending;
            if (pending > 4u)
                nds_audio_snap_to_frame(curFrame);
            else
            {
                sStreamLastFrame++;
                mzm_audio_advance_vblank();
            }
        }
        else
        {
            if (sAudioVblankDone == sAudioVblankNeed)
            {
                *(vu32 *)0x04000208u = oldIme;
                break;
            }
            sAudioVblankDone++;
        }
        sAudioPumpCount++;
        *(vu32 *)0x04000208u = oldIme;
        UpdateAudio();
        ran = 1u;
    }
    sInAudioPump = 0;
    return ran;
}

/*
 * GBA SoundCodeB replacement: initializes interleaved stereo mix buffer
 * (gNdsMusicMixBuf) with reverb feedback from the previous ring buffer pass.
 */
u32 *nds_sound_code_b(u32 *dst1, u32 *dst2, u32 *rawData, u32 count)
{
    s32 *out = (s32 *)rawData;
    s32 reverb = (s32)mzm_audio_get_reverb();
    u32 totalSamples = count * 2u;
    u32 i;

    /* Run once-per-frame stream sync & PSG tick on the first SoundCodeB call */
    if (sAudioInitialized && !gNdsInIrq && rawData == (u32 *)mzm_audio_get_music_raw_data())
    {
        nds_audio_stream_sync();
        nds_audio_psg_tick();
    }

    if (reverb == 0)
    {
        memset(out, 0, totalSamples * 2u * sizeof(s32));
        return rawData + count * 4u;
    }

#if NDS_HIRES_AUDIO
    (void)dst2;
    u32 off = (u32)((const u8 *)dst1 - mzm_audio_get_sound_raw_data());
    const s16 *ringR = sHiresRingR + off;
    const s16 *ringL = sHiresRingL + off;

    for (i = 0; i < totalSamples; i++)
    {
        /* Exact GBA reverb gain at full 16-bit precision (s16 = mix << 1) */
        s32 sum = ((s32)ringR[i] + (s32)ringL[i]) << 1;
        s32 rev = (reverb * sum) >> 10;
        out[0] = rev;
        out[1] = rev;
        out += 2;
    }
#else
    const s8 *r0 = (const s8 *)dst1;
    const s8 *r1 = (const s8 *)dst2;

    for (i = 0; i < totalSamples; i++)
    {
        s32 sum = (s32)r0[i] + (s32)r1[i] + (s32)r0[i + 0x600] + (s32)r1[i + 0x600];
        s32 prod = reverb * sum;
        s32 rev = prod >> 9;
        if (rev < 0)
            rev++;
        rev <<= 7;
        out[0] = rev;
        out[1] = rev;
        out += 2;
    }
#endif

    return (u32 *)out;
}

/*
 * GBA SoundCodeA replacement: mixes a DirectSound channel into gNdsMusicMixBuf
 * with linear interpolation, reverse, and fixed-frequency modes.
 */
void nds_sound_code_a(void *pChanVoid, u32 *rawData, u32 numSamples)
{
    struct MzmSoundChannel *ch = (struct MzmSoundChannel *)pChanVoid;
    struct PcmCacheEntry *pcm;
    const s8 *data;
    s32 *mix = (s32 *)rawData;
    s32 volR = (s32)ch->unk_11;
    s32 volL = (s32)ch->unk_12;
    u32 totalSamples = numSamples * 4u;
    u32 size;
    u32 loop;
    bool isLooped;
    u32 i;

    if (!sAudioInitialized || totalSamples == 0u)
        return;

    pcm = pcm_cache_get(ch->pSample);
    if (!pcm)
    {
        ch->unk_0 = 0;
        unk_20a4(ch);
        return;
    }

    data = sPcmPool + pcm->ramOffset;
    size = pcm->size;
    loop = pcm->loop;
    isLooped = ((pcm->stat & 0x4000u) != 0u) && (size > loop);

    if (ch->unk_1 == 0x20u)
    {
        /* Reverse playback (non-looped) */
        u32 pos = ch->unk_18;
        u32 step = ch->unk_1C;

        for (i = 0; i < totalSamples; i++)
        {
            if (pos <= step)
            {
                ch->unk_0 = 0;
                unk_20a4(ch);
                return;
            }
            pos -= step;
            u32 idx = pos >> 14;
            if (idx >= size)
                idx = size - 1u;
            s32 s0 = data[idx];
            s32 s1 = (idx > 0u) ? data[idx - 1u] : 0;
            s32 frac = (s32)(0x4000u - (pos & 0x3FFFu));
            s32 samp = s0 + (((s1 - s0) * frac) >> 14);
            mix[0] += samp * volR;
            mix[1] += samp * volL;
            mix += 2;
        }
        ch->unk_18 = pos;
    }
    else if (ch->unk_1 == 0x08u)
    {
#if NDS_HIRES_AUDIO
        /*
         * Fixed-frequency playback (originally 1:1 at GBA 13,379 Hz):
         * At 26,758 Hz (2x GBA rate), advance by 0.5 sample/step with 2x linear
         * interpolation (ch->unk_18 holds pos << 1) so pitch & duration stay exact.
         */
        u32 pos = ch->unk_18;
        u32 size2 = size << 1;
        u32 loop2 = loop << 1;
        u32 loopLen2 = isLooped ? (size2 - loop2) : 0u;

        for (i = 0; i < totalSamples; i++)
        {
            if (pos >= size2)
            {
                if (isLooped)
                {
                    pos = loop2 + ((pos - loop2) % loopLen2);
                }
                else
                {
                    ch->unk_0 = 0;
                    unk_20a4(ch);
                    return;
                }
            }
            u32 idx = pos >> 1;
            s32 s0 = data[idx];
            s32 samp = (pos & 1u) ? ((s0 + (s32)data[idx + 1u]) >> 1) : s0;
            mix[0] += samp * volR;
            mix[1] += samp * volL;
            mix += 2;
            pos++;
        }
        if (pos >= size2)
        {
            if (isLooped)
                pos = loop2 + ((pos - loop2) % loopLen2);
            else
            {
                ch->unk_0 = 0;
                unk_20a4(ch);
                return;
            }
        }
        ch->unk_18 = pos;
#else
        /* Fixed-frequency 1:1 playback at 13,379 Hz (unk_18 is unshifted integer sample index) */
        u32 idx = ch->unk_18;

        for (i = 0; i < totalSamples; i++)
        {
            if (idx >= size)
            {
                if (isLooped)
                {
                    idx = loop + ((idx - loop) % (size - loop));
                }
                else
                {
                    ch->unk_0 = 0;
                    unk_20a4(ch);
                    return;
                }
            }
            s32 samp = data[idx++];
            mix[0] += samp * volR;
            mix[1] += samp * volL;
            mix += 2;
        }
        if (idx >= size)
        {
            if (isLooped)
                idx = loop + ((idx - loop) % (size - loop));
            else
            {
                ch->unk_0 = 0;
                unk_20a4(ch);
                return;
            }
        }
        ch->unk_18 = idx;
#endif
    }
    else
    {
        /* Standard linearly interpolated playback */
        u32 pos = ch->unk_18;
        u32 step = ch->unk_1C;
        u32 loopLenFixed = isLooped ? ((size - loop) << 14) : 0u;

        for (i = 0; i < totalSamples; i++)
        {
            u32 idx = pos >> 14;
            if (idx >= size)
            {
                if (isLooped)
                {
                    do { pos -= loopLenFixed; } while ((pos >> 14) >= size);
                    idx = pos >> 14;
                }
                else
                {
                    ch->unk_0 = 0;
                    unk_20a4(ch);
                    return;
                }
            }
            s32 s0 = data[idx];
            s32 s1 = data[idx + 1u]; /* valid via +1 guard byte in pcm_cache_get */
            s32 frac = (s32)(pos & 0x3FFFu);
            s32 samp = s0 + (((s1 - s0) * frac) >> 14);
            mix[0] += samp * volR;
            mix[1] += samp * volL;
            mix += 2;
            pos += step;
        }

        if ((pos >> 14) >= size)
        {
            if (isLooped)
            {
                do { pos -= loopLenFixed; } while ((pos >> 14) >= size);
            }
            else
            {
                ch->unk_0 = 0;
                unk_20a4(ch);
                return;
            }
        }
        ch->unk_18 = pos;
    }
}

/*
 * GBA SoundCodeC replacement: saturates/quantizes interleaved 32-bit mix buffer
 * into the stereo PCM ring buffer and flushes ARM9 D-Cache for ARM7 DMA.
 */
u32 *nds_sound_code_c(u32 *dst, u32 *rawData, u32 count)
{
    const s32 *in = (const s32 *)rawData;
    u32 totalSamples = count * 4u;
    u32 i;

#if NDS_HIRES_AUDIO
    u32 off = (u32)((const u8 *)dst - mzm_audio_get_sound_raw_data());
    s16 *dstR = sHiresRingR + off;
    s16 *dstL = sHiresRingL + off;

    for (i = 0; i < totalSamples; i++)
    {
        /* Preserve full 15-bit mix precision into 16-bit PCM (exact same gain as s8 = mix >> 7) */
        s32 r = in[0] << 1;
        s32 l = in[1] << 1;
        if (r > 32767) r = 32767; else if (r < -32768) r = -32768;
        if (l > 32767) l = 32767; else if (l < -32768) l = -32768;
        dstR[i] = (s16)r;
        dstL[i] = (s16)l;
        in += 2;
    }

    DC_FlushRange(dstR, totalSamples * sizeof(s16));
    DC_FlushRange(dstL, totalSamples * sizeof(s16));
#else
    u8 *dstR = (u8 *)dst;
    u8 *dstL = dstR + 0x600;

    for (i = 0; i < totalSamples; i++)
    {
        s32 r = in[0] >> 7;
        s32 l = in[1] >> 7;
        if (r > 127) r = 127; else if (r < -128) r = -128;
        if (l > 127) l = 127; else if (l < -128) l = -128;
        dstR[i] = (u8)(s8)r;
        dstL[i] = (u8)(s8)l;
        in += 2;
    }

    DC_FlushRange(dstR, totalSamples);
    DC_FlushRange(dstL, totalSamples);
#endif

    return (u32 *)in;
}

#ifndef DUAL_MODE
/* Exact replacement for GBA soundcode.s CallGetNoteFrequency */
unsigned int CallGetNoteFrequency(unsigned int freq, unsigned int pitch)
{
    return (unsigned int)(((unsigned long long)freq * (unsigned long long)pitch) >> 18);
}

/* Dummy CallSoundCodeA/B/C symbols (audio_wrappers.c uses nds_sound_code_a/b/c directly under #ifdef NDS) */
void CallSoundCodeA(void) {}
void CallSoundCodeB(void) {}
void CallSoundCodeC(void) {}
#endif
