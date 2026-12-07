/*
 * ports/linux_rp2350/linux_audio.c — MMBasic audio HAL over /dev/sound.
 *
 * Drives the board's core-1 I2S synth/mixer (/dev/sound, 32 kHz 16-bit
 * stereo on PIO2 + DMA):
 *
 *   - PLAY TONE        -> voices 0 (left) and 1 (right), phase-continuous on
 *                         back-to-back PLAY TONE updates, with monotonic
 *                         deadline tracking for >65 s durations, pause/resume,
 *                         and completion interrupts.
 *   - PLAY SOUND /     -> 4 slots x 2 sides mapped to voices 0..3 (L) and
 *     PLAY NOTE           4..7 (R); waveforms S/Q/T/W/P/N on core-1 voices,
 *                         user wavetable U (PLAY LOAD SOUND) looped via
 *                         PCM channels 0..7.
 *   - PLAY WAV / MP3 / -> continuous resampling 16-bit LE stereo PCM stream
 *     FLAC / MODFILE      ring (RP_SND_STREAM_*).
 *   - PLAY VOLUME      -> per-channel 0..100 attenuation on voices and stream
 *                         (leaves the system-wide RP_SND_SET_MASTER alone).
 *
 * /dev/sound is opened lazily on the first sound-producing call and closed
 * when playback stops or the process exits. If /dev/sound is absent (I2S not
 * configured in boot setup) or busy, PLAY TONE and PLAY SOUND degrade
 * silently so games and scripts keep running, while file playback returns an
 * error from hal_audio_sample_begin().
 */

#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "rp2350_sound.h"
#include "MMBasic_Includes.h"
#include "Hardware_Includes.h"
#include "port_config.h"
#include "hal/hal_audio_control.h"
#include "hal/hal_audio_stream.h"
#include "hal/hal_time.h"
#include "audio_runtime.h"
#include "linux_audio.h"

#ifndef HAL_PORT_LINUX_SOUND_DEV
#define HAL_PORT_LINUX_SOUND_DEV "/dev/sound"
#endif

/* Core-1 synth runs at 32 kHz; keep oscillator frequencies strictly below
 * Nyquist (16 kHz) so phase increments never alias or stall. */
#define RP_SND_MAX_FREQ_HZ 15999.0

/* Throttle RP_SND_STREAM_STATUS ioctls during tight PAUSE/polling loops. */
#define STREAM_STATUS_MIN_INTERVAL_US 4000ULL

/* Cap MOD files loaded into RAM to respect the 4 MiB ATRANS data limit. */
#define LINUX_RP2350_MOD_MAX_BYTES (1024UL * 1024UL)

/* ABI layout guards against drift from rp2350-native-linux's rp2350-sound.h. */
_Static_assert(sizeof(void *) == 4, "RP2350 /dev/sound ioctls assume 32-bit pointers");
_Static_assert(sizeof(struct rp_snd_voice) == 16, "rp_snd_voice size mismatch");
_Static_assert(sizeof(struct rp_snd_sample_load) == 16, "rp_snd_sample_load size mismatch");
_Static_assert(sizeof(struct rp_snd_pcm_play) == 8, "rp_snd_pcm_play size mismatch");
_Static_assert(sizeof(struct rp_snd_pcm_ctl) == 4, "rp_snd_pcm_ctl size mismatch");
_Static_assert(sizeof(struct rp_snd_stream_start) == 8, "rp_snd_stream_start size mismatch");
_Static_assert(sizeof(struct rp_snd_stream_write) == 16, "rp_snd_stream_write size mismatch");
_Static_assert(sizeof(struct rp_snd_stream_ctl) == 12, "rp_snd_stream_ctl size mismatch");

/* PLAY LOAD SOUND target table (4096 unsigned 12-bit samples, 0..4095). */
extern unsigned short * usertable;

static volatile sig_atomic_t s_fd = -1;
static int s_unavailable = 0;

static int s_vol_left = 100;
static int s_vol_right = 100;
static int s_paused = 0;

static struct {
    int active;
    int finite;
    double left_hz;
    double right_hz;
    uint64_t deadline_us;
    uint64_t remaining_us;
} s_tone;

struct sound_chan {
    uint8_t active;
    uint8_t is_user;
    uint8_t wave;
    uint8_t is_white;
    uint8_t vol; /* 0..25 */
    double freq_hz;
};

