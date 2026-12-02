#include <nds/arm9/sound.h>
#include <nds/arm9/cache.h>
#include <nds/fifocommon.h>
#include <nds/fifomessages.h>
#include <string.h>

/*
 * Native 16-Channel NDS Hardware Audio Driver for Metroid: Zero Mission.
 *
 * - Maps MZM's DirectSound voices (gMusicInfo.soundChannels[0..maxSoundChannels-1])
 *   directly to NDS hardware PCM channels via libnds IPC (soundPlaySample /
 *   soundSetFreq / soundSetVolume / soundSetPan / soundKill).
 * - Uses a 192 KB Main RAM PCM sample cache backed by NitroFS .vrom so the
 *   1.51 MB of direct_sound_samples stay in NitroFS without overflowing 4 MB DS RAM.
 * - Maps GBA PSG channels 1, 2 (Square) and 4 (Noise) to NDS hardware PSG/Noise channels.
 */

#define NDS_VROM_BASE 0x08000000u
#define NDS_VROM_END  0x09000000u

extern volatile u8 gNdsInIrq;
extern void nds_vrom_read(unsigned int vrom_addr, void *dst, unsigned int len);
extern unsigned int nds_vrom_read32(unsigned int vrom_addr);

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
    u8 unk_11; /* final left volume (0..127) */
    u8 unk_12; /* final right volume (0..127) */
    u8 unk_13;
    u32 *pSize;
    u32 unk_18; /* fixed-point sample position (<< 14) */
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
extern int mzm_audio_get_channel_index(const void *pChannel);
extern void mzm_audio_advance_vblank(void);

/* --- 192 KB Main RAM PCM Sample Cache (VROM -> ARM9 RAM -> ARM7 Hardware) --- */
#define PCM_POOL_SIZE   (192 * 1024)
#define PCM_MAX_ENTRIES 48

struct PcmCacheEntry {
    u32 srcAddr;
    u32 ramOffset;
    u32 size;
    u32 loop;
    u16 stat;
    u16 pad;
};

static u8 sPcmPool[PCM_POOL_SIZE] __attribute__((aligned(4)));
static struct PcmCacheEntry sPcmEntries[PCM_MAX_ENTRIES];
static u32 sPcmEntryCount = 0;
static u32 sPcmPoolUsed = 0;

/* Per-voice NDS hardware channel tracking (MZM uses up to 12 DirectSound channels) */
#define MAX_MZM_VOICES 12

struct NdsVoiceState {
    int hwId;
    u32 lastSampleAddr;
    u32 lastPos;
    u16 lastFreq;
    u8 lastVol;
    u8 lastPan;
    u8 seenThisFrame;
};

static struct NdsVoiceState sVoices[MAX_MZM_VOICES];
static u8 sAudioInitialized = 0;

/* PSG hardware channel tracking (GBA Square 1, Square 2, Noise) with 60 Hz envelope decay */
static int sPsgHwId[4] = { -1, -1, -1, -1 };
static u16 sPsgFreq[4] = { 0, 0, 0, 0 };
static u8  sPsgVol[4]  = { 0, 0, 0, 0 };
static u8  sPsgDuty[4] = { 2, 2, 2, 2 };
static u8  sPsgEnvVol[4] = { 0, 0, 0, 0 };
static u8  sPsgEnvDir[4] = { 0, 0, 0, 0 };
static u8  sPsgEnvStep[4] = { 0, 0, 0, 0 };
static u8  sPsgEnvCnt[4] = { 0, 0, 0, 0 };
static u8  sPsgLenLoad[4] = { 0, 0, 0, 0 };
static u8  sPsgLenEnable[4] = { 0, 0, 0, 0 };
static u8  sPsgLenFrames[4] = { 0, 0, 0, 0 };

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

static int nds_safe_play_sample(const void *data, SoundFormat format, u32 dataSize,
                                u16 freq, u8 volume, u8 pan, bool loop, u16 loopPoint)
{
    FifoMessage msg;
    if (dataSize < 4)
        return -1;
    msg.type = SOUND_PLAY_MESSAGE;
    msg.SoundPlay.data = data;
    msg.SoundPlay.freq = freq;
    msg.SoundPlay.volume = volume;
    msg.SoundPlay.pan = pan;
    msg.SoundPlay.loop = loop;
    msg.SoundPlay.format = format;
    msg.SoundPlay.loopPoint = loopPoint;
    msg.SoundPlay.dataSize = dataSize >> 2;
    return nds_fifo_sound_play(&msg);
}

