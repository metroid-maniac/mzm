#include <nds/arm9/sound.h>
#include <nds/arm9/cache.h>
#include <string.h>

/*
 * GBA PSG (Square 1 w/ sweep, Square 2, Programmable Wave 3, Noise 4) -> NDS Hardware Audio Driver.
 *
 * Also provides C replacements for upstream Thumb routines UploadSampleToWaveRam() and unk_5104()
 * so GBA hardware register writes to 0x04000060..0x0400009F never hit NDS display registers
 * (e.g. REG_DISP3DCNT @ 0x04000060, REG_DISPCAPCNT @ 0x04000064, REG_MASTER_BRIGHT @ 0x0400006C).
 */

#define NDS_VROM_BASE 0x08000000u
#define NDS_VROM_END  0x09000000u

extern volatile u8 gNdsInIrq;
extern u8 nds_audio_is_initialized(void);
extern int nds_safe_play_sample(const void *data, SoundFormat format, u32 dataSize,
                                u16 freq, u8 volume, u8 pan, bool loop, u16 loopPoint);
extern int nds_safe_play_psg(DutyCycle cycle, u16 freq, u8 volume, u8 pan);
extern int nds_safe_play_noise(u16 freq, u8 volume, u8 pan);
#ifndef DUAL_MODE
extern void nds_vrom_read(unsigned int vrom_addr, void *dst, unsigned int len);
#else
static inline void nds_vrom_read(unsigned int vrom_addr, void *dst, unsigned int len)
{
    memcpy(dst, (const void *)vrom_addr, len);
}
#endif

/* Programmable Wave 3 & 7-bit LFSR Noise PCM buffers: MUST reside in Main RAM (not DTCM) for ARM7 DMA */
static s8 sWavePcm[32] __attribute__((aligned(32)));
/* 4x 127-step GBA 7-bit LFSR metallic noise sequence (508 bytes = 127 words, 32-byte aligned, per GBARunner2/3) */
static s8 sLfsr7Pcm[508] __attribute__((aligned(32)));
static u8 sLfsr7Built = 0;

/* PSG per-channel state (0=Square1, 1=Square2, 2=Wave3, 3=Noise4) */
static int sPsgHwId[4]       __attribute__((section(".dtcm"))) = { -1, -1, -1, -1 };
static u16 sPsgFreq[4]       __attribute__((section(".dtcm"))) = { 0, 0, 0, 0 };
static u16 sPsgRate[4]       __attribute__((section(".dtcm"))) = { 0, 0, 0, 0 };
static u8  sPsgVol[4]        __attribute__((section(".dtcm"))) = { 0, 0, 0, 0 };
static u8  sPsgPan[4]        __attribute__((section(".dtcm"))) = { 64, 64, 64, 64 };
static u8  sPsgMutedByPan[4] __attribute__((section(".dtcm"))) = { 0, 0, 0, 0 };
static u8  sPsgDuty[4]       __attribute__((section(".dtcm"))) = { 2, 2, 2, 2 };
static u8  sPsgActiveDuty[4] __attribute__((section(".dtcm"))) = { 2, 2, 2, 2 };
static u8  sPsgEnvLoad[4]    __attribute__((section(".dtcm"))) = { 0, 0, 0, 0 };
static u8  sPsgEnvVol[4]     __attribute__((section(".dtcm"))) = { 0, 0, 0, 0 };
static u8  sPsgEnvDir[4]     __attribute__((section(".dtcm"))) = { 0, 0, 0, 0 };
static u8  sPsgEnvStep[4]    __attribute__((section(".dtcm"))) = { 0, 0, 0, 0 };
static u8  sPsgEnvCnt[4]     __attribute__((section(".dtcm"))) = { 0, 0, 0, 0 };
static u8  sPsgLenLoad[4]    __attribute__((section(".dtcm"))) = { 0, 0, 0, 0 };
static u8  sPsgLenEnable[4]  __attribute__((section(".dtcm"))) = { 0, 0, 0, 0 };
static u8  sPsgLenFrames[4]  __attribute__((section(".dtcm"))) = { 0, 0, 0, 0 };

