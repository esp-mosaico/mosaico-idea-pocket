// SPDX-License-Identifier: Apache-2.0
#include "fans_private.h"
#include "mp_components.h"
#include "mp_audio.h"

#include <stdio.h>
#include <string.h>

/* Live Bilibili follower counter. Only validated observations drive the
 * split-flap display, daily history, recent samples and growth feedback. */

static uint32_t bf_add_sat(uint32_t a, uint32_t b)
{
    return (UINT32_MAX - a < b) ? UINT32_MAX : (a + b);
}

static unsigned bf_decimal_digits(uint64_t v)
{
    unsigned n = 1u;
    while (v >= 10u) {
        v /= 10u;
        ++n;
    }
    return n;
}

static char bf_digit_at(uint64_t v, unsigned pos)
{
    while (pos--) v /= 10u;
    return (char)('0' + (v % 10u));
}

/* ============================================================================
 * Authoritative Split-Flap Counter Model (Exact Flip & Carry Cascade)
 * ============================================================================ */
static void b_fans_set_growth_effect(b_fans_model_t *m, uint64_t growth)
{
    if (growth <= 1u) {
        m->growth_tier = B_FANS_GROWTH_SINGLE;
        m->celebration_duration_ms = 650u;
    } else if (growth < 10u) {
        m->growth_tier = B_FANS_GROWTH_SMALL;
        m->celebration_duration_ms = 900u;
    } else if (growth < 50u) {
        m->growth_tier = B_FANS_GROWTH_BURST;
        m->celebration_duration_ms = 1300u;
    } else {
        m->growth_tier = B_FANS_GROWTH_SURGE;
        m->celebration_duration_ms = 1800u;
    }
    m->celebration_ms = m->celebration_duration_ms;
}

static void b_fans_begin_flip(b_fans_model_t *m, uint64_t target)
{
    if (m->reduced_motion || m->displayed == target) {
        m->displayed = target;
        m->flipping = false;
        return;
    }
    m->flip_from = m->displayed;
    m->flip_to = target;
    m->flip_ms = 0u;
    m->flipping = true;
}

static void b_fans_clear_inspection(b_fans_model_t *m);

static void bf_sample(b_fans_model_t *m, bool foreground)
{
    const mp_fans_account_t *a = m->data;
    const mp_fans_log_t *log = &a->log;
    if (!log->history_count || log->observed_at_s == m->seen_at_s) return;
    uint64_t before = m->count;
    bool animate = foreground && m->baseline && a->status == MP_FANS_LIVE && a->live_point_count &&
                   !a->live_points[a->live_point_count - 1].background &&
                   log->observed_at_s - m->seen_at_s <= 30;
    if (m->seen_at_s && (m->seen_at_s + 28800u) / 86400u != a->live_day)
        b_fans_clear_inspection(m);
    m->seen_at_s = log->observed_at_s;
    m->count = log->history[log->history_count - 1].last;
    m->baseline = true;
    if (!animate) {
        m->displayed = m->count;
        m->flipping = false;
        m->queued = false;
        return;
    }
    if (m->count > before) {
        m->growth = m->count - before;
        b_fans_set_growth_effect(m, m->growth);
    }
    if (m->flipping) {
        m->queued_target = m->count;
        m->queued = (m->queued_target != m->flip_to);
    } else {
        b_fans_begin_flip(m, m->count);
    }
}

unsigned b_fans_digit_count(const b_fans_model_t *m)
{
    uint64_t c = (m->flipping && m->flip_from > m->flip_to) ? m->flip_from
               : m->flipping ? m->flip_to
               : m->displayed;
    unsigned n = bf_decimal_digits(c);
    return (n < 5u) ? 5u : n;
}

b_fans_digit_t b_fans_digit(const b_fans_model_t *m, unsigned from_right)
{
    b_fans_digit_t d = {0};
    if (from_right >= B_FANS_DIGITS) return d;
    d.before = bf_digit_at(m->flipping ? m->flip_from : m->displayed, from_right);
    d.after = bf_digit_at(m->flipping ? m->flip_to : m->displayed, from_right);
    d.changing = m->flipping && (d.before != d.after);
    if (d.changing) {
        unsigned rank = 0u;
        for (unsigned i = 0u; i < from_right; ++i) {
            if (bf_digit_at(m->flip_from, i) != bf_digit_at(m->flip_to, i)) ++rank;
        }
        uint32_t delay = (uint32_t)rank * B_FANS_CARRY_MS;
        d.elapsed_ms = (m->flip_ms > delay) ? (m->flip_ms - delay) : 0u;
        if (d.elapsed_ms > B_FANS_FLIP_MS) d.elapsed_ms = B_FANS_FLIP_MS;
    }
    return d;
}

