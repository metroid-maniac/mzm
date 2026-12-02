#include <nds/arm9/sound.h>
#include <nds/arm9/cache.h>
#include <nds/fifocommon.h>
#include <nds/fifomessages.h>
#include <string.h>

/*
 * Bit-Exact GBA DirectSound Software Mixer + 2-Channel Drift-Locked NDS PCM Stream
 * for Metroid: Zero Mission.
 *
 * - Runs MZM's exact GBA mixing pipeline (SoundCodeB w/ reverb, SoundCodeA w/ linear
 *   interpolation, reverse & fixed-frequency modes, SoundCodeC w/ GBA saturation LUT)
 *   into gMusicInfo.soundRawData[0..bufBytes-1] (Right) and [+0x600..] (Left).
 * - Streams the stereo ring buffer continuously via 2 permanently looping NDS hardware
 *   PCM channels (Right pan=127, Left pan=0, vol=127), Bresenham-locked to NDS VBlank
 *   (280,095 sound-clock ticks/frame) for zero clock drift.
 * - Uses a 256 KB Main RAM PCM sample cache backed by NitroFS .vrom (evicting samples
 *   never kills any playing voice because ARM7 only reads gMusicInfo.soundRawData).
 * - Delegates GBA PSG channels 1-4 to port/src/nds_audio_psg.c.
 */

#define NDS_VROM_BASE 0x08000000u
#define NDS_VROM_END  0x09000000u

/* NDS ARM7 sound clock ticks per NDS VBlank: (355 * 263 * 6) / 2 = 280,095 */
#define NDS_SOUND_TICKS_PER_VBLANK 280095u

extern volatile u8 gNdsInIrq;
extern void nds_vrom_read(unsigned int vrom_addr, void *dst, unsigned int len);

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
    u32 unk_18; /* fixed-point sample position (<< 14), or integer sample index for unk_1 == 0x08 */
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
extern void unk_20a4(void *pChannel);
extern unsigned short mzm_audio_get_sample_rate(void);
extern unsigned char mzm_audio_get_reverb(void);
extern unsigned short mzm_audio_get_samples_per_frame(void);
extern unsigned char mzm_audio_get_ring_blocks(void);
extern unsigned char *mzm_audio_get_sound_raw_data(void);
extern unsigned int *mzm_audio_get_music_raw_data(void);
extern const unsigned char *mzm_audio_get_clip_lut(void);
extern void mzm_audio_advance_vblank(void);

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
static struct PcmCacheEntry sPcmEntries[PCM_MAX_ENTRIES] __attribute__((section(".sbss")));
static u32 sPcmEntryCount __attribute__((section(".dtcm"))) = 0;
static u32 sPcmPoolUsed __attribute__((section(".dtcm"))) = 0;

/* 2-channel NDS hardware PCM stereo ring stream state */
static int sStreamHwR      __attribute__((section(".dtcm"))) = -1;
static int sStreamHwL      __attribute__((section(".dtcm"))) = -1;
static u32 sStreamBufBytes __attribute__((section(".dtcm"))) = 0;
static u16 sStreamSpf      __attribute__((section(".dtcm"))) = 0;
static u16 sLastStreamFreq __attribute__((section(".dtcm"))) = 0;
static u32 sDriftErr       __attribute__((section(".dtcm"))) = 0;
static u8  sAudioInitialized __attribute__((section(".dtcm"))) = 0;

u8 nds_audio_is_initialized(void)
{
    return sAudioInitialized;
}

/* Safe non-deadlocking wrappers around libnds FIFO_SOUND play commands */
static int nds_fifo_sound_play(FifoMessage *msg)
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
        nds_vrom_read(addr + 16u, dst, hdr.size);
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

static void nds_audio_stream_stop(void)
{
    if (sStreamHwR >= 0)
    {
        soundKill(sStreamHwR);
        sStreamHwR = -1;
    }
    if (sStreamHwL >= 0)
    {
        soundKill(sStreamHwL);
        sStreamHwL = -1;
    }
    sStreamBufBytes = 0;
    sStreamSpf = 0;
    sLastStreamFreq = 0;
    sDriftErr = 0;
}