static int nds_safe_play_psg(DutyCycle cycle, u16 freq, u8 volume, u8 pan)
{
    FifoMessage msg;
    msg.type = SOUND_PSG_MESSAGE;
    msg.SoundPsg.freq = freq;
    msg.SoundPsg.volume = volume;
    msg.SoundPsg.pan = pan;
    msg.SoundPsg.dutyCycle = cycle;
    return nds_fifo_sound_play(&msg);
}

static int nds_safe_play_noise(u16 freq, u8 volume, u8 pan)
{
    FifoMessage msg;
    msg.type = SOUND_NOISE_MESSAGE;
    msg.SoundPsg.freq = freq;
    msg.SoundPsg.volume = volume;
    msg.SoundPsg.pan = pan;
    return nds_fifo_sound_play(&msg);
}

static void pcm_cache_reset(void)
{
    u32 i;
    /* Stop all hardware voices before invalidating cache pool */
    for (i = 0; i < MAX_MZM_VOICES; i++)
    {
        if (sVoices[i].hwId >= 0)
        {
            soundKill(sVoices[i].hwId);
            sVoices[i].hwId = -1;
        }
        sVoices[i].lastSampleAddr = 0;
    }
    sPcmEntryCount = 0;
    sPcmPoolUsed = 0;
}

static struct PcmCacheEntry *pcm_cache_get(const void *pSample)
{
    u32 addr = (u32)pSample;
    u32 i;
    struct MzmWaveHeader hdr;
    u32 alignedSize;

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

    if (hdr.size == 0 || hdr.size > (PCM_POOL_SIZE - 4096))
        return NULL;

    alignedSize = (hdr.size + 3u) & ~3u;

    /* If pool or entry table is full, reset cleanly */
    if (sPcmEntryCount >= PCM_MAX_ENTRIES || (sPcmPoolUsed + alignedSize) > PCM_POOL_SIZE)
    {
        pcm_cache_reset();
    }

    u8 *dst = sPcmPool + sPcmPoolUsed;
    if (addr >= NDS_VROM_BASE && addr < NDS_VROM_END)
        nds_vrom_read(addr + 16u, dst, hdr.size);
    else
        memcpy(dst, (const u8 *)pSample + 16u, hdr.size);

    /* Flush ARM9 D-Cache so ARM7 hardware DMA reads valid PCM bytes */
    DC_FlushRange(dst, alignedSize);

    struct PcmCacheEntry *e = &sPcmEntries[sPcmEntryCount++];
    e->srcAddr   = addr;
    e->ramOffset = sPcmPoolUsed;
    e->size      = hdr.size;
    e->loop      = hdr.loop;
    e->stat      = hdr.stat;
    sPcmPoolUsed += alignedSize;
    return e;
}

void nds_audio_init(void)
{
    u32 i;
    if (!sAudioInitialized)
    {
        soundEnable();
        sAudioInitialized = 1;
    }

    for (i = 0; i < MAX_MZM_VOICES; i++)
    {
        sVoices[i].hwId = -1;
        sVoices[i].lastSampleAddr = 0;
        sVoices[i].lastPos = 0;
        sVoices[i].lastFreq = 0;
        sVoices[i].lastVol = 0;
        sVoices[i].lastPan = 64;
        sVoices[i].seenThisFrame = 0;
    }

    for (i = 0; i < 4; i++)
    {
        if (sPsgHwId[i] >= 0)
            soundKill(sPsgHwId[i]);
        sPsgHwId[i] = -1;
        sPsgFreq[i] = 0;
        sPsgVol[i] = 0;
    }

    sPcmEntryCount = 0;
    sPcmPoolUsed = 0;
}

/* Advance MZM's 60 Hz audio frame counter (replaces GBA DMA2IntrCode) */
void nds_audio_vblank_tick(void)
{
    if (!sAudioInitialized)
        return;

    mzm_audio_advance_vblank();
}

/* SoundCodeB replacement: clears GBA mix buffer (no-op on NDS hardware voices) */
u32 *nds_sound_code_b(u32 *dst1, u32 *dst2, u32 *rawData, u32 count)
{
    (void)dst1; (void)dst2;
    return rawData + count;
}

