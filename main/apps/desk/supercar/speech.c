// SPDX-License-Identifier: Apache-2.0
#include "app_private.h"
#include "mp_shell.h"
#include "mp_assets.h"
#include <math.h>
#include <stdatomic.h>
#ifdef ESP_PLATFORM
#ifndef LOG_LOCAL_LEVEL
#define LOG_LOCAL_LEVEL ESP_LOG_INFO
#endif
#include "esp_log.h"
#include "esp_timer.h"
#if CONFIG_MOSAICO_WAKE_PASSIVE_FOLLOWUP_ENABLE
#include "mosaico_wake_followup_gate.h"
#endif
#endif

enum { LISTENING = 4, THINKING = 5, SPEAKING = 6, WAKE = 10, GREETING = 11 };
enum { METER_ARMED = 1, TIME_MASK = 0x7fffff };

/* Atomic words cross the audio/UI boundary. No retained audio or pointers into
 * the foreground arena. Zero disables measurement; quiet_wait is separate so
 * playback PCM samples cannot race with follow-up calibration status. */
static _Atomic uint32_t meter;
static _Atomic bool quiet_wait;

#if defined(ESP_PLATFORM) && CONFIG_MOSAICO_WAKE_PASSIVE_FOLLOWUP_ENABLE
/* The board owns capture, echo rejection, voice detection and deadlines.
 * Only the robot session trims the follow-up gate for short replies while
 * rejecting brief breaths/clicks that would trigger a 6 s no-receipt close.
 * Use the actual gate prototype so a framework ABI change fails the build. */
extern __typeof__(mosaico_wake_followup_gate_arm) __real_mosaico_wake_followup_gate_arm;
extern __typeof__(mosaico_wake_followup_gate_process) __real_mosaico_wake_followup_gate_process;
static uint32_t gate_ceiling_cfg = 48u;
static uint32_t gate_floor_cfg = 64u;
static bool gate_calibrated;

bool __wrap_mosaico_wake_followup_gate_arm(mosaico_wake_followup_gate_t *gate,
        int64_t until, int64_t hard, int64_t window, size_t quiet, size_t speech,
        size_t energetic, size_t gap, size_t limit, uint32_t ceiling, uint32_t floor)
{
    bool orbit = atomic_load_explicit(&meter,memory_order_relaxed) != 0;
    gate_ceiling_cfg = ceiling;
    gate_floor_cfg = floor;
    gate_calibrated = false;
    if (orbit) {
        /* AFE runs at 16 kHz. Keep the original candidate and gap limits. */
        if (quiet > 256u*16) quiet = 256u*16;
        if (speech > 416u*16) speech = 416u*16;
        if (energetic > 224u*16) energetic = 224u*16;
        if (energetic > speech) energetic = speech;
    }
    bool ok = __real_mosaico_wake_followup_gate_arm(gate,until,hard,window,quiet,
                           speech,energetic,gap,limit,ceiling,floor);
    if (orbit) {
        atomic_store_explicit(&quiet_wait, ok, memory_order_relaxed);
        ESP_LOGI("mp_perf", "model=supercar followup=arm ok=%d",ok);
    } else {
        atomic_store_explicit(&quiet_wait, false, memory_order_relaxed);
    }
    return ok;
}

mosaico_wake_followup_gate_event_t __wrap_mosaico_wake_followup_gate_process(
        mosaico_wake_followup_gate_t *gate, int64_t now_us, bool playback, bool vad,
        uint32_t level, size_t count)
{
    bool quiet = gate && gate->quiet_qualified;
    bool orbit = gate && gate->active && atomic_load_explicit(&meter,memory_order_relaxed);
    uint32_t prev_threshold = gate ? gate->energy_threshold : gate_floor_cfg;
    if (orbit && !quiet && !gate_calibrated && !playback && !gate->calibration_blocked && count) {
        /* The default ceiling of 48 can stall in an ordinary room. Allow a
         * bounded floor only on the initial calibration of each window so a
         * rejected speech attempt never ratchets the threshold upward. */
        const uint32_t room_limit = 160u;
        uint32_t peak = level > gate->quiet_level_peak ? level : gate->quiet_level_peak;
        if (peak <= room_limit && peak > gate->maximum_quiet_level) {
            gate->maximum_quiet_level = peak;
            if (gate->minimum_speech_level <= peak) gate->minimum_speech_level = peak + 1;
        }
    }
    mosaico_wake_followup_gate_event_t result =
        __real_mosaico_wake_followup_gate_process(gate,now_us,playback,vad,level,count);
    if (orbit) {
        if (!quiet && gate->quiet_qualified) {
            gate_calibrated = true;
            /* When the ceiling was raised above the configured quiet limit, keep
             * the upstream 3x multiplier from deafening the gate (e.g. >480). */
            if (gate->maximum_quiet_level > gate_ceiling_cfg) {
                uint32_t peak = gate->quiet_level_peak;
                uint32_t margin = peak / 2u > 48u ? peak / 2u : 48u;
                uint32_t cap = peak + margin;
                if (cap < gate_floor_cfg) cap = gate_floor_cfg;
                if (cap < prev_threshold) cap = prev_threshold;
                if (gate->energy_threshold > cap) gate->energy_threshold = cap;
            }
        }
        bool waiting = gate->active && !gate->quiet_qualified &&
                       result == MOSAICO_WAKE_FOLLOWUP_GATE_WAITING;
        atomic_store_explicit(&quiet_wait, waiting, memory_order_relaxed);
        if (result == MOSAICO_WAKE_FOLLOWUP_GATE_SPEECH)
            ESP_LOGI("mp_perf", "model=supercar followup=speech");
        else if (result == MOSAICO_WAKE_FOLLOWUP_GATE_TIMEOUT)
            ESP_LOGI("mp_perf", "model=supercar followup=timeout quiet=%d peak=%u max_q=%u thr=%u",
                     gate->quiet_qualified ? 1 : 0, (unsigned)gate->quiet_level_peak,
                     (unsigned)gate->maximum_quiet_level, (unsigned)gate->energy_threshold);
        else if (!quiet && gate->quiet_qualified)
            ESP_LOGI("mp_perf", "model=supercar followup=ready threshold=%u",
                     (unsigned)gate->energy_threshold);
    } else if (atomic_load_explicit(&quiet_wait, memory_order_relaxed)) {
        atomic_store_explicit(&quiet_wait, false, memory_order_relaxed);
    }
    return result;
}
#endif

