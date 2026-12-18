// SPDX-License-Identifier: Apache-2.0
/**
 * Thin compatibility wrapper forwarding to SDK `mosaico_audio.h`
 * (`components/mosaico_audio`).
 */
#pragma once

#include "mp_app.h"
#include "mosaico_audio.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifndef __cplusplus
_Static_assert(MP_ECHO_SLOTS == MOSAICO_AUDIO_REC_SLOTS,
               "MP_ECHO_SLOTS must match MOSAICO_AUDIO_REC_SLOTS");
#endif

#define MP_AUDIO_RATE          MOSAICO_AUDIO_RATE
#define MP_AUDIO_FRAME_SAMPLES MOSAICO_AUDIO_FRAME_SAMPLES
#define MP_AUDIO_VOICES        MOSAICO_AUDIO_VOICES

typedef mosaico_audio_wave_t mp_wave_t;
#define MP_WAVE_SINE    MOSAICO_WAVE_SINE
#define MP_WAVE_TRI     MOSAICO_WAVE_TRI
#define MP_WAVE_SQUARE  MOSAICO_WAVE_SQUARE
#define MP_WAVE_ORGAN   MOSAICO_WAVE_ORGAN
#define MP_WAVE_STRINGS MOSAICO_WAVE_STRINGS
#define MP_WAVE_PLUCK   MOSAICO_WAVE_PLUCK
#define MP_WAVE_BOWL    MOSAICO_WAVE_BOWL
#define MP_WAVE_CLICK   MOSAICO_WAVE_CLICK

typedef mosaico_audio_noise_t mp_noise_kind_t;
#define MP_NOISE_WHITE MOSAICO_NOISE_WHITE
#define MP_NOISE_PINK  MOSAICO_NOISE_PINK
#define MP_NOISE_BROWN MOSAICO_NOISE_BROWN
#define MP_NOISE_RAIN  MOSAICO_NOISE_RAIN
#define MP_NOISE_OCEAN MOSAICO_NOISE_OCEAN
#define MP_NOISE_COUNT MOSAICO_NOISE_COUNT

typedef mosaico_audio_drone_t mp_drone_timbre_t;
#define MP_DRONE_TANPURA MOSAICO_DRONE_TANPURA
#define MP_DRONE_ORGAN   MOSAICO_DRONE_ORGAN
#define MP_DRONE_STRINGS MOSAICO_DRONE_STRINGS
#define MP_DRONE_SINE    MOSAICO_DRONE_SINE

typedef mosaico_audio_sfx_t mp_sfx_t;
#define MP_SFX_TAP         MOSAICO_SFX_TAP
#define MP_SFX_CLICK       MOSAICO_SFX_CLICK
#define MP_SFX_SUCCESS     MOSAICO_SFX_SUCCESS
#define MP_SFX_ERROR       MOSAICO_SFX_ERROR
#define MP_SFX_ALERT       MOSAICO_SFX_ALERT
#define MP_SFX_SHUTTER     MOSAICO_SFX_SHUTTER
#define MP_SFX_BEAT_ACCENT MOSAICO_SFX_BEAT_ACCENT
#define MP_SFX_BEAT_NORMAL MOSAICO_SFX_BEAT_NORMAL
#define MP_SFX_BEAT_SUB    MOSAICO_SFX_BEAT_SUB
#define MP_SFX_MOKUGYO     MOSAICO_SFX_MOKUGYO
#define MP_SFX_POP         MOSAICO_SFX_POP
#define MP_SFX_SWITCH      MOSAICO_SFX_SWITCH
#define MP_SFX_COIN        MOSAICO_SFX_COIN

typedef mosaico_audio_voice_t mp_voice_t;
typedef mosaico_audio_t mp_audio_t;

static inline void mp_audio_init(mp_audio_t *a) { mosaico_audio_init(a); }
static inline void mp_audio_deinit(mp_audio_t *a) { mosaico_audio_deinit(a); }
static inline void mp_audio_note(mp_audio_t *a, mp_wave_t wave, float hz, float end_hz,
                                 uint16_t dur_ms, float gain)
{
    mosaico_audio_note(a, wave, hz, end_hz, dur_ms, gain);
}
static inline void mp_audio_sfx(mp_audio_t *a, mp_sfx_t sfx) { mosaico_audio_sfx(a, sfx); }
static inline void mp_audio_set_drone(mp_audio_t *a, bool on, float root_hz,
                                      mp_drone_timbre_t timbre)
{
    mosaico_audio_set_drone(a, on, root_hz, timbre);
}
static inline void mp_audio_pluck_drone_string(mp_audio_t *a, int str_idx)
{
    mosaico_audio_pluck_drone_string(a, str_idx);
}
static inline void mp_audio_set_morse_key(mp_audio_t *a, bool down)
{
    mosaico_audio_set_morse_key(a, down);
}
static inline void mp_audio_set_bowl_rub(mp_audio_t *a, float energy)
{
    mosaico_audio_set_bowl_rub(a, energy);
}
static inline void mp_audio_set_noise(mp_audio_t *a, bool on, mp_noise_kind_t a_kind,
                                      uint8_t mix_a, mp_noise_kind_t b_kind,
                                      uint8_t mix_b, float fade_scale)
{
    mosaico_audio_set_noise(a, on, a_kind, mix_a, b_kind, mix_b, fade_scale);
}
static inline bool mp_audio_is_noise_on(mp_audio_t *a) { return mosaico_audio_is_noise_on(a); }

