// SPDX-License-Identifier: Apache-2.0
#include "mp_audio.h"
#include "mp_gfx.h"

#include <stdlib.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
static void *audio_psram_alloc(size_t n) { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); }
static void audio_psram_free(void *p) { heap_caps_free(p); }
#define AUDIO_LOCK(a)     do { if ((a)->lock) (void)xSemaphoreTake((a)->lock, portMAX_DELAY); } while (0)
#define AUDIO_TRYLOCK(a)  ((a)->lock ? (xSemaphoreTake((a)->lock, 0) == pdTRUE) : true)
#define AUDIO_UNLOCK(a)   do { if ((a)->lock) (void)xSemaphoreGive((a)->lock); } while (0)
#else
static void *audio_psram_alloc(size_t n) { return malloc(n); }
static void audio_psram_free(void *p) { free(p); }
#define AUDIO_LOCK(a)     ((void)(a))
#define AUDIO_TRYLOCK(a)  (true)
#define AUDIO_UNLOCK(a)   ((void)(a))
#endif

/* Echo mic-path 120 Hz 1st-order HPF + smooth soft noise-gate state
 * (zero heap, pure float, reset on init and rec_start under AUDIO_LOCK). */
static float s_echo_hpf_x1;
static float s_echo_hpf_y1;
static float s_echo_gate_env;
static float s_echo_gate_gain;

static void echo_mic_dsp_reset(void)
{
    s_echo_hpf_x1 = 0.0f;
    s_echo_hpf_y1 = 0.0f;
    s_echo_gate_env = 0.0f;
    s_echo_gate_gain = 0.25f;
}

static inline uint32_t xorshift32(uint32_t *s)
{
    uint32_t x = *s;
    if (x == 0u) x = 0x9E3779B9u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *s = x;
    return x;
}

static inline float rand_signed(uint32_t *s)
{
    return (float)((int32_t)xorshift32(s)) * (1.0f / 2147483648.0f);
}

static inline uint32_t hz_to_step(float hz)
{
    if (!(hz >= 1.0f)) hz = 1.0f;
    if (hz > 7500.0f) hz = 7500.0f;
    return (uint32_t)(hz * (4294967296.0f / (float)MP_AUDIO_RATE));
}

static inline float phase_sin(uint32_t p)
{
    return mp_sinf((float)(p >> 20) * (6.28318531f / 4096.0f));
}

void mp_audio_init(mp_audio_t *a)
{
    if (!a) return;
    memset(a, 0, sizeof(*a));
#ifdef ESP_PLATFORM
    a->lock = xSemaphoreCreateMutexStatic(&a->lock_buf);
#endif
    a->rng = 0xC0FFEE42u;
    a->drone_root_hz = 130.81f; /* C3 */
    a->noise_master = 1.0f;
    a->echo_active_slot = -1;
    atomic_init(&a->echo_recording_atomic, false);
    a->echo_cap_samples = MP_AUDIO_RATE * 10u; /* 10s * 32 KB/s = 320 KB PSRAM per used slot */
    echo_mic_dsp_reset();
}

void mp_audio_deinit(mp_audio_t *a)
{
    if (!a) return;
    int16_t *to_free[MP_ECHO_SLOTS];
    atomic_store_explicit(&a->echo_recording_atomic, false, memory_order_release);
    AUDIO_LOCK(a);
    a->echo_recording = false;
    a->echo_playing = false;
    a->echo_active_slot = -1;
    for (int i = 0; i < MP_ECHO_SLOTS; ++i) {
        to_free[i] = a->echo_buf[i];
        a->echo_buf[i] = NULL;
        a->echo_len[i] = 0;
    }
    AUDIO_UNLOCK(a);
    for (int i = 0; i < MP_ECHO_SLOTS; ++i) {
        if (to_free[i]) audio_psram_free(to_free[i]);
    }
}

