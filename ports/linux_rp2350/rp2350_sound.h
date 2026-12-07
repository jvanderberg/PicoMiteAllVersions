/* SPDX-License-Identifier: GPL-2.0-only WITH Linux-syscall-note */
/*
 * ports/linux_rp2350/rp2350_sound.h — userspace uAPI for /dev/sound
 * (rp2350-native-linux: linux/drivers/rp2350/rp2350-sound.h).
 *
 * Core 1 synthesizes and mixes into a 32 kHz 16-bit stereo I2S stream on
 * PIO2 + DMA ch 6:
 *   1. 8 waveform/tone voices (square, sine, triangle, saw, LFSR noise)
 *   2. 9-channel YM3812 (OPL2) FM synth + IMF music & AdLib SFX
 *   3. 8-channel resampling PCM sample mixer (U8 mono, S16 mono/stereo)
 *   4. Continuous resampling 16-bit LE stereo PCM ring stream
 *
 * Fixed-width fields: identical layout in kernel and 32-bit user space.
 */
#ifndef RP2350_SOUND_H
#define RP2350_SOUND_H

#include <stdint.h>
#include <sys/ioctl.h>

typedef uint8_t __u8;
typedef uint16_t __u16;
typedef int16_t __s16;
typedef uint32_t __u32;

#define RP_SND_NUM_VOICES 8
#define RP_SND_NUM_PCM 8
#define RP_SND_MAX_SAMPLES 64

/* Waveform types for RP_SND_VOICE */
#define RP_SND_WAVE_OFF 0
#define RP_SND_WAVE_SQUARE 1
#define RP_SND_WAVE_SINE 2
#define RP_SND_WAVE_TRIANGLE 3
#define RP_SND_WAVE_SAW 4
#define RP_SND_WAVE_NOISE 5

/* PCM sample formats for RP_SND_SAMPLE_LOAD */
#define RP_SND_FMT_U8_MONO 0
#define RP_SND_FMT_S16_MONO 1
#define RP_SND_FMT_S16_STEREO 2

/* Active bitmask bits in rp_snd_info.active */
#define RP_SND_ACT_PCM_MASK 0x000000ffu
#define RP_SND_ACT_MUSIC (1u << 8)
#define RP_SND_ACT_OPL_SFX (1u << 9)
#define RP_SND_ACT_PCSPK (1u << 10)
#define RP_SND_ACT_STREAM (1u << 11)
#define RP_SND_ACT_VOICE_SHIFT 16

struct rp_snd_info {
    __u32 rate_hz;
    __u32 master_vol;
    __u32 active;
    __u32 music_pos;
    __u32 underruns;
    __u32 max_samples;
};

struct rp_snd_voice {
    __u8 ch;
    __u8 wave;
    __u8 vol_l;
    __u8 vol_r;
    __u32 freq_q8;
    __u16 dur_ms;
    __s16 slide_q8;
    __u16 decay_ms;
    __u16 pad;
};

struct rp_snd_sample_load {
    __u32 id;
    __u32 data_ptr;
    __u32 len;
    __u16 rate_hz;
    __u8 fmt;
    __u8 pad;
};

#define RP_SND_CH_AUTO 0xff
#define RP_SND_PCM_LOOP 1

struct rp_snd_pcm_play {
    __u8 ch;
    __u8 vol_l;
    __u8 vol_r;
    __u8 flags;
    __u32 id;
};

#define RP_SND_PCM_STOP 0
#define RP_SND_PCM_VOL 1

struct rp_snd_pcm_ctl {
    __u8 ch;
    __u8 op;
    __u8 vol_l;
    __u8 vol_r;
};

struct rp_snd_stream_start {
    __u16 rate_hz;
    __u8 vol_l;
    __u8 vol_r;
    __u32 buf_frames;
};

struct rp_snd_stream_write {
    __u32 data_ptr;
    __u32 frames;
    __u32 space;
    __u32 queued;
};

#define RP_SND_STREAM_STOP 0
#define RP_SND_STREAM_PAUSE 1
#define RP_SND_STREAM_RESUME 2
#define RP_SND_STREAM_VOL 3
#define RP_SND_STREAM_EOF 4
#define RP_SND_STREAM_STATUS 5

struct rp_snd_stream_ctl {
    __u8 op;
    __u8 vol_l;
    __u8 vol_r;
    __u8 active;
    __u32 space;
    __u32 queued;
};

#define RP_SND_INFO _IOR('S', 0x01, struct rp_snd_info)
#define RP_SND_RESET _IO('S', 0x02)
#define RP_SND_SET_MASTER _IOW('S', 0x03, __u32)
#define RP_SND_VOICE _IOW('S', 0x04, struct rp_snd_voice)
#define RP_SND_SAMPLE_LOAD _IOW('S', 0x0c, struct rp_snd_sample_load)
#define RP_SND_SAMPLE_FREE _IOW('S', 0x0d, __u32)
#define RP_SND_PCM_PLAY _IOWR('S', 0x0e, struct rp_snd_pcm_play)
#define RP_SND_PCM_CTL _IOW('S', 0x0f, struct rp_snd_pcm_ctl)
#define RP_SND_STREAM_START _IOWR('S', 0x10, struct rp_snd_stream_start)
#define RP_SND_STREAM_WRITE _IOWR('S', 0x11, struct rp_snd_stream_write)
#define RP_SND_STREAM_CTL _IOWR('S', 0x12, struct rp_snd_stream_ctl)

#endif /* RP2350_SOUND_H */