static void b_fans_model_tick(b_fans_model_t *m, uint32_t dt_ms)
{
    m->celebration_ms = (m->celebration_ms > dt_ms) ? (m->celebration_ms - dt_ms) : 0u;
    if (m->flipping) {
        m->flip_ms = bf_add_sat(m->flip_ms, dt_ms);
        unsigned changed = 0u;
        for (unsigned i = 0u; i < B_FANS_DIGITS; ++i) {
            if (bf_digit_at(m->flip_from, i) != bf_digit_at(m->flip_to, i)) ++changed;
        }
        uint32_t dur = B_FANS_FLIP_MS + (changed > 0u ? (changed - 1u) : 0u) * B_FANS_CARRY_MS;
        if (m->flip_ms >= dur || m->reduced_motion) {
            m->displayed = m->flip_to;
            m->flipping = false;
            if (m->queued) {
                m->queued = false;
                b_fans_begin_flip(m, m->queued_target);
            }
        }
    }
}

bool b_fans_delta(const b_fans_model_t *m, unsigned days, int64_t *delta)
{
    if (!delta || !m->data->log.history_count || days == 0u || days > B_FANS_HISTORY) return false;
    const b_fans_day_t *last = &m->data->log.history[m->data->log.history_count - 1u];
    if (last->day < days) return false;
    uint32_t base_day = last->day - days;
    for (unsigned i = 0u; i < m->data->log.history_count; ++i) {
        const b_fans_day_t *cur = &m->data->log.history[i];
        if (cur->day == base_day) {
            *delta = (int64_t)last->last - (int64_t)cur->last;
            return true;
        }
        if (cur->day == base_day + 1u && cur->baseline_known) {
            *delta = (int64_t)last->last - (int64_t)cur->first;
            return true;
        }
    }
    return false;
}

bool b_fans_today_delta(const b_fans_model_t *m, int64_t *delta)
{
    if (!m || !delta || !m->data->log.history_count) return false;
    const b_fans_day_t *today = &m->data->log.history[m->data->log.history_count - 1u];
    *delta = (int64_t)today->last - (int64_t)today->first;
    return true;
}

bool b_fans_chart_range(const b_fans_model_t *m, unsigned days, b_fans_chart_range_t *rng)
{
    if (!m->data->log.history_count || !days) return false;
    rng->last = m->data->log.history_count - 1u;
    rng->first = rng->last;
    rng->last_day = m->data->log.history[rng->last].day;
    while (rng->first > 0u && rng->last_day - m->data->log.history[rng->first - 1u].day < days) {
        --rng->first;
    }
    rng->first_day = rng->last_day - days + 1u;
    rng->low = m->data->log.history[rng->first].last;
    rng->high = rng->low;
    for (unsigned i = rng->first; i <= rng->last; ++i) {
        if (m->data->log.history[i].last < rng->low) rng->low = m->data->log.history[i].last;
        if (m->data->log.history[i].last > rng->high) rng->high = m->data->log.history[i].last;
    }
    return true;
}

static bool b_fans_inspect_day(b_fans_model_t *m, uint32_t req)
{
    if (!m->data->log.history_count || !m->trend_days) return false;
    uint32_t latest = m->data->log.history[m->data->log.history_count - 1u].day;
    unsigned closest = m->data->log.history_count - 1u;
    uint32_t best_dist = UINT32_MAX;
    for (unsigned i = 0u; i < m->data->log.history_count; ++i) {
        uint32_t cur_day = m->data->log.history[i].day;
        if (latest - cur_day >= m->trend_days) continue;
        uint32_t dist = (req > cur_day) ? (req - cur_day) : (cur_day - req);
        if (dist < best_dist) {
            best_dist = dist;
            closest = i;
        }
    }
    m->inspected_day = m->data->log.history[closest].day;
    m->trend_inspecting = true;
    return true;
}