void mp_audio_note(mp_audio_t *a, mp_wave_t wave, float hz, float end_hz, uint16_t dur_ms, float gain)
{
    if (!a || dur_ms == 0u) return;
    AUDIO_LOCK(a);
    int slot = 0;
    uint32_t oldest = 0;
    for (int i = 0; i < (int)MP_AUDIO_VOICES; ++i) {
        if (!a->voices[i].active) { slot = i; break; }
        if (a->voices[i].age_samples >= oldest) { oldest = a->voices[i].age_samples; slot = i; }
    }
    mp_voice_t *v = &a->voices[slot];
    memset(v, 0, sizeof(*v));
    v->active = true;
    v->wave = wave;
    v->freq_hz = hz;
    v->freq_end_hz = (end_hz > 0.0f) ? end_hz : hz;
    v->dur_samples = ((uint32_t)dur_ms * MP_AUDIO_RATE) / 1000u;
    if (v->dur_samples < 32u) v->dur_samples = 32u;
    v->gain = mp_clampf(gain, 0.0f, 1.0f);

    if (wave == MP_WAVE_PLUCK) {
        int len = (int)((float)MP_AUDIO_RATE / (hz > 65.0f ? hz : 65.0f));
        if (len < 16) len = 16;
        if (len > 255) len = 255;
        v->ks_len = (uint16_t)len;
        for (int i = 0; i < len; ++i) v->ks_buf[i] = rand_signed(&a->rng);
    }
    AUDIO_UNLOCK(a);
}

void mp_audio_sfx(mp_audio_t *a, mp_sfx_t sfx)
{
    if (!a) return;
    switch (sfx) {
    case MP_SFX_TAP:         mp_audio_note(a, MP_WAVE_TRI, 420.0f, 520.0f, 28, 0.25f); break;
    case MP_SFX_CLICK:       mp_audio_note(a, MP_WAVE_CLICK, 900.0f, 450.0f, 18, 0.42f); break;
    case MP_SFX_SUCCESS:
        mp_audio_note(a, MP_WAVE_SINE, 523.25f, 523.25f, 110, 0.35f);
        mp_audio_note(a, MP_WAVE_SINE, 659.25f, 783.99f, 180, 0.35f);
        break;
    case MP_SFX_ERROR:       mp_audio_note(a, MP_WAVE_SQUARE, 210.0f, 130.0f, 95, 0.22f); break;
    case MP_SFX_ALERT:
        mp_audio_note(a, MP_WAVE_BOWL, 660.0f, 660.0f, 550, 0.48f);
        mp_audio_note(a, MP_WAVE_SINE, 990.0f, 990.0f, 380, 0.28f);
        break;
    case MP_SFX_SHUTTER:     mp_audio_note(a, MP_WAVE_CLICK, 1600.0f, 280.0f, 40, 0.55f); break;
    case MP_SFX_BEAT_ACCENT: mp_audio_note(a, MP_WAVE_CLICK, 1320.0f, 880.0f, 26, 0.65f); break;
    case MP_SFX_BEAT_NORMAL: mp_audio_note(a, MP_WAVE_CLICK, 880.0f, 620.0f, 22, 0.48f); break;
    case MP_SFX_BEAT_SUB:    mp_audio_note(a, MP_WAVE_CLICK, 620.0f, 480.0f, 14, 0.28f); break;
    case MP_SFX_MOKUGYO:     mp_audio_note(a, MP_WAVE_SINE, 560.0f, 410.0f, 75, 0.55f); break;
    case MP_SFX_POP:         mp_audio_note(a, MP_WAVE_SINE, 320.0f, 980.0f, 42, 0.45f); break;
    case MP_SFX_SWITCH:      mp_audio_note(a, MP_WAVE_CLICK, 1150.0f, 700.0f, 16, 0.48f); break;
    case MP_SFX_COIN:        mp_audio_note(a, MP_WAVE_SINE, 1567.98f, 2093.0f, 160, 0.35f); break;
    }
}

void mp_audio_set_drone(mp_audio_t *a, bool on, float root_hz, mp_drone_timbre_t timbre)
{
    if (!a) return;
    AUDIO_LOCK(a);
    a->drone_on = on;
    if (root_hz >= 55.0f && root_hz <= 880.0f) a->drone_root_hz = root_hz;
    a->drone_timbre = timbre;
    AUDIO_UNLOCK(a);
}

void mp_audio_pluck_drone_string(mp_audio_t *a, int str_idx)
{
    if (!a || str_idx < 0 || str_idx >= 4) return;
    AUDIO_LOCK(a);
    a->drone_pluck_boost[str_idx] = 1.0f;
    AUDIO_UNLOCK(a);
}

void mp_audio_set_morse_key(mp_audio_t *a, bool down)
{
    if (!a) return;
    AUDIO_LOCK(a);
    a->morse_key_down = down;
    AUDIO_UNLOCK(a);
}