/* Channels 0..3 = slots 1..4 Left; channels 4..7 = slots 1..4 Right. */
static struct sound_chan s_sound[RP_SND_NUM_VOICES];
static uint8_t s_user_loaded_mask = 0;
static uint8_t s_pcm_active_mask = 0;
static uint8_t s_pcm_stereo_mask = 0;

static struct {
    int active;
    int eof_sent;
    int ever_pushed;
    int failed;
    uint32_t rate_hz;
    uint32_t space;
    uint32_t queued;
    uint32_t fail_budget;
    uint8_t hw_active;
    uint64_t last_query_us;
    uint64_t fail_last_us;
} s_stream;

static void tone_apply_hw(void);
static void sound_apply_slot_hw(int slot_idx, int reload_l, int reload_r);

static int snd_open_except(int skip_slot) {
    if (s_fd >= 0) return (int)s_fd;
    if (s_unavailable) return -1;

    int fd;
    do {
        fd = open(HAL_PORT_LINUX_SOUND_DEV, O_RDWR | O_CLOEXEC);
    } while (fd < 0 && errno == EINTR);

    if (fd < 0) {
        /* Cache only permanent filesystem/permission errors (e.g. I2S disabled
         * in boot setup); transient errors like ENODEV, EBUSY, ETIMEDOUT, or
         * EIO retry on the next audio call. */
        if (errno == ENOENT || errno == ENXIO || errno == EACCES ||
            errno == EPERM || errno == ENOTDIR) {
            s_unavailable = 1;
        }
        return -1;
    }

    s_fd = fd;

    /* Re-apply any active tone or sound slots recorded while /dev/sound was
     * unavailable (e.g. held by another process). Skip `skip_slot` when the
     * caller is about to update and apply it immediately afterward. */
    if (s_tone.active) tone_apply_hw();
    for (int slot_idx = 0; slot_idx < 4; slot_idx++) {
        if (slot_idx == skip_slot) continue;
        if (s_sound[slot_idx].active || s_sound[slot_idx + 4].active) {
            sound_apply_slot_hw(slot_idx, s_sound[slot_idx].is_user,
                                s_sound[slot_idx + 4].is_user);
        }
    }
    return (int)s_fd;
}

static int snd_open(void) {
    return snd_open_except(-1);
}

static void snd_close(void) {
    int fd = (int)s_fd;
    s_fd = -1;
    s_user_loaded_mask = 0;
    s_pcm_active_mask = 0;
    s_pcm_stereo_mask = 0;
    if (fd >= 0) close(fd);
}

static int any_sound_active(void) {
    for (uint8_t ch = 0; ch < RP_SND_NUM_VOICES; ch++) {
        if (s_sound[ch].active) return 1;
    }
    return 0;
}

static void snd_close_if_idle(void) {
    if (!s_tone.active && !s_stream.active && !any_sound_active()) {
        snd_close();
    }
}

static int snd_ioctl(unsigned long req, void * arg) {
    int fd = (int)s_fd;
    if (fd < 0) {
        errno = EBADF;
        return -1;
    }
    int rc;
    do {
        rc = ioctl(fd, req, arg);
    } while (rc < 0 && errno == EINTR);
    return rc;
}

static uint8_t scale_pct(int pct) {
    if (pct <= 0) return 0;
    if (pct >= 100) return 255;
    return (uint8_t)((pct * 255 + 50) / 100);
}

static uint8_t scale_slot_vol(int slot_vol, int master_pct) {
    if (slot_vol <= 0 || master_pct <= 0) return 0;
    if (slot_vol > 25) slot_vol = 25;
    if (master_pct > 100) master_pct = 100;
    return (uint8_t)((slot_vol * master_pct * 255 + 1250) / 2500);
}

static uint32_t freq_to_q8(double hz) {
    if (!(hz > 0.0)) return 0;
    if (hz > RP_SND_MAX_FREQ_HZ) hz = RP_SND_MAX_FREQ_HZ;
    double scaled = hz * 256.0 + 0.5;
    if (scaled < 1.0) return 1;
    return (uint32_t)scaled;
}

static void voice_send(uint8_t ch, uint8_t wave, uint8_t vol_l, uint8_t vol_r,
                       uint32_t freq_q8) {
    if (s_fd < 0) return;
    struct rp_snd_voice v;
    memset(&v, 0, sizeof v);
    v.ch = ch;
    v.wave = wave;
    v.vol_l = vol_l;
    v.vol_r = vol_r;
    v.freq_q8 = freq_q8;
    /* dur_ms = 0 (sustained) so core 1 stays under Linux deadline/pause
     * control and rpsnd_release() immediately silences voices on abrupt exit. */
    (void)snd_ioctl(RP_SND_VOICE, &v);
}