/* Square 1 frequency sweep state (SOUND1CNT_L @ 0x04000060) */
static u8  sSweepTime  __attribute__((section(".dtcm"))) = 0;
static u8  sSweepDir   __attribute__((section(".dtcm"))) = 0;
static u8  sSweepShift __attribute__((section(".dtcm"))) = 0;
static u8  sSweepCnt   __attribute__((section(".dtcm"))) = 0;

/* Wave 3 playback enable (SOUND3CNT_L bit 7 @ 0x04000070) & raw volume level (0..4) */
static u8  sWaveEnabled  __attribute__((section(".dtcm"))) = 0;
static u8  sWaveVolLevel __attribute__((section(".dtcm"))) = 0; /* 0=0%, 1=25%, 2=50%, 3=75%, 4=100% */

/* Noise 4 7-bit metallic LFSR mode tracking */
static u8  sNoiseActive7Bit __attribute__((section(".dtcm"))) = 0;

/* GBA SOUNDCNT_H (0x04000082) bits 0-1: PSG mix ratio (0=25%, 1=50%, 2=100%) */
static u8  sPsgMixVol __attribute__((section(".dtcm"))) = 2;

static const DutyCycle kSquareDuties[4] = {
    DutyCycle_12,
    DutyCycle_25,
    DutyCycle_50,
    DutyCycle_75
};

static inline u8 psg_effective_vol(u32 ch)
{
    return sPsgMutedByPan[ch] ? 0u : sPsgVol[ch];
}

/*
 * Returns true if the PSG envelope can produce sound:
 * - Either initial/current volume > 0, OR
 * - Attack envelope (dir == 1 && step > 0) starting from 0.
 * Note: ClearRegistersForPsg writes 0x08 (ivol=0, dir=1, step=0), which returns false.
 */
static inline bool psg_env_can_sound(u32 ch)
{
    return (sPsgEnvVol[ch] > 0u) || (sPsgEnvDir[ch] == 1u && sPsgEnvStep[ch] > 0u);
}

/*
 * Convert GBA 11-bit square rate to NDS PSG timer frequency.
 * NDS PSG hardware takes 8 timer overflows per full square-wave period (8-step duty table),
 * and libnds sets SOUNDxTMR = -0x01000000 / freq directly, so timer freq = 8 * audible Hz
 * = (8 * 131072) / (2048 - rate) = 1048576 / (2048 - rate).
 */
static inline u16 psg_square_rate_to_hz(u32 rate)
{
    u32 hz = (rate < 2048u) ? (1048576u / (2048u - rate)) : 65535u;
    if (hz < 257u) hz = 257u;
    if (hz > 65535u) hz = 65535u;
    return (u16)hz;
}

static inline u8 psg_env_vol_to_nds(u8 ivol)
{
    /*
     * GBA mixer levels (GBATEK): DirectSound at 100% spans +/-0x200 (8-bit sample << 2), while a
     * PSG channel at envelope 15 / master volume 7 / PSG mix 100% only spans 15 * 8 = 120 peak-to-peak
     * (~1/8 of DirectSound's 1024 peak-to-peak range).
     *
     * The NDS DirectSound stream is hard-panned at vol=127 (full scale per side). A centered NDS voice
     * contributes ~vol/2 per side, and the NDS PSG square is bipolar (+/-amplitude), so for the GBA's
     * 120/1024 p-p ratio each side needs a peak of ~15/127 => SCHANNEL_VOL = ivol * 2 at 100% PSG mix
     * (50% mix: ivol, 25% mix: ivol / 2).
     */
    if (sPsgMixVol >= 2u)
        return (u8)(ivol * 2u);
    if (sPsgMixVol == 1u)
        return ivol;
    return (u8)(ivol >> 1);
}

static inline u8 psg_wave_vol_to_nds(u8 level)
{
    /* level: 0=0%, 1=25%, 2=50%, 3=75%, 4=100% -> 0..32 at 100% PSG mix (same scale as squares) */
    u8 base = (u8)(level * 8u);
    if (sPsgMixVol >= 2u)
        return base;
    if (sPsgMixVol == 1u)
        return (u8)(base >> 1);
    return (u8)(base >> 2);
}