/* SoundCodeA replacement: advances voice position & drives NDS hardware PCM channel */
void nds_sound_code_a(void *pChanVoid, u32 *rawData, u32 numSamples)
{
    struct MzmSoundChannel *ch = (struct MzmSoundChannel *)pChanVoid;
    int idx = mzm_audio_get_channel_index(pChanVoid);

    (void)rawData;

    if (!sAudioInitialized || gNdsInIrq || idx < 0 || idx >= MAX_MZM_VOICES)
        return;

    struct NdsVoiceState *v = &sVoices[idx];
    struct PcmCacheEntry *pcm = pcm_cache_get(ch->pSample);
    if (!pcm)
    {
        if (v->hwId >= 0)
        {
            soundKill(v->hwId);
            v->hwId = -1;
        }
        return;
    }

    u32 sampleRate = mzm_audio_get_sample_rate();
    if (sampleRate == 0)
        sampleRate = 13379;

    /* Compute playback frequency in Hz from 14-bit fixed-point step */
    u32 hz = (u32)(((u64)ch->unk_1C * (u64)sampleRate) >> 14);
    if (hz < 200) hz = 200;
    if (hz > 60000) hz = 60000;

    /* Compute volume (0..127) and stereo pan (0..127) from left/right volumes */
    u32 volL = ch->unk_11;
    u32 volR = ch->unk_12;
    u32 vol = (volL > volR) ? volL : volR;
    if (vol > 127) vol = 127;
    u32 pan = 64;
    if (volL + volR > 0)
        pan = (volR * 127u) / (volL + volR);

    bool isLooped = (pcm->stat & 0x4000u) ? true : false;
    u32 curPos = ch->unk_18;
    bool needRestart = (v->hwId < 0) || (v->lastSampleAddr != pcm->srcAddr) || (curPos != v->lastPos);

    /* Advance fixed-point sample position (GBA SoundCodeA processes 4 samples per unit of numSamples) */
    u32 step = ch->unk_1C;
    u32 actualSamples = numSamples * 4u;
    u32 nextPos = curPos + step * actualSamples;
    u32 sizeFixed = pcm->size << 14;

    if (nextPos >= sizeFixed)
    {
        if (isLooped && pcm->size > pcm->loop)
        {
            u32 loopLenFixed = (pcm->size - pcm->loop) << 14;
            u32 loopStartFixed = pcm->loop << 14;
            nextPos = loopStartFixed + ((nextPos - loopStartFixed) % loopLenFixed);
        }
        else
        {
            /* One-shot sample finished */
            ch->unk_0 = 0;
            unk_20a4(ch);
            if (v->hwId >= 0)
            {
                soundKill(v->hwId);
                v->hwId = -1;
            }
            v->lastSampleAddr = 0;
            v->seenThisFrame = 0;
            return;
        }
    }

    ch->unk_18 = nextPos;
    v->lastPos = nextPos;
    v->seenThisFrame = 1;

    if (needRestart)
    {
        if (v->hwId >= 0)
        {
            soundKill(v->hwId);
            v->hwId = -1;
        }

        if (vol > 0)
        {
            u16 loopPointWords = (u16)(pcm->loop >> 2);
            v->hwId = nds_safe_play_sample(
                sPcmPool + pcm->ramOffset,
                SoundFormat_8Bit,
                pcm->size,
                (u16)hz,
                (u8)vol,
                (u8)pan,
                isLooped,
                loopPointWords
            );
            v->lastSampleAddr = pcm->srcAddr;
            v->lastFreq = (u16)hz;
            v->lastVol = (u8)vol;
            v->lastPan = (u8)pan;
        }
        else
        {
            v->lastSampleAddr = 0;
        }
    }
    else if (v->hwId >= 0)
    {
        if ((u16)hz != v->lastFreq)
        {
            soundSetFreq(v->hwId, (u16)hz);
            v->lastFreq = (u16)hz;
        }
        if ((u8)vol != v->lastVol)
        {
            soundSetVolume(v->hwId, (u8)vol);
            v->lastVol = (u8)vol;
        }
        if ((u8)pan != v->lastPan)
        {
            soundSetPan(v->hwId, (u8)pan);
            v->lastPan = (u8)pan;
        }
    }
}