void mp_audio_set_bowl_rub(mp_audio_t *a, float energy)
{
    if (!a) return;
    AUDIO_LOCK(a);
    a->bowl_rub_energy = mp_clampf(energy, 0.0f, 1.0f);
    AUDIO_UNLOCK(a);
}

void mp_audio_set_noise(mp_audio_t *a, bool on, mp_noise_kind_t a_kind, uint8_t mix_a,
                        mp_noise_kind_t b_kind, uint8_t mix_b, float fade_scale)
{
    if (!a) return;
    AUDIO_LOCK(a);
    a->noise_on = on;
    a->noise_a = a_kind;
    a->noise_b = b_kind;
    a->noise_gain_a = (float)mix_a * 0.01f;
    a->noise_gain_b = (float)mix_b * 0.01f;
    a->noise_master = mp_clampf(fade_scale, 0.0f, 1.0f);
    AUDIO_UNLOCK(a);
}

bool mp_audio_echo_rec_start(mp_audio_t *a, int slot)
{
    if (!a || slot < 0 || slot >= MP_ECHO_SLOTS) return false;
    int16_t *fresh = NULL;
    AUDIO_LOCK(a);
    bool need_alloc = (a->echo_buf[slot] == NULL);
    uint32_t cap = a->echo_cap_samples;
    AUDIO_UNLOCK(a);

    if (need_alloc) {
        fresh = (int16_t *)audio_psram_alloc(cap * sizeof(int16_t));
        if (!fresh) return false;
    }

    AUDIO_LOCK(a);
    if (!a->echo_buf[slot]) {
        a->echo_buf[slot] = fresh;
        fresh = NULL;
    }
    a->echo_playing = false;
    a->echo_len[slot] = 0;
    a->echo_active_slot = (int8_t)slot;
    echo_mic_dsp_reset();
    a->echo_recording = true;
    atomic_store_explicit(&a->echo_recording_atomic, true, memory_order_release);
    a->echo_rec_level = 0.0f;
    AUDIO_UNLOCK(a);

    if (fresh) audio_psram_free(fresh);
    return true;
}

uint32_t mp_audio_echo_rec_stop(mp_audio_t *a)
{
    if (!a) return 0u;
    atomic_store_explicit(&a->echo_recording_atomic, false, memory_order_release);
    AUDIO_LOCK(a);
    a->echo_recording = false;
    int slot = a->echo_active_slot;
    uint32_t ds = (slot >= 0 && slot < MP_ECHO_SLOTS) ? ((a->echo_len[slot] * 10u) / MP_AUDIO_RATE) : 0u;
    AUDIO_UNLOCK(a);
    return ds;
}

bool mp_audio_is_echo_recording(const mp_audio_t *a)
{
    if (!a) return false;
    return atomic_load_explicit(&a->echo_recording_atomic, memory_order_acquire);
}

void mp_audio_echo_feed_mic(mp_audio_t *a, const int16_t *pcm, size_t count)
{
    if (!a || !pcm || count == 0u) return;
    /* Lock-free fast-path: mic_tap_cb runs on high-priority AFE task and MUST NEVER block */
    if (!atomic_load_explicit(&a->echo_recording_atomic, memory_order_acquire)) return;
    if (!AUDIO_TRYLOCK(a)) return;
    if (!a->echo_recording) { AUDIO_UNLOCK(a); return; }
    int slot = a->echo_active_slot;
    if (slot < 0 || slot >= MP_ECHO_SLOTS || !a->echo_buf[slot]) { AUDIO_UNLOCK(a); return; }
    uint32_t len = a->echo_len[slot];
    uint32_t peak = 0;
    for (size_t i = 0; i < count && len < a->echo_cap_samples; ++i) {
        /* 1st-order 120 Hz HPF / DC-blocker + smooth soft noise gate (-12 dB below ~260 LSB). */
        float x = (float)pcm[i];
        float y = x - s_echo_hpf_x1 + 0.953f * s_echo_hpf_y1;
        s_echo_hpf_x1 = x;
        s_echo_hpf_y1 = y;

        float abs_y = (y < 0.0f) ? -y : y;
        float env_alpha = (abs_y > s_echo_gate_env) ? 0.03f : 0.00125f;
        s_echo_gate_env += (abs_y - s_echo_gate_env) * env_alpha;

        float target_gain;
        if (s_echo_gate_env <= 180.0f) {
            target_gain = 0.25f; /* -12 dB attenuation for quiet hiss */
        } else if (s_echo_gate_env >= 340.0f) {
            target_gain = 1.0f;
        } else {
            target_gain = 0.25f + 0.75f * ((s_echo_gate_env - 180.0f) * (1.0f / 160.0f));
        }
        float gain_alpha = (target_gain > s_echo_gate_gain) ? 0.04f : 0.002f;
        s_echo_gate_gain += (target_gain - s_echo_gate_gain) * gain_alpha;

        float gated = mp_clampf(y * s_echo_gate_gain, -32767.0f, 32767.0f);
        int16_t s = (int16_t)gated;
        a->echo_buf[slot][len++] = s;
        uint32_t ab = (uint32_t)(s < 0 ? -(int32_t)s : (int32_t)s);
        if (ab > peak) peak = ab;
    }
    a->echo_len[slot] = len;
    a->echo_rec_level = mp_clampf((float)peak * (1.0f / 20000.0f), 0.0f, 1.0f);
    if (len >= a->echo_cap_samples) {
        a->echo_recording = false;
        atomic_store_explicit(&a->echo_recording_atomic, false, memory_order_release);
    }
    AUDIO_UNLOCK(a);
}