static void voice_stop(uint8_t ch) {
    voice_send(ch, RP_SND_WAVE_OFF, 0, 0, 0);
}

static void pcm_stop(uint8_t ch) {
    if (!(s_pcm_active_mask & (uint8_t)(1u << ch))) return;
    s_pcm_active_mask &= (uint8_t)~(1u << ch);
    s_pcm_stereo_mask &= (uint8_t)~(1u << ch);
    if (s_fd < 0) return;
    struct rp_snd_pcm_ctl c;
    memset(&c, 0, sizeof c);
    c.ch = ch;
    c.op = RP_SND_PCM_STOP;
    (void)snd_ioctl(RP_SND_PCM_CTL, &c);
}

static void pcm_set_vol(uint8_t ch, uint8_t vol_l, uint8_t vol_r) {
    if (s_fd < 0 || !(s_pcm_active_mask & (uint8_t)(1u << ch))) return;
    struct rp_snd_pcm_ctl c;
    memset(&c, 0, sizeof c);
    c.ch = ch;
    c.op = RP_SND_PCM_VOL;
    c.vol_l = vol_l;
    c.vol_r = vol_r;
    (void)snd_ioctl(RP_SND_PCM_CTL, &c);
}

static void user_sample_free(uint8_t ch) {
    if (s_fd < 0 || !(s_user_loaded_mask & (uint8_t)(1u << ch))) return;
    uint32_t id = ch;
    (void)snd_ioctl(RP_SND_SAMPLE_FREE, &id);
    s_user_loaded_mask &= (uint8_t)~(1u << ch);
}

static void tone_apply_hw(void) {
    if (!s_tone.active || s_fd < 0) return;

    if (s_paused) {
        voice_stop(0);
        voice_stop(1);
        return;
    }

    uint8_t vl = scale_pct(s_vol_left);
    uint8_t vr = scale_pct(s_vol_right);
    uint32_t fl = freq_to_q8(s_tone.left_hz);
    uint32_t fr = freq_to_q8(s_tone.right_hz);

    if (fl > 0 && fl == fr && (vl > 0 || vr > 0)) {
        /* Equal frequency on both channels: drive a single voice with both L/R
         * volumes so mono-summed DACs (e.g. MAX98357A) never see phase skew. */
        voice_send(0, RP_SND_WAVE_SINE, vl, vr, fl);
        voice_stop(1);
        return;
    }

    if (fl > 0 && vl > 0) {
        voice_send(0, RP_SND_WAVE_SINE, vl, 0, fl);
    } else {
        voice_stop(0);
    }

    if (fr > 0 && vr > 0) {
        voice_send(1, RP_SND_WAVE_SINE, 0, vr, fr);
    } else {
        voice_stop(1);
    }
}

static void sound_start_user_hw(uint8_t ch, double freq_hz, uint8_t vl, uint8_t vr,
                                int is_stereo) {
    if (s_fd < 0 || usertable == NULL) return;

    double hz = freq_hz;
    if (!(hz > 0.0)) hz = 1.0;
    if (hz > RP_SND_MAX_FREQ_HZ) hz = RP_SND_MAX_FREQ_HZ;

    /* Pick the largest power-of-2 cycle length (up to 256 samples) whose
     * playback rate fits in rp_snd_sample_load.rate_hz (uint16_t). */
    int n_samples = 256;
    while (n_samples > 4 && hz * (double)n_samples > 65535.0) {
        n_samples >>= 1;
    }
    uint32_t rate = (uint32_t)(hz * (double)n_samples + 0.5);
    if (rate < 1) rate = 1;
    if (rate > 65535) rate = 65535;

    /* Box-average each stride from the 4096-entry 12-bit unsigned table to
     * reduce harmonic aliasing, then center and scale to +-8192 to match
     * core-1's built-in synth voice headroom. */
    int16_t buf[256];
    int step = 4096 / n_samples;
    for (int i = 0; i < n_samples; i++) {
        int32_t acc = 0;
        for (int j = 0; j < step; j++) {
            acc += (int32_t)usertable[i * step + j];
        }
        int32_t s = (acc / step) - 2048;
        if (s < -2048) s = -2048;
        if (s > 2047) s = 2047;
        buf[i] = (int16_t)(s << 2);
    }

    struct rp_snd_sample_load sl;
    memset(&sl, 0, sizeof sl);
    sl.id = ch;
    sl.data_ptr = (uint32_t)(uintptr_t)buf;
    sl.len = (uint32_t)(n_samples * (int)sizeof(int16_t));
    sl.rate_hz = (uint16_t)rate;
    sl.fmt = RP_SND_FMT_S16_MONO;
    if (snd_ioctl(RP_SND_SAMPLE_LOAD, &sl) != 0) return;
    s_user_loaded_mask |= (uint8_t)(1u << ch);

    struct rp_snd_pcm_play pp;
    memset(&pp, 0, sizeof pp);
    pp.ch = ch;
    pp.vol_l = vl;
    pp.vol_r = vr;
    pp.flags = RP_SND_PCM_LOOP;
    pp.id = ch;
    if (snd_ioctl(RP_SND_PCM_PLAY, &pp) == 0) {
        s_pcm_active_mask |= (uint8_t)(1u << ch);
        if (is_stereo)
            s_pcm_stereo_mask |= (uint8_t)(1u << ch);
        else
            s_pcm_stereo_mask &= (uint8_t)~(1u << ch);
    }
}