/* SoundCodeC replacement: cleans up any stopped voices at end of UpdateMusic() */
u32 *nds_sound_code_c(u32 *dst, u32 *rawData, u32 count)
{
    u32 i;
    (void)dst;

    if (sAudioInitialized && !gNdsInIrq)
    {
        for (i = 0; i < MAX_MZM_VOICES; i++)
        {
            if (!sVoices[i].seenThisFrame && sVoices[i].hwId >= 0)
            {
                soundKill(sVoices[i].hwId);
                sVoices[i].hwId = -1;
                sVoices[i].lastSampleAddr = 0;
            }
            sVoices[i].seenThisFrame = 0;
        }

        /* Tick GBA PSG length counter & envelope decay at ~60 Hz so PSG/Noise notes don't stick forever */
        for (i = 0; i < 4; i++)
        {
            if (sPsgHwId[i] < 0)
                continue;

            if (sPsgLenEnable[i])
            {
                if (sPsgLenFrames[i] > 0)
                    sPsgLenFrames[i]--;
                if (sPsgLenFrames[i] == 0)
                {
                    soundKill(sPsgHwId[i]);
                    sPsgHwId[i] = -1;
                    sPsgVol[i] = 0;
                    continue;
                }
            }

            if (sPsgEnvStep[i] > 0)
            {
                sPsgEnvCnt[i]++;
                if (sPsgEnvCnt[i] >= sPsgEnvStep[i])
                {
                    sPsgEnvCnt[i] = 0;
                    if (sPsgEnvDir[i] == 0)
                    {
                        if (sPsgEnvVol[i] > 0)
                            sPsgEnvVol[i]--;
                    }
                    else
                    {
                        if (sPsgEnvVol[i] < 15)
                            sPsgEnvVol[i]++;
                    }

                    u8 vol = (u8)(sPsgEnvVol[i] * 8u);
                    if (vol > 127) vol = 127;
                    sPsgVol[i] = vol;
                    if (vol == 0)
                    {
                        soundKill(sPsgHwId[i]);
                        sPsgHwId[i] = -1;
                    }
                    else
                    {
                        soundSetVolume(sPsgHwId[i], vol);
                    }
                }
            }
        }
    }

    return rawData + count;
}

static void psg_set_envelope(u32 ch, u8 envByte)
{
    u8 ivol = (envByte >> 4) & 0xFu;
    u8 vol = (u8)(ivol * 8u);
    if (vol > 127) vol = 127;
    sPsgEnvVol[ch] = ivol;
    sPsgEnvDir[ch] = (envByte >> 3) & 1u;
    sPsgEnvStep[ch] = envByte & 7u;
    sPsgEnvCnt[ch] = 0;
    sPsgVol[ch] = vol;
    if (vol == 0 && sPsgHwId[ch] >= 0)
    {
        soundKill(sPsgHwId[ch]);
        sPsgHwId[ch] = -1;
    }
    else if (sPsgHwId[ch] >= 0)
    {
        soundSetVolume(sPsgHwId[ch], vol);
    }
}

