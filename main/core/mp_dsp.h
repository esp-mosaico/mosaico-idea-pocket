// SPDX-License-Identifier: Apache-2.0
/**
 * Real-time 16 kHz audio DSP engine (pure float, zero soft-float double):
 *  - 512-sample YIN pitch detector with parabolic interpolation (+/-1 cent)
 *  - 256-point radix-2 FFT + Hann window + A-weighting dB(A) (Fast/Slow)
 *  - 32-band spectrum, 64-petal bloom, 12-pitch chroma, onset/clap flux
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef ESP_PLATFORM
#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define MP_DSP_SAMPLE_RATE 16000u
#define MP_DSP_WIN_SIZE    512u
#define MP_DSP_FFT_SIZE    256u
#define MP_DSP_YIN_MAX_LAG 296u

typedef struct mp_dsp {
#ifdef ESP_PLATFORM
    portMUX_TYPE ring_lock;
#endif
    int16_t ring[MP_DSP_WIN_SIZE];
    uint16_t write_pos;
    uint32_t sample_seq;
    uint32_t last_analyzed_seq;
    bool last_analyzed_yin;
    bool active;

    /* Precomputed tables & PSRAM scratch buffers (keeps GSP task stack tiny) */
    float hann_win[MP_DSP_FFT_SIZE];
    float a_weight[MP_DSP_FFT_SIZE / 2];
    float work_x[MP_DSP_WIN_SIZE];
    float work_re[MP_DSP_FFT_SIZE];
    float work_im[MP_DSP_FFT_SIZE];
    float work_diff[MP_DSP_YIN_MAX_LAG];
    float work_cmnd[MP_DSP_YIN_MAX_LAG];

    /* Pitch detection (YIN) */
    float pitch_hz;
    float pitch_conf;      /* 0..1 */
    int8_t midi_note;      /* -1 if none, else 24..96 */
    float cents;           /* -50..+50 */
    uint16_t a4_hz;        /* 415..446 */

    /* Level & A-weighted dB */
    float rms_dbfs;        /* -96..0 */
    float db_fast;         /* approx dB(A) SPL reference (30..115) */
    float db_slow;
    float db_max;
    float db_avg;
    uint32_t db_avg_n;

    /* Spectrum & visualizers */
    float bands32[32];
    float peaks32[32];
    float chroma12[12];
    int16_t scope_wave[128];
    float onset_flux;
    float prev_mag[MP_DSP_FFT_SIZE / 2];
    bool clap_edge;
    uint32_t last_clap_seq;
} mp_dsp_t;

void mp_dsp_init(mp_dsp_t *d, uint16_t a4_hz);
void mp_dsp_reset_stats(mp_dsp_t *d);
/* Feed mono 16 kHz PCM samples (called from mic tap or synthetic simulator). */
void mp_dsp_feed(mp_dsp_t *d, const int16_t *pcm, size_t count);
/* Run FFT (+ optional YIN pitch) analysis on the latest 512 samples. */
void mp_dsp_analyze_ex(mp_dsp_t *d, bool run_yin);
void mp_dsp_analyze(mp_dsp_t *d);
/* Helper: format MIDI note name ("C4", "F#3", etc., sharp/flat selectable). */
void mp_dsp_midi_name(int midi, bool use_flat, char *out, size_t cap);
/* Helper: convert MIDI note to frequency given A4 reference. */
float mp_dsp_midi_to_hz(float midi, uint16_t a4_hz);

#ifdef __cplusplus
}
#endif
