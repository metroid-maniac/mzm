#include "structs/audio.h"

/*
 * Clean C bridge between upstream MZM's structs/audio.h and port/src/nds_audio.c
 * (avoids any type clash between upstream types.h and libnds ndstypes.h, with zero hardcoded offsets).
 */

unsigned short mzm_audio_get_sample_rate(void)
{
    return gMusicInfo.sampleRate;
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