bool mp_audio_echo_play(mp_audio_t *a, int slot, uint8_t pitch_mode)
{
    if (!a || slot < 0 || slot >= MP_ECHO_SLOTS) return false;
    atomic_store_explicit(&a->echo_recording_atomic, false, memory_order_release);
    AUDIO_LOCK(a);
    if (!a->echo_buf[slot] || a->echo_len[slot] == 0u) {
        AUDIO_UNLOCK(a);
        return false;
    }
    a->echo_recording = false;
    a->echo_active_slot = (int8_t)slot;
    a->echo_pitch_mode = pitch_mode % 3u;
    a->echo_play_pos = 0.0f;
    a->echo_playing = true;
    AUDIO_UNLOCK(a);
    return true;
}

void mp_audio_echo_stop(mp_audio_t *a)
{
    if (!a) return;
    atomic_store_explicit(&a->echo_recording_atomic, false, memory_order_release);
    AUDIO_LOCK(a);
    a->echo_playing = false;
    a->echo_recording = false;
    AUDIO_UNLOCK(a);
}

void mp_audio_echo_delete(mp_audio_t *a, int slot)
{
    if (!a || slot < 0 || slot >= MP_ECHO_SLOTS) return;
    AUDIO_LOCK(a);
    if (a->echo_active_slot == slot) {
        a->echo_playing = false;
        a->echo_recording = false;
        atomic_store_explicit(&a->echo_recording_atomic, false, memory_order_release);
    }
    a->echo_len[slot] = 0;
    AUDIO_UNLOCK(a);
}

bool mp_audio_echo_load_pcm(mp_audio_t *a, int slot, const int16_t *pcm, uint32_t sample_count)
{
    if (!a || slot < 0 || slot >= MP_ECHO_SLOTS || !pcm || sample_count == 0u) return false;
    int16_t *fresh = NULL;
    AUDIO_LOCK(a);
    bool need_alloc = (a->echo_buf[slot] == NULL);
    uint32_t cap = a->echo_cap_samples;
    AUDIO_UNLOCK(a);

    if (need_alloc) {
        fresh = (int16_t *)audio_psram_alloc(cap * sizeof(int16_t));
        if (!fresh) return false;
    }

    AUDIO_LOCK(a);
    if (!a->echo_buf[slot]) {
        a->echo_buf[slot] = fresh;
        fresh = NULL;
    }
    uint32_t n = sample_count;
    if (n > a->echo_cap_samples) n = a->echo_cap_samples;
    memcpy(a->echo_buf[slot], pcm, (size_t)n * sizeof(int16_t));
    a->echo_len[slot] = n;
    AUDIO_UNLOCK(a);

    if (fresh) audio_psram_free(fresh);
    return true;
}

uint32_t mp_audio_echo_copy_pcm(mp_audio_t *a, int slot, int16_t *dst, uint32_t cap_samples)
{
    if (!a || slot < 0 || slot >= MP_ECHO_SLOTS || !dst || cap_samples == 0u) return 0u;
    AUDIO_LOCK(a);
    uint32_t n = 0u;
    if (a->echo_buf[slot] && a->echo_len[slot] > 0u) {
        n = a->echo_len[slot];
        if (n > cap_samples) n = cap_samples;
        memcpy(dst, a->echo_buf[slot], (size_t)n * sizeof(int16_t));
    }
    AUDIO_UNLOCK(a);
    return n;
}