const b_fans_day_t *b_fans_inspected_day(const b_fans_model_t *m)
{
    if (!m->trend_inspecting || !m->data->log.history_count || !m->trend_days) return NULL;
    uint32_t latest = m->data->log.history[m->data->log.history_count - 1u].day;
    for (unsigned i = 0u; i < m->data->log.history_count; ++i) {
        if (m->data->log.history[i].day == m->inspected_day && latest - m->inspected_day < m->trend_days) {
            return &m->data->log.history[i];
        }
    }
    return NULL;
}

static void b_fans_clear_inspection(b_fans_model_t *m)
{
    m->trend_inspecting = false;
    m->inspected_day = 0u;
    m->trend_comparing = false;
    m->comparison_anchor_day = 0u;
}

bool b_fans_comparison(const b_fans_model_t *m,
                              const b_fans_day_t **earlier,
                              const b_fans_day_t **later)
{
    if (!earlier || !later || !m->trend_comparing) return false;
    const b_fans_day_t *sel = b_fans_inspected_day(m);
    const b_fans_day_t *anc = NULL;
    if (!sel) return false;
    uint32_t latest = m->data->log.history[m->data->log.history_count - 1u].day;
    for (unsigned i = 0u; i < m->data->log.history_count; ++i) {
        if (m->data->log.history[i].day == m->comparison_anchor_day &&
            latest - m->data->log.history[i].day < m->trend_days) {
            anc = &m->data->log.history[i];
        }
    }
    if (!anc || anc->day == sel->day) return false;
    *earlier = (anc->day <= sel->day) ? anc : sel;
    *later = (anc->day <= sel->day) ? sel : anc;
    return true;
}

static bool b_fans_begin_comparison(b_fans_model_t *m)
{
    const b_fans_day_t *earlier = NULL;
    const b_fans_day_t *later = NULL;
    if (b_fans_comparison(m, &earlier, &later)) return true;
    if (m->data->log.history_count < 2u || !m->trend_days) return false;
    const b_fans_day_t *sel = b_fans_inspected_day(m);
    uint32_t latest = m->data->log.history[m->data->log.history_count - 1u].day;
    unsigned first = m->data->log.history_count - 1u;
    while (first > 0u && latest - m->data->log.history[first - 1u].day < m->trend_days) --first;
    if (first == m->data->log.history_count - 1u) return false;
    if (sel) {
        m->comparison_anchor_day = sel->day;
    } else {
        m->comparison_anchor_day = m->data->log.history[first].day;
        (void)b_fans_inspect_day(m, latest);
    }
    m->trend_comparing = true;
    return true;
}

/* ============================================================================
 * Account scheduling and feedback
 * ============================================================================ */
static void bf_play_growth_feedback(mp_ctx_t *ctx, b_fans_growth_tier_t tier)
{
    if (!ctx) return;
    if (tier == B_FANS_GROWTH_SURGE) {
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
        mp_audio_sfx(ctx->audio, MP_SFX_SUCCESS);
    } else if (tier == B_FANS_GROWTH_BURST) {
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
        mp_audio_note(ctx->audio, MP_WAVE_SINE, 880.0f, 1174.66f, 90u, 0.22f);
    } else if (tier == B_FANS_GROWTH_SMALL) {
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        mp_audio_note(ctx->audio, MP_WAVE_SINE, 784.0f, 987.77f, 60u, 0.18f);
    } else {
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        mp_audio_note(ctx->audio, MP_WAVE_CLICK, 1080.0f, 440.0f, 20u, 0.15f);
    }
}

static void bf_select(bfans_state_t *st, uint8_t slot)
{
    st->preset_idx = slot;
    st->flap_click_mask = 0;
    b_fans_model_t *m = &st->accounts[slot];
    m->displayed = m->count;
    m->flipping = m->queued = false;
    m->celebration_ms = 0;
    b_fans_clear_inspection(m);
}

static void bf_load_custom_uid(bfans_state_t *st, const char *uid)
{
    bool changed = strcmp(st->service->accounts[BF_CUSTOM_UID].log.uid, uid) != 0;
    unsigned slot = mp_fans_set_custom(st->service, uid);
    if (changed && (slot == BF_CUSTOM_UID || !*uid)) {
        b_fans_model_t *custom = &st->accounts[BF_CUSTOM_UID];
        memset(custom, 0, sizeof(*custom));
        custom->data = &st->service->accounts[BF_CUSTOM_UID];
    }
    bf_select(st, (uint8_t)slot);
}