static void psg_build_lfsr7_table(void)
{
    u16 lfsr = 0x7Fu;
    u32 i;
    if (sLfsr7Built)
        return;
    for (i = 0; i < 127u; i++)
    {
        s8 sample = (lfsr & 1u) ? -128 : 127;
        u16 bit = (u16)(((lfsr & 1u) ^ ((lfsr >> 1) & 1u)) & 1u);
        lfsr = (u16)((lfsr >> 1) | (bit << 6));
        sLfsr7Pcm[i]          = sample;
        sLfsr7Pcm[i + 127u]   = sample;
        sLfsr7Pcm[i + 254u]   = sample;
        sLfsr7Pcm[i + 381u]   = sample;
    }
    DC_FlushRange(sLfsr7Pcm, sizeof(sLfsr7Pcm));
    sLfsr7Built = 1;
}

static void psg_kill_channel(u32 ch)
{
    if (sPsgHwId[ch] >= 0)
    {
        soundKill(sPsgHwId[ch]);
        sPsgHwId[ch] = -1;
    }
}

/*
 * Latch GBA SOUNDxCNT_H envelope byte without disturbing the currently playing envelope
 * (matches GBA hardware: envelope reloads only on trigger bit 15, except DAC-off (bits 3..7 == 0)).
 */
static void psg_latch_envelope(u32 ch, u8 envByte)
{
    sPsgEnvLoad[ch] = envByte;

    /* GBA DAC-off: initial volume == 0 and direction == decrease (bits 7..3 == 0) */
    if ((envByte & 0xF8u) == 0u)
    {
        sPsgEnvVol[ch]  = 0;
        sPsgEnvDir[ch]  = 0;
        sPsgEnvStep[ch] = 0;
        sPsgEnvCnt[ch]  = 0;
        sPsgVol[ch]     = 0;
        psg_kill_channel(ch);
    }
}

/* Load latched envelope parameters when GBA trigger bit 15 (0x8000) is written */
static void psg_load_envelope_on_trigger(u32 ch)
{
    u8 envByte = sPsgEnvLoad[ch];
    u8 ivol = (envByte >> 4) & 0xFu;
    u8 dir  = (envByte >> 3) & 1u;
    u8 step = envByte & 7u;

    sPsgEnvVol[ch]  = ivol;
    sPsgEnvDir[ch]  = dir;
    sPsgEnvStep[ch] = step;
    sPsgEnvCnt[ch]  = 0;
    sPsgVol[ch]     = psg_env_vol_to_nds(ivol);
}

void nds_audio_psg_init(void)
{
    u32 i;
    bool canKill = nds_audio_is_initialized() && !gNdsInIrq;

    for (i = 0; i < 4u; i++)
    {
        if (canKill && sPsgHwId[i] >= 0)
            soundKill(sPsgHwId[i]);
        sPsgHwId[i]       = -1;
        sPsgFreq[i]       = 0;
        sPsgRate[i]       = 0;
        sPsgVol[i]        = 0;
        sPsgPan[i]        = 64;
        sPsgMutedByPan[i] = 0;
        sPsgDuty[i]       = 2;
        sPsgActiveDuty[i] = 2;
        sPsgEnvLoad[i]    = 0;
        sPsgEnvVol[i]     = 0;
        sPsgEnvDir[i]     = 0;
        sPsgEnvStep[i]    = 0;
        sPsgEnvCnt[i]     = 0;
        sPsgLenLoad[i]    = 0;
        sPsgLenEnable[i]  = 0;
        sPsgLenFrames[i]  = 0;
    }

    sSweepTime       = 0;
    sSweepDir        = 0;
    sSweepShift      = 0;
    sSweepCnt        = 0;
    sWaveEnabled     = 0;
    sWaveVolLevel    = 0;
    sNoiseActive7Bit = 0;
    sPsgMixVol       = 2;

    memset(sWavePcm, 0, sizeof(sWavePcm));
    DC_FlushRange(sWavePcm, sizeof(sWavePcm));
    psg_build_lfsr7_table();
}

