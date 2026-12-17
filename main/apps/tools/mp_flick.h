// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Sample actual clamped movement, so dragging into a hard stop stores no impulse. */
typedef struct {
    uint32_t sample_ms;
    float speed;
    float fraction;
    int limit;
    bool running;
} mp_flick_t;

static inline void mp_flick_begin(mp_flick_t *f, uint32_t now)
{
    *f = (mp_flick_t){.sample_ms = now};
}

static inline void mp_flick_move(mp_flick_t *f, int16_t *offset, int next, int limit, uint32_t now)
{
    uint32_t dt = now - f->sample_ms;
    int pos = next < 0 ? 0 : next > limit ? limit : next;
    float speed = (float)(pos - *offset) / (float)(dt < 8 ? 8 : dt);
    if (speed > 1.6f) speed = 1.6f;
    if (speed < -1.6f) speed = -1.6f;
    f->speed = dt > 90 || speed * f->speed <= 0 ? speed : (f->speed + speed) * 0.5f;
    f->sample_ms = now;
    f->limit = limit;
    *offset = (int16_t)pos;
}

/* The shell sends SWIPE after UP. Never add a fixed second page jump. */
static inline void mp_flick_release(mp_flick_t *f, uint32_t now)
{
    f->running = now - f->sample_ms < 85 && (f->speed > 0.18f || f->speed < -0.18f);
}

static inline void mp_flick_tick(mp_flick_t *f, int16_t *offset, uint32_t dt)
{
    if (!f->running || !dt) return;
    if (dt > 60) dt = 60;
    f->speed /= 1.0f + (float)dt * 0.012f;
    f->fraction += f->speed * (float)dt;
    int step = (int)f->fraction;
    f->fraction -= (float)step;
    int pos = *offset + step;
    *offset = (int16_t)(pos < 0 ? 0 : pos > f->limit ? f->limit : pos);
    if (pos <= 0 || pos >= f->limit || (f->speed < 0.025f && f->speed > -0.025f))
        f->running = false;
}