static void bf_refresh(mp_ctx_t *ctx, bfans_state_t *st)
{
    for (unsigned i = 0; i < BF_SLOTS; ++i) {
        if (st->tab == BF_TAB_ACCOUNT || i == st->preset_idx)
            mp_fans_refresh(st->service, i, ctx->now_ms);
    }
    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
}

/* ============================================================================
 * Trend Inspection Helper
 * ============================================================================ */
static void bf_trend_inspect_x(mp_ctx_t *ctx, bfans_state_t *st, int x)
{
    b_fans_model_t *m = &st->accounts[st->preset_idx];
    b_fans_chart_range_t rng;
    if (!b_fans_chart_range(m, m->trend_days, &rng)) return;

    int cx = mp_clampi(x, BF_PLOT_L, BF_PLOT_R);
    uint32_t span = rng.last_day - rng.first_day;
    uint32_t req = rng.first_day +
                   (uint32_t)(((uint64_t)(cx - BF_PLOT_L) * (uint64_t)span +
                               (uint64_t)(BF_PLOT_R - BF_PLOT_L) / 2u) /
                              (uint64_t)(BF_PLOT_R - BF_PLOT_L));
    bool was_sel = m->trend_inspecting;
    uint32_t prev = m->inspected_day;
    if (b_fans_inspect_day(m, req) && (!was_sel || prev != m->inspected_day)) {
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
    }
}

/* ============================================================================
 * App Lifecycle Callbacks (enter, exit, tick, input, render)
 * ============================================================================ */
static void bf_enter(mp_ctx_t *ctx, void *state, uint8_t tab)
{
    if (!state) return;
    bfans_state_t *st = (bfans_state_t *)state;
    memset(st, 0, sizeof(*st));
    uint8_t init_tab = tab;
    if (init_tab == 0u && ctx && ctx->initial_tab <= 2u) {
        init_tab = ctx->initial_tab;
    }
    st->tab = (init_tab <= 2u) ? init_tab : (uint8_t)BF_TAB_HOME;
    st->service = &ctx->bg->fans;
    for (unsigned i = 0; i < BF_SLOTS; ++i) {
        st->accounts[i].data = &st->service->accounts[i];
        bf_sample(&st->accounts[i], false);
    }
    bf_select(st, 0);
    bf_view_acquire();
}

static void bf_exit(mp_ctx_t *ctx, void *state)
{
    (void)ctx;
    (void)state;
    bf_view_release();
}

static bool bf_back(mp_ctx_t *ctx, void *state)
{
    (void)ctx;
    bfans_state_t *st = (bfans_state_t *)state;
    if (!st) return false;
    if (st->tab == BF_TAB_UID) {
        st->tab = BF_TAB_ACCOUNT;
        return true;
    }
    if (st->tab != BF_TAB_HOME) {
        st->tab = BF_TAB_HOME;
        st->chart_drag = false;
        st->chart_drag_block_swipe = false;
        return true;
    }
    return false;
}

/* Restore navigation only. The shell has kept collecting readings. */
static void bf_save_session(void *dst, const void *state)
{
    const bfans_state_t *st = state;
    bfans_state_t *saved = dst;
    memset(saved, 0, sizeof(*saved));
    saved->tab = st->tab;
    saved->preset_idx = st->preset_idx;
    saved->uid_replace_on_type = st->uid_replace_on_type;
    for (unsigned i = 0; i < BF_SLOTS; ++i) {
        saved->accounts[i].trend_days = st->accounts[i].trend_days;
        memcpy(saved->accounts[i].edit_uid, st->accounts[i].edit_uid, sizeof(st->accounts[i].edit_uid));
    }
}

static void bf_restore_session(void *state, const void *src)
{
    bfans_state_t *st = state;
    const bfans_state_t *saved = src;
    st->tab = saved->tab;
    st->uid_replace_on_type = saved->uid_replace_on_type;
    for (unsigned i = 0; i < BF_SLOTS; ++i) {
        st->accounts[i].trend_days = saved->accounts[i].trend_days;
        memcpy(st->accounts[i].edit_uid, saved->accounts[i].edit_uid, sizeof(st->accounts[i].edit_uid));
    }
    bf_select(st, saved->preset_idx);
}