static uint32_t sound_chan_freq_q8(const struct sound_chan * c) {
    if (c->wave == RP_SND_WAVE_NOISE) {
        /* 'N' = full-rate 32 kHz white noise (freq_q8 = 0);
         * 'P' = pitched periodic noise stepped at 8x frequency. */
        return c->is_white ? 0 : freq_to_q8(c->freq_hz * 8.0);
    }
    return freq_to_q8(c->freq_hz);
}

static void sound_apply_chan_hw(uint8_t ch, int reload_user) {
    if (s_fd < 0) return;
    const struct sound_chan * c = &s_sound[ch];

    if (!c->active) {
        voice_stop(ch);
        pcm_stop(ch);
        user_sample_free(ch);
        return;
    }

    if (c->is_user) {
        uint8_t vl = 0, vr = 0;
        if (!s_paused) {
            if (ch < 4)
                vl = scale_slot_vol(c->vol, s_vol_left);
            else
                vr = scale_slot_vol(c->vol, s_vol_right);
        }
        voice_stop(ch);
        if (reload_user || !(s_pcm_active_mask & (uint8_t)(1u << ch))) {
            sound_start_user_hw(ch, c->freq_hz, vl, vr, 0);
        } else {
            s_pcm_stereo_mask &= (uint8_t)~(1u << ch);
            pcm_set_vol(ch, vl, vr);
        }
        return;
    }

    pcm_stop(ch);
    user_sample_free(ch);

    if (s_paused) {
        voice_stop(ch);
        return;
    }

    uint8_t vl = 0, vr = 0;
    if (ch < 4)
        vl = scale_slot_vol(c->vol, s_vol_left);
    else
        vr = scale_slot_vol(c->vol, s_vol_right);

    if (vl == 0 && vr == 0) {
        voice_stop(ch);
        return;
    }

    voice_send(ch, c->wave, vl, vr, sound_chan_freq_q8(c));
}

static void sound_apply_slot_hw(int slot_idx, int reload_l, int reload_r) {
    if (s_fd < 0 || slot_idx < 0 || slot_idx >= 4) return;
    uint8_t ch_l = (uint8_t)slot_idx;
    uint8_t ch_r = (uint8_t)(slot_idx + 4);
    const struct sound_chan * cl = &s_sound[ch_l];
    const struct sound_chan * cr = &s_sound[ch_r];

    /* If both ears play wavetable 'U' at the same frequency, upload once and
     * drive one stereo PCM channel to keep L and R strictly phase-aligned. */
    if (cl->active && cr->active && cl->is_user && cr->is_user &&
        cl->freq_hz == cr->freq_hz) {
        uint8_t vl = s_paused ? 0 : scale_slot_vol(cl->vol, s_vol_left);
        uint8_t vr = s_paused ? 0 : scale_slot_vol(cr->vol, s_vol_right);
        voice_stop(ch_l);
        voice_stop(ch_r);
        pcm_stop(ch_r);
        user_sample_free(ch_r);
        if (reload_l || reload_r || !(s_pcm_active_mask & (uint8_t)(1u << ch_l)) ||
            !(s_pcm_stereo_mask & (uint8_t)(1u << ch_l))) {
            sound_start_user_hw(ch_l, cl->freq_hz, vl, vr, 1);
        } else {
            pcm_set_vol(ch_l, vl, vr);
        }
        return;
    }

    /* If both ears play the same built-in waveform at the same frequency,
     * drive a single voice with both L/R volumes so mono-summed DACs never
     * see phase cancellation across two separate voice updates. */
    if (cl->active && cr->active && !cl->is_user && !cr->is_user &&
        cl->wave == cr->wave && cl->is_white == cr->is_white) {
        uint32_t fql = sound_chan_freq_q8(cl);
        uint32_t fqr = sound_chan_freq_q8(cr);
        if (fql == fqr) {
            pcm_stop(ch_l);
            user_sample_free(ch_l);
            pcm_stop(ch_r);
            user_sample_free(ch_r);
            voice_stop(ch_r);
            uint8_t vl = s_paused ? 0 : scale_slot_vol(cl->vol, s_vol_left);
            uint8_t vr = s_paused ? 0 : scale_slot_vol(cr->vol, s_vol_right);
            if (vl == 0 && vr == 0) {
                voice_stop(ch_l);
            } else {
                voice_send(ch_l, cl->wave, vl, vr, fql);
            }
            return;
        }
    }

    sound_apply_chan_hw(ch_l, reload_l);
    sound_apply_chan_hw(ch_r, reload_r);
}