bool supercar_waiting_for_quiet(void)
{
    return atomic_load_explicit(&quiet_wait, memory_order_relaxed);
}

void supercar_measure_speech(const int16_t *pcm, size_t count, uint32_t ms)
{
    uint32_t previous = atomic_load_explicit(&meter, memory_order_relaxed);
    if (!previous || !pcm || !count) return;
    unsigned sum = 0, n = 0;
    for (size_t i = 0; i < count; i += 4) {
        int value = pcm[i];
        sum += (unsigned)(value < 0 ? -value : value);
        ++n;
    }
    unsigned mean = sum / n;
    unsigned level = mean <= 48 ? 0 : mean >= 2088 ? 255 : (mean - 48) / 8;
    uint32_t sample = 0x80000000u | ((ms & TIME_MASK) << 8) | level;
    atomic_compare_exchange_strong_explicit(&meter, &previous, sample,
                                            memory_order_relaxed, memory_order_relaxed);
}

#ifdef ESP_PLATFORM
/* Matches private mosaico_board/private/board_voice_internal.h:112 (`play_pcm`).
 * Preserve its validation, blocking behavior and return code. */
extern esp_err_t __real_play_pcm(const int16_t *, size_t, uint32_t, uint32_t, void *);
esp_err_t __wrap_play_pcm(const int16_t *pcm, size_t count, uint32_t rate, uint32_t generation, void *ctx)
{
    esp_err_t err = __real_play_pcm(pcm, count, rate, generation, ctx);
    if (err == ESP_OK && atomic_load_explicit(&meter, memory_order_relaxed))
        supercar_measure_speech(pcm, count, (uint32_t)(esp_timer_get_time() / 1000));
    return err;
}
#endif

static float playback_level(uint32_t now)
{
    uint32_t sample = atomic_load_explicit(&meter, memory_order_relaxed);
    if (!(sample & 0x80000000u) || ((now - (sample >> 8)) & TIME_MASK) > 125) return 0.f;
    return sqrtf((sample & 255u) / 255.f);
}

void supercar_voice_reset(supercar_app_t *s, mp_ctx_t *ctx)
{
    if (s->intro == INTRO_SPEAKING) mp_audio_set_clip(ctx->audio, NULL, 0);
    atomic_store_explicit(&meter, 0, memory_order_relaxed);
    atomic_store_explicit(&quiet_wait, false, memory_order_relaxed);
    s->intro = INTRO_IDLE;
    s->awaiting_pose = false;
    s->car.voice = 0;
    s->car.attention = s->car.mouth = 0.f;
    s->open_frames = s->mouth_changes = 0;
}

void supercar_greet(supercar_app_t *s, mp_ctx_t *ctx)
{
    if (s->intro != INTRO_IDLE || s->car.attention > 0.f) return;
    if (ctx->owner) mp_shell_prompt_accepted(ctx->owner);
    s->intro = INTRO_QUEUED;
    s->intro_ms = ctx->now_ms;
}

/* Play from mapped flash on the product mixer. Never record the greeting,
 * enqueue text to the cloud, or use a user's saved Echo slot. */