static void nds_audio_stream_sync(void)
{
    u8 ringBlocks = mzm_audio_get_ring_blocks();
    u16 spf = mzm_audio_get_samples_per_frame();
    u32 bufBytes = (u32)ringBlocks * 16u;

    if (bufBytes < 16u || spf == 0u || bufBytes > 0x600u)
        return;

    u32 ticks = NDS_SOUND_TICKS_PER_VBLANK / spf;
    u32 rem   = NDS_SOUND_TICKS_PER_VBLANK % spf;
    u16 freqHi = (u16)(16777216u / ticks);
    u16 freqLo = (u16)(16777216u / (ticks + 1u));

    if (sStreamHwR < 0 || sStreamHwL < 0 || bufBytes != sStreamBufBytes || spf != sStreamSpf)
    {
        u8 *rawBuf = mzm_audio_get_sound_raw_data();
        nds_audio_stream_stop();
        DC_FlushRange(rawBuf, 0xC00u);

        sStreamHwR = nds_safe_play_sample(rawBuf,          SoundFormat_8Bit, bufBytes, freqHi, 127, 127, true, 0);
        sStreamHwL = nds_safe_play_sample(rawBuf + 0x600u, SoundFormat_8Bit, bufBytes, freqHi, 127, 0,   true, 0);
        sStreamBufBytes = bufBytes;
        sStreamSpf      = spf;
        sLastStreamFreq = freqHi;
        sDriftErr       = 0;
        return;
    }

    /* Bresenham lock to exact 280,095 NDS sound-clock ticks per VBlank (zero drift) */
    sDriftErr += rem;
    u16 targetFreq;
    if (sDriftErr >= spf)
    {
        sDriftErr -= spf;
        targetFreq = freqLo;
    }
    else
    {
        targetFreq = freqHi;
    }

    if (targetFreq != sLastStreamFreq)
    {
        soundSetFreq(sStreamHwR, targetFreq);
        soundSetFreq(sStreamHwL, targetFreq);
        sLastStreamFreq = targetFreq;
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

    sPcmEntryCount = 0;
    sPcmPoolUsed = 0;

    nds_audio_psg_init();
}

/* Advance MZM's 60 Hz audio frame counter (replaces GBA DMA2IntrCode) */
void nds_audio_vblank_tick(void)
{
    if (!sAudioInitialized)
        return;

    mzm_audio_advance_vblank();
}

/*
 * Exact GBA SoundCodeB replacement: initializes interleaved stereo mix buffer
 * (gMusicInfo.musicRawData) with reverb feedback from gMusicInfo.soundRawData.
 */
u32 *nds_sound_code_b(u32 *dst1, u32 *dst2, u32 *rawData, u32 count)
{
    const s8 *r0 = (const s8 *)dst1;
    const s8 *r1 = (const s8 *)dst2;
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

    return (u32 *)out;
}

/*
 * Exact GBA SoundCodeA replacement: mixes a DirectSound channel into
 * gMusicInfo.musicRawData with GBA linear interpolation, reverse, and fixed-freq modes.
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
        /* Fixed-frequency 1:1 playback (unk_18 is unshifted integer sample index) */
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
    }
    else
    {
        /* Standard interpolated playback */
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
 * Exact GBA SoundCodeC replacement: saturates/quantizes interleaved 32-bit mix buffer
 * through GBA's sArray_808cce2 LUT into gMusicInfo.soundRawData (Right & Left) and flushes D-Cache.
 */
u32 *nds_sound_code_c(u32 *dst, u32 *rawData, u32 count)
{
    u8 *dstR = (u8 *)dst;
    u8 *dstL = dstR + 0x600;
    const u32 *in = rawData;
    const u8 *lut = mzm_audio_get_clip_lut();
    u32 totalSamples = count * 4u;
    u32 i;

    for (i = 0; i < totalSamples; i++)
    {
        dstR[i] = lut[(in[0] >> 7) & 0x1FFu];
        dstL[i] = lut[(in[1] >> 7) & 0x1FFu];
        in += 2;
    }

    DC_FlushRange(dstR, totalSamples);
    DC_FlushRange(dstL, totalSamples);

    return (u32 *)in;
}

/* Exact replacement for GBA soundcode.s CallGetNoteFrequency */
unsigned int CallGetNoteFrequency(unsigned int freq, unsigned int pitch)
{
    return (unsigned int)(((unsigned long long)freq * (unsigned long long)pitch) >> 18);
}

/* Dummy CallSoundCodeA/B/C symbols (audio_wrappers.c uses nds_sound_code_a/b/c directly under #ifdef NDS) */
void CallSoundCodeA(void) {}
void CallSoundCodeB(void) {}
void CallSoundCodeC(void) {}