static void bf_tick(mp_ctx_t *ctx, void *state, uint32_t dt_ms)
{
    if (!state) return;
    bfans_state_t *st = (bfans_state_t *)state;
    b_fans_model_t *m = &st->accounts[st->preset_idx];
    for (unsigned i = 0; i < BF_SLOTS; ++i) {
        b_fans_model_t *row = &st->accounts[i];
        bool foreground = row == m && st->tab == BF_TAB_HOME;
        uint64_t previous = row->seen_at_s;
        bf_sample(row, foreground);
        if (foreground && row->seen_at_s != previous && row->celebration_ms)
            bf_play_growth_feedback(ctx, row->growth_tier);
    }
    if (dt_ms > 50u) dt_ms = 50u;
    st->anim_ms = bf_add_sat(st->anim_ms, dt_ms);

    /* Advance split-flap animation & fire mechanical ticks per falling flap */
    bool was_flipping = m->flipping;
    b_fans_model_tick(m, dt_ms);
    if (m->flipping) {
        unsigned digits = b_fans_digit_count(m);
        for (unsigned i = 0u; i < digits && i < B_FANS_DIGITS; ++i) {
            b_fans_digit_t d = b_fans_digit(m, i);
            uint16_t bit = (uint16_t)(1u << i);
            if (d.changing && d.elapsed_ms >= (B_FANS_FLIP_MS / 2u) &&
                (st->flap_click_mask & bit) == 0u) {
                st->flap_click_mask |= bit;
                if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                if (ctx && ctx->audio) {
                    mp_audio_note(ctx->audio, MP_WAVE_CLICK,
                                  1050.0f + (float)i * 75.0f, 360.0f, 16u, 0.16f);
                }
            }
        }
    } else if (was_flipping) {
        st->flap_click_mask = 0u;
    }
}