static float synth_noise_kind(mp_audio_t *a, int layer, mp_noise_kind_t k, float w, float pink, float brown)
{
    switch (k) {
    case MP_NOISE_WHITE: return w * 0.28f;
    case MP_NOISE_PINK:  return pink * 0.42f;
    case MP_NOISE_BROWN: return brown * 0.65f;
    case MP_NOISE_RAIN: {
        if ((xorshift32(&a->rng) & 0x3FFu) == 0u) a->rain_drop_env[layer] = 0.35f;
        float drop = a->rain_drop_env[layer] * phase_sin(a->rain_drop_phase[layer]);
        a->rain_drop_phase[layer] += hz_to_step(layer ? 2120.0f : 1850.0f);
        a->rain_drop_env[layer] *= 0.985f;
        return pink * 0.35f + drop;
    }
    case MP_NOISE_OCEAN: {
        a->ocean_lfo_phase[layer] += layer ? 0.000053f : 0.000045f;
        if (a->ocean_lfo_phase[layer] >= 6.283185f) a->ocean_lfo_phase[layer] -= 6.283185f;
        float wave = 0.55f + 0.45f * mp_sinf(a->ocean_lfo_phase[layer]);
        return (brown * 0.55f + pink * 0.25f) * wave;
    }
    default: return 0.0f;
    }
}

void mp_audio_set_clip(mp_audio_t *a, const uint8_t *pcm, uint32_t samples)
{
    if (!a) return;
    AUDIO_LOCK(a);
    a->clip_pcm = pcm;
    a->clip_remaining = pcm ? samples : 0;
    a->clip_level = 0;
    AUDIO_UNLOCK(a);
}

bool mp_audio_clip_level(mp_audio_t *a, uint16_t *mean)
{
    if (!a || !mean) return false;
    AUDIO_LOCK(a);
    *mean = a->clip_level;
    bool playing = a->clip_remaining != 0;
    AUDIO_UNLOCK(a);
    return playing;
}

