// SPDX-License-Identifier: Apache-2.0
/* Standalone host shim: pure inline physical-key & gesture helpers. */
#ifndef MOSAICO_TOUCH_H
#define MOSAICO_TOUCH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "mosaico_product.h"
#include "mosaico_spec.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct mosaico_rect {
    int16_t x;
    int16_t y;
    int16_t w;
    int16_t h;
} mosaico_rect_t;

static inline bool mosaico_rect_valid(const mosaico_rect_t *r)
{
    return r != NULL && r->w > 0 && r->h > 0;
}

static inline bool mosaico_rect_contains(const mosaico_rect_t *r, int16_t x, int16_t y)
{
    return mosaico_rect_valid(r) && x >= r->x && y >= r->y &&
           x < (int32_t)r->x + r->w && y < (int32_t)r->y + r->h;
}

static inline int16_t mosaico_touch_abs16(int16_t v)
{
    return (int16_t)(v < 0 ? -v : v);
}

static inline bool mosaico_gesture_swipe(const mosaico_product_gesture_event_t *g,
                                         mosaico_product_gesture_direction_t direction,
                                         int16_t min_px)
{
    if (g == NULL || g->direction != (uint8_t)direction) return false;
    int16_t travel = (direction == MOSAICO_PRODUCT_GESTURE_LEFT ||
                      direction == MOSAICO_PRODUCT_GESTURE_RIGHT)
                         ? mosaico_touch_abs16(g->delta_x)
                         : mosaico_touch_abs16(g->delta_y);
    return travel >= min_px;
}

typedef enum {
    MOSAICO_KEY_NONE = 0,
    MOSAICO_KEY_CLICK,
    MOSAICO_KEY_DOUBLE_CLICK,
    MOSAICO_KEY_HOLD,
    MOSAICO_KEY_HOLD_RELEASE,
} mosaico_key_action_t;

typedef struct mosaico_key_detector {
    uint32_t hold_ms;
    uint32_t double_ms;
    uint32_t down_ms;
    uint32_t click_deadline_ms;
    bool down;
    bool hold_fired;
    bool click_pending;
} mosaico_key_detector_t;

#define MOSAICO_KEY_DETECTOR_DISABLED UINT32_MAX

static inline void mosaico_key_detector_init(mosaico_key_detector_t *d,
                                             uint32_t hold_ms,
                                             uint32_t double_ms)
{
    d->hold_ms = (hold_ms == 0u) ? (uint32_t)MOSAICO_SPEC_KEY_HOLD_MS
               : (hold_ms == MOSAICO_KEY_DETECTOR_DISABLED) ? 0u : hold_ms;
    d->double_ms = (double_ms == 0u) ? (uint32_t)MOSAICO_SPEC_KEY_DBL_WINDOW_MS
                 : (double_ms == MOSAICO_KEY_DETECTOR_DISABLED) ? 0u : double_ms;
    d->down_ms = 0u;
    d->click_deadline_ms = 0u;
    d->down = false;
    d->hold_fired = false;
    d->click_pending = false;
}

static inline void mosaico_key_detector_cancel(mosaico_key_detector_t *d)
{
    d->down = false;
    d->hold_fired = false;
    d->click_pending = false;
    d->down_ms = 0u;
    d->click_deadline_ms = 0u;
}

static inline bool mosaico_key_detector_pressed(const mosaico_key_detector_t *d)
{
    return d->down;
}

static inline uint32_t mosaico_key_detector_held_ms(const mosaico_key_detector_t *d,
                                                    uint32_t now)
{
    int32_t held = (int32_t)(now - d->down_ms);
    return held > 0 ? (uint32_t)held : 0u;
}

static inline mosaico_key_action_t mosaico_key_detector_edge(
    mosaico_key_detector_t *d, bool pressed, uint32_t now)
{
    if (pressed) {
        if (d->down) return MOSAICO_KEY_NONE;
        bool expired = d->click_pending && (int32_t)(now - d->click_deadline_ms) >= 0;
        if (expired) {
            d->click_pending = false;
            d->click_deadline_ms = 0u;
        }
        d->down = true;
        d->hold_fired = false;
        d->down_ms = now;
        return expired ? MOSAICO_KEY_CLICK : MOSAICO_KEY_NONE;
    }
    if (!d->down) return MOSAICO_KEY_NONE;
    d->down = false;
    if (d->hold_fired) {
        d->hold_fired = false;
        return MOSAICO_KEY_HOLD_RELEASE;
    }
    if (d->hold_ms != 0u && mosaico_key_detector_held_ms(d, now) >= d->hold_ms) {
        d->click_pending = false;
        d->click_deadline_ms = 0u;
        return MOSAICO_KEY_HOLD;
    }
    if (d->click_pending) {
        d->click_pending = false;
        d->click_deadline_ms = 0u;
        return MOSAICO_KEY_DOUBLE_CLICK;
    }
    if (d->double_ms == 0u) return MOSAICO_KEY_CLICK;
    d->click_pending = true;
    d->click_deadline_ms = now + d->double_ms;
    return MOSAICO_KEY_NONE;
}

static inline mosaico_key_action_t mosaico_key_detector_tick(
    mosaico_key_detector_t *d, uint32_t now)
{
    if (d->down && !d->hold_fired && d->hold_ms != 0u &&
        mosaico_key_detector_held_ms(d, now) >= d->hold_ms) {
        d->hold_fired = true;
        d->click_pending = false;
        d->click_deadline_ms = 0u;
        return MOSAICO_KEY_HOLD;
    }
    if (d->click_pending && !d->down &&
        (int32_t)(now - d->click_deadline_ms) >= 0) {
        d->click_pending = false;
        d->click_deadline_ms = 0u;
        return MOSAICO_KEY_CLICK;
    }
    return MOSAICO_KEY_NONE;
}

static inline bool mosaico_key_detector_activity(
    mosaico_key_detector_t *d, const mosaico_product_activity_payload_t *a,
    uint8_t key, uint32_t now, mosaico_key_action_t *action)
{
    if (a == NULL || a->source != (uint8_t)MOSAICO_PRODUCT_ACTIVITY_KEY ||
        a->x != (int16_t)key) {
        return false;
    }
    mosaico_key_action_t out = mosaico_key_detector_edge(d, a->pressed != 0u, now);
    if (action) *action = out;
    return true;
}

#ifdef __cplusplus
}
#endif
#endif /* MOSAICO_TOUCH_H */