static float local_intro(supercar_app_t *s, mp_ctx_t *ctx, bool interrupted)
{
    uint32_t elapsed = ctx->now_ms - s->intro_ms;
    if (s->intro == INTRO_IDLE) return 0.f;
    if (interrupted || elapsed > 5500u) {
        if (s->intro == INTRO_SPEAKING) mp_audio_set_clip(ctx->audio, NULL, 0);
        s->intro = INTRO_IDLE;
        return 0.f;
    }
    bool muted = ctx->store && (ctx->store->muted || !ctx->store->volume_pct);
    if (s->intro == INTRO_QUEUED && elapsed >= 375u) {
        uint32_t samples = 0;
        const uint8_t *clip = muted ? NULL : mp_assets_orbit_hello(ctx->lang_en, &samples);
        if (clip && ctx->audio) {
            mp_audio_set_clip(ctx->audio, clip, samples);
            s->intro = INTRO_SPEAKING;
#ifdef ESP_PLATFORM
            ESP_LOGI("mp_perf", "model=supercar greeting=%s samples=%u",
                     ctx->lang_en ? "en" : "zh", (unsigned)samples);
#endif
        } else {
            s->intro = INTRO_DRAIN;
        }
        s->intro_ms = ctx->now_ms;
    } else if (s->intro == INTRO_SPEAKING) {
        uint16_t level = 0;
        if (!muted && mp_audio_clip_level(ctx->audio, &level))
            return level <= 48 ? 0.f : sqrtf(fminf(1.f,(level - 48) / 3000.f));
        mp_audio_set_clip(ctx->audio,NULL,0);
        s->intro = INTRO_DRAIN;
        s->intro_ms = ctx->now_ms;
    } else if (s->intro == INTRO_DRAIN && elapsed >= (muted ? 1500u : 260u)) {
        /* Drain the eight queued 20 ms periods and clear the speaker tail. */
        s->intro = INTRO_IDLE;
        if (ctx->trigger_xiaozhi && ctx->trigger_xiaozhi(ctx,NULL)) {
            s->intro = INTRO_LISTEN;
            s->intro_ms = ctx->now_ms;
        } else if (!ctx->trigger_xiaozhi && ctx->toast) {
            ctx->toast(ctx, ctx->lang_en ? "Voice unavailable" : "语音暂不可用");
        }
    } else if (s->intro == INTRO_LISTEN && elapsed > 2200u) {
        s->intro = INTRO_IDLE;
    }
    return 0.f;
}

void supercar_voice_tick(supercar_app_t *s, mp_ctx_t *ctx, float dt)
{
    car_state_t *c = &s->car;
    uint8_t status = ctx->sensors ? ctx->sensors->voice_status : 0;
    bool cancelled = ctx->owner && ctx->owner->voice_cancelled;
    bool overlay = ctx->owner && ctx->owner->voice_overlay_open;
    bool active = status == LISTENING || status == THINKING || status == SPEAKING || status == WAKE;
    float local = local_intro(s,ctx,active || cancelled || overlay);
    if (s->intro == INTRO_SPEAKING) status = GREETING;
    bool attending = !cancelled && (active || overlay || s->intro != INTRO_IDLE);
    if (cancelled || !overlay || !active) s->awaiting_pose = false;
    else if (status == LISTENING && c->voice != LISTENING) s->awaiting_pose = true;
    else if (s->awaiting_pose && status == SPEAKING && ctx->sensors->last_user_text[0]) {
        /* MCP gets first choice through the thinking phase. Only a final user
         * command can supply a missing pose. Never interpret assistant text. */
        s->awaiting_pose = false;
        orbit_spoken_pose(s, ctx->sensors->last_user_text);
    }
    if (attending && !atomic_load_explicit(&meter, memory_order_relaxed))
        atomic_store_explicit(&meter, METER_ARMED, memory_order_relaxed);
    if (!attending && c->attention) {
        atomic_store_explicit(&meter, 0, memory_order_relaxed);
        atomic_store_explicit(&quiet_wait, false, memory_order_relaxed);
    }
    c->attention = attending ? fminf(1.f, c->attention + dt/.35f) : fmaxf(0.f, c->attention - dt/.38f);

    uint32_t now = ctx->now_ms;
#ifdef ESP_PLATFORM
    now = (uint32_t)(esp_timer_get_time() / 1000);
#endif
    float target = status == SPEAKING && attending ? playback_level(now) : local;
    float old = c->mouth;
    c->mouth = target < .05f ? 0.f : old + (target - old) * fminf(1.f, dt/.065f);
    if (status != c->voice) {
#ifdef ESP_PLATFORM
        if (attending || c->attention || c->voice == SPEAKING) {
            ESP_LOGI("mp_perf", "model=supercar voice=%u next=%u intro=%u walk_ms=%u open_frames=%u mouth_changes=%u",
                     (unsigned)c->voice, (unsigned)status, (unsigned)s->intro, (unsigned)(c->walk*1000.f),
                     (unsigned)s->open_frames, (unsigned)s->mouth_changes);
        }
#endif
        s->open_frames = s->mouth_changes = 0;
        c->voice = status;
    }
    if (c->mouth > .05f) ++s->open_frames;
    if (fabsf(c->mouth-old) > .10f) ++s->mouth_changes;
}
