// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "mp_components.h"
#include "mp_radio_net.h"
#include "mp_theme.h"
#include "radio_assets.h"

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RADIO_PREF_VERSION 1u
#define RADIO_F_AUTO_CITY  (1u << 0)

#define RAD_KNOB_CX        RAD_ASSET_KNOB_CX
#define RAD_KNOB_CY        RAD_ASSET_KNOB_CY
#define RAD_KNOB_R         64
#define RAD_PX_PER_MHZ     24.0f
#define RAD_LIST_TOP       58
#define RAD_LIST_VIEW_TOP  54
#define RAD_LIST_VIEW_BOT  428
#define RAD_LIST_VIEW_H    (RAD_LIST_VIEW_BOT - RAD_LIST_VIEW_TOP)
#define RAD_LIST_ROW_H     72
#define RAD_LIST_ROW_PITCH 80

typedef struct {
    uint8_t version;
    uint8_t cat;
    uint8_t city_idx; /* 0 = auto, 1..N = preset city */
    uint8_t flags;
    uint8_t reserved[12];
} radio_prefs_t;

_Static_assert(sizeof(radio_prefs_t) == 16u, "radio_prefs_t fits MP_APP_DATA_BYTES");

typedef enum {
    RADIO_TAB_TUNER = 0,
    RADIO_TAB_LIST,
    RADIO_TAB_CITY,
} radio_tab_t;

typedef enum {
    RAD_HIT_NONE = -1,
    RAD_HIT_BACK = 1,
    RAD_HIT_CAPSULE = 2,
    RAD_HIT_FAV = 3,
    RAD_HIT_DIAL = 4,
    RAD_HIT_LIST_BTN = 5,
    RAD_HIT_PREV = 6,
    RAD_HIT_PLAY = 7,
    RAD_HIT_NEXT = 8,
    RAD_HIT_CITY_BTN = 9,
    RAD_HIT_REFRESH = 10,
    RAD_HIT_LTAB_0 = 11,
    RAD_HIT_LTAB_1 = 12,
    RAD_HIT_AUTO_CITY = 13,
    RAD_HIT_KNOB = 14,
    RAD_HIT_ROW_BASE = 20,
    RAD_HIT_CAT_BASE = 50,
    RAD_HIT_CITY_BASE = 60,
} rad_hit_id_t;

typedef struct {
    radio_prefs_t prefs;
    radio_tab_t tab;
    uint8_t list_sub; /* 0=catalog, 1=favorites */
    int16_t list_scroll;
    mp_scroll_t list_motion;
    int16_t drag_start_x;
    int16_t drag_start_y;
    int16_t drag_base_scroll;
    bool dragging;
    bool dial_moved;
    uint8_t drag_source; /* 0=none, 1=dial, 2=knob */
    int16_t knob_last_x;
    int16_t knob_last_y;
    bool list_dragging;
    bool list_moved;
    bool list_did_drag;
    bool pending_autoplay;
    int8_t pressed_id;
    int selected_idx;
    int dial_anchor_idx;
    float dial_pos;
    float vu_smooth;
    float anim_phase;
    uint32_t anim_ms;
    mp_radio_snapshot_t snap;
    mp_radio_station_t favs[MP_RADIO_MAX_FAVS];
    uint8_t fav_count;
    radio_assets_t assets;
} radio_state_t;

_Static_assert(sizeof(radio_state_t) <= MP_APP_STATE_ARENA_BYTES, "radio fits 64 KiB arena");

static inline mp_box_t rad_box_back(void)     { return (mp_box_t){8, 6, 72, 52}; }
static inline mp_box_t rad_box_capsule(void)  { return (mp_box_t){116, 8, 248, 48}; }
static inline mp_box_t rad_box_fav(void)      { return (mp_box_t){398, 6, 74, 52}; }
static inline mp_box_t rad_box_dial(void)     { return (mp_box_t){46, 98, 306, 76}; }
static inline mp_box_t rad_box_knob(void)     { return (mp_box_t){308, 246, 140, 140}; }
static inline mp_box_t rad_box_list_btn(void) { return (mp_box_t){28, 412, 86, 56}; }
static inline mp_box_t rad_box_prev(void)     { return (mp_box_t){136, 412, 70, 56}; }
static inline mp_box_t rad_box_play(void)     { return (mp_box_t){208, 408, 64, 64}; }
static inline mp_box_t rad_box_next(void)     { return (mp_box_t){274, 412, 70, 56}; }
static inline mp_box_t rad_box_city_btn(void) { return (mp_box_t){366, 412, 86, 56}; }

static inline mp_box_t rad_box_cat_chip(int idx)
{
    int col = idx % 4;
    int row = idx / 4;
    return (mp_box_t){(int16_t)(21 + col * 112), (int16_t)(94 + row * 68), 102, 56};
}

static inline mp_box_t rad_box_city_chip(int idx)
{
    int col = idx % 4;
    int row = idx / 4;
    return (mp_box_t){(int16_t)(21 + col * 112), (int16_t)(274 + row * 68), 102, 56};
}

static inline float rad_fabsf(float v)
{
    return v < 0.0f ? -v : v;
}

static inline float rad_step_mhz(uint8_t cnt)
{
    if (cnt <= 12u) return 1.0f;
    return 16.0f / (float)(cnt - 1u);
}

static inline float rad_base_mhz(uint8_t cnt)
{
    if (cnt <= 1u) return 98.5f;
    float step = rad_step_mhz(cnt);
    return 98.0f - 0.5f * (float)(cnt - 1u) * step;
}

static inline float rad_dial_mhz(float dial_pos, uint8_t cnt)
{
    if (cnt == 0u) return mp_clampf(98.5f + dial_pos, 88.0f, 108.0f);
    return mp_clampf(rad_base_mhz(cnt) + dial_pos * rad_step_mhz(cnt), 88.0f, 108.0f);
}

static inline float rad_station_mhz(int idx, uint8_t cnt)
{
    return rad_dial_mhz((float)idx, cnt);
}

static inline float rad_px_per_station(uint8_t cnt)
{
    return rad_step_mhz(cnt) * RAD_PX_PER_MHZ;
}

static inline int rad_list_max_scroll(uint8_t cnt)
{
    if (cnt == 0u) return 0;
    int content_end = RAD_LIST_TOP + (int)cnt * RAD_LIST_ROW_PITCH - 8;
    int max_s = content_end - (RAD_LIST_VIEW_BOT - 10);
    return max_s > 0 ? max_s : 0;
}

void radio_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb);
bool radio_mcp(mp_ctx_t *ctx, void *state, const char *action, int32_t p1,
               const char *p2, char *reply, size_t cap);

void radio_favs_load(mp_radio_station_t *favs, uint8_t *count);
void radio_favs_save(const mp_radio_station_t *favs, uint8_t count);
int radio_fav_find(const mp_radio_station_t *favs, uint8_t count, const char *url);
bool radio_fav_toggle(mp_radio_station_t *favs, uint8_t *count, const mp_radio_station_t *st);

void radio_service_request_fetch(mp_ctx_t *ctx, const radio_prefs_t *pr, bool force);
void radio_service_play(mp_ctx_t *ctx, const mp_radio_station_t *st);
void radio_service_toggle_pause(mp_ctx_t *ctx);
void radio_service_stop(mp_ctx_t *ctx);

#ifdef __cplusplus
}
#endif
