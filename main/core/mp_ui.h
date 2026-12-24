// SPDX-License-Identifier: Apache-2.0
/**
 * Official mosaico-ui component primitives (status bar, header, bottom capsule
 * tab bar, 24-stripe orange slider, wide pill toggle, vertical liquid slider,
 * live analog watch dial, page dots, non-intrusive reminder banner).
 */
#pragma once

#include "mp_gfx.h"
#include "mp_icons.h"
#include "mp_font.h"
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef mosaico_box_t mp_box_t;
typedef enum {
    MP_ACTION_PRIMARY, MP_ACTION_SECONDARY, MP_ACTION_DANGER, MP_ACTION_DISABLED
} mp_action_style_t;
typedef enum {
    MP_STATE_LOADING, MP_STATE_EMPTY, MP_STATE_OFFLINE, MP_STATE_CACHED,
    MP_STATE_RETRY, MP_STATE_DENIED
} mp_ui_state_t;

static inline bool mp_box_hit(mp_box_t b, int x, int y)
{
    return mosaico_box_hit(b, x, y);
}
typedef mosaico_scroll_t mp_scroll_t;
/* Speed is in px/s. Call drag on movement and coast on release ticks. */
static inline void mp_ui_scroll_drag(mp_scroll_t *motion, int delta, uint32_t now)
{
    mosaico_scroll_drag(motion, delta, now);
}
static inline bool mp_ui_scroll_coast(mp_scroll_t *motion, int16_t *position, int limit, uint32_t now)
{
    return mosaico_scroll_coast(motion, position, limit, now);
}
void mp_ui_icon_button(mp_canvas_t *c, mp_box_t b, mp_icon_id_t icon, bool active, bool pressed);
void mp_ui_action(mp_canvas_t *c, mp_box_t b, const char *label, mp_action_style_t style, bool pressed);
void mp_ui_row(mp_canvas_t *c, mp_box_t b, const char *label, const char *value, bool selected);
/* Reuse a full-width row in the current viewport. Visit bottom to top for
 * positive dy and top to bottom otherwise. Exclude any faded source lines. */
static inline bool mp_ui_scroll_row(mp_canvas_t *c, int y, int height, int dy, int fade)
{
    return mosaico_canvas_scroll_row(c, y, height, dy, fade);
}
static inline void mp_ui_progress(mp_canvas_t *c, mp_box_t b, unsigned percent, uint16_t accent)
{
    mosaico_gfx_progress(c, b, percent, accent);
}
void mp_ui_state(mp_canvas_t *c, mp_box_t b, mp_ui_state_t state, bool en);
static inline void mp_ui_trend(mp_canvas_t *c, mp_box_t b, const int32_t *values, size_t count, uint16_t ink)
{
    mosaico_gfx_trend(c, b, values, count, ink);
}
void mp_ui_badge(mp_canvas_t *c, int x, int y, unsigned count);
void mp_ui_bell(mp_canvas_t *c, int x, int y, unsigned unread);
/* Prefer a 24px label, falling back to an 18px caption for narrow fields. */
mp_font_id_t mp_ui_label_font(const char *text, int width);
void mp_ui_label(mp_canvas_t *c, mp_box_t b, mp_font_id_t font, mp_align_t align,
                 const char *text, uint16_t ink);
typedef enum {
    MP_WATCH_CLASSIC = 0, /* Ivory dial + steel hands + orange second hand */
    MP_WATCH_ORANGE,      /* Dark textured grid dial + cream/orange hands */
    MP_WATCH_MINIMAL,     /* Orbital Regulator on Home */
    MP_WATCH_SKIN_COUNT
} mp_watch_skin_t;

typedef struct {
    uint8_t hour;
    uint8_t minute;
    uint8_t second;
    uint8_t battery_pct;
    bool charging;
    bool wifi_online;
    bool battery_valid;
    bool usb_connected;
    int8_t wifi_rssi;
    bool xiaozhi_ready;
    bool muted;
    bool haptics_on;
    bool bg_timer_active;
    const char *left_label; /* optional override (e.g. date on Home to avoid duplicate 10:09) */
} mp_status_info_t;

