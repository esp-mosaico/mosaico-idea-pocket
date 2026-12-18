// SPDX-License-Identifier: Apache-2.0
/**
 * Thin compatibility wrapper forwarding to SDK `mosaico_dsp.h`
 * (`components/mosaico_dsp`).
 */
#pragma once

#include "mosaico_dsp.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MP_DSP_SAMPLE_RATE MOSAICO_DSP_SAMPLE_RATE
#define MP_DSP_WIN_SIZE    MOSAICO_DSP_WIN_SIZE
#define MP_DSP_FFT_SIZE    MOSAICO_DSP_FFT_SIZE
#define MP_DSP_YIN_MAX_LAG MOSAICO_DSP_YIN_MAX_LAG

typedef mosaico_dsp_t mp_dsp_t;

static inline void mp_dsp_init(mp_dsp_t *d, uint16_t a4_hz) { mosaico_dsp_init(d, a4_hz); }
static inline void mp_dsp_reset_stats(mp_dsp_t *d) { mosaico_dsp_reset_stats(d); }
static inline void mp_dsp_feed(mp_dsp_t *d, const int16_t *pcm, size_t count)
{
    mosaico_dsp_feed(d, pcm, count);
}
static inline void mp_dsp_analyze_ex(mp_dsp_t *d, bool run_yin)
{
    mosaico_dsp_analyze_ex(d, run_yin);
}
static inline void mp_dsp_analyze(mp_dsp_t *d) { mosaico_dsp_analyze(d); }
static inline void mp_dsp_midi_name(int midi, bool use_flat, char *out, size_t cap)
{
    mosaico_dsp_midi_name(midi, use_flat, out, cap);
}
static inline float mp_dsp_midi_to_hz(float midi, uint16_t a4_hz)
{
    return mosaico_dsp_midi_to_hz(midi, a4_hz);
}

#ifdef __cplusplus
}
#endif