/* Tick GBA PSG length counters, envelopes (~64 Hz), and Square 1 sweep (~128 Hz) at 60 Hz */
void nds_audio_psg_tick(void)
{
    u32 i;

    if (!nds_audio_is_initialized() || gNdsInIrq)
        return;

    /* Square 1 frequency sweep at ~128 Hz (~2 ticks per 60 Hz frame) */
    if (sPsgHwId[0] >= 0 && sSweepTime > 0u && sSweepShift > 0u)
    {
        u32 step;
        for (step = 0; step < 2u; step++)
        {
            sSweepCnt++;
            if (sSweepCnt >= sSweepTime)
            {
                u32 rate = sPsgRate[0];
                u32 delta = rate >> sSweepShift;
                sSweepCnt = 0;

                if (sSweepDir == 0u)
                {
                    rate += delta;
                    if (rate >= 2048u)
                    {
                        psg_kill_channel(0);
                        sPsgVol[0] = 0;
                        break;
                    }
                }
                else
                {
                    rate = (rate > delta) ? (rate - delta) : 0u;
                }

                sPsgRate[0] = (u16)rate;
                u16 hz = psg_square_rate_to_hz(rate);
                if (hz != sPsgFreq[0])
                {
                    sPsgFreq[0] = hz;
                    soundSetFreq(sPsgHwId[0], hz);
                }
            }
        }
    }

    for (i = 0; i < 4u; i++)
    {
        if (sPsgHwId[i] < 0)
            continue;

        /* Length counter */
        if (sPsgLenEnable[i])
        {
            if (sPsgLenFrames[i] > 0u)
                sPsgLenFrames[i]--;
            if (sPsgLenFrames[i] == 0u)
            {
                psg_kill_channel(i);
                sPsgVol[i] = 0;
                continue;
            }
        }

        /* Hardware envelope (channels 0, 1, 3 only; Wave 3 uses software volume steps) */
        if (i != 2u && sPsgEnvStep[i] > 0u)
        {
            sPsgEnvCnt[i]++;
            if (sPsgEnvCnt[i] >= sPsgEnvStep[i])
            {
                sPsgEnvCnt[i] = 0;
                if (sPsgEnvDir[i] == 0u)
                {
                    if (sPsgEnvVol[i] > 0u)
                        sPsgEnvVol[i]--;
                }
                else
                {
                    if (sPsgEnvVol[i] < 15u)
                        sPsgEnvVol[i]++;
                }

                u8 vol = psg_env_vol_to_nds(sPsgEnvVol[i]);
                sPsgVol[i] = vol;

                if (vol == 0u && sPsgEnvDir[i] == 0u)
                {
                    psg_kill_channel(i);
                }
                else
                {
                    soundSetVolume(sPsgHwId[i], psg_effective_vol(i));
                }
            }
        }
    }
}