void mp_ui_battery(mp_canvas_t *c, int x, int y, bool valid, bool charging, unsigned pct);
void mp_ui_status_bar(mp_canvas_t *c, const mp_status_info_t *st);

/* Official mosaico-ui top bar (64px). If show_back is true, draws left chevron
 * with centered 24px title; else draws 14x14 #FF4C01 square + title (m4Header/Settings). */
void mp_ui_header(mp_canvas_t *c, const char *title, bool show_back, const char *right_pill);
void mp_ui_header_title(mp_canvas_t *c, const char *title, int cy, bool has_action);
bool mp_ui_hit_back(int x, int y);
bool mp_ui_hit_header_right(int x, int y);

/* Bottom capsule uses MP_TAB_BAR_* from mp_theme.h. */
void mp_ui_bottom_tabs(mp_canvas_t *c, const char *const *labels, int count, int active_idx);
int mp_ui_hit_bottom_tabs(int x, int y, int count); /* -1 if outside */

/* Official 110x48 pill toggle switch (#3B3C3D off / #E64501 on, 67x41 white thumb). */
static inline void mp_ui_toggle(mp_canvas_t *c, int x, int y, bool on)
{
    mosaico_gfx_toggle(c, x, y, on);
}
static inline bool mp_ui_hit_rect(int x, int y, int rx, int ry, int rw, int rh)
{
    return mosaico_hit_rect(x, y, rx, ry, rw, rh);
}

/* Official 30-display 24-stripe segmented orange horizontal slider (456x62). */
void mp_ui_slider_24(mp_canvas_t *c, int x, int y, const char *label, const char *val_str, int pct);
int mp_ui_slider_24_value_at(int touch_x, int slider_x); /* returns 0..100 quantized to 24 steps */

/* Official 25-cc 102x204 vertical liquid pill slider (#3B3C3D track, #EDEFF2 fill). */
void mp_ui_vbar(mp_canvas_t *c, int x, int y, int pct, bool is_volume);
int mp_ui_vbar_value_at(int touch_y, int bar_y);

/* Official full-pill CTA button (min 84px height recommended for danger/primary). */
void mp_ui_pill_btn(mp_canvas_t *c, int x, int y, int w, int h,
                    const char *label, uint16_t bg, uint16_t fg);

/* Official watch-faces.css live analog dial (169x169 or any square size). */
void mp_ui_watch_dial(mp_canvas_t *c, int x, int y, int size,
                      mp_watch_skin_t skin, uint8_t hour, uint8_t minute, uint8_t second);

/* Desktop bottom page dots (active dot #FF4C01, others #3B3C3D). */
static inline void mp_ui_page_dots(mp_canvas_t *c, int page_idx, int page_count)
{
    mosaico_gfx_page_dots(c, page_idx, page_count);
}

/* Non-intrusive reminder overlay ("提醒不坑局") and uniform game pause card. */
void mp_ui_alert_banner(mp_canvas_t *c, const char *title, const char *detail, bool is_echo, bool lang_en);
void mp_ui_pause_sheet(mp_canvas_t *c, const char *title, bool lang_en);
int mp_ui_hit_pause_sheet(int x, int y); /* 0=resume, 1=restart, 2=exit, -1=none */

/* Home indicator bar (fades in when finger touches bottom 56px). */
static inline void mp_ui_home_indicator(mp_canvas_t *c, uint8_t alpha)
{
    mosaico_gfx_home_indicator(c, alpha);
}

/* One-line toast pill (1.7s feedback). */
void mp_ui_toast(mp_canvas_t *c, const char *msg, bool at_top);

/* Crisp white QR plate with centered 1-bit bitmap and optional L-corner reticles. */
void mp_ui_qr_card(mp_canvas_t *c, int box_x, int box_y, int box_w, int radius,
                   const uint8_t *bits, int qr_size, int stride, uint16_t reticle_col);

/* Resolve official XiaoZhi console URL (honors custom https:// URL if present in status_msg). */
void mp_ui_xiaozhi_bind_url(const char *status_msg, char *out, size_t cap);

#ifdef __cplusplus
}
#endif
