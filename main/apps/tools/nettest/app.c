// SPDX-License-Identifier: Apache-2.0
#include "app_private.h"
#include "mp_audio.h"
#include "mp_compact_ui.h"
#include "mp_store.h"

#include <string.h>

#define NT_TWO_PI_F 6.28318531f

static bool is_busy(mp_nt_state_t s)
{
    return s == MP_NT_PROBING || s == MP_NT_DOWNLOAD || s == MP_NT_UPLOAD;
}

static float nt_target_kbps(const nt_state_t *st)
{
    switch (st->snap.state) {
    case MP_NT_DOWNLOAD:
    case MP_NT_UPLOAD:
        return (float)st->snap.live_kbps;
    case MP_NT_DONE:
        return (float)st->snap.down_kbps;
    case MP_NT_IDLE:
        return (float)st->prefs.last_down_kbps;
    default:
        return 0.0f;
    }
}

static float nt_speed_norm_approx(float kbps)
{
    if (!(kbps > 0.0f)) return 0.0f;
    if (kbps >= 50000.0f) return 1.0f;
    return mp_clampf(kbps / 25000.0f, 0.0f, 1.0f);
}

static bool hit_dial_core(int x, int y)
{
    int dx = x - NT_DIAL_CENTER_X;
    int dy = y - NT_DIAL_CENTER_Y;
    return (dx * dx + dy * dy) <= NT_DIAL_HIT_R2;
}

static void nettest_enter(mp_ctx_t *ctx, void *state, uint8_t tab)
{
    nt_state_t *st = (nt_state_t *)state;
    memset(st, 0, sizeof(*st));
    if (ctx) (void)mp_app_read(ctx, MP_ID_NETTEST, &st->prefs, sizeof(st->prefs));
    if (st->prefs.version != NT_PREF_VERSION) {
        memset(&st->prefs, 0, sizeof(st->prefs));
        st->prefs.version = NT_PREF_VERSION;
    }
    if (st->prefs.preset >= mp_nettest_preset_count()) st->prefs.preset = 0u;
    mp_nettest_snapshot(&st->snap);
    (void)nt_assets_ensure(&st->assets);
    st->saved_this_run = (st->snap.state == MP_NT_DONE);
    st->show_probes = (tab == 1u);
    st->pulse_phase = 0.4f;
    st->radar_phase = 0.12f;
    st->flow_phase = 0.0f;
    st->disp_kbps = nt_target_kbps(st);
}

static void nettest_exit(mp_ctx_t *ctx, void *state)
{
    (void)ctx;
    nt_state_t *st = (nt_state_t *)state;
    mp_nettest_cancel();
    if (st) nt_assets_release(&st->assets);
}

static void on_tick(mp_ctx_t *ctx, void *state, uint32_t dt_ms)
{
    nt_state_t *st = (nt_state_t *)state;
    mp_nettest_snapshot(&st->snap);
    if (st->snap.state == MP_NT_DONE && !st->saved_this_run) {
        st->saved_this_run = true;
        st->prefs.last_rtt_ms = st->snap.rtt_ms;
        st->prefs.last_down_kbps = st->snap.down_kbps;
        st->prefs.last_up_kbps = st->snap.up_kbps;
        st->prefs.last_epoch_s = (ctx && ctx->sensors) ? ctx->sensors->epoch_s : 0u;
        if (ctx) {
            (void)mp_app_save(ctx, MP_ID_NETTEST, &st->prefs, sizeof(st->prefs));
            if (ctx->audio) mp_audio_sfx(ctx->audio, MP_SFX_SUCCESS);
        }
    }

    if (st->press_ms > 0u) {
        st->press_ms = (dt_ms >= st->press_ms) ? 0u : (uint16_t)(st->press_ms - dt_ms);
        if (st->press_ms == 0u && !st->press_held) st->pressed_id = NT_PRESS_NONE;
    }

    float dt_s = (float)dt_ms * 0.001f;
    if (dt_s < 0.0f) dt_s = 0.0f;
    if (dt_s > 0.05f) dt_s = 0.05f;

    float tgt = nt_target_kbps(st);
    float diff = tgt - st->disp_kbps;
    float adiff = (diff < 0.0f) ? -diff : diff;
    if (adiff < 1.0f) {
        st->disp_kbps = tgt;
    } else {
        float k = mp_clampf(dt_s * 9.5f, 0.0f, 0.45f);
        st->disp_kbps += diff * k;
    }

    bool busy = is_busy(st->snap.state);
    float p_rate = busy ? 4.4f : 2.1f;
    st->pulse_phase += dt_s * p_rate;
    if (st->pulse_phase >= NT_TWO_PI_F) st->pulse_phase -= NT_TWO_PI_F;

    float r_rate = (st->snap.state == MP_NT_PROBING) ? 0.58f : 0.36f;
    st->radar_phase += dt_s * r_rate;
    if (st->radar_phase >= 1.0f) st->radar_phase -= 1.0f;

    float f_rate = 0.90f + nt_speed_norm_approx(st->disp_kbps) * 2.20f;
    st->flow_phase += dt_s * f_rate;
    if (st->flow_phase >= 1.0f) st->flow_phase -= 1.0f;
}

static void toggle_run(mp_ctx_t *ctx, nt_state_t *st)
{
    if (is_busy(st->snap.state)) {
        mp_nettest_cancel();
        mp_nettest_snapshot(&st->snap);
        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        return;
    }
    bool online = ctx && ctx->sensors && ctx->sensors->wifi_online;
    st->saved_this_run = false;
    mp_nettest_start(st->prefs.preset, online);
    mp_nettest_snapshot(&st->snap);
    if (!online && ctx && ctx->toast) {
        ctx->toast(ctx, ctx->lang_en ? "Connect Wi-Fi first" : "请先连接 Wi-Fi");
    } else if (ctx && ctx->haptic) {
        ctx->haptic(ctx, MP_HAPTIC_CLICK);
    }
}