static void stream_mark_failed(void) {
    if (!s_stream.failed) {
        s_stream.failed = 1;
        s_stream.fail_budget = 0;
        s_stream.fail_last_us = hal_time_us_64();
    }
    s_stream.space = 0;
    s_stream.queued = 0;
    s_stream.hw_active = 0;
}

/* Pace failed-stream draining at the stream's real-time sample rate so looping
 * MODs don't spin forever inside audio_stream_service() and finite files reach
 * EOF at roughly their natural duration. */
static uint32_t stream_failed_budget(void) {
    uint64_t now = hal_time_us_64();
    if (s_paused || s_stream.rate_hz == 0) {
        s_stream.fail_last_us = now;
        return 0;
    }
    if (now > s_stream.fail_last_us) {
        uint64_t delta_us = now - s_stream.fail_last_us;
        if (delta_us > 1000000ULL) delta_us = 1000000ULL;
        uint64_t add = (delta_us * (uint64_t)s_stream.rate_hz) / 1000000ULL;
        if (add > 0) {
            uint64_t total = (uint64_t)s_stream.fail_budget + add;
            if (total >= 8192ULL) {
                s_stream.fail_budget = 8192;
                s_stream.fail_last_us = now;
            } else {
                s_stream.fail_budget = (uint32_t)total;
                s_stream.fail_last_us +=
                    (add * 1000000ULL) / (uint64_t)s_stream.rate_hz;
            }
        }
    }
    return s_stream.fail_budget;
}

static void stream_refresh_status(int force) {
    if (!s_stream.active || s_stream.failed || s_fd < 0) return;
    uint64_t now = hal_time_us_64();
    if (!force && (now - s_stream.last_query_us) < STREAM_STATUS_MIN_INTERVAL_US) return;

    struct rp_snd_stream_ctl ctl;
    memset(&ctl, 0, sizeof ctl);
    ctl.op = RP_SND_STREAM_STATUS;
    if (snd_ioctl(RP_SND_STREAM_CTL, &ctl) == 0) {
        s_stream.space = ctl.space;
        s_stream.queued = ctl.queued;
        s_stream.hw_active = ctl.active;
        s_stream.last_query_us = now;
    } else {
        stream_mark_failed();
        s_stream.last_query_us = now;
    }
}

/* ------------------------------------------------------------------ */
/* HAL audio control (hal/hal_audio_control.h)                         */
/* ------------------------------------------------------------------ */

void hal_audio_init(void) {
    s_unavailable = 0;
}

int hal_audio_tone_interrupt_supported(void) {
    return 1;
}

/* Override Audio.c's weak hook so back-to-back PLAY TONE calls keep the
 * current tone voices running without tearing down /dev/sound, allowing
 * click-free phase-continuous frequency sweeps. */
void audio_cmd_play_prepare_tone(void) {
    if (CurrentlyPlaying == P_NOTHING || CurrentlyPlaying == P_STOP ||
        CurrentlyPlaying == P_TONE) {
        return;
    }
    StopAudio();
}

