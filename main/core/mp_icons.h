// SPDX-License-Identifier: Apache-2.0
/**
 * Procedural anti-aliased industrial vector icons matching mosaico-ui
 * (118x118 white circular medallions with charcoal #181819 + orange #FF4C01).
 */
#pragma once

#include "mp_gfx.h"
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    /* Page 1: AI Vision & Core */
    MP_ICO_XIAOZHI = 0,
    MP_ICO_CAMERA,
    MP_ICO_VAULT,
    MP_ICO_CLOCK,
    MP_ICO_CALENDAR,
    MP_ICO_ECHO,
    /* Page 2: Focus & Wellness */
    MP_ICO_FOCUS,
    MP_ICO_WELLNESS,
    MP_ICO_BREATHE,
    MP_ICO_NOISE,
    MP_ICO_STREAK,
    MP_ICO_LIGHT,
    /* Page 3: Sensors & Utility */
    MP_ICO_LEVEL,
    MP_ICO_METERS,
    MP_ICO_REMOTE,
    MP_ICO_WORKOUT,
    MP_ICO_LUCKY,
    MP_ICO_SCORE,
    /* Page 4: OCTAVE Music Workstation */
    MP_ICO_TUNER,
    MP_ICO_BEAT,
    MP_ICO_CHORDS,
    MP_ICO_FRET,
    MP_ICO_SCOPE,
    MP_ICO_EAR,
    /* Page 5: Physics Desk & Fidget */
    MP_ICO_LIQUID,
    MP_ICO_SILK,
    MP_ICO_KINETIC,
    MP_ICO_PLANT,
    MP_ICO_FIDGET,
    MP_ICO_MORSE,
    /* Page 6: Games & System */
    MP_ICO_NEON_RAIN,
    MP_ICO_COPYCAT,
    MP_ICO_STRATEGY,
    MP_ICO_REFLEX,
    MP_ICO_ARCADE,
    MP_ICO_SETTINGS,
    MP_ICO_CUBE,
    MP_ICO_SUPERCAR,
    MP_ICO_BADGE,
    MP_ICO_RADIO,
    MP_ICO_UNDERCOVER,
    MP_ICO_NETTEST,
    MP_ICO_NETEASE,
    MP_ICO_COUNT
} mp_icon_id_t;

/* Draw a full 118x118 (or scaled) mosaico-ui circular white medallion icon centered at (cx, cy). */
void mp_icon_draw_medallion(mp_canvas_t *c, mp_icon_id_t id, int cx, int cy, int diameter, bool pressed);
/* Toggle/draw the seasonal Santa hat overlay on app medallion icons (Christmas Day). */
void mp_icons_set_christmas(bool enabled);
void mp_icon_draw_santa_hat(mp_canvas_t *c, int cx, int cy, int diameter);
/* Release the lazy-inflated PSRAM icon RLE buffer (safe to call repeatedly). */
void mp_icons_deinit(void);

/* Draw monochrome / orange glyph only (used inside Control Center circles & tabs). */
void mp_icon_draw_glyph(mp_canvas_t *c, mp_icon_id_t id, int cx, int cy, int size,
                        uint16_t ink, uint16_t accent);

/* System chrome icons */
void mp_icon_wifi(mp_canvas_t *c, int cx, int cy, int size, uint16_t col, bool connected);
void mp_icon_battery(mp_canvas_t *c, int x, int y, uint8_t pct, bool charging, uint16_t col);
void mp_icon_mute(mp_canvas_t *c, int cx, int cy, int size, uint16_t col, bool muted);
void mp_icon_vibrate(mp_canvas_t *c, int cx, int cy, int size, uint16_t col);
void mp_icon_sun(mp_canvas_t *c, int cx, int cy, int size, uint16_t col);
void mp_icon_volume(mp_canvas_t *c, int cx, int cy, int size, uint16_t col);
void mp_icon_moon(mp_canvas_t *c, int cx, int cy, int size, uint16_t col);
void mp_icon_chevron_left(mp_canvas_t *c, int cx, int cy, int size, uint16_t col);
void mp_icon_chevron_right(mp_canvas_t *c, int cx, int cy, int size, uint16_t col);
void mp_icon_play_pause(mp_canvas_t *c, int cx, int cy, int size, uint16_t col, bool playing);
void mp_icon_flip(mp_canvas_t *c, int cx, int cy, int size, uint16_t col);
void mp_icon_aod(mp_canvas_t *c, int cx, int cy, int size, uint16_t col);
void mp_icon_mic(mp_canvas_t *c, int cx, int cy, int size, uint16_t col);

#ifdef __cplusplus
}
#endif