static bool on_back(mp_ctx_t *ctx, void *state)
{
    nt_state_t *st = (nt_state_t *)state;
    if (st && st->show_probes) {
        st->show_probes = false;
        st->pressed_id = NT_PRESS_NONE;
        st->press_ms = 0u;
        st->press_held = false;
        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        return true;
    }
    return false;
}

static uint8_t hit_target(const nt_state_t *st, int x, int y)
{
    if (st->show_probes) {
        if (mp_compact_hit_right(x, y)) return NT_PRESS_DIAG_RUN;
        if (mp_box_hit(k_nt_diag_bar, x, y)) return NT_PRESS_ACTION;
        return NT_PRESS_NONE;
    }
    if (mp_box_hit(k_nt_preset, x, y) && !is_busy(st->snap.state)) return NT_PRESS_PRESET;
    if (!is_busy(st->snap.state) && hit_dial_core(x, y)) return NT_PRESS_GO;
    if (mp_box_hit(k_nt_cards, x, y)) return NT_PRESS_STRIP;
    if (mp_box_hit(k_nt_diag_btn, x, y)) return NT_PRESS_DIAG_BTN;
    if (mp_box_hit(k_nt_start, x, y)) return NT_PRESS_ACTION;
    return NT_PRESS_NONE;
}

static void on_input(mp_ctx_t *ctx, void *state, const mp_input_evt_t *ev)
{
    nt_state_t *st = (nt_state_t *)state;
    if (!ctx || !st || !ev) return;

    if (ev->type == MP_INP_BOOT_CLICK) {
        toggle_run(ctx, st);
        return;
    }

    if (ev->type == MP_INP_DOWN) {
        uint8_t h = hit_target(st, ev->x, ev->y);
        st->pressed_id = h;
        st->press_held = (h != NT_PRESS_NONE);
        st->press_ms = 0u;
        return;
    }
    if (ev->type == MP_INP_MOVE) {
        if (st->press_held && hit_target(st, ev->x, ev->y) != st->pressed_id) {
            st->pressed_id = NT_PRESS_NONE;
            st->press_held = false;
        }
        return;
    }
    if (ev->type == MP_INP_UP) {
        st->press_held = false;
        if (st->press_ms == 0u) st->pressed_id = NT_PRESS_NONE;
        return;
    }
    if (ev->type == MP_INP_CANCEL) {
        st->press_held = false;
        st->press_ms = 0u;
        st->pressed_id = NT_PRESS_NONE;
        return;
    }

    if (st->show_probes && ev->type == MP_INP_SWIPE_RIGHT) {
        (void)on_back(ctx, st);
        return;
    }

    if (ev->type != MP_INP_TAP && ev->type != MP_INP_DOUBLE_TAP) return;

    if (st->show_probes) {
        if (mp_compact_hit_back(ev->x, ev->y)) {
            (void)on_back(ctx, st);
            return;
        }
        if (mp_compact_hit_right(ev->x, ev->y)) {
            st->pressed_id = NT_PRESS_DIAG_RUN;
            st->press_ms = 120u;
            toggle_run(ctx, st);
            return;
        }
        if (mp_box_hit(k_nt_diag_bar, ev->x, ev->y)) {
            st->pressed_id = NT_PRESS_ACTION;
            st->press_ms = 120u;
            toggle_run(ctx, st);
        }
        return;
    }

    if (mp_compact_hit_back(ev->x, ev->y)) {
        if (ctx->go_home) ctx->go_home(ctx);
        return;
    }
    if (mp_box_hit(k_nt_preset, ev->x, ev->y)) {
        if (!is_busy(st->snap.state)) {
            st->prefs.preset = (uint8_t)((st->prefs.preset + 1u) % mp_nettest_preset_count());
            (void)mp_app_save(ctx, MP_ID_NETTEST, &st->prefs, sizeof(st->prefs));
            st->pressed_id = NT_PRESS_PRESET;
            st->press_ms = 140u;
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        }
        return;
    }
    if (!is_busy(st->snap.state) && hit_dial_core(ev->x, ev->y)) {
        st->pressed_id = NT_PRESS_GO;
        st->press_ms = 120u;
        toggle_run(ctx, st);
        return;
    }
    if (mp_box_hit(k_nt_cards, ev->x, ev->y)) {
        st->pressed_id = NT_PRESS_NONE;
        st->press_ms = 0u;
        st->press_held = false;
        st->show_probes = true;
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        return;
    }
    if (mp_box_hit(k_nt_diag_btn, ev->x, ev->y)) {
        st->pressed_id = NT_PRESS_NONE;
        st->press_ms = 0u;
        st->press_held = false;
        st->show_probes = true;
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        return;
    }
    if (mp_box_hit(k_nt_start, ev->x, ev->y)) {
        st->pressed_id = NT_PRESS_ACTION;
        st->press_ms = 120u;
        toggle_run(ctx, st);
    }
}

const mp_app_desc_t mp_app_nettest = {
    MP_INFO_NETTEST,
    .state_size = sizeof(nt_state_t),
    .on_enter = nettest_enter,
    .on_exit = nettest_exit,
    .on_tick = on_tick,
    .on_render = nettest_render,
    .on_input = on_input,
    .on_back = on_back,
    .on_mcp_cmd = nettest_mcp,
};
