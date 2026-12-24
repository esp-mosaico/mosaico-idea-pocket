// SPDX-License-Identifier: Apache-2.0
#include "clock_private.h"
#include "mp_components.h"
#include "mp_audio.h"
#include "mp_shell.h"
#include "mp_tz.h"

#include <stdio.h>
#include <string.h>

static uint8_t next_repeat_mask(uint8_t cur)
{
    if (cur == 0x7Fu) return 0x3Eu;
    if (cur == 0x3Eu) return 0x41u;
    if (cur == 0x41u) return 0x00u;
    return 0x7Fu;
}

static void step_selected_alarm(mp_ctx_t *ctx, clock_state_t *st, bool is_min, int delta)
{
    if (!ctx || !st || !ctx->store) return;
    st->sel_alarm = (uint8_t)(st->sel_alarm & 1u);
    mp_alarm_cfg_t *al = &ctx->store->alarms[st->sel_alarm];
    if (!is_min) {
        st->prev_hour = al->hour % 24u;
        int nh = ((int)al->hour + delta) % 24;
        if (nh < 0) nh += 24;
        al->hour = (uint8_t)nh;
        st->flip_hr_ms = 1u;
        st->flash_hr_dir = (delta >= 0) ? 1 : -1;
    } else {
        st->prev_min = al->minute % 60u;
        int nm = ((int)al->minute + delta) % 60;
        if (nm < 0) nm += 60;
        al->minute = (uint8_t)nm;
        st->flip_min_ms = 1u;
        st->flash_min_dir = (delta >= 0) ? 1 : -1;
    }
    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
    mp_audio_note(ctx->audio, MP_WAVE_CLICK, is_min ? 1120.0f : 960.0f, 380.0f, 16u, 0.14f);
    if (ctx->request_save) ctx->request_save(ctx);
}

/* ============================================================================
 * Lifecycle: enter, tick, input
 * ============================================================================ */
static void clk_enter(mp_ctx_t *ctx, void *state, uint8_t tab)
{
    if (!state) return;
    clock_state_t *st = (clock_state_t *)state;
    memset(st, 0, sizeof(*st));
    st->tab = (tab <= 3u) ? tab : 0u;
    st->painted_tab = UINT8_MAX;
    uint32_t cur_min = (ctx && ctx->bg && ctx->bg->timer_total_ms >= 60000u)
                     ? (ctx->bg->timer_total_ms / 60000u) : 5u;
    if (cur_min < 1u) cur_min = 1u;
    if (cur_min > 60u) cur_min = 60u;
    st->timer_set_min = (uint8_t)cur_min;
    st->drag_plate = -1;
    st->extra_city = 9u; /* San Francisco */
    if (ctx && ctx->store) {
        st->prev_hour = ctx->store->alarms[0].hour % 24u;
        st->prev_min = ctx->store->alarms[0].minute % 60u;
    }
}

static void clk_exit(mp_ctx_t *ctx, void *state)
{
    (void)ctx;
    clock_state_t *st = (clock_state_t *)state;
    if (!st) return;
    st->drag_plate = -1;
    st->drag_moved = false;
    st->dial_dragging = false;
    st->world_scrubbing = false;
    st->world_scrub_moved = false;
    st->world_scrub_direct = false;
}

static void clk_tick(mp_ctx_t *ctx, void *state, uint32_t dt_ms)
{
    (void)ctx;
    if (!state) return;
    if (dt_ms > 200u) dt_ms = 200u;
    clock_state_t *st = (clock_state_t *)state;
    if (st->flip_hr_ms > 0u) {
        uint32_t nxt = (uint32_t)st->flip_hr_ms + dt_ms;
        st->flip_hr_ms = (nxt >= CLK_FLIP_DUR_MS) ? 0u : (uint8_t)nxt;
    }
    if (st->flip_min_ms > 0u) {
        uint32_t nxt = (uint32_t)st->flip_min_ms + dt_ms;
        st->flip_min_ms = (nxt >= CLK_FLIP_DUR_MS) ? 0u : (uint8_t)nxt;
    }
}