/* GBA PSG register write hook (maps Square 1, Square 2, Noise to NDS hardware PSG/Noise) */
void nds_audio_psg_write(u32 regAddr, u16 val, u8 is8Bit)
{
    if (!sAudioInitialized || gNdsInIrq)
        return;

    /* GBA SOUNDCNT_X (0x04000084): bit 7 = master PSG enable */
    if (regAddr == 0x04000084u && (val & 0x80u) == 0)
    {
        u32 i;
        for (i = 0; i < 4; i++)
        {
            if (sPsgHwId[i] >= 0)
            {
                soundKill(sPsgHwId[i]);
                sPsgHwId[i] = -1;
            }
            sPsgVol[i] = 0;
            sPsgEnvVol[i] = 0;
        }
        return;
    }

    /* GBA PSG Square 1: 0x04000062 (cnt_h: len+duty+env), 0x04000064 (cnt_x: freq+len_en+restart) */
    if (regAddr == 0x04000062u || regAddr == 0x04000063u)
    {
        u8 hi = is8Bit ? (u8)val : (u8)(val >> 8);
        if (regAddr == 0x04000062u && is8Bit)
        {
            sPsgLenLoad[0] = val & 0x3Fu;
            sPsgDuty[0] = (val >> 6) & 3u;
        }
        else
        {
            if (!is8Bit)
            {
                sPsgLenLoad[0] = val & 0x3Fu;
                sPsgDuty[0] = (val >> 6) & 3u;
            }
            psg_set_envelope(0, hi);
        }
    }
    else if (regAddr == 0x04000064u)
    {
        u32 rate = val & 0x7FFu;
        u32 hz = (rate < 2048u) ? (131072u / (2048u - rate)) : 1000u;
        if (hz < 100) hz = 100;
        if (hz > 16000) hz = 16000;
        sPsgFreq[0] = (u16)hz;
        sPsgLenEnable[0] = (val & 0x4000u) ? 1u : 0u;
        if ((val & 0x8000u) && sPsgVol[0] > 0)
        {
            if (sPsgHwId[0] >= 0) soundKill(sPsgHwId[0]);
            static const DutyCycle kDuties[4] = { DutyCycle_12, DutyCycle_25, DutyCycle_50, DutyCycle_75 };
            sPsgEnvCnt[0] = 0;
            sPsgLenFrames[0] = (u8)(((64u - sPsgLenLoad[0]) * 60u + 128u) / 256u);
            if (sPsgLenFrames[0] == 0) sPsgLenFrames[0] = 1;
            sPsgHwId[0] = nds_safe_play_psg(kDuties[sPsgDuty[0] & 3u], sPsgFreq[0], sPsgVol[0], 64);
        }
        else if (sPsgHwId[0] >= 0)
        {
            soundSetFreq(sPsgHwId[0], sPsgFreq[0]);
        }
    }
    /* GBA PSG Square 2: 0x04000068 (cnt_l), 0x0400006C (cnt_h) */
    else if (regAddr == 0x04000068u || regAddr == 0x04000069u)
    {
        u8 hi = is8Bit ? (u8)val : (u8)(val >> 8);
        if (regAddr == 0x04000068u && is8Bit)
        {
            sPsgLenLoad[1] = val & 0x3Fu;
            sPsgDuty[1] = (val >> 6) & 3u;
        }
        else
        {
            if (!is8Bit)
            {
                sPsgLenLoad[1] = val & 0x3Fu;
                sPsgDuty[1] = (val >> 6) & 3u;
            }
            psg_set_envelope(1, hi);
        }
    }
    else if (regAddr == 0x0400006Cu)
    {
        u32 rate = val & 0x7FFu;
        u32 hz = (rate < 2048u) ? (131072u / (2048u - rate)) : 1000u;
        if (hz < 100) hz = 100;
        if (hz > 16000) hz = 16000;
        sPsgFreq[1] = (u16)hz;
        sPsgLenEnable[1] = (val & 0x4000u) ? 1u : 0u;
        if ((val & 0x8000u) && sPsgVol[1] > 0)
        {
            if (sPsgHwId[1] >= 0) soundKill(sPsgHwId[1]);
            static const DutyCycle kDuties[4] = { DutyCycle_12, DutyCycle_25, DutyCycle_50, DutyCycle_75 };
            sPsgEnvCnt[1] = 0;
            sPsgLenFrames[1] = (u8)(((64u - sPsgLenLoad[1]) * 60u + 128u) / 256u);
            if (sPsgLenFrames[1] == 0) sPsgLenFrames[1] = 1;
            sPsgHwId[1] = nds_safe_play_psg(kDuties[sPsgDuty[1] & 3u], sPsgFreq[1], sPsgVol[1], 64);
        }
        else if (sPsgHwId[1] >= 0)
        {
            soundSetFreq(sPsgHwId[1], sPsgFreq[1]);
        }
    }
    /* GBA PSG Noise: 0x04000078 (cnt_l), 0x0400007C (cnt_h) */
    else if (regAddr == 0x04000078u || regAddr == 0x04000079u)
    {
        u8 hi = is8Bit ? (u8)val : (u8)(val >> 8);
        if (regAddr == 0x04000078u && is8Bit)
            sPsgLenLoad[3] = val & 0x3Fu;
        else
        {
            if (!is8Bit)
                sPsgLenLoad[3] = val & 0x3Fu;
            psg_set_envelope(3, hi);
        }
    }
    else if (regAddr == 0x0400007Cu)
    {
        u32 r = val & 7u;
        u32 s = (val >> 4) & 0xFu;
        u32 div = (r == 0) ? 1u : (r * 2u);
        u32 hz = (524288u / div) >> (s + 1u);
        if (hz < 200) hz = 200;
        if (hz > 32000) hz = 32000;
        sPsgFreq[3] = (u16)hz;
        sPsgLenEnable[3] = (val & 0x4000u) ? 1u : 0u;
        if ((val & 0x8000u) && sPsgVol[3] > 0)
        {
            if (sPsgHwId[3] >= 0) soundKill(sPsgHwId[3]);
            sPsgEnvCnt[3] = 0;
            sPsgLenFrames[3] = (u8)(((64u - sPsgLenLoad[3]) * 60u + 128u) / 256u);
            if (sPsgLenFrames[3] == 0) sPsgLenFrames[3] = 1;
            sPsgHwId[3] = nds_safe_play_noise(sPsgFreq[3], sPsgVol[3], 64);
        }
        else if (sPsgHwId[3] >= 0)
        {
            soundSetFreq(sPsgHwId[3], sPsgFreq[3]);
        }
    }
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
