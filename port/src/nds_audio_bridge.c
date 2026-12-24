#include "structs/audio.h"
#include "structs/game_state.h"
#include "data/audio.h"

/*
 * Clean C bridge between upstream MZM's structs/audio.h and port/src/nds_audio.c
 * (avoids any type clash between upstream types.h and libnds ndstypes.h, with zero hardcoded offsets).
 */

unsigned short mzm_audio_get_sample_rate(void)
{
    return gMusicInfo.sampleRate;
}

unsigned char mzm_audio_get_reverb(void)
{
    return gMusicInfo.reverb;
}

unsigned short mzm_audio_get_samples_per_frame(void)
{
    return gMusicInfo.unk_14;
}

unsigned char mzm_audio_get_ring_blocks(void)
{
    return gMusicInfo.unk_E;
}

unsigned char mzm_audio_get_blocks_per_frame(void)
{
    return gMusicInfo.unk_C;
}

void mzm_audio_set_play_block(unsigned char blk)
{
    gMusicInfo.unk_10 = blk;
}

unsigned char *mzm_audio_get_sound_raw_data(void)
{
    return gMusicInfo.soundRawData;
}

extern unsigned int gNdsMusicMixBuf[];

unsigned int *mzm_audio_get_music_raw_data(void)
{
    return gNdsMusicMixBuf;
}

const unsigned char *mzm_audio_get_clip_lut(void)
{
    return sArray_808cce2;
}

int mzm_audio_get_channel_index(const void *pChannel)
{
    const struct SoundChannel *ch = (const struct SoundChannel *)pChannel;
    if (ch < gMusicInfo.soundChannels || ch >= gMusicInfo.soundChannels + ARRAY_SIZE(gMusicInfo.soundChannels))
        return -1;
    return (int)(ch - gMusicInfo.soundChannels);
}

void mzm_audio_advance_vblank(void)
{
    u8 unk_c = gMusicInfo.unk_C;
    u8 unk_e = gMusicInfo.unk_E;
    u8 next;

    if (unk_c == 0 || unk_e == 0)
        return;

    next = gMusicInfo.unk_10 + unk_c;
    if (next >= unk_e)
        next -= unk_e;
    gMusicInfo.unk_10 = next;
}

unsigned char mzm_audio_is_vblank_active(void)
{
    return gVblankActive ? 1u : 0u;
}

unsigned char mzm_audio_is_occupied(void)
{
    return gMusicInfo.occupied ? 1u : 0u;
}