static inline bool mp_audio_echo_rec_start(mp_audio_t *a, int slot)
{
    return mosaico_audio_rec_start(a, slot);
}
static inline uint32_t mp_audio_echo_rec_stop(mp_audio_t *a) { return mosaico_audio_rec_stop(a); }
static inline void mp_audio_echo_feed_mic(mp_audio_t *a, const int16_t *pcm, size_t count)
{
    mosaico_audio_rec_feed_mic(a, pcm, count);
}
static inline bool mp_audio_echo_play(mp_audio_t *a, int slot, uint8_t pitch_mode)
{
    return mosaico_audio_rec_play(a, slot, pitch_mode);
}
static inline void mp_audio_echo_stop(mp_audio_t *a) { mosaico_audio_rec_stop_play(a); }
static inline void mp_audio_echo_delete(mp_audio_t *a, int slot)
{
    mosaico_audio_rec_delete(a, slot);
}
static inline bool mp_audio_echo_load_pcm(mp_audio_t *a, int slot,
                                          const int16_t *pcm, uint32_t sample_count)
{
    return mosaico_audio_rec_load_pcm(a, slot, pcm, sample_count);
}
static inline uint32_t mp_audio_echo_copy_pcm(mp_audio_t *a, int slot,
                                              int16_t *dst, uint32_t cap_samples)
{
    return mosaico_audio_rec_copy_pcm(a, slot, dst, cap_samples);
}
static inline bool mp_audio_is_echo_recording(const mp_audio_t *a)
{
    return mosaico_audio_is_recording(a);
}
static inline bool mp_audio_echo_is_playing(mp_audio_t *a)
{
    return mosaico_audio_rec_is_playing(a);
}
static inline int mp_audio_echo_active_slot(mp_audio_t *a)
{
    return mosaico_audio_rec_active_slot(a);
}
static inline uint32_t mp_audio_echo_samples(mp_audio_t *a, int slot)
{
    return mosaico_audio_rec_samples(a, slot);
}
static inline float mp_audio_echo_play_pos(mp_audio_t *a)
{
    return mosaico_audio_rec_play_pos(a);
}
static inline float mp_audio_echo_rec_level(mp_audio_t *a)
{
    return mosaico_audio_rec_level(a);
}
static inline float mp_audio_echo_play_level(mp_audio_t *a, int slot)
{
    return mosaico_audio_rec_play_level(a, slot);
}

static inline void mp_audio_set_clip(mp_audio_t *a, const uint8_t *pcm, uint32_t samples)
{
    mosaico_audio_set_clip(a, pcm, samples);
}
static inline bool mp_audio_clip_level(mp_audio_t *a, uint16_t *mean)
{
    return mosaico_audio_clip_level(a, mean);
}

static inline bool mp_audio_stream_open(mp_audio_t *a, uint32_t cap_samples,
                                        uint32_t prebuf_samples)
{
    return mosaico_audio_stream_open(a, cap_samples, prebuf_samples);
}
static inline void mp_audio_stream_close(mp_audio_t *a) { mosaico_audio_stream_close(a); }
static inline void mp_audio_stream_set_paused(mp_audio_t *a, bool paused)
{
    mosaico_audio_stream_set_paused(a, paused);
}
static inline void mp_audio_stream_flush(mp_audio_t *a) { mosaico_audio_stream_flush(a); }
static inline size_t mp_audio_stream_write_resample(mp_audio_t *a, const int16_t *pcm,
                                                    size_t frames, uint32_t src_rate,
                                                    uint8_t channels)
{
    return mosaico_audio_stream_write_resample(a, pcm, frames, src_rate, channels);
}
static inline uint32_t mp_audio_stream_buffered(mp_audio_t *a)
{
    return mosaico_audio_stream_buffered(a);
}
static inline uint16_t mp_audio_stream_level(mp_audio_t *a)
{
    return mosaico_audio_stream_level(a);
}
static inline bool mp_audio_stream_is_playing(mp_audio_t *a)
{
    return mosaico_audio_stream_is_playing(a);
}

static inline bool mp_audio_render_frame(mp_audio_t *a, int16_t out[MP_AUDIO_FRAME_SAMPLES],
                                         float master_vol)
{
    return mosaico_audio_render_frame(a, out, master_vol);
}

#ifdef __cplusplus
}
#endif