void hal_audio_tone(double left_hz, double right_hz,
                    int has_duration, int64_t duration_ms) {
    if (has_duration && duration_ms <= 0) return;

    (void)snd_open();
    s_paused = 0;
    s_tone.active = 1;
    s_tone.left_hz = left_hz;
    s_tone.right_hz = right_hz;
    if (has_duration) {
        s_tone.finite = 1;
        s_tone.remaining_us = (uint64_t)duration_ms * 1000ULL;
        s_tone.deadline_us = hal_time_us_64() + s_tone.remaining_us;
    } else {
        s_tone.finite = 0;
        s_tone.remaining_us = 0;
        s_tone.deadline_us = 0;
    }
    tone_apply_hw();
}

void hal_audio_sound(int slot, const char * ch, const char * type,
                     double freq_hz, int volume) {
    if (slot < 1 || slot > 4 || !ch || !type) return;

    int do_left = (ch[0] == 'L' || ch[0] == 'l' || ch[0] == 'B' || ch[0] == 'b' ||
                   ch[0] == 'M' || ch[0] == 'm');
    int do_right = (ch[0] == 'R' || ch[0] == 'r' || ch[0] == 'B' || ch[0] == 'b' ||
                    ch[0] == 'M' || ch[0] == 'm');
    if (!do_left && !do_right) return;

    char t = type[0];
    if (t >= 'a' && t <= 'z') t = (char)(t - 'a' + 'A');

    int slot_idx = slot - 1;
    int is_off = (t == 'O');
    if (!is_off) {
        (void)snd_open_except(slot_idx);
        if (s_paused) {
            /* Audio.c switches CurrentlyPlaying from P_PAUSE_SOUND to P_SOUND
             * on a new PLAY SOUND; unpause any other active slots to match. */
            s_paused = 0;
            for (int i = 0; i < 4; i++) {
                if (i == slot_idx) continue;
                if (s_sound[i].active || s_sound[i + 4].active) {
                    sound_apply_slot_hw(i, 0, 0);
                }
            }
        }
    }

    int sides[2] = {do_left, do_right};
    int reload[2] = {0, 0};
    for (int side = 0; side < 2; side++) {
        if (!sides[side]) continue;
        uint8_t vch = (uint8_t)(side * 4 + slot_idx);
        struct sound_chan * c = &s_sound[vch];

        if (is_off) {
            memset(c, 0, sizeof *c);
            continue;
        }

        c->active = 1;
        c->vol = (volume < 0) ? 0 : (volume > 25 ? 25 : (uint8_t)volume);
        c->freq_hz = freq_hz;
        c->is_user = 0;
        c->is_white = 0;

        switch (t) {
        case 'S':
            c->wave = RP_SND_WAVE_SINE;
            break;
        case 'Q':
            c->wave = RP_SND_WAVE_SQUARE;
            break;
        case 'T':
            c->wave = RP_SND_WAVE_TRIANGLE;
            break;
        case 'W':
            c->wave = RP_SND_WAVE_SAW;
            break;
        case 'P':
            c->wave = RP_SND_WAVE_NOISE;
            c->is_white = 0;
            break;
        case 'N':
            c->wave = RP_SND_WAVE_NOISE;
            c->is_white = 1;
            break;
        case 'U':
            c->is_user = 1;
            c->wave = RP_SND_WAVE_OFF;
            reload[side] = 1;
            break;
        default:
            memset(c, 0, sizeof *c);
            break;
        }
    }

    sound_apply_slot_hw(slot_idx, reload[0], reload[1]);
    if (is_off) snd_close_if_idle();
}

void hal_audio_stop(void) {
    if (s_stream.active) {
        hal_audio_sample_end();
    }
    if (s_fd >= 0) {
        (void)snd_ioctl(RP_SND_RESET, NULL);
        snd_close();
    }
    memset(&s_tone, 0, sizeof s_tone);
    memset(s_sound, 0, sizeof s_sound);
    memset(&s_stream, 0, sizeof s_stream);
    s_paused = 0;
}

void hal_audio_volume(int left_pct, int right_pct) {
    if (left_pct < 0) left_pct = 0;
    if (left_pct > 100) left_pct = 100;
    if (right_pct < 0) right_pct = 0;
    if (right_pct > 100) right_pct = 100;
    s_vol_left = left_pct;
    s_vol_right = right_pct;

    if (s_fd < 0) return;

    if (s_stream.active && !s_stream.failed) {
        struct rp_snd_stream_ctl ctl;
        memset(&ctl, 0, sizeof ctl);
        ctl.op = RP_SND_STREAM_VOL;
        ctl.vol_l = scale_pct(s_vol_left);
        ctl.vol_r = scale_pct(s_vol_right);
        (void)snd_ioctl(RP_SND_STREAM_CTL, &ctl);
    }

    if (s_paused) return;

    if (s_tone.active) tone_apply_hw();

    for (int slot_idx = 0; slot_idx < 4; slot_idx++) {
        if (s_sound[slot_idx].active || s_sound[slot_idx + 4].active) {
            sound_apply_slot_hw(slot_idx, 0, 0);
        }
    }
}