void nds_audio_psg_write(u32 regAddr, u16 val, u8 is8Bit)
{
    if (!nds_audio_is_initialized() || gNdsInIrq)
        return;

    /* GBA SOUNDCNT_X (0x04000084): bit 7 = master PSG enable */
    if (regAddr == 0x04000084u)
    {
        if ((val & 0x80u) == 0u)
        {
            u32 i;
            for (i = 0; i < 4u; i++)
            {
                psg_kill_channel(i);
                sPsgVol[i]    = 0;
                sPsgEnvVol[i] = 0;
            }
            sWaveEnabled = 0;
        }
        return;
    }

    /* GBA SOUNDCNT_H (0x04000082): bits 0-1 = PSG mix volume (0=25%, 1=50%, 2=100%) */
    if (regAddr == 0x04000082u)
    {
        u8 newMix = (u8)(val & 3u);
        if (newMix > 2u) newMix = 2u;
        if (newMix != sPsgMixVol)
        {
            u32 i;
            sPsgMixVol = newMix;
            for (i = 0; i < 4u; i++)
            {
                sPsgVol[i] = (i == 2u) ? psg_wave_vol_to_nds(sWaveVolLevel)
                                       : psg_env_vol_to_nds(sPsgEnvVol[i]);
                if (sPsgHwId[i] >= 0)
                    soundSetVolume(sPsgHwId[i], psg_effective_vol(i));
            }
        }
        return;
    }

    /* GBA SOUNDCNT_L high byte (0x04000081): PSG L/R panning & enable per channel */
    if (regAddr == 0x04000081u || (regAddr == 0x04000080u && !is8Bit))
    {
        u8 hi = (regAddr == 0x04000081u) ? (u8)(val & 0xFFu) : (u8)((val >> 8) & 0xFFu);
        u32 i;
        for (i = 0; i < 4u; i++)
        {
            u8 rEn = (hi >> i) & 1u;
            u8 lEn = (hi >> (i + 4u)) & 1u;
            u8 pan;
            u8 muted;

            if (lEn && rEn)
            {
                pan = 64u;
                muted = 0u;
            }
            else if (lEn)
            {
                pan = 0u;
                muted = 0u;
            }
            else if (rEn)
            {
                pan = 127u;
                muted = 0u;
            }
            else
            {
                pan = 64u;
                muted = 1u;
            }

            u8 prevPan   = sPsgPan[i];
            u8 prevMuted = sPsgMutedByPan[i];
            sPsgPan[i]        = pan;
            sPsgMutedByPan[i] = muted;

            if (sPsgHwId[i] >= 0)
            {
                if (pan != prevPan)
                    soundSetPan(sPsgHwId[i], pan);
                if (muted != prevMuted)
                    soundSetVolume(sPsgHwId[i], psg_effective_vol(i));
            }
        }
        return;
    }

    /* GBA PSG Square 1: 0x04000060 (sweep), 0x04000062 (cnt_h), 0x04000064 (cnt_x) */
    if (regAddr == 0x04000060u)
    {
        sSweepShift = (u8)(val & 7u);
        sSweepDir   = (u8)((val >> 3) & 1u);
        sSweepTime  = (u8)((val >> 4) & 7u);
    }
    else if (regAddr == 0x04000062u || regAddr == 0x04000063u)
    {
        u8 hi = is8Bit ? (u8)(val & 0xFFu) : (u8)((val >> 8) & 0xFFu);
        if (regAddr == 0x04000062u && is8Bit)
        {
            sPsgLenLoad[0] = (u8)(val & 0x3Fu);
            sPsgDuty[0]    = (u8)((val >> 6) & 3u);
        }
        else
        {
            if (!is8Bit)
            {
                sPsgLenLoad[0] = (u8)(val & 0x3Fu);
                sPsgDuty[0]    = (u8)((val >> 6) & 3u);
            }
            psg_latch_envelope(0, hi);
        }
    }
    else if (regAddr == 0x04000064u)
    {
        u32 rate = val & 0x7FFu;
        sPsgRate[0]      = (u16)rate;
        sPsgFreq[0]      = psg_square_rate_to_hz(rate);
        sPsgLenEnable[0] = (val & 0x4000u) ? 1u : 0u;

        if (val & 0x8000u)
        {
            psg_load_envelope_on_trigger(0);
            if (!psg_env_can_sound(0))
            {
                psg_kill_channel(0);
            }
            else
            {
                sSweepCnt = 0;
                sPsgLenFrames[0] = (u8)(((64u - sPsgLenLoad[0]) * 60u + 128u) / 256u);
                if (sPsgLenFrames[0] == 0u) sPsgLenFrames[0] = 1u;
                if (sPsgHwId[0] >= 0 && sPsgActiveDuty[0] == sPsgDuty[0])
                {
                    soundSetFreq(sPsgHwId[0], sPsgFreq[0]);
                    soundSetVolume(sPsgHwId[0], psg_effective_vol(0));
                    soundSetPan(sPsgHwId[0], sPsgPan[0]);
                }
                else
                {
                    psg_kill_channel(0);
                    sPsgActiveDuty[0] = sPsgDuty[0];
                    sPsgHwId[0] = nds_safe_play_psg(
                        kSquareDuties[sPsgDuty[0] & 3u],
                        sPsgFreq[0],
                        psg_effective_vol(0),
                        sPsgPan[0]
                    );
                }
            }
        }
        else if (sPsgHwId[0] >= 0)
        {
            soundSetFreq(sPsgHwId[0], sPsgFreq[0]);
        }
    }
    /* GBA PSG Square 2: 0x04000068 (cnt_l), 0x0400006C (cnt_h) */
    else if (regAddr == 0x04000068u || regAddr == 0x04000069u)
    {
        u8 hi = is8Bit ? (u8)(val & 0xFFu) : (u8)((val >> 8) & 0xFFu);
        if (regAddr == 0x04000068u && is8Bit)
        {
            sPsgLenLoad[1] = (u8)(val & 0x3Fu);
            sPsgDuty[1]    = (u8)((val >> 6) & 3u);
        }
        else
        {
            if (!is8Bit)
            {
                sPsgLenLoad[1] = (u8)(val & 0x3Fu);
                sPsgDuty[1]    = (u8)((val >> 6) & 3u);
            }
            psg_latch_envelope(1, hi);
        }
    }
    else if (regAddr == 0x0400006Cu)
    {
        u32 rate = val & 0x7FFu;
        sPsgRate[1]      = (u16)rate;
        sPsgFreq[1]      = psg_square_rate_to_hz(rate);
        sPsgLenEnable[1] = (val & 0x4000u) ? 1u : 0u;

        if (val & 0x8000u)
        {
            psg_load_envelope_on_trigger(1);
            if (!psg_env_can_sound(1))
            {
                psg_kill_channel(1);
            }
            else
            {
                sPsgLenFrames[1] = (u8)(((64u - sPsgLenLoad[1]) * 60u + 128u) / 256u);
                if (sPsgLenFrames[1] == 0u) sPsgLenFrames[1] = 1u;
                if (sPsgHwId[1] >= 0 && sPsgActiveDuty[1] == sPsgDuty[1])
                {
                    soundSetFreq(sPsgHwId[1], sPsgFreq[1]);
                    soundSetVolume(sPsgHwId[1], psg_effective_vol(1));
                    soundSetPan(sPsgHwId[1], sPsgPan[1]);
                }
                else
                {
                    psg_kill_channel(1);
                    sPsgActiveDuty[1] = sPsgDuty[1];
                    sPsgHwId[1] = nds_safe_play_psg(
                        kSquareDuties[sPsgDuty[1] & 3u],
                        sPsgFreq[1],
                        psg_effective_vol(1),
                        sPsgPan[1]
                    );
                }
            }
        }
        else if (sPsgHwId[1] >= 0)
        {
            soundSetFreq(sPsgHwId[1], sPsgFreq[1]);
        }
    }
    /* GBA PSG Wave 3: 0x04000070 (cnt_l), 0x04000072 (cnt_h), 0x04000074 (cnt_x) */
    else if (regAddr == 0x04000070u)
    {
        sWaveEnabled = (val & 0x80u) ? 1u : 0u;
        if (!sWaveEnabled)
        {
            psg_kill_channel(2);
            sPsgVol[2] = 0;
        }
    }
    else if (regAddr == 0x04000072u || regAddr == 0x04000073u)
    {
        if (regAddr == 0x04000072u && is8Bit)
        {
            sPsgLenLoad[2] = (u8)(val & 0xFFu);
        }
        else
        {
            u8 hi = is8Bit ? (u8)(val & 0xFFu) : (u8)((val >> 8) & 0xFFu);
            u8 vol;

            if (!is8Bit)
                sPsgLenLoad[2] = (u8)(val & 0xFFu);

            if (hi & 0x80u)
            {
                sWaveVolLevel = 3u; /* 75% forced volume */
            }
            else
            {
                switch ((hi >> 5) & 3u)
                {
                    case 1:  sWaveVolLevel = 4u; break; /* 100% */
                    case 2:  sWaveVolLevel = 2u; break; /* 50% */
                    case 3:  sWaveVolLevel = 1u; break; /* 25% */
                    default: sWaveVolLevel = 0u; break; /* 0% mute */
                }
            }

            vol = psg_wave_vol_to_nds(sWaveVolLevel);
            sPsgVol[2] = vol;
            if (sPsgHwId[2] >= 0)
                soundSetVolume(sPsgHwId[2], psg_effective_vol(2));
        }
    }
    else if (regAddr == 0x04000074u)
    {
        u32 rate = val & 0x7FFu;
        u32 hz = (rate < 2048u) ? (2097152u / (2048u - rate)) : 60000u;
        if (hz < 257u) hz = 257u;
        if (hz > 60000u) hz = 60000u;

        sPsgRate[2]      = (u16)rate;
        sPsgFreq[2]      = (u16)hz;
        sPsgLenEnable[2] = (val & 0x4000u) ? 1u : 0u;

        if (val & 0x8000u)
        {
            if (sWaveEnabled)
            {
                sPsgLenFrames[2] = (u8)(((256u - (u32)sPsgLenLoad[2]) * 60u + 128u) / 256u);
                if (sPsgLenFrames[2] == 0u) sPsgLenFrames[2] = 1u;
                if (sPsgHwId[2] >= 0)
                {
                    soundSetFreq(sPsgHwId[2], sPsgFreq[2]);
                    soundSetVolume(sPsgHwId[2], psg_effective_vol(2));
                    soundSetPan(sPsgHwId[2], sPsgPan[2]);
                }
                else
                {
                    sPsgHwId[2] = nds_safe_play_sample(
                        sWavePcm,
                        SoundFormat_8Bit,
                        sizeof(sWavePcm),
                        sPsgFreq[2],
                        psg_effective_vol(2),
                        sPsgPan[2],
                        true,
                        0
                    );
                }
            }
            else
            {
                psg_kill_channel(2);
            }
        }
        else if (sPsgHwId[2] >= 0)
        {
            soundSetFreq(sPsgHwId[2], sPsgFreq[2]);
        }
    }
    /* GBA PSG Noise 4: 0x04000078 (cnt_l), 0x0400007C (cnt_h) */
    else if (regAddr == 0x04000078u || regAddr == 0x04000079u)
    {
        u8 hi = is8Bit ? (u8)(val & 0xFFu) : (u8)((val >> 8) & 0xFFu);
        if (regAddr == 0x04000078u && is8Bit)
        {
            sPsgLenLoad[3] = (u8)(val & 0x3Fu);
        }
        else
        {
            if (!is8Bit)
                sPsgLenLoad[3] = (u8)(val & 0x3Fu);
            psg_latch_envelope(3, hi);
        }
    }
    else if (regAddr == 0x0400007Cu)
    {
        u32 r = val & 7u;
        u32 s = (val >> 4) & 0xFu;
        u8 is7Bit = (val & 0x0008u) ? 1u : 0u;
        /* GBA Noise clock: 524288 Hz / r / 2^(s+1), with r=0 treated as r=0.5 */
        u32 hz = (r == 0u) ? (1048576u >> (s + 1u)) : ((524288u / r) >> (s + 1u));
        if (hz < 257u) hz = 257u;
        if (hz > 65535u) hz = 65535u;

        sPsgFreq[3]      = (u16)hz;
        sPsgLenEnable[3] = (val & 0x4000u) ? 1u : 0u;

        if (val & 0x8000u)
        {
            psg_load_envelope_on_trigger(3);
            if (!psg_env_can_sound(3))
            {
                psg_kill_channel(3);
            }
            else
            {
                sPsgLenFrames[3] = (u8)(((64u - sPsgLenLoad[3]) * 60u + 128u) / 256u);
                if (sPsgLenFrames[3] == 0u) sPsgLenFrames[3] = 1u;
                if (sPsgHwId[3] >= 0 && sNoiseActive7Bit == is7Bit)
                {
                    soundSetFreq(sPsgHwId[3], sPsgFreq[3]);
                    soundSetVolume(sPsgHwId[3], psg_effective_vol(3));
                    soundSetPan(sPsgHwId[3], sPsgPan[3]);
                }
                else
                {
                    psg_kill_channel(3);
                    sNoiseActive7Bit = is7Bit;
                    if (is7Bit)
                    {
                        psg_build_lfsr7_table();
                        sPsgHwId[3] = nds_safe_play_sample(
                            sLfsr7Pcm,
                            SoundFormat_8Bit,
                            sizeof(sLfsr7Pcm),
                            sPsgFreq[3],
                            psg_effective_vol(3),
                            sPsgPan[3],
                            true,
                            0
                        );
                    }
                    else
                    {
                        sPsgHwId[3] = nds_safe_play_noise(
                            sPsgFreq[3],
                            psg_effective_vol(3),
                            sPsgPan[3]
                        );
                    }
                }
            }
        }
        else if (sPsgHwId[3] >= 0)
        {
            soundSetFreq(sPsgHwId[3], sPsgFreq[3]);
        }
    }
}