static void handle_timer_dial(mp_ctx_t *ctx, clock_state_t *st, int x, int y)
{
    if (!ctx || !ctx->bg || !st || ctx->bg->timer_running || ctx->bg->timer_paused) return;
    float dx = (float)(x - TIMER_CX);
    float dy = (float)(y - TIMER_CY);
    float r2 = dx * dx + dy * dy;
    if (r2 < 52.0f * 52.0f || r2 > 122.0f * 122.0f) return;
    float ang = mp_atan2f(dy, dx) * (180.0f / CLK_PI_F) + 90.0f;
    if (ang < 0.0f) ang += 360.0f;
    int raw_mins = (int)(ang / 6.0f + 0.5f);
    if (raw_mins < 1) raw_mins = 60;
    if (raw_mins > 60) raw_mins = 60;
    int mins = raw_mins;
    if (st->timer_set_min >= 52 && raw_mins <= 8) mins = 60;
    else if (st->timer_set_min <= 8 && raw_mins >= 52) mins = 1;
    if (mins != st->timer_set_min) {
        st->timer_set_min = (uint8_t)mins;
        ctx->bg->timer_total_ms = (uint32_t)mins * 60000u;
        ctx->bg->timer_rem_ms = ctx->bg->timer_total_ms;
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
    }
}

static void clk_apply_world_scrub(mp_ctx_t *ctx, clock_state_t *st, int16_t next_off)
{
    next_off = (int16_t)mp_clampi((int)next_off, -720, 720);
    if (next_off != st->scrub_offset_min) {
        st->scrub_offset_min = next_off;
        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_SOFT);
    }
}

static int16_t clk_world_ruler_x_to_off(int x)
{
    int rel = mp_clampi(x - WORLD_RULER_X0, 0, WORLD_RULER_W);
    /* Map [0..WORLD_RULER_W] -> [-24..+24] half-hour detents */
    int steps = (rel * 48 + WORLD_RULER_W / 2) / WORLD_RULER_W - 24;
    return (int16_t)(mp_clampi(steps, -24, 24) * 30);
}