void hal_audio_pause(void) {
    if (s_paused) return;
    s_paused = 1;

    if (s_tone.active) {
        if (s_tone.finite) {
            uint64_t now = hal_time_us_64();
            s_tone.remaining_us = (s_tone.deadline_us > now)
                                      ? (s_tone.deadline_us - now)
                                      : 0;
        }
        tone_apply_hw();
    }

    for (int slot_idx = 0; slot_idx < 4; slot_idx++) {
        if (s_sound[slot_idx].active || s_sound[slot_idx + 4].active) {
            sound_apply_slot_hw(slot_idx, 0, 0);
        }
    }

    if (s_stream.active && !s_stream.failed && s_fd >= 0) {
        struct rp_snd_stream_ctl ctl;
        memset(&ctl, 0, sizeof ctl);
        ctl.op = RP_SND_STREAM_PAUSE;
        (void)snd_ioctl(RP_SND_STREAM_CTL, &ctl);
    }
}

void hal_audio_resume(void) {
    if (!s_paused) return;
    s_paused = 0;

    if (s_tone.active) {
        if (s_tone.finite) {
            s_tone.deadline_us = hal_time_us_64() + s_tone.remaining_us;
        }
        tone_apply_hw();
    }

    for (int slot_idx = 0; slot_idx < 4; slot_idx++) {
        if (s_sound[slot_idx].active || s_sound[slot_idx + 4].active) {
            sound_apply_slot_hw(slot_idx, 0, 0);
        }
    }

    if (s_stream.active) {
        if (s_stream.failed) {
            s_stream.fail_last_us = hal_time_us_64();
        } else if (s_fd >= 0) {
            struct rp_snd_stream_ctl ctl;
            memset(&ctl, 0, sizeof ctl);
            ctl.op = RP_SND_STREAM_RESUME;
            if (snd_ioctl(RP_SND_STREAM_CTL, &ctl) == 0) {
                s_stream.space = ctl.space;
                s_stream.queued = ctl.queued;
                s_stream.hw_active = ctl.active;
                s_stream.last_query_us = hal_time_us_64();
            } else {
                stream_mark_failed();
            }
        }
    }
}

/* ------------------------------------------------------------------ */
/* HAL PCM stream sink (hal/hal_audio_stream.h)                        */
/* ------------------------------------------------------------------ */

int hal_audio_sample_begin(int sample_rate_hz) {
    if (sample_rate_hz < 1000 || sample_rate_hz > 65535) return -1;
    if (s_stream.active) hal_audio_sample_end();
    if (snd_open() < 0) return -1;

    static const uint32_t ring_sizes[] = {8192, 4096, 2048};
    struct rp_snd_stream_start req;
    int started = 0;

    for (size_t i = 0; i < sizeof(ring_sizes) / sizeof(ring_sizes[0]); i++) {
        memset(&req, 0, sizeof req);
        req.rate_hz = (uint16_t)sample_rate_hz;
        req.vol_l = scale_pct(s_vol_left);
        req.vol_r = scale_pct(s_vol_right);
        req.buf_frames = ring_sizes[i];
        if (snd_ioctl(RP_SND_STREAM_START, &req) == 0) {
            started = 1;
            break;
        }
        if (errno != ENOMEM) break;
    }

    if (!started) {
        snd_close_if_idle();
        return -1;
    }

    s_paused = 0;
    s_stream.active = 1;
    s_stream.eof_sent = 0;
    s_stream.ever_pushed = 0;
    s_stream.failed = 0;
    s_stream.rate_hz = (uint32_t)sample_rate_hz;
    s_stream.space = req.buf_frames;
    s_stream.queued = 0;
    s_stream.fail_budget = 0;
    s_stream.hw_active = 1;
    s_stream.last_query_us = hal_time_us_64();
    s_stream.fail_last_us = 0;
    return 0;
}

void hal_audio_sample_end(void) {
    if (!s_stream.active) return;
    if (s_fd >= 0) {
        struct rp_snd_stream_ctl ctl;
        memset(&ctl, 0, sizeof ctl);
        ctl.op = RP_SND_STREAM_STOP;
        (void)snd_ioctl(RP_SND_STREAM_CTL, &ctl);
    }
    memset(&s_stream, 0, sizeof s_stream);
    snd_close_if_idle();
}