/* C replacement for upstream Thumb UploadSampleToWaveRam(const u32 *pSample) */
#ifdef DUAL_MODE
void nds_audio_psg_upload_wave(const u32 *pSample)
#else
void UploadSampleToWaveRam(const u32 *pSample)
#endif
{
    u8 raw[16];
    u32 addr;
    u32 i;

    if (!pSample)
        return;

    addr = (u32)pSample;
    if (addr >= NDS_VROM_BASE && addr < NDS_VROM_END)
        nds_vrom_read(addr, raw, sizeof(raw));
    else
        memcpy(raw, pSample, sizeof(raw));

    /* Convert 16 bytes (32 4-bit samples, high nibble first) to signed 8-bit PCM */
    for (i = 0; i < 16u; i++)
    {
        u8 hi = (raw[i] >> 4) & 0xFu;
        u8 lo = raw[i] & 0xFu;
        sWavePcm[i * 2u]      = (s8)(((int)hi - 8) * 16);
        sWavePcm[i * 2u + 1u] = (s8)(((int)lo - 8) * 16);
    }

    DC_FlushRange(sWavePcm, sizeof(sWavePcm));
}

/* C replacement for upstream Thumb unk_5104(struct PsgSoundData *pSound) */
#ifdef DUAL_MODE
void nds_audio_psg_unk_5104(void *pSoundVoid)
#else
void unk_5104(void *pSoundVoid)
#endif
{
    u8 *pSound = (u8 *)pSoundVoid;
    u32 r4;
    u16 r3;
    u16 r5;
    u8 *pVariables;
    u8 channel;

    if (!pSound)
        return;

    /* Verified against asm/audio_internal_constants.inc:
     *   o_PSGSoundData_unk_10     = 0x10 (unk_10, unk_11, unk_12, undefined_13)
     *   o_PSGSoundData_unk_14     = 0x14 (u16)
     *   o_PSGSoundData_pVariables = 0x24 (struct TrackVariables *)
     *   o_TrackVariables_channel  = 0x34 (u8)
     */
    r4 = *(const u32 *)(pSound + 0x10u);
    r5 = *(const u16 *)(pSound + 0x14u);
    pVariables = *(u8 * const *)(pSound + 0x24u);

    if (pVariables)
    {
        channel = pVariables[0x34u] & 7u;
        r3 = (u16)((r4 >> 8) & 0xFFFFu);

        switch (channel)
        {
            case 1: /* Square 1 */
                nds_audio_psg_write(0x04000060u, (u16)(r4 & 0xFFu), 1u);
                nds_audio_psg_write(0x04000062u, r3, 0u);
                nds_audio_psg_write(0x04000064u, r5, 0u);
                break;

            case 2: /* Square 2 */
                nds_audio_psg_write(0x04000068u, r3, 0u);
                nds_audio_psg_write(0x0400006Cu, r5, 0u);
                break;

            case 3: /* Programmable Wave 3 */
                nds_audio_psg_write(0x04000070u, (u16)(r4 & 0xFFu), 1u);
                nds_audio_psg_write(0x04000072u, r3, 0u);
                nds_audio_psg_write(0x04000074u, r5, 0u);
                break;

            case 4: /* Noise 4 */
                nds_audio_psg_write(0x04000078u, r3, 0u);
                nds_audio_psg_write(0x0400007Cu, r5, 0u);
                break;

            default:
                break;
        }
    }

    /* Clear bit 15 (restart flag) in pSound->unk_14 */
    *(u16 *)(pSound + 0x14u) = (u16)(r5 & 0x7FFFu);
}