bool mp_audio_render_frame(mp_audio_t *a, int16_t out[MP_AUDIO_FRAME_SAMPLES], float master_vol)
{
    if (!a || !out) return false;
    AUDIO_LOCK(a);
    bool any_active = a->clip_remaining || a->noise_on || a->drone_on || a->drone_env > 0.001f ||
                      a->morse_key_down || a->morse_env > 0.001f ||
                      a->bowl_rub_energy > 0.002f || a->echo_playing;
    if (!any_active) {
        for (unsigned i = 0; i < MP_AUDIO_VOICES; ++i) {
            if (a->voices[i].active) { any_active = true; break; }
        }
    }
    float vol = mp_clampf(master_vol, 0.0f, 1.0f);
    if (!any_active || (vol <= 0.0005f && !a->echo_playing)) {
        AUDIO_UNLOCK(a);
        memset(out, 0, MP_AUDIO_FRAME_SAMPLES * sizeof(int16_t));
        return false;
    }
    uint32_t clip_sum = 0;
    uint32_t drone_steps[4] = {
        hz_to_step(a->drone_root_hz),
        hz_to_step(a->drone_root_hz * 1.5f),     /* 5th */
        hz_to_step(a->drone_root_hz * 2.0f),     /* Octave */
        hz_to_step(a->drone_root_hz * 3.0f),     /* 12th */
    };
    uint32_t morse_step = hz_to_step(700.0f);

    for (unsigned n = 0; n < MP_AUDIO_FRAME_SAMPLES; ++n) {
        float mix = 0.0f;

        /* 1. Polyphonic voices */
        for (unsigned i = 0; i < MP_AUDIO_VOICES; ++i) {
            mp_voice_t *v = &a->voices[i];
            if (!v->active) continue;
            if (v->age_samples >= v->dur_samples) { v->active = false; continue; }
            float t = (float)v->age_samples / (float)v->dur_samples;
            float hz = v->freq_hz + (v->freq_end_hz - v->freq_hz) * t;
            float env = 1.0f;
            if (v->age_samples < 80u) env = (float)v->age_samples * (1.0f / 80.0f);
            float rem = (float)(v->dur_samples - v->age_samples);
            if (rem < 240.0f) {
                float tail = rem * (1.0f / 240.0f);
                if (tail < env) env = tail;
            }
            float sample = 0.0f;
            if (v->wave == MP_WAVE_PLUCK) {
                uint16_t p0 = v->ks_pos;
                uint16_t p1 = (uint16_t)((p0 + 1u) % v->ks_len);
                sample = v->ks_buf[p0];
                v->ks_buf[p0] = 0.498f * (v->ks_buf[p0] + v->ks_buf[p1]);
                v->ks_pos = p1;
                /* Preserve tail fade-out while keeping crisp pluck attack */
                if (v->age_samples < 80u) env = 1.0f;
            } else {
                v->phase += hz_to_step(hz);
                switch (v->wave) {
                case MP_WAVE_SINE:
                    sample = phase_sin(v->phase);
                    break;
                case MP_WAVE_TRI: {
                    float r = (float)(v->phase >> 16) * (1.0f / 65536.0f);
                    sample = (r < 0.5f) ? (4.0f * r - 1.0f) : (3.0f - 4.0f * r);
                    break;
                }
                case MP_WAVE_SQUARE:
                    sample = (v->phase & 0x80000000u) ? 0.65f : -0.65f;
                    break;
                case MP_WAVE_ORGAN:
                    sample = 0.55f * phase_sin(v->phase) +
                             0.28f * phase_sin(v->phase * 2u) +
                             0.14f * phase_sin(v->phase * 3u);
                    break;
                case MP_WAVE_STRINGS:
                    sample = 0.60f * phase_sin(v->phase) +
                             0.25f * phase_sin(v->phase * 2u + 0x10000000u) +
                             0.15f * phase_sin(v->phase * 3u);
                    break;
                case MP_WAVE_BOWL: {
                    v->phase2 += hz_to_step(hz * 2.756f);
                    v->phase3 += hz_to_step(hz * 5.404f);
                    float decay = 1.0f - t;
                    decay *= decay;
                    sample = (0.60f * phase_sin(v->phase) +
                              0.26f * phase_sin(v->phase2) +
                              0.14f * phase_sin(v->phase3)) * decay;
                    env = 1.0f;
                    break;
                }
                case MP_WAVE_CLICK: {
                    float decay = 1.0f - t;
                    decay = decay * decay * decay;
                    sample = (0.7f * phase_sin(v->phase) + 0.3f * rand_signed(&a->rng)) * decay;
                    env = 1.0f;
                    break;
                }
                default: break;
                }
            }
            mix += sample * env * v->gain;
            v->age_samples++;
        }

        /* 2. Continuous Drone (zero-click smooth fade) */
        float drone_tgt = a->drone_on ? 1.0f : 0.0f;
        a->drone_env += (drone_tgt - a->drone_env) * 0.0025f;
        if (a->drone_env > 0.0005f) {
            float d = 0.0f;
            for (int k = 0; k < 4; ++k) {
                a->drone_phase[k] += drone_steps[k];
                float boost = 1.0f + a->drone_pluck_boost[k] * 1.4f;
                a->drone_pluck_boost[k] *= 0.9994f;
                float s = phase_sin(a->drone_phase[k]);
                if (a->drone_timbre == MP_DRONE_TANPURA) {
                    s = 0.6f * s + 0.25f * phase_sin(a->drone_phase[k] * 2u) +
                        0.15f * phase_sin(a->drone_phase[k] * 4u);
                } else if (a->drone_timbre == MP_DRONE_ORGAN) {
                    s = 0.65f * s + 0.35f * phase_sin(a->drone_phase[k] * 2u);
                } else if (a->drone_timbre == MP_DRONE_STRINGS) {
                    s = 0.7f * s + 0.3f * phase_sin(a->drone_phase[k] * 3u);
                }
                float w = (k == 0) ? 0.40f : ((k == 1) ? 0.25f : ((k == 2) ? 0.22f : 0.13f));
                d += s * w * boost;
            }
            mix += d * a->drone_env * 0.42f;
        }

        /* 3. Singing Bowl Rub */
        if (a->bowl_rub_energy > 0.002f) {
            a->bowl_phase[0] += hz_to_step(256.0f);
            a->bowl_phase[1] += hz_to_step(705.5f);
            a->bowl_phase[2] += hz_to_step(1382.0f);
            float b = 0.6f * phase_sin(a->bowl_phase[0]) +
                      0.28f * phase_sin(a->bowl_phase[1]) +
                      0.12f * phase_sin(a->bowl_phase[2]);
            mix += b * a->bowl_rub_energy * 0.45f;
            a->bowl_rub_energy *= 0.9995f;
        }

        /* 4. Morse 700 Hz raised-cosine sidetone */
        float mtgt = a->morse_key_down ? 1.0f : 0.0f;
        a->morse_env += (mtgt - a->morse_env) * 0.03f;
        if (a->morse_env > 0.001f) {
            a->morse_phase += morse_step;
            mix += phase_sin(a->morse_phase) * a->morse_env * 0.42f;
        }

        /* 5. Dual-layer procedural ambient noise */
        if (a->noise_on && a->noise_master > 0.001f) {
            float w = rand_signed(&a->rng);
            /* Paul Kellet 7-pole pink noise approximation */
            a->pink_b[0] = 0.99886f * a->pink_b[0] + w * 0.0555179f;
            a->pink_b[1] = 0.99332f * a->pink_b[1] + w * 0.0750759f;
            a->pink_b[2] = 0.96900f * a->pink_b[2] + w * 0.1538520f;
            a->pink_b[3] = 0.86650f * a->pink_b[3] + w * 0.3104856f;
            a->pink_b[4] = 0.55000f * a->pink_b[4] + w * 0.5329522f;
            a->pink_b[5] = -0.7616f * a->pink_b[5] - w * 0.0168980f;
            float pink = (a->pink_b[0] + a->pink_b[1] + a->pink_b[2] + a->pink_b[3] +
                          a->pink_b[4] + a->pink_b[5] + a->pink_b[6] + w * 0.5362f) * 0.11f;
            a->pink_b[6] = w * 0.115926f;
            a->brown_state = mp_clampf(a->brown_state * 0.985f + w * 0.06f, -1.0f, 1.0f);

            float na = synth_noise_kind(a, 0, a->noise_a, w, pink, a->brown_state) * a->noise_gain_a;
            float nb = synth_noise_kind(a, 1, a->noise_b, w, pink, a->brown_state) * a->noise_gain_b;
            mix += (na + nb) * a->noise_master;
        }

        /* 6. Echo voice playback with optional pitch shift */
        if (a->echo_playing && a->echo_active_slot >= 0 && a->echo_active_slot < MP_ECHO_SLOTS) {
            int s = a->echo_active_slot;
            uint32_t len = a->echo_len[s];
            uint32_t idx = (uint32_t)a->echo_play_pos;
            if (idx + 1u >= len || !a->echo_buf[s]) {
                a->echo_playing = false;
            } else {
                float frac = a->echo_play_pos - (float)idx;
                float s0 = (float)a->echo_buf[s][idx];
                float s1 = (float)a->echo_buf[s][idx + 1u];
                /* 16 ms (256-sample) linear fade-in & fade-out window to prevent clicks. */
                float fade = 1.0f;
                if (a->echo_play_pos < 256.0f) {
                    fade = a->echo_play_pos * (1.0f / 256.0f);
                }
                float rem = (float)(len - 1u) - a->echo_play_pos;
                if (rem < 256.0f) {
                    float tail = (rem > 0.0f) ? (rem * (1.0f / 256.0f)) : 0.0f;
                    if (tail < fade) fade = tail;
                }
                mix += (s0 + (s1 - s0) * frac) * (1.0f / 32768.0f) * 0.95f * fade;
                float rate = (a->echo_pitch_mode == 1u) ? 1.35f : ((a->echo_pitch_mode == 2u) ? 0.78f : 1.0f);
                a->echo_play_pos += rate;
            }
        }

        if (a->clip_remaining) {
            int16_t sample;
            memcpy(&sample, a->clip_pcm, sizeof(sample));
            a->clip_pcm += 2;
            if (!--a->clip_remaining) a->clip_pcm = NULL;
            clip_sum += (uint32_t)abs((int)sample);
            mix += sample * (1.f/32768.f);
        }
        mix = mp_clampf(mix * vol, -0.98f, 0.98f);
        out[n] = (int16_t)(mix * 32767.0f);
    }
    a->clip_level = (uint16_t)(clip_sum / MP_AUDIO_FRAME_SAMPLES);
    AUDIO_UNLOCK(a);
    return vol > 0.0005f;
}