int hal_audio_sample_push(const int16_t * frames, int frame_count) {
    if (!s_stream.active || !frames || frame_count <= 0) return 0;
    /* If /dev/sound failed mid-stream, drain at real-time pace from the
     * time-based budget so looping MODs don't spin and finite files finish
     * near their natural duration. */
    if (s_stream.failed || s_fd < 0) {
        if (!s_stream.failed) stream_mark_failed();
        uint32_t avail = stream_failed_budget();
        uint32_t take = ((uint32_t)frame_count < avail) ? (uint32_t)frame_count : avail;
        s_stream.fail_budget -= take;
        return (int)take;
    }

    struct rp_snd_stream_write wr;
    memset(&wr, 0, sizeof wr);
    wr.data_ptr = (uint32_t)(uintptr_t)frames;
    wr.frames = (uint32_t)frame_count;
    if (snd_ioctl(RP_SND_STREAM_WRITE, &wr) != 0) {
        stream_mark_failed();
        return 0;
    }

    if (wr.frames > 0) s_stream.ever_pushed = 1;
    s_stream.space = wr.space;
    s_stream.queued = wr.queued;
    s_stream.last_query_us = hal_time_us_64();
    return (int)wr.frames;
}

int hal_audio_sample_acquire(int16_t ** frames, int * frame_capacity) {
    (void)frames;
    (void)frame_capacity;
    return 0;
}

void hal_audio_sample_commit(int frame_count) {
    (void)frame_count;
}

int hal_audio_sample_space(void) {
    if (!s_stream.active) return 0;
    if (s_stream.failed) return (int)stream_failed_budget();
    if (s_stream.space < 256) stream_refresh_status(0);
    if (s_stream.failed) return (int)stream_failed_budget();
    return (int)s_stream.space;
}

int hal_audio_sample_queued(void) {
    if (!s_stream.active || s_stream.failed) return 0;
    stream_refresh_status(0);
    if (s_stream.failed) return 0;
    if (s_stream.queued > 0) return (int)s_stream.queued;
    /* Keep the session alive while core 1 drains its final DMA/PIO tail
     * (including right after the decoder exhausts, before EOF is sent). */
    if ((s_stream.eof_sent || s_stream.ever_pushed) && s_stream.hw_active) return 1;
    return 0;
}

void hal_audio_sample_eof(void) {
    if (!s_stream.active || s_stream.eof_sent) return;
    s_stream.eof_sent = 1;
    if (s_stream.failed || s_fd < 0) {
        stream_mark_failed();
        return;
    }

    struct rp_snd_stream_ctl ctl;
    memset(&ctl, 0, sizeof ctl);
    ctl.op = RP_SND_STREAM_EOF;
    if (snd_ioctl(RP_SND_STREAM_CTL, &ctl) == 0) {
        s_stream.space = ctl.space;
        s_stream.queued = ctl.queued;
        s_stream.hw_active = ctl.active;
        s_stream.last_query_us = hal_time_us_64();
    } else {
        stream_mark_failed();
    }
}

void * hal_audio_workmem_alloc(unsigned long bytes) {
    return malloc((size_t)bytes);
}

void * hal_audio_workmem_realloc(void * p, unsigned long bytes) {
    return realloc(p, (size_t)bytes);
}

void hal_audio_workmem_free(void * p) {
    free(p);
}

unsigned long hal_audio_mod_max_file_bytes(void) {
    return LINUX_RP2350_MOD_MAX_BYTES;
}

/* ------------------------------------------------------------------ */
/* Port lifecycle hooks (linux_audio.h)                                */
/* ------------------------------------------------------------------ */

void linux_audio_service(void) {
    if (!s_tone.active || !s_tone.finite || s_paused) return;
    if (CurrentlyPlaying != P_TONE) {
        s_tone.active = 0;
        return;
    }
    if (hal_time_us_64() < s_tone.deadline_us) return;

    voice_stop(0);
    voice_stop(1);
    memset(&s_tone, 0, sizeof s_tone);
    snd_close_if_idle();
    CurrentlyPlaying = P_NOTHING;
    WAVcomplete = true;
}

void linux_audio_shutdown(void) {
    hal_audio_stop();
    s_unavailable = 0;
}

void linux_audio_emergency_shutdown(void) {
    int fd = (int)s_fd;
    s_fd = -1;
    if (fd >= 0) close(fd);
}