static void clk_input(mp_ctx_t *ctx, void *state, const mp_input_evt_t *ev)
{
    if (!ctx || !state || !ev) return;
    clock_state_t *st = (clock_state_t *)state;
    mp_bg_t *bg = ctx->bg;
    mp_store_t *cfg = ctx->store;

    if (ev->type == MP_INP_DOWN) {
        st->press_x = ev->x;
        st->press_y = ev->y;
    } else if (ev->type == MP_INP_MOVE || ev->type == MP_INP_UP) {
        st->press_x = st->press_y = 0;
    }

    if (ev->type == MP_INP_BOOT_CLICK) {
        if (st->tab == 0u) {
            if (!cfg) return;
            cfg->alarms[st->sel_alarm].enabled = cfg->alarms[st->sel_alarm].enabled ? 0u : 1u;
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
            mp_audio_sfx(ctx->audio, MP_SFX_SWITCH);
            if (ctx->request_save) ctx->request_save(ctx);
        } else if (st->tab == 1u) {
            if (!bg) return;
            if (bg->sw_running) {
                if (bg->sw_lap_count >= MP_SW_LAP_MAX) {
                    if (ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Max 20 laps" : "已达 20 圈上限");
                    return;
                }
                mp_bg_sw_lap(bg);
            } else {
                mp_bg_sw_toggle(bg);
            }
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
        } else if (st->tab == 2u) {
            if (!bg) return;
            if (bg->timer_rem_ms == 0u) mp_bg_timer_start(bg, (uint32_t)st->timer_set_min * 60u);
            else mp_bg_timer_toggle(bg);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
        } else {
            st->extra_city = (uint8_t)((st->extra_city + 1u) % 12u);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            if (ctx->toast) {
                char msg[48];
                snprintf(msg, sizeof(msg), "%s: %s",
                         ctx->lang_en ? "City 5" : "城市",
                         ctx->lang_en ? k_cities[st->extra_city].en : k_cities[st->extra_city].zh);
                ctx->toast(ctx, msg);
            }
        }
        return;
    }

    /* Reserve the rotary dial, alarm plates, and world time scrubber for direct manipulation. */
    if (ev->type == MP_INP_SWIPE_LEFT || ev->type == MP_INP_SWIPE_RIGHT ||
        ev->type == MP_INP_INTERACT_RIGHT || ev->type == MP_INP_INTERACT_LEFT) {
        bool key = ev->type == MP_INP_INTERACT_RIGHT || ev->type == MP_INP_INTERACT_LEFT;
        int sy = ev->y - ev->dy;
        if (!key && st->tab == 3u && (st->world_scrub_moved ||
            (sy >= WORLD_ROW_Y0 && sy < MP_COMPACT_TAB_TOP))) {
            st->world_scrub_moved = false;
            return;
        }
        if (!key && ((st->tab == 2u && sy >= TIMER_CY - 122 && sy <= TIMER_CY + 122) ||
                     (st->tab == 0u && sy >= FLAP_Y && sy < FLAP_Y + FLAP_H))) return;
        int step = ev->type == MP_INP_SWIPE_LEFT || ev->type == MP_INP_INTERACT_RIGHT ? 1 : -1;
        int tab = mp_clampi((int)st->tab + step, 0, 3);
        if (tab != st->tab && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        st->tab = (uint8_t)tab;
        st->drag_plate = -1;
        st->dial_dragging = st->drag_moved = false;
        st->world_scrubbing = st->world_scrub_moved = st->world_scrub_direct = false;
        return;
    }

    /* Tab 0 direct-manipulation vertical drag scrubbing on Hour/Minute split-flap plates */
    if (st->tab == 0u) {
        if (ev->type == MP_INP_DOWN) {
            st->drag_plate = -1;
            st->drag_moved = false;
            st->drag_accum = 0;
            st->drag_last_y = ev->y;
            if (mp_ui_hit_rect(ev->x, ev->y, FLAP_HR_X, FLAP_Y, FLAP_W, FLAP_H)) {
                st->drag_plate = 0;
            } else if (mp_ui_hit_rect(ev->x, ev->y, FLAP_MIN_X, FLAP_Y, FLAP_W, FLAP_H)) {
                st->drag_plate = 1;
            }
            return;
        }
        if (ev->type == MP_INP_MOVE && st->drag_plate >= 0) {
            int dy = (int)ev->y - (int)st->drag_last_y;
            st->drag_last_y = ev->y;
            st->drag_accum = (int16_t)(st->drag_accum + dy);
            int thresh = (st->drag_plate == 0) ? 20 : 12;
            while (st->drag_accum <= -thresh) {
                st->drag_accum = (int16_t)(st->drag_accum + thresh);
                st->drag_moved = true;
                step_selected_alarm(ctx, st, st->drag_plate == 1, 1);
            }
            while (st->drag_accum >= thresh) {
                st->drag_accum = (int16_t)(st->drag_accum - thresh);
                st->drag_moved = true;
                step_selected_alarm(ctx, st, st->drag_plate == 1, -1);
            }
            return;
        }
        if (ev->type == MP_INP_UP) {
            st->drag_plate = -1;
            st->drag_moved = false;
            return;
        }
    }

    /* Tab 2 rotary dial touch/drag */
    if (st->tab == 2u) {
        if (ev->type == MP_INP_DOWN) {
            float dx = (float)(ev->x - TIMER_CX);
            float dy = (float)(ev->y - TIMER_CY);
            float r2 = dx * dx + dy * dy;
            if (r2 >= 52.0f * 52.0f && r2 <= 122.0f * 122.0f && bg && !bg->timer_running && !bg->timer_paused) {
                st->dial_dragging = true;
                handle_timer_dial(ctx, st, ev->x, ev->y);
                return;
            }
        } else if (ev->type == MP_INP_MOVE && st->dial_dragging) {
            handle_timer_dial(ctx, st, ev->x, ev->y);
            return;
        } else if (ev->type == MP_INP_UP || ev->type == MP_INP_CANCEL) {
            st->dial_dragging = false;
            return;
        }
    }

    /* Tab 3 Braun 24h Time-Travel Scrubber (±12h in 30-min detents) */
    if (st->tab == 3u) {
        if (ev->type == MP_INP_DOWN) {
            st->world_scrubbing = false;
            st->world_scrub_moved = false;
            st->world_scrub_direct = false;
            if (ev->y >= WORLD_ROW_Y0 && ev->y < MP_COMPACT_TAB_TOP) {
                bool on_reset = (st->scrub_offset_min != 0 &&
                                 mp_box_hit(clk_world_reset, ev->x, ev->y));
                if (!on_reset) {
                    st->world_scrubbing = true;
                    st->scrub_start_x = ev->x;
                    st->scrub_start_off = st->scrub_offset_min;
                    if (ev->y >= 388) {
                        st->world_scrub_direct = true;
                        clk_apply_world_scrub(ctx, st, clk_world_ruler_x_to_off(ev->x));
                    }
                }
            }
            return;
        }
        if (ev->type == MP_INP_MOVE && st->world_scrubbing) {
            int dx = (int)ev->x - (int)st->scrub_start_x;
            if (dx > 6 || dx < -6) st->world_scrub_moved = true;
            if (st->world_scrub_direct) {
                st->world_scrub_moved = true;
                clk_apply_world_scrub(ctx, st, clk_world_ruler_x_to_off(ev->x));
            } else if (st->world_scrub_moved) {
                int steps = (dx >= 0) ? ((dx + 7) / 14) : ((dx - 7) / 14);
                clk_apply_world_scrub(ctx, st, (int16_t)((int)st->scrub_start_off + steps * 30));
            }
            return;
        }
        if (ev->type == MP_INP_UP || ev->type == MP_INP_CANCEL) {
            st->world_scrubbing = false;
            st->world_scrub_direct = false;
            if (ev->type == MP_INP_CANCEL) st->world_scrub_moved = false;
            return;
        }
    }

    bool repeat_plate_tap = ev->type == MP_INP_DOUBLE_TAP && st->tab == 0u &&
                            ev->y >= FLAP_Y && ev->y < FLAP_Y + FLAP_H;
    if (ev->type != MP_INP_TAP && !repeat_plate_tap) return;
    if (st->drag_moved) {
        st->drag_moved = false;
        return;
    }
    if (st->tab == 3u && st->world_scrub_moved) {
        st->world_scrub_moved = false;
        return;
    }

    if (mp_compact_hit_back(ev->x, ev->y)) {
        if (ctx->go_home) ctx->go_home(ctx);
        return;
    }
    if (mp_compact_hit_right(ev->x, ev->y)) {
        mp_home_toggle_face(ctx->owner);
        return;
    }

    int t = mp_compact_tab_at(ev->x, ev->y, 4);
    if (t >= 0) {
        st->tab = (uint8_t)t;
        st->drag_plate = -1;
        st->drag_moved = false;
        st->dial_dragging = false;
        st->world_scrubbing = false;
        st->world_scrub_moved = false;
        st->world_scrub_direct = false;
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        return;
    }

    if (st->tab == 0u) {
        if (!cfg) return;
        /* Top active alarm bar: left repeat cycle, right enable switch */
        if (mp_box_hit(clk_alarm_switch, ev->x, ev->y)) {
            cfg->alarms[st->sel_alarm].enabled = cfg->alarms[st->sel_alarm].enabled ? 0u : 1u;
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
            mp_audio_sfx(ctx->audio, MP_SFX_SWITCH);
            if (ctx->request_save) ctx->request_save(ctx);
            return;
        }
        if (mp_box_hit(clk_repeat, ev->x, ev->y)) {
            cfg->alarms[st->sel_alarm].repeat_mask = next_repeat_mask(cfg->alarms[st->sel_alarm].repeat_mask);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            if (ctx->request_save) ctx->request_save(ctx);
            if (ctx->toast) {
                char rmsg[48];
                snprintf(rmsg, sizeof(rmsg), "%s: %s",
                         ctx->lang_en ? "Repeat" : "重复",
                         repeat_mask_label(cfg->alarms[st->sel_alarm].repeat_mask, ctx->lang_en));
                ctx->toast(ctx, rmsg);
            }
            return;
        }

        /* Tap upper/lower half of Hour or Minute split-flap plates */
        if (mp_ui_hit_rect(ev->x, ev->y, FLAP_HR_X, FLAP_Y, FLAP_W, FLAP_H)) {
            step_selected_alarm(ctx, st, false, (ev->y < FLAP_HINGE_Y) ? 1 : -1);
            return;
        }
        if (mp_ui_hit_rect(ev->x, ev->y, FLAP_MIN_X, FLAP_Y, FLAP_W, FLAP_H)) {
            step_selected_alarm(ctx, st, true, (ev->y < FLAP_HINGE_Y) ? 1 : -1);
            return;
        }

        /* Secondary Alarm Selector Strip */
        for (int i = 0; i < 2; ++i) {
            if (mp_box_hit(clk_alarm_row(i), ev->x, ev->y)) {
                if (ev->x >= 344) {
                    cfg->alarms[i].enabled = cfg->alarms[i].enabled ? 0u : 1u;
                    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
                    mp_audio_sfx(ctx->audio, MP_SFX_SWITCH);
                    if (ctx->request_save) ctx->request_save(ctx);
                } else if (st->sel_alarm != (uint8_t)i) {
                    st->prev_hour = cfg->alarms[st->sel_alarm].hour % 24u;
                    st->prev_min = cfg->alarms[st->sel_alarm].minute % 60u;
                    st->sel_alarm = (uint8_t)i;
                    st->flip_hr_ms = 1u;
                    st->flip_min_ms = 1u;
                    st->flash_hr_dir = 0;
                    st->flash_min_dir = 0;
                    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                } else {
                    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                }
                return;
            }
        }
    } else if (st->tab == 1u) {
        if (!bg) return;
        /* Tap center stopwatch bezel -> Start/Pause */
        int dx = ev->x - 240;
        int dy = ev->y - 164;
        if (dx * dx + dy * dy <= 104 * 104) {
            mp_bg_sw_toggle(bg);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
            mp_audio_sfx(ctx->audio, MP_SFX_TAP);
            return;
        }
        /* Chronograph 3 flat mechanical keys: Reset | Lap | Start/Pause */
        if (mp_box_hit(clk_sw_reset, ev->x, ev->y)) {
            mp_bg_sw_reset(bg);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            mp_audio_sfx(ctx->audio, MP_SFX_TAP);
        } else if (mp_box_hit(clk_sw_lap, ev->x, ev->y)) {
            if (!bg->sw_running) {
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                if (ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Start first" : "请先开始计时");
            } else if (bg->sw_lap_count >= MP_SW_LAP_MAX) {
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                if (ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Max 20 laps" : "已达 20 圈上限");
            } else {
                mp_bg_sw_lap(bg);
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                mp_audio_sfx(ctx->audio, MP_SFX_TAP);
            }
        } else if (mp_box_hit(clk_sw_toggle, ev->x, ev->y)) {
            mp_bg_sw_toggle(bg);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
            mp_audio_sfx(ctx->audio, MP_SFX_TAP);
        }
    } else if (st->tab == 2u) {
        if (!bg) return;
        /* Tap inner timer readout -> Start/Pause */
        int dx = ev->x - TIMER_CX;
        int dy = ev->y - TIMER_CY;
        if (dx * dx + dy * dy < 52 * 52) {
            if (bg->timer_rem_ms == 0u) mp_bg_timer_start(bg, (uint32_t)st->timer_set_min * 60u);
            else mp_bg_timer_toggle(bg);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
            mp_audio_sfx(ctx->audio, MP_SFX_TAP);
            return;
        }
        /* 5 flat text presets (1m / 3m / 5m / 10m / 15m) at y=296..350 */
        if (mp_box_hit(clk_presets, ev->x, ev->y)) {
            int idx = (ev->x - clk_presets.x) * 5 / clk_presets.w;
            uint16_t pm = k_timer_presets[idx];
            st->timer_set_min = pm;
            mp_bg_timer_reset(bg);
            bg->timer_total_ms = (uint32_t)pm * 60000u;
            bg->timer_rem_ms = bg->timer_total_ms;
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            mp_audio_sfx(ctx->audio, MP_SFX_TAP);
            return;
        }
        /* Reset | Start/Pause flat keycaps */
        if (mp_box_hit(clk_timer_reset, ev->x, ev->y)) {
            if (bg->timer_total_ms == 0u) bg->timer_total_ms = (uint32_t)st->timer_set_min * 60000u;
            mp_bg_timer_reset(bg);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            mp_audio_sfx(ctx->audio, MP_SFX_TAP);
        } else if (mp_box_hit(clk_timer_toggle, ev->x, ev->y)) {
            if (bg->timer_rem_ms == 0u) mp_bg_timer_start(bg, (uint32_t)st->timer_set_min * 60u);
            else mp_bg_timer_toggle(bg);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
            mp_audio_sfx(ctx->audio, MP_SFX_TAP);
        }
    } else {
        /* Reset pill (+4.5h · 回此刻) */
        if (st->scrub_offset_min != 0 && mp_box_hit(clk_world_reset, ev->x, ev->y)) {
            st->scrub_offset_min = 0;
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
            mp_audio_sfx(ctx->audio, MP_SFX_TAP);
            return;
        }
        /* Direct tap on 24h Braun scrubber ruler */
        if (ev->y >= 388 && ev->y < MP_COMPACT_TAB_TOP) {
            clk_apply_world_scrub(ctx, st, clk_world_ruler_x_to_off(ev->x));
            return;
        }
        /* World GMT 5-row table (y=54..354, 60px/row): tap row 1..3 cycles store city, row 4 cycles extra_city */
        if (ev->y >= WORLD_ROW_Y0 && ev->y < WORLD_ROW_Y0 + 5 * WORLD_ROW_H) {
            int row = (ev->y - WORLD_ROW_Y0) / WORLD_ROW_H;
            if (row >= 1 && row <= 3) {
                if (!cfg) return;
                int slot = row - 1;
                cfg->world_cities[slot] = (uint8_t)((cfg->world_cities[slot] + 1u) % 12u);
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                if (ctx->request_save) ctx->request_save(ctx);
            } else if (row == 4) {
                st->extra_city = (uint8_t)((st->extra_city + 1u) % 12u);
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            } else if (row == 0) {
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                if (ctx->toast) {
                    char off[16], msg[48];
                    uint32_t ep = ctx->sensors ? ctx->sensors->epoch_s : 0u;
                    mp_tz_format_offset(mp_tz_current_offset_min(cfg, ep), off, sizeof(off));
                    snprintf(msg, sizeof(msg), ctx->lang_en ? "Local (%s)" : "本地 (%s)", off);
                    ctx->toast(ctx, msg);
                }
            }
        }
    }
}

static bool clk_mcp_cmd(mp_ctx_t *ctx, void *state, const char *action,
                        int32_t p1, const char *p2, char *reply, size_t cap)
{
    clock_state_t *st = (clock_state_t *)state;
    if (!ctx || !st || !action) return false;

    if (strcmp(action, "tab") == 0) {
        uint8_t next = (uint8_t)mp_clampi((int)p1, 0, 3);
        if (p2 && p2[0]) {
            if (strcmp(p2, "alarm") == 0) next = 0u;
            else if (strcmp(p2, "stopwatch") == 0 || strcmp(p2, "stop") == 0) next = 1u;
            else if (strcmp(p2, "timer") == 0) next = 2u;
            else if (strcmp(p2, "world") == 0) next = 3u;
        }
        st->tab = next;
        if (reply && cap > 0u) snprintf(reply, cap, "{\"tab\":%u}", (unsigned)st->tab);
        return true;
    }
    if (strcmp(action, "alarm_toggle") == 0 && ctx->store) {
        uint8_t idx = (p1 >= 0 && p1 <= 1) ? (uint8_t)p1 : (uint8_t)(st->sel_alarm & 1u);
        ctx->store->alarms[idx].enabled = ctx->store->alarms[idx].enabled ? 0u : 1u;
        if (ctx->request_save) ctx->request_save(ctx);
        if (reply && cap > 0u) {
            snprintf(reply, cap, "{\"alarm\":%u,\"enabled\":%s}",
                     (unsigned)idx, ctx->store->alarms[idx].enabled ? "true" : "false");
        }
        return true;
    }
    if (strcmp(action, "sw_toggle") == 0 && ctx->bg) {
        st->tab = 1u;
        mp_bg_sw_toggle(ctx->bg);
        if (reply && cap > 0u) snprintf(reply, cap, "{\"sw_running\":%s}", ctx->bg->sw_running ? "true" : "false");
        return true;
    }
    if (strcmp(action, "sw_lap") == 0 && ctx->bg) {
        st->tab = 1u;
        mp_bg_sw_lap(ctx->bg);
        if (reply && cap > 0u) snprintf(reply, cap, "{\"laps\":%u}", (unsigned)ctx->bg->sw_lap_count);
        return true;
    }
    if (strcmp(action, "sw_reset") == 0 && ctx->bg) {
        st->tab = 1u;
        mp_bg_sw_reset(ctx->bg);
        if (reply && cap > 0u) snprintf(reply, cap, "{\"sw_reset\":true}");
        return true;
    }
    if (strcmp(action, "timer_start") == 0 && ctx->bg) {
        st->tab = 2u;
        int mins = mp_clampi((int)p1 > 0 ? (int)p1 : (int)st->timer_set_min, 1, 60);
        st->timer_set_min = (uint8_t)mins;
        mp_bg_timer_start(ctx->bg, (uint32_t)mins * 60u);
        if (reply && cap > 0u) snprintf(reply, cap, "{\"timer_min\":%d}", mins);
        return true;
    }
    if (strcmp(action, "timer_toggle") == 0 && ctx->bg) {
        st->tab = 2u;
        mp_bg_timer_toggle(ctx->bg);
        if (reply && cap > 0u) snprintf(reply, cap, "{\"timer_running\":%s}", ctx->bg->timer_running ? "true" : "false");
        return true;
    }
    if (strcmp(action, "timer_reset") == 0 && ctx->bg) {
        st->tab = 2u;
        mp_bg_timer_reset(ctx->bg);
        if (reply && cap > 0u) snprintf(reply, cap, "{\"timer_reset\":true}");
        return true;
    }
    return false;
}

static void save_session(void *dst, const void *state)
{
    clock_state_t *v = dst;
    memcpy(dst, state, sizeof(clock_state_t));
    v->painted_tab = UINT8_MAX;
    v->press_x = v->press_y = 0;
    v->drag_plate = -1;
    v->dial_dragging = v->drag_moved = false;
    v->world_scrubbing = v->world_scrub_moved = v->world_scrub_direct = false;
}

static void restore_session(void *state, const void *src)
{
    memcpy(state, src, sizeof(clock_state_t));
}

static uint8_t clock_session_tab(const void *state)
{
    return ((const clock_state_t *)state)->tab;
}

const mp_app_desc_t mp_app_clock = {
    MP_INFO_CLOCK,
    .flags = MP_APP_FLAG_NONE,
    .save_session = save_session,
    .restore_session = restore_session,
    .session_tab = clock_session_tab,
    .state_size = sizeof(clock_state_t),
    .on_enter = clk_enter,
    .on_exit = clk_exit,
    .on_input = clk_input,
    .on_tick = clk_tick,
    .on_render = clk_render,
    .on_mcp_cmd = clk_mcp_cmd,
};