static void bf_input(mp_ctx_t *ctx, void *state, const mp_input_evt_t *ev)
{
    if (!ctx || !state || !ev) return;
    bfans_state_t *st = (bfans_state_t *)state;
    b_fans_model_t *m = &st->accounts[st->preset_idx];

    if (ev->type == MP_INP_DOWN) {
        st->press_x = ev->x;
        st->press_y = ev->y;
        st->chart_drag = false;
        st->chart_drag_block_swipe = false;
    } else if (ev->type == MP_INP_MOVE || ev->type == MP_INP_UP) {
        st->press_x = st->press_y = 0;
    }
    if (ev->type == MP_INP_LONG_PRESS && st->chart_drag && st->tab == BF_TAB_TREND) {
        if (m->trend_comparing) b_fans_clear_inspection(m);
        bf_trend_inspect_x(ctx, st, ev->x);
        if (b_fans_begin_comparison(m)) {
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
        } else if (ctx->toast) {
            ctx->toast(ctx, ctx->lang_en ? "Need two days" : "至少需要两天数据");
        }
        return;
    }
    if (ev->type == MP_INP_IMU_SHAKE && st->tab == BF_TAB_HOME) {
        bf_refresh(ctx, st);
        return;
    }

    if (ev->type == MP_INP_INTERACT_LEFT || ev->type == MP_INP_INTERACT_RIGHT) {
        if (st->tab != BF_TAB_UID) {
            uint8_t next_tab = st->tab;
            if (ev->type == MP_INP_INTERACT_RIGHT && st->tab < BF_TAB_ACCOUNT) {
                next_tab = (uint8_t)(st->tab + 1u);
            } else if (ev->type == MP_INP_INTERACT_LEFT && st->tab > BF_TAB_HOME) {
                next_tab = (uint8_t)(st->tab - 1u);
            }
            if (next_tab != st->tab) {
                st->tab = next_tab;
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            }
        }
        return;
    }

    /* BOOT refreshes without modifying any observation. */
    if (ev->type == MP_INP_BOOT_CLICK) {
        if (st->tab != BF_TAB_HOME) {
            st->tab = BF_TAB_HOME;
        }
        bf_refresh(ctx, st);
        return;
    }

    /* Trend chart drag scrubbing (y=154..372) */
    if (st->tab == BF_TAB_TREND && m->trend_days) {
        if (ev->type == MP_INP_DOWN && mp_ui_hit_rect(ev->x, ev->y, 16, 154, 448, 218)) {
            st->chart_drag = true;
            st->chart_drag_block_swipe = true;
            bf_trend_inspect_x(ctx, st, ev->x);
            return;
        }
        if (ev->type == MP_INP_MOVE && st->chart_drag) {
            bf_trend_inspect_x(ctx, st, ev->x);
            return;
        }
        if (ev->type == MP_INP_UP && st->chart_drag) {
            st->chart_drag = false;
            return;
        }
    }

    /* Swipe left/right navigation across primary tabs */
    if (ev->type == MP_INP_SWIPE_LEFT || ev->type == MP_INP_SWIPE_RIGHT) {
        if (st->chart_drag_block_swipe) {
            st->chart_drag_block_swipe = false;
            return;
        }
        if (st->tab == BF_TAB_UID) {
            if (ev->type == MP_INP_SWIPE_RIGHT) {
                st->tab = BF_TAB_ACCOUNT;
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            }
            return;
        }
        uint8_t next_tab = st->tab;
        if (ev->type == MP_INP_SWIPE_LEFT && st->tab < BF_TAB_ACCOUNT) {
            next_tab = (uint8_t)(st->tab + 1u);
        } else if (ev->type == MP_INP_SWIPE_RIGHT && st->tab > BF_TAB_HOME) {
            next_tab = (uint8_t)(st->tab - 1u);
        }
        if (next_tab != st->tab) {
            st->tab = next_tab;
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        }
        return;
    }

    /* Accept both TAP and rapid DOUBLE_TAP (essential for fast UID typing & rapid flips) */
    if (ev->type != MP_INP_TAP && ev->type != MP_INP_DOUBLE_TAP) return;
    st->chart_drag_block_swipe = false;

    if (st->tab == BF_TAB_HOME) {
        if (mp_ui_hit_back(ev->x, ev->y)) {
            if (ctx->go_home) ctx->go_home(ctx);
            return;
        }
        if (mp_ui_hit_header_right(ev->x, ev->y) ||
            mp_ui_hit_rect(ev->x, ev->y, 12, 144, 456, 166)) {
            bf_refresh(ctx, st);
            return;
        }
        /* Sparkline row tap -> open Trend tab */
        if (mp_ui_hit_rect(ev->x, ev->y, 16, 348, 448, 52)) {
            st->tab = BF_TAB_TREND;
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            return;
        }
        bool trend = mp_box_hit(bf_trend_action, ev->x, ev->y);
        if (trend || mp_box_hit(bf_account_action, ev->x, ev->y)) {
            st->tab = trend ? BF_TAB_TREND : BF_TAB_ACCOUNT;
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            return;
        }
    } else if (st->tab == BF_TAB_TREND) {
        /* Top-left '<' returns to HOME */
        if (mp_ui_hit_back(ev->x, ev->y)) {
            st->tab = BF_TAB_HOME;
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            return;
        }
        /* Top-right action resets day inspection / comparison */
        if (mp_ui_hit_header_right(ev->x, ev->y) && (m->trend_inspecting || m->trend_comparing)) {
            b_fans_clear_inspection(m);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            return;
        }
        /* Chart tap to inspect day */
        if (mp_ui_hit_rect(ev->x, ev->y, 16, 154, 448, 218)) {
            bf_trend_inspect_x(ctx, st, ev->x);
            return;
        }
        int index = mp_compact_tab_at(ev->x, ev->y, 4);
        if (index >= 0) {
            if (index < 3) {
                m->trend_days = index == 0 ? 0 : index == 1 ? 7 : 30;
                b_fans_clear_inspection(m);
            } else if (m->trend_comparing) {
                b_fans_clear_inspection(m);
            } else {
                if (!m->trend_days) m->trend_days = 7;
                if (!b_fans_begin_comparison(m) && ctx->toast)
                    ctx->toast(ctx, ctx->lang_en ? "Need two days" : "至少需要两天数据");
            }
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            return;
        }
    } else if (st->tab == BF_TAB_ACCOUNT) {
        /* Top-left '<' returns to HOME */
        if (mp_ui_hit_back(ev->x, ev->y)) {
            st->tab = BF_TAB_HOME;
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            return;
        }
        if (mp_ui_hit_header_right(ev->x, ev->y)) {
            bf_refresh(ctx, st);
            return;
        }
        if (ev->y >= BF_ACCOUNT_TOP && ev->y < BF_CUSTOM_Y) {
            uint8_t idx = (uint8_t)((ev->y - BF_ACCOUNT_TOP) / BF_ACCOUNT_ROW_H);
            if (st->preset_idx != idx) bf_select(st, idx);
            st->tab = BF_TAB_HOME;
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
            if (ctx->toast) ctx->toast(ctx, bf_account_label(st, ctx->lang_en));
            return;
        }
        if (ev->y >= BF_CUSTOM_Y && ev->y < BF_ACCOUNT_BOTTOM) {
            const char *uid = st->accounts[BF_CUSTOM_UID].data->log.uid;
            if (uid[0] && ev->x < 380) {
                bf_select(st, BF_CUSTOM_UID);
                st->tab = BF_TAB_HOME;
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
                return;
            }
            memcpy(m->edit_uid, uid, sizeof(m->edit_uid));
            st->uid_replace_on_type = true;
            st->tab = BF_TAB_UID;
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            return;
        }
        if (ev->y >= BF_ACCOUNT_BOTTOM) {
            st->tab = BF_TAB_HOME;
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            return;
        }
    } else if (st->tab == BF_TAB_UID) {
        /* Top-left '<' returns to ACCOUNT */
        if (mp_ui_hit_back(ev->x, ev->y)) {
            st->tab = BF_TAB_ACCOUNT;
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            return;
        }
        /* Top-right action or tapping UID input box clears UID */
        if (mp_ui_hit_header_right(ev->x, ev->y) || mp_box_hit(bf_uid_field, ev->x, ev->y)) {
            m->edit_uid[0] = '\0';
            st->uid_replace_on_type = false;
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            return;
        }
        for (int key = 0; key < 12; ++key) {
            if (mp_box_hit(bf_key(key), ev->x, ev->y)) {
                size_t len = strlen(m->edit_uid);
                if (key == 9) {
                    /* Delete */
                    st->uid_replace_on_type = false;
                    if (len > 0u) {
                        m->edit_uid[len - 1u] = '\0';
                        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                        mp_audio_sfx(ctx->audio, MP_SFX_TAP);
                    }
                } else if (key == 11) {
                    /* Confirm */
                    if (!len && st->accounts[BF_CUSTOM_UID].data->log.uid[0]) {
                        bf_load_custom_uid(st, "");
                        st->tab = BF_TAB_ACCOUNT;
                        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
                    } else if (mp_fans_valid_uid(m->edit_uid)) {
                        char target_uid[sizeof(m->edit_uid)];
                        snprintf(target_uid, sizeof(target_uid), "%s", m->edit_uid);
                        bf_load_custom_uid(st, target_uid);
                        st->tab = BF_TAB_HOME;
                        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
                        mp_audio_sfx(ctx->audio, MP_SFX_SUCCESS);
                        if (ctx->toast) {
                            ctx->toast(ctx, ctx->lang_en ? "UID Updated" : "UID 已更新");
                        }
                    } else {
                        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_HEAVY);
                        mp_audio_sfx(ctx->audio, MP_SFX_ERROR);
                    }
                } else {
                    char ch = (key == 10) ? '0' : (char)('1' + key);
                    if (st->uid_replace_on_type) {
                        st->uid_replace_on_type = false;
                        m->edit_uid[0] = '\0';
                        len = 0u;
                    }
                    if (len == 0u && ch == '0') {
                        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_HEAVY);
                    } else if (len < B_FANS_UID_DIGITS) {
                        m->edit_uid[len] = ch;
                        m->edit_uid[len + 1u] = '\0';
                        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                        mp_audio_sfx(ctx->audio, MP_SFX_TAP);
                    }
                }
                return;
            }
        }
    }
}

static uint8_t bf_session_tab(const void *state)
{
    const bfans_state_t *st = state;
    return st->tab == BF_TAB_UID ? BF_TAB_ACCOUNT : st->tab;
}

const mp_app_desc_t mp_app_morse = {
    MP_INFO_FANS,
    .flags = 0,
    .state_size = sizeof(bfans_state_t),
    .on_enter = bf_enter,
    .on_exit = bf_exit,
    .save_session = bf_save_session,
    .restore_session = bf_restore_session,
    .session_tab = bf_session_tab,
    .on_input = bf_input,
    .on_tick = bf_tick,
    .on_render = bf_render,
    .on_back = bf_back,
};
