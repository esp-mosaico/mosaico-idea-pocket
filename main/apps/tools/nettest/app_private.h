// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "mp_components.h"
#include "mp_nettest.h"
#include "mp_theme.h"
#include "nt_assets.h"

#include <stdbool.h>
#include <stdint.h>

#define NT_PREF_VERSION 1u

typedef enum {
    NT_PRESS_NONE = 0,
    NT_PRESS_PRESET,
    NT_PRESS_GO,
    NT_PRESS_STRIP,
    NT_PRESS_DIAG_BTN,
    NT_PRESS_ACTION,
    NT_PRESS_DIAG_RUN,
} nt_press_id_t;

typedef struct {
    uint8_t version;
    uint8_t preset;
    uint16_t last_rtt_ms;
    uint32_t last_down_kbps;
    uint32_t last_up_kbps;
    uint32_t last_epoch_s;
} nt_prefs_t;

_Static_assert(sizeof(nt_prefs_t) == 16u, "nt_prefs_t fits MP_APP_DATA_BYTES");

typedef struct {
    nt_prefs_t prefs;
    mp_nt_snapshot_t snap;
    nt_assets_t assets;
    bool saved_this_run;
    bool show_probes;
    float disp_kbps;
    float pulse_phase;
    float radar_phase;
    float flow_phase;
    uint8_t pressed_id;
    uint16_t press_ms;
    bool press_held;
} nt_state_t;

_Static_assert(sizeof(nt_state_t) <= MP_APP_STATE_ARENA_BYTES, "nettest fits 64 KiB arena");

#define NT_DIAL_CENTER_X NT_ASSET_GAUGE_CX
#define NT_DIAL_CENTER_Y NT_ASSET_GAUGE_CY
#define NT_DIAL_HIT_R2   (82 * 82)

static const mp_box_t k_nt_preset   = {308, 0, 172, 48};
static const mp_box_t k_nt_cards    = {28, 354, 424, 54};
static const mp_box_t k_nt_start    = {150, 416, 180, 46};
static const mp_box_t k_nt_diag_btn = {340, 416, 108, 46};
static const mp_box_t k_nt_diag_bar = {48, 412, 384, 44};

static inline bool nt_shows_go_core(const nt_state_t *st)
{
    return (st->snap.state == MP_NT_IDLE && st->prefs.last_down_kbps == 0u) ||
           st->snap.state == MP_NT_OFFLINE;
}

void nettest_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb);
bool nettest_mcp(mp_ctx_t *ctx, void *state, const char *action, int32_t p1,
                 const char *p2, char *reply, size_t cap);
