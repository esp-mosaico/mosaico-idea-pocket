// SPDX-License-Identifier: Apache-2.0
/**
 * 16 kHz mono audio synthesizer, dual-layer ambient noise mixer, and Echo
 * 8-slot voice recorder/pitch-shifted player (pure float/int, zero double).
 * Outputs 320-sample (20 ms) frames for mosaico_board_product_audio_stream_*.
 */
#pragma once

#include "mp_app.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifndef __cplusplus
#include <stdatomic.h>
#define MP_AUDIO_ATOMIC_BOOL _Atomic bool
#else
#define MP_AUDIO_ATOMIC_BOOL bool
#endif

#ifdef ESP_PLATFORM
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define MP_AUDIO_RATE          16000u
#define MP_AUDIO_FRAME_SAMPLES 320u /* 20 ms */
#define MP_AUDIO_VOICES        6u

typedef enum {
    MP_WAVE_SINE = 0,
    MP_WAVE_TRI,
    MP_WAVE_SQUARE,
    MP_WAVE_ORGAN,
    MP_WAVE_STRINGS,
    MP_WAVE_PLUCK,     /* Karplus-Strong plucked string */
    MP_WAVE_BOWL,      /* Tibetan singing bowl inharmonic partials */
    MP_WAVE_CLICK,     /* Metronome / woodblock impulse */
} mp_wave_t;

typedef enum {
    MP_NOISE_WHITE = 0,
    MP_NOISE_PINK,
    MP_NOISE_BROWN,
    MP_NOISE_RAIN,
    MP_NOISE_OCEAN,
    MP_NOISE_COUNT
} mp_noise_kind_t;

typedef enum {
    MP_DRONE_TANPURA = 0,
    MP_DRONE_ORGAN,
    MP_DRONE_STRINGS,
    MP_DRONE_SINE,
} mp_drone_timbre_t;

typedef enum {
    MP_SFX_TAP = 0,
    MP_SFX_CLICK,
    MP_SFX_SUCCESS,
    MP_SFX_ERROR,
    MP_SFX_ALERT,
    MP_SFX_SHUTTER,
    MP_SFX_BEAT_ACCENT,
    MP_SFX_BEAT_NORMAL,
    MP_SFX_BEAT_SUB,
    MP_SFX_MOKUGYO,
    MP_SFX_POP,
    MP_SFX_SWITCH,
    MP_SFX_COIN,
} mp_sfx_t;

typedef struct {
    bool active;
    mp_wave_t wave;
    float freq_hz;
    float freq_end_hz;
    uint32_t phase;
    uint32_t phase2;
    uint32_t phase3;
    uint32_t age_samples;
    uint32_t dur_samples;
    float gain;
    /* Compact Karplus-Strong delay line (max lag 256 => >= 62.5 Hz) */
    float ks_buf[256];
    uint16_t ks_len;
    uint16_t ks_pos;
} mp_voice_t;

typedef struct mp_audio {
#ifdef ESP_PLATFORM
    StaticSemaphore_t lock_buf;
    SemaphoreHandle_t lock;
#endif
    mp_voice_t voices[MP_AUDIO_VOICES];
    uint32_t rng;

    /* Continuous Drone */
    bool drone_on;
    mp_drone_timbre_t drone_timbre;
    float drone_root_hz;
    float drone_env;
    uint32_t drone_phase[4];
    float drone_pluck_boost[4];

    /* Continuous Morse key sidetone (700 Hz raised cosine) */
    bool morse_key_down;
    float morse_env;
    uint32_t morse_phase;

    /* Dual-layer ambient noise */
    bool noise_on;
    mp_noise_kind_t noise_a;
    mp_noise_kind_t noise_b;
    float noise_gain_a;
    float noise_gain_b;
    float noise_master; /* 0..1 sleep fade */
    float pink_b[7];
    float brown_state;
    float ocean_lfo_phase[2];
    float rain_drop_env[2];
    uint32_t rain_drop_phase[2];

    /* Singing bowl continuous rub resonance */
    float bowl_rub_energy;
    uint32_t bowl_phase[3];

    /* Echo voice recording & playback (PSRAM-backed when active, up to 10s/slot in RAM) */
    bool echo_recording;
    MP_AUDIO_ATOMIC_BOOL echo_recording_atomic;
    bool echo_playing;
    int8_t echo_active_slot;
    uint8_t echo_pitch_mode; /* 0=normal, 1=chipmunk 1.35x, 2=radio 0.78x */
    int16_t *echo_buf[MP_ECHO_SLOTS];
    uint32_t echo_len[MP_ECHO_SLOTS];
    uint32_t echo_cap_samples;
    float echo_play_pos;
    float echo_rec_level;
    const uint8_t *clip_pcm;
    uint32_t clip_remaining;
    uint16_t clip_level;
} mp_audio_t;

void mp_audio_init(mp_audio_t *a);
void mp_audio_deinit(mp_audio_t *a);
void mp_audio_note(mp_audio_t *a, mp_wave_t wave, float hz, float end_hz, uint16_t dur_ms, float gain);
void mp_audio_sfx(mp_audio_t *a, mp_sfx_t sfx);
void mp_audio_set_drone(mp_audio_t *a, bool on, float root_hz, mp_drone_timbre_t timbre);
void mp_audio_pluck_drone_string(mp_audio_t *a, int str_idx);
void mp_audio_set_morse_key(mp_audio_t *a, bool down);
void mp_audio_set_bowl_rub(mp_audio_t *a, float energy);
void mp_audio_set_noise(mp_audio_t *a, bool on, mp_noise_kind_t a_kind, uint8_t mix_a,
                        mp_noise_kind_t b_kind, uint8_t mix_b, float fade_scale);

/* Echo recording/playback */
bool mp_audio_echo_rec_start(mp_audio_t *a, int slot);
uint32_t mp_audio_echo_rec_stop(mp_audio_t *a); /* returns duration_ds */
void mp_audio_echo_feed_mic(mp_audio_t *a, const int16_t *pcm, size_t count);
bool mp_audio_echo_play(mp_audio_t *a, int slot, uint8_t pitch_mode);
void mp_audio_echo_stop(mp_audio_t *a);
void mp_audio_echo_delete(mp_audio_t *a, int slot);
bool mp_audio_echo_load_pcm(mp_audio_t *a, int slot, const int16_t *pcm, uint32_t sample_count);
uint32_t mp_audio_echo_copy_pcm(mp_audio_t *a, int slot, int16_t *dst, uint32_t cap_samples);
bool mp_audio_is_echo_recording(const mp_audio_t *a);

/* The PCM is an immutable 16 kHz mono PCM16LE asset. Pass NULL to stop. */
void mp_audio_set_clip(mp_audio_t *a, const uint8_t *pcm, uint32_t samples);
bool mp_audio_clip_level(mp_audio_t *a, uint16_t *mean);

/* Render one 20ms (320-sample) mono PCM frame. Returns true if non-silent. */
bool mp_audio_render_frame(mp_audio_t *a, int16_t out[MP_AUDIO_FRAME_SAMPLES], float master_vol);

#ifdef __cplusplus
}
#endif
