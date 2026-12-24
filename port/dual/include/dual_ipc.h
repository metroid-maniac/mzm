#ifndef DUAL_IPC_H
#define DUAL_IPC_H

#include <stdint.h>

/* Placed in uncached NDS Main RAM mirror (0x027FF000 -> physical 0x023FF000) */
#define DUAL_IPC_ADDR       0x027FF000u
#define DUAL_IPC_MAGIC      0x4D5A4D37u /* 'MZM7' */

#define DUAL_SND_NONE         0u
#define DUAL_SND_PLAY_SAMPLE  1u
#define DUAL_SND_PLAY_PSG     2u
#define DUAL_SND_PLAY_NOISE   3u
#define DUAL_SND_KILL         4u
#define DUAL_SND_SET_FREQ     5u
#define DUAL_SND_SET_VOL      6u
#define DUAL_SND_SET_PAN      7u
#define DUAL_SND_STREAM_START 8u
#define DUAL_SND_STREAM_STOP  9u

typedef struct {
    volatile uint32_t arm7_ready;
    /* Generic 16-channel NDS hardware sound command */
    volatile uint32_t snd_seq;
    volatile uint32_t snd_ack;
    volatile uint32_t snd_cmd;
    volatile int32_t  snd_ret;
    volatile uint32_t snd_data;
    volatile uint32_t snd_data2;
    volatile uint32_t snd_len_words;
    volatile uint16_t snd_freq;
    volatile uint16_t snd_loop_point;
    volatile uint16_t snd_timer;
    volatile uint16_t snd_spf;
    volatile uint8_t  snd_ch;
    volatile uint8_t  snd_fmt;      /* 0=8bit, 1=16bit, 2=ADPCM, 3=PSG/Noise */
    volatile uint8_t  snd_vol;
    volatile uint8_t  snd_pan;
    volatile uint8_t  snd_loop;
    volatile uint8_t  snd_duty;
    volatile uint16_t snd_pad;
    /* Monotonic ARM7 Timer3 audio frame counter for closed-loop stream pacing */
    volatile uint32_t stream_frames;
    /* Power management */
    volatile uint32_t pm_seq;
    volatile uint32_t pm_ack;
    volatile uint32_t pm_bottom_bl;
    /* Mirror of ARM7 REG_EXTKEYIN */
    volatile uint16_t ext_keys;
    volatile uint16_t pad2;
} DualIpc;

#define DUAL_IPC ((DualIpc *)DUAL_IPC_ADDR)

#endif /* DUAL_IPC_H */
