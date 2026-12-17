// SPDX-License-Identifier: Apache-2.0
/**
 * Page 1 Slot 5: Braun / Muji Editorial Tabletop Calendar & Countdown (日历)
 *  - Pure #000000 OLED chassis, slim editorial top row (y=12..48) with
 *    borderless '<' back, bold YYYY年 MM月 (MP_FONT_LG), clean '<'/'>' arrows,
 *    and plain-text 今日 jump.
 *  - Tab 0 (农历月历): 1px top hairline, weekend-highlighted weekday header,
 *    generous 7x6 calendar matrix (60x44px cells, #FF4C01 Today solid circle,
 *    centered orange countdown dot, horizontal selection underline), and
 *    editorial lunar / solar-term / 宜忌 footer strip (y=364..428).
 *  - Tab 1 (倒数日): pure-black hairline-separated milestone rows with giant
 *    right-aligned #FF4C01 day count + flat '+ 新建' / '编辑' controls.
 *  - Slim flat bottom tab line.
 */
#include "mp_apps_decl.h"
#include "mp_compact_ui.h"
#include "mp_font.h"
#include "mp_lunar.h"
#include "mp_store.h"
#include "mp_theme.h"
#include "mp_ui.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* -------------------------------------------------------------------------- */
/* Braun / Muji OLED True-Black Editorial Design Tokens (R60-safe 480x480)    */
/* -------------------------------------------------------------------------- */
#define CAL_C_INK           MP_C_TEXT                    /* #FCFCFF */
#define CAL_C_WEEKEND       mp_rgb565(0xDCDFE8u)         /* crisp warm white */
#define CAL_C_SEC           MP_C_TEXT_SEC                /* #91919B */
#define CAL_C_QUIET         mp_rgb565(0x666A74u)         /* calm editorial grey */
#define CAL_C_MUTED         mp_rgb565(0x4C505Au)         /* past / inactive */
#define CAL_C_RULE          mp_rgb565(0x24262Au)         /* 1px crisp hairline */
#define CAL_C_RULE_SUB      mp_rgb565(0x181A1Fu)         /* subtle inner rule */
#define CAL_C_TERM_DOT      mp_rgb565(0xA87A44u)         /* lunar term/fest dot */
#define CAL_C_DANGER        mp_rgb565(MP_RGB_BRAND_RED)  /* #E8362D delete ink */

#define CAL_GRID_X0         30
#define CAL_CELL_W          60                           /* 7 * 60 = 420 (30..450) */
#define CAL_FOOTER_LINE_Y   360

#define CAL_PRESET_COUNT    6

typedef struct {
    uint8_t tab;            /* 0=Lunar Month Grid, 1=Countdowns */
    int view_y;
    int view_m;
    int sel_d;
    bool edit_mode;         /* Tab 1 delete edit mode */
    bool create_mode;       /* Tab 1 inline hairline '+ 新建' creator */
    int new_y;
    int new_m;
    int new_d;
    uint8_t new_preset;     /* 0..CAL_PRESET_COUNT-1 */
} cal_state_t;

_Static_assert(sizeof(cal_state_t) <= MP_APP_STATE_ARENA_BYTES,
               "cal_state_t exceeds MP_APP_STATE_ARENA_BYTES");

static const char *const k_en_months[12] = {
    "JAN", "FEB", "MAR", "APR", "MAY", "JUN",
    "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"
};

static const char *const k_lunar_mon_zh[12] = {
    "正", "二", "三", "四", "五", "六", "七", "八", "九", "十", "冬", "腊"
};

static const char *const k_lunar_p_zh[4] = {"初", "十", "廿", "卅"};
static const char *const k_lunar_d_zh[10] = {
    "十", "一", "二", "三", "四", "五", "六", "七", "八", "九"
};

static const char *const k_wd_zh[7] = {"日", "一", "二", "三", "四", "五", "六"};
static const char *const k_wd_en[7] = {"S", "M", "T", "W", "T", "F", "S"};
static const char *const k_wd_en_long[7] = {
    "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"
};

typedef struct {
    const char *yi_zh;
    const char *ji_zh;
    const char *yi_en;
} cal_almanac_t;

static const cal_almanac_t k_almanac[12] = {
    {"读书·静心", "熬夜", "Read · Calm"},
    {"出行·会友", "急躁", "Travel · Meet"},
    {"整理·复盘", "拖延", "Tidy · Review"},
    {"运动·早睡", "久坐", "Move · Rest"},
    {"创作·思考", "分心", "Create · Focus"},
    {"远眺·喝水", "熬夜", "Walk · Hydrate"},
    {"学习·打卡", "急躁", "Study · Track"},
    {"冥想·休息", "嘈杂", "Breathe · Rest"},
    {"习琴·听乐", "拖延", "Music · Listen"},
    {"规划·决策", "犹豫", "Plan · Decide"},
    {"散步·晒暖", "久坐", "Stroll · Sun"},
    {"收心·早睡", "熬夜", "Unwind · Sleep"},
};

static const char *const k_preset_zh[CAL_PRESET_COUNT] = {
    "纪念日", "生日", "旅行", "考试", "目标", "农历"
};
static const char *const k_preset_en[CAL_PRESET_COUNT] = {
    "Anniv", "Bday", "Trip", "Exam", "Goal", "Lunar"
};

/* -------------------------------------------------------------------------- */
/* Date & Lunar Helpers                                                       */
/* -------------------------------------------------------------------------- */
static void cal_get_today(const mp_ctx_t *ctx, int *out_y, int *out_m, int *out_d)
{
    int y = (ctx && ctx->sensors && ctx->sensors->year) ? (int)ctx->sensors->year : 2026;
    int m = (ctx && ctx->sensors && ctx->sensors->month) ? (int)ctx->sensors->month : 10;
    int d = (ctx && ctx->sensors && ctx->sensors->day) ? (int)ctx->sensors->day : 18;
    y = mp_clampi(y, 1901, 2099);
    m = mp_clampi(m, 1, 12);
    d = mp_clampi(d, 1, mp_days_in_month(y, m));
    *out_y = y;
    *out_m = m;
    *out_d = d;
}

static void cal_grid_metrics(int year, int month, int *out_y0, int *out_row_h, int *out_rows)
{
    int first_wd = mp_weekday_of(year, month, 1);
    int dim = mp_days_in_month(year, month);
    int rows = (first_wd + dim + 6) / 7;
    if (rows < 5) rows = 5;
    if (rows > 6) rows = 6;
    *out_rows = rows;
    if (rows <= 5) {
        *out_y0 = 96;
        *out_row_h = 48; /* 96..336 centered cleanly inside 82..354 */
    } else {
        *out_y0 = 86;
        *out_row_h = 44; /* 86..350 exact 60x44px cells inside 82..354 */
    }
}

static void cal_step_month(cal_state_t *st, int delta)
{
    st->view_m += delta;
    if (st->view_m < 1) {
        if (st->view_y > 1901) {
            st->view_m = 12;
            st->view_y--;
        } else {
            st->view_m = 1;
        }
    }
    if (st->view_m > 12) {
        if (st->view_y < 2099) {
            st->view_m = 1;
            st->view_y++;
        } else {
            st->view_m = 12;
        }
    }
    st->view_y = mp_clampi(st->view_y, 1901, 2099);
    int dim = mp_days_in_month(st->view_y, st->view_m);
    if (st->sel_d > dim) st->sel_d = dim;
}

static void cal_add_days_to(int *y, int *m, int *d, int delta_days)
{
    int ny = *y;
    int nm = *m;
    int nd = *d + delta_days;
    while (nd > mp_days_in_month(ny, nm)) {
        nd -= mp_days_in_month(ny, nm);
        nm++;
        if (nm > 12) {
            nm = 1;
            ny++;
            if (ny > 2099) { ny = 2099; nm = 12; nd = 31; break; }
        }
    }
    while (nd < 1) {
        nm--;
        if (nm < 1) {
            nm = 12;
            ny--;
            if (ny < 1901) { ny = 1901; nm = 1; nd = 1; break; }
        }
        nd += mp_days_in_month(ny, nm);
    }
    *y = ny;
    *m = nm;
    *d = nd;
}

static void cal_format_lunar_md(const mp_lunar_t *lu, char *out, size_t cap)
{
    if (!lu || !out || cap == 0u) return;
    int mi = (lu->lunar_month >= 1 && lu->lunar_month <= 12) ? (lu->lunar_month - 1) : 0;
    const char *m_str = k_lunar_mon_zh[mi];
    int ld = mp_clampi(lu->lunar_day, 1, 30);
    char d_str[16];
    if (ld == 10) {
        snprintf(d_str, sizeof(d_str), "初十");
    } else if (ld == 20) {
        snprintf(d_str, sizeof(d_str), "二十");
    } else if (ld == 30) {
        snprintf(d_str, sizeof(d_str), "三十");
    } else {
        int p = (ld - 1) / 10;
        int r = ld % 10;
        snprintf(d_str, sizeof(d_str), "%.6s%.6s",
                 k_lunar_p_zh[(p >= 0 && p < 4) ? p : 0],
                 k_lunar_d_zh[(r >= 0 && r < 10) ? r : 0]);
    }
    snprintf(out, cap, "%s%.8s月%.12s", lu->is_leap ? "闰" : "", m_str, d_str);
}

static void cal_copy_utf8_trunc(char *dst, size_t dst_cap, const char *src)
{
    if (!dst || dst_cap == 0u) return;
    if (!src) { dst[0] = '\0'; return; }
    size_t out_i = 0u;
    size_t i = 0u;
    while (src[i] != '\0') {
        unsigned char c = (unsigned char)src[i];
        size_t clen = 1u;
        if ((c & 0xE0u) == 0xC0u) clen = 2u;
        else if ((c & 0xF0u) == 0xE0u) clen = 3u;
        else if ((c & 0xF8u) == 0xF0u) clen = 4u;
        if (out_i + clen >= dst_cap) break;
        for (size_t k = 0u; k < clen && src[i] != '\0'; ++k) {
            dst[out_i++] = src[i++];
        }
    }
    dst[out_i] = '\0';
}

static void cal_strip_zodiac_gz(const char *gz_in, char *out, size_t cap)
{
    /* mp_lunar_format_year_gz returns e.g. "丙午马年" (12 UTF-8 bytes);
     * compact to "丙午年" (9 UTF-8 bytes) for clean Braun editorial cadence. */
    if (!gz_in || !out || cap == 0u) return;
    size_t len = strlen(gz_in);
    if (len == 12u && cap >= 10u) {
        memcpy(out, gz_in, 6u);      /* 2 CJK stem+branch chars */
        memcpy(out + 6u, gz_in + 9u, 3u); /* "年" */
        out[9u] = '\0';
        return;
    }
    snprintf(out, cap, "%s", gz_in);
}

static bool cal_has_countdown_on(const mp_store_t *cfg, int y, int m, int d)
{
    if (!cfg) return false;
    for (int i = 0; i < MP_COUNTDOWN_MAX; ++i) {
        const mp_countdown_cfg_t *cd = &cfg->countdowns[i];
        if (cd->used && (int)cd->year == y && (int)cd->month == m && (int)cd->day == d) {
            return true;
        }
    }
    return false;
}

static void cal_add_countdown(mp_ctx_t *ctx, int y, int m, int d, const char *custom_label)
{
    if (!ctx || !ctx->store) return;
    mp_store_t *cfg = ctx->store;
    y = mp_clampi(y, 1901, 2099);
    m = mp_clampi(m, 1, 12);
    d = mp_clampi(d, 1, mp_days_in_month(y, m));

    mp_lunar_t lu;
    char ltag[32] = "";
    if (mp_lunar_from_gregorian(y, m, d, &lu)) {
        mp_lunar_format_short(&lu, ltag, sizeof(ltag));
    }
    char full_lbl[64];
    if (custom_label && custom_label[0] != '\0') {
        snprintf(full_lbl, sizeof(full_lbl), "%s", custom_label);
    } else if (ltag[0] != '\0') {
        snprintf(full_lbl, sizeof(full_lbl), "%02d/%02d %s", m, d, ltag);
    } else {
        snprintf(full_lbl, sizeof(full_lbl), "%04d.%02d.%02d", y, m, d);
    }
    char trunc_lbl[sizeof(cfg->countdowns[0].label)];
    cal_copy_utf8_trunc(trunc_lbl, sizeof(trunc_lbl), full_lbl);

    for (int i = 0; i < MP_COUNTDOWN_MAX; ++i) {
        const mp_countdown_cfg_t *cd = &cfg->countdowns[i];
        if (cd->used && (int)cd->year == y && (int)cd->month == m && (int)cd->day == d &&
            strcmp(cd->label, trunc_lbl) == 0) {
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            if (ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Already pinned" : "该日期已添加");
            return;
        }
    }

    int slot = -1;
    for (int i = 0; i < MP_COUNTDOWN_MAX; ++i) {
        if (!cfg->countdowns[i].used) {
            slot = i;
            break;
        }
    }
    bool replaced = false;
    if (slot < 0) {
        slot = MP_COUNTDOWN_MAX - 1;
        replaced = true;
    }
    cfg->countdowns[slot].used = 1u;
    cfg->countdowns[slot].year = (uint16_t)y;
    cfg->countdowns[slot].month = (uint8_t)m;
    cfg->countdowns[slot].day = (uint8_t)d;
    snprintf(cfg->countdowns[slot].label, sizeof(cfg->countdowns[slot].label), "%s", trunc_lbl);

    if (ctx->request_save) ctx->request_save(ctx);
    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
    if (ctx->toast) {
        if (replaced) {
            ctx->toast(ctx, ctx->lang_en ? "Full · Updated #6" : "已满 · 覆盖第6条");
        } else {
            ctx->toast(ctx, ctx->lang_en ? "Pinned Countdown" : "已添加倒数日");
        }
    }
}

static void cal_delete_countdown(mp_ctx_t *ctx, int row)
{
    if (!ctx || !ctx->store || row < 0 || row >= MP_COUNTDOWN_MAX) return;
    if (!ctx->store->countdowns[row].used) return;
    for (int i = row; i + 1 < MP_COUNTDOWN_MAX; ++i) {
        ctx->store->countdowns[i] = ctx->store->countdowns[i + 1];
    }
    memset(&ctx->store->countdowns[MP_COUNTDOWN_MAX - 1], 0, sizeof(mp_countdown_cfg_t));
    if (ctx->request_save) ctx->request_save(ctx);
    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
    if (ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Countdown Deleted" : "已删除倒数日");
}

/* -------------------------------------------------------------------------- */
/* Minimal Editorial Chrome Primitives (Zero Pill Clutter)                    */
/* -------------------------------------------------------------------------- */
static void cal_draw_chevron_l(mp_canvas_t *fb, int cx, int cy, int half_h,
                               float thick, uint16_t col)
{
    float x_r = (float)(cx + half_h / 2 + 1);
    float x_l = (float)(cx - half_h / 2 + 1);
    mp_gfx_line(fb, x_r, (float)(cy - half_h), x_l, (float)cy, thick, col, 255u);
    mp_gfx_line(fb, x_l, (float)cy, x_r, (float)(cy + half_h), thick, col, 255u);
}

static void cal_draw_chevron_r(mp_canvas_t *fb, int cx, int cy, int half_h,
                               float thick, uint16_t col)
{
    float x_l = (float)(cx - half_h / 2 - 1);
    float x_r = (float)(cx + half_h / 2 - 1);
    mp_gfx_line(fb, x_l, (float)(cy - half_h), x_r, (float)cy, thick, col, 255u);
    mp_gfx_line(fb, x_r, (float)cy, x_l, (float)(cy + half_h), thick, col, 255u);
}

static void cal_draw_arrow_v(mp_canvas_t *fb, int cx, int cy, bool up, uint16_t col)
{
    float y_tip = up ? (float)(cy - 4) : (float)(cy + 4);
    float y_base = up ? (float)(cy + 4) : (float)(cy - 4);
    mp_gfx_line(fb, (float)(cx - 7), y_base, (float)cx, y_tip, 1.8f, col, 255u);
    mp_gfx_line(fb, (float)cx, y_tip, (float)(cx + 7), y_base, 1.8f, col, 255u);
}

static void cal_draw_bottom_tabs(mp_canvas_t *fb, bool en, uint8_t active_tab)
{
    const char *labels[] = {en ? "Calendar" : "农历月历", en ? "Countdowns" : "倒数日"};
    mp_compact_tabs(fb, labels, 2, active_tab);
}

/* -------------------------------------------------------------------------- */
/* Lifecycle & Input                                                          */
/* -------------------------------------------------------------------------- */
static void cal_enter(mp_ctx_t *ctx, void *state, uint8_t tab)
{
    if (!state) return;
    cal_state_t *st = (cal_state_t *)state;
    memset(st, 0, sizeof(*st));
    st->tab = (tab <= 1u) ? tab : 0u;
    cal_get_today(ctx, &st->view_y, &st->view_m, &st->sel_d);
    st->edit_mode = false;
    st->create_mode = false;
    st->new_y = st->view_y;
    st->new_m = st->view_m;
    st->new_d = st->sel_d;
    st->new_preset = 0u;
}

static bool cal_back(mp_ctx_t *ctx, void *state)
{
    cal_state_t *st = (cal_state_t *)state;
    if (!st) return false;
    if (st->tab == 1u && st->create_mode) {
        st->create_mode = false;
        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        return true;
    }
    if (st->tab == 1u && st->edit_mode) {
        st->edit_mode = false;
        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        return true;
    }
    return false;
}

static void cal_open_creator(mp_ctx_t *ctx, cal_state_t *st)
{
    int ty = 2026, tm = 10, td = 18;
    cal_get_today(ctx, &ty, &tm, &td);
    st->new_y = st->view_y;
    st->new_m = st->view_m;
    st->new_d = st->sel_d;
    /* Default to Today + 30d if currently pointing at Today */
    if (st->new_y == ty && st->new_m == tm && st->new_d == td) {
        cal_add_days_to(&st->new_y, &st->new_m, &st->new_d, 30);
    }
    st->new_preset = 0u;
    st->edit_mode = false;
    st->create_mode = true;
}

static void cal_input_creator(mp_ctx_t *ctx, cal_state_t *st, const mp_input_evt_t *ev)
{
    /* Top back or top-right Cancel exits creator */
    if (ev->y < 56 && (ev->x < 84 || ev->x >= 364)) {
        st->create_mode = false;
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        return;
    }

    /* 3-column Year / Month / Day steppers (x=36..444, 136px/col) */
    if (ev->x >= 30 && ev->x < 450 && ev->y >= 64 && ev->y < 236) {
        int col = (ev->x - 30) / 140;
        if (col < 0) col = 0;
        if (col > 2) col = 2;
        int delta = (ev->y < 150) ? 1 : -1;
        if (col == 0) {
            st->new_y = mp_clampi(st->new_y + delta, 1901, 2099);
        } else if (col == 1) {
            st->new_m += delta;
            if (st->new_m < 1) {
                if (st->new_y > 1901) { st->new_m = 12; st->new_y--; }
                else st->new_m = 1;
            }
            if (st->new_m > 12) {
                if (st->new_y < 2099) { st->new_m = 1; st->new_y++; }
                else st->new_m = 12;
            }
        } else {
            cal_add_days_to(&st->new_y, &st->new_m, &st->new_d, delta);
        }
        int dim = mp_days_in_month(st->new_y, st->new_m);
        if (st->new_d > dim) st->new_d = dim;
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        return;
    }

    /* Preset label selector strip (y=252..312) */
    if (ev->y >= 252 && ev->y < 312 && ev->x >= 24 && ev->x < 456) {
        int idx = (ev->x - 24) / 72;
        st->new_preset = (uint8_t)mp_clampi(idx, 0, CAL_PRESET_COUNT - 1);
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        return;
    }

    /* Quick offset row (y=316..364): +7d | +30d | +100d | +1yr */
    if (ev->y >= 316 && ev->y < 364 && ev->x >= 24 && ev->x < 456) {
        int q = mp_clampi((ev->x - 24) / 108, 0, 3);
        int ty = 2026, tm = 10, td = 18;
        cal_get_today(ctx, &ty, &tm, &td);
        st->new_y = ty;
        st->new_m = tm;
        st->new_d = td;
        if (q == 0) cal_add_days_to(&st->new_y, &st->new_m, &st->new_d, 7);
        else if (q == 1) cal_add_days_to(&st->new_y, &st->new_m, &st->new_d, 30);
        else if (q == 2) cal_add_days_to(&st->new_y, &st->new_m, &st->new_d, 100);
        else {
            st->new_y = mp_clampi(ty + 1, 1901, 2099);
            int dim = mp_days_in_month(st->new_y, st->new_m);
            if (st->new_d > dim) st->new_d = dim;
        }
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        return;
    }

    /* Flat bottom confirm bar (y=372..432): Cancel | Save */
    if (ev->y >= 372 && ev->y < 432 && ev->x >= 24 && ev->x < 456) {
        if (ev->x < 240) {
            st->create_mode = false;
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        } else {
            const char *lbl = NULL;
            if (st->new_preset < CAL_PRESET_COUNT - 1u) {
                lbl = ctx->lang_en ? k_preset_en[st->new_preset] : k_preset_zh[st->new_preset];
            }
            cal_add_countdown(ctx, st->new_y, st->new_m, st->new_d, lbl);
            st->create_mode = false;
        }
    }
}

static void cal_input(mp_ctx_t *ctx, void *state, const mp_input_evt_t *ev)
{
    if (!ctx || !state || !ev) return;
    cal_state_t *st = (cal_state_t *)state;

    if ((ev->type == MP_INP_SWIPE_LEFT || ev->type == MP_INP_INTERACT_RIGHT) && st->tab == 0u) {
        cal_step_month(st, 1);
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        return;
    }
    if ((ev->type == MP_INP_SWIPE_RIGHT || ev->type == MP_INP_INTERACT_LEFT) && st->tab == 0u) {
        cal_step_month(st, -1);
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        return;
    }
    if (ev->type == MP_INP_BOOT_CLICK) {
        if (st->tab == 1u && st->create_mode) {
            const char *lbl = (st->new_preset < CAL_PRESET_COUNT - 1u)
                ? (ctx->lang_en ? k_preset_en[st->new_preset] : k_preset_zh[st->new_preset])
                : NULL;
            cal_add_countdown(ctx, st->new_y, st->new_m, st->new_d, lbl);
            st->create_mode = false;
        } else if (st->tab == 1u) {
            cal_open_creator(ctx, st);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        } else {
            cal_add_countdown(ctx, st->view_y, st->view_m, st->sel_d, NULL);
        }
        return;
    }
    bool hold_date = ev->type == MP_INP_LONG_PRESS && st->tab == 0u &&
                     ev->y >= 82 && ev->y < CAL_FOOTER_LINE_Y;
    if (ev->type != MP_INP_TAP && !hold_date) return;

    /* Bottom flat tab bar */
    int t = mp_compact_tab_at(ev->x, ev->y, 2);
    if (t >= 0) {
        st->tab = (uint8_t)t;
        st->create_mode = false;
        if (st->tab == 0u) st->edit_mode = false;
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        return;
    }

    if (st->tab == 1u && st->create_mode) {
        cal_input_creator(ctx, st, ev);
        return;
    }

    /* Slim editorial top row (y=0..56) */
    if (ev->y < 56) {
        if (ev->x < 76) {
            if (ctx->go_home) ctx->go_home(ctx);
            return;
        }
        if (st->tab == 0u) {
            if (ev->x >= 76 && ev->x < 134) {
                cal_step_month(st, -1);
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                return;
            }
            if (ev->x >= 324 && ev->x < 384) {
                cal_step_month(st, 1);
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                return;
            }
            if (ev->x >= 384) {
                cal_get_today(ctx, &st->view_y, &st->view_m, &st->sel_d);
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                return;
            }
        } else {
            if (ev->x >= 306 && ev->x < 394) {
                cal_open_creator(ctx, st);
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                return;
            }
            if (ev->x >= 394) {
                bool any = false;
                if (ctx->store) {
                    for (int k = 0; k < MP_COUNTDOWN_MAX; ++k) {
                        if (ctx->store->countdowns[k].used) { any = true; break; }
                    }
                }
                if (!any) {
                    st->edit_mode = false;
                    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                    if (ctx->toast) ctx->toast(ctx, ctx->lang_en ? "No countdowns yet" : "暂无倒数日");
                } else {
                    st->edit_mode = !st->edit_mode;
                    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                }
                return;
            }
        }
        return;
    }

    if (st->tab == 0u) {
        /* 7x6 Calendar Matrix Tap */
        int grid_y0 = 0, row_h = 0, rows = 0;
        cal_grid_metrics(st->view_y, st->view_m, &grid_y0, &row_h, &rows);
        if (ev->x >= CAL_GRID_X0 && ev->x < CAL_GRID_X0 + 7 * CAL_CELL_W &&
            ev->y >= grid_y0 && ev->y < grid_y0 + rows * row_h) {
            int col = (ev->x - CAL_GRID_X0) / CAL_CELL_W;
            int row = (ev->y - grid_y0) / row_h;
            if (col >= 0 && col < 7 && row >= 0 && row < rows) {
                int first_wd = mp_weekday_of(st->view_y, st->view_m, 1);
                int day = row * 7 + col - first_wd + 1;
                if (day >= 1 && day <= mp_days_in_month(st->view_y, st->view_m)) {
                    st->sel_d = day;
                    if (hold_date) {
                        st->tab = 1u;
                        cal_open_creator(ctx, st);
                        st->new_y = st->view_y;
                        st->new_m = st->view_m;
                        st->new_d = day;
                    }
                    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                }
            }
            return;
        }
        /* Footer right '+ 倒数' quick pin */
        if (ev->y >= CAL_FOOTER_LINE_Y && ev->y < 434 && ev->x >= 352) {
            cal_add_countdown(ctx, st->view_y, st->view_m, st->sel_d, NULL);
            return;
        }
    } else {
        /* Tab 1: Countdowns list */
        if (!ctx->store) return;
        int used_rows[MP_COUNTDOWN_MAX];
        int shown = 0;
        for (int i = 0; i < MP_COUNTDOWN_MAX; ++i) {
            if (ctx->store->countdowns[i].used) used_rows[shown++] = i;
        }
        if (shown == 0) {
            if (ev->y >= 240 && ev->y < 320 && ev->x >= 140 && ev->x < 340) {
                cal_open_creator(ctx, st);
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            }
            return;
        }
        if (ev->y >= 60 && ev->y < 60 + shown * 60) {
            int vis_idx = (ev->y - 60) / 60;
            if (vis_idx >= 0 && vis_idx < shown) {
                int slot = used_rows[vis_idx];
                if (st->edit_mode && ev->x >= 348) {
                    cal_delete_countdown(ctx, slot);
                    /* Auto-exit edit mode if list is now empty */
                    bool any = false;
                    for (int k = 0; k < MP_COUNTDOWN_MAX; ++k) {
                        if (ctx->store->countdowns[k].used) { any = true; break; }
                    }
                    if (!any) st->edit_mode = false;
                } else if (st->edit_mode) {
                    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                    if (ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Tap Delete on right" : "点击右侧删除");
                } else {
                    /* Tap milestone row -> jump calendar directly to that date */
                    const mp_countdown_cfg_t *cd = &ctx->store->countdowns[slot];
                    st->view_y = mp_clampi((int)cd->year, 1901, 2099);
                    st->view_m = mp_clampi((int)cd->month, 1, 12);
                    st->sel_d = mp_clampi((int)cd->day, 1, mp_days_in_month(st->view_y, st->view_m));
                    st->tab = 0u;
                    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                }
            }
        }
    }
}

/* -------------------------------------------------------------------------- */
/* Rendering — Tab 0: Braun / Muji Editorial Lunar Calendar                   */
/* -------------------------------------------------------------------------- */
static void cal_render_month_tab(const mp_ctx_t *ctx, const cal_state_t *st, mp_canvas_t *fb)
{
    bool en = ctx->lang_en;
    int ty = 2026, tm = 10, td = 18;
    cal_get_today(ctx, &ty, &tm, &td);
    bool at_today = (st->view_y == ty && st->view_m == tm && st->sel_d == td);

    /* Slim editorial top row (y=12..48): borderless '<' + YYYY年 MM月 + '<'/'>' + 今日 */
    cal_draw_chevron_l(fb, 34, 30, 8, 2.0f, CAL_C_INK);
    cal_draw_chevron_l(fb, 96, 30, 5, 1.8f, CAL_C_SEC);
    cal_draw_chevron_r(fb, 354, 30, 5, 1.8f, CAL_C_SEC);

    char ym_buf[48];
    if (en) {
        int mi = mp_clampi(st->view_m - 1, 0, 11);
        snprintf(ym_buf, sizeof(ym_buf), "%04d · %s", st->view_y, k_en_months[mi]);
    } else {
        snprintf(ym_buf, sizeof(ym_buf), "%04d年 %02d月", st->view_y, st->view_m);
    }
    int lg_h = mp_font_line_height(MP_FONT_LG);
    mp_font_draw_aligned(fb, MP_FONT_LG, 118, 30 - lg_h / 2, 214,
                         MP_ALIGN_CENTER, ym_buf, CAL_C_INK, 255u);

    int sm_h = mp_font_line_height(MP_FONT_SM);
    mp_font_draw_aligned(fb, MP_FONT_SM, 376, 30 - sm_h / 2, 74, MP_ALIGN_RIGHT,
                         en ? "Today" : "今日",
                         at_today ? CAL_C_QUIET : MP_C_ORANGE, 255u);

    /* Crisp 1px top hairline */
    mp_gfx_fill_rect(fb, 24, 52, 432, 1, CAL_C_RULE);

    /* Weekday header strip (日/六 in subtle #FF4C01) */
    for (int col = 0; col < 7; ++col) {
        bool wknd = (col == 0 || col == 6);
        uint16_t wc = wknd ? MP_C_ORANGE : CAL_C_QUIET;
        uint8_t wa = wknd ? 215u : 255u;
        mp_font_draw_aligned(fb, MP_FONT_SM, CAL_GRID_X0 + col * CAL_CELL_W, 59,
                             CAL_CELL_W, MP_ALIGN_CENTER,
                             en ? k_wd_en[col] : k_wd_zh[col], wc, wa);
    }
    mp_gfx_fill_rect(fb, CAL_GRID_X0, 81, 7 * CAL_CELL_W, 1, CAL_C_RULE_SUB);

    /* Generous uncluttered 7x6 calendar matrix (60x44px cells, y=82..354) */
    int grid_y0 = 0, row_h = 0, rows = 0;
    cal_grid_metrics(st->view_y, st->view_m, &grid_y0, &row_h, &rows);
    int first_wd = mp_weekday_of(st->view_y, st->view_m, 1);
    int dim = mp_days_in_month(st->view_y, st->view_m);
    int body_h = mp_font_line_height(MP_FONT_BODY);

    for (int day = 1; day <= dim; ++day) {
        int idx = first_wd + day - 1;
        int r = idx / 7;
        int c = idx % 7;
        if (r >= rows) break;

        int cell_x = CAL_GRID_X0 + c * CAL_CELL_W;
        int cx = cell_x + CAL_CELL_W / 2;
        int cell_y = grid_y0 + r * row_h;
        int num_cy = cell_y + (row_h - 10) / 2;

        bool is_today = (st->view_y == ty && st->view_m == tm && day == td);
        bool is_sel = (day == st->sel_d);
        bool is_wknd = (c == 0 || c == 6);

        /* Today: crisp #FF4C01 solid circle behind numeral */
        if (is_today) {
            mp_gfx_fill_circle(fb, (float)cx, (float)num_cy, 15.5f, MP_C_ORANGE, 255u);
        }

        char dbuf[32];
        snprintf(dbuf, sizeof(dbuf), "%d", day);
        uint16_t dcol = is_today ? MP_C_WHITE
                      : (is_sel ? CAL_C_INK : (is_wknd ? CAL_C_WEEKEND : CAL_C_INK));
        mp_font_draw_aligned(fb, MP_FONT_BODY, cell_x, num_cy - body_h / 2,
                             CAL_CELL_W, MP_ALIGN_CENTER, dbuf, dcol, 255u);

        /* Centered event dot: solid #FF4C01 beneath countdown dates; subtle bronze on fest/term */
        bool has_cd = cal_has_countdown_on(ctx->store, st->view_y, st->view_m, day);
        mp_lunar_t dlu;
        bool has_lu = mp_lunar_from_gregorian(st->view_y, st->view_m, day, &dlu);
        float dot_y = (float)(cell_y + row_h - 7);
        if (has_cd) {
            mp_gfx_fill_circle(fb, (float)cx, dot_y, 2.5f, MP_C_ORANGE, 255u);
        } else if (has_lu && (dlu.fest_zh || dlu.term_zh)) {
            mp_gfx_fill_circle(fb, (float)cx, dot_y, 1.9f, CAL_C_TERM_DOT, 220u);
        }

        /* Clean horizontal selection underline on selected date */
        if (is_sel) {
            mp_gfx_fill_rect(fb, cx - 12, cell_y + row_h - 2, 24, 2,
                             is_today ? MP_C_WHITE : MP_C_ORANGE);
        }
    }

    /* Editorial Lunar & Solar-Term Footer Strip (y=364..428, 1px top hairline) */
    mp_gfx_fill_rect(fb, 24, CAL_FOOTER_LINE_Y, 432, 1, CAL_C_RULE);

    /* Left large crisp tabular date badge */
    char badge[32];
    snprintf(badge, sizeof(badge), "%02d", st->sel_d);
    int d48_h = mp_font_line_height(MP_FONT_DISP_48);
    bool sel_is_today = (st->view_y == ty && st->view_m == tm && st->sel_d == td);
    mp_font_draw_aligned(fb, MP_FONT_DISP_48, 22, 396 - d48_h / 2, 84,
                         MP_ALIGN_CENTER, badge,
                         sel_is_today ? MP_C_ORANGE : CAL_C_INK, 255u);
    mp_gfx_fill_rect(fb, 112, 372, 1, 48, CAL_C_RULE);

    /* Lunar year, month/day, festival/solar-term & 宜忌 line from mp_lunar */
    mp_lunar_t lu;
    bool lu_ok = mp_lunar_from_gregorian(st->view_y, st->view_m, st->sel_d, &lu);
    int wd = mp_weekday_of(st->view_y, st->view_m, st->sel_d);
    int32_t jdn = mp_gregorian_to_jdn(st->view_y, st->view_m, st->sel_d);
    int alm_idx = (int)((jdn % 12 + 12) % 12);

    if (!en) {
        char gz_raw[32] = "";
        char gz_clean[32] = "";
        char lmd[32] = "";
        char line1[80] = "";
        const char *tag = NULL;

        if (lu_ok) {
            mp_lunar_format_year_gz(lu.lunar_year, gz_raw, sizeof(gz_raw));
            cal_strip_zodiac_gz(gz_raw, gz_clean, sizeof(gz_clean));
            cal_format_lunar_md(&lu, lmd, sizeof(lmd));
            snprintf(line1, sizeof(line1), "%s %s", gz_clean, lmd);
            if (lu.fest_zh) tag = lu.fest_zh;
            else if (lu.term_zh) tag = lu.term_zh;
        } else {
            snprintf(line1, sizeof(line1), "%04d.%02d.%02d", st->view_y, st->view_m, st->sel_d);
        }

        mp_font_draw_aligned(fb, MP_FONT_BODY, 124, 371, 250, MP_ALIGN_LEFT,
                             line1, CAL_C_INK, 255u);
        int w1 = mp_font_measure(MP_FONT_BODY, line1);
        if (tag && (124 + w1 < 350)) {
            char tag_buf[48];
            snprintf(tag_buf, sizeof(tag_buf), " · %s", tag);
            mp_font_draw_aligned(fb, MP_FONT_BODY, 124 + w1, 371, 374 - (124 + w1),
                                 MP_ALIGN_LEFT, tag_buf, MP_C_ORANGE, 255u);
        } else if (124 + w1 < 340) {
            char wd_buf[32];
            snprintf(wd_buf, sizeof(wd_buf), " · 周%s", k_wd_zh[mp_clampi(wd, 0, 6)]);
            mp_font_draw_aligned(fb, MP_FONT_BODY, 124 + w1, 371, 374 - (124 + w1),
                                 MP_ALIGN_LEFT, wd_buf, CAL_C_SEC, 255u);
        }

        /* Row 2: 宜 / 忌 (and solar term if both festival & solar term share a date) */
        char line2[80];
        if (lu_ok && lu.fest_zh && lu.term_zh) {
            snprintf(line2, sizeof(line2), "节气 %s · 宜 %s", lu.term_zh, k_almanac[alm_idx].yi_zh);
        } else {
            snprintf(line2, sizeof(line2), "宜 %s  忌 %s",
                     k_almanac[alm_idx].yi_zh, k_almanac[alm_idx].ji_zh);
        }
        mp_font_draw_aligned(fb, MP_FONT_SM, 124, 404, 246, MP_ALIGN_LEFT,
                             line2, CAL_C_SEC, 255u);
    } else {
        char line1[64];
        if (lu_ok) {
            snprintf(line1, sizeof(line1), "%s · Lunar %s%d/%d",
                     k_wd_en_long[mp_clampi(wd, 0, 6)],
                     lu.is_leap ? "L" : "", lu.lunar_month, lu.lunar_day);
        } else {
            snprintf(line1, sizeof(line1), "%s · %04d-%02d-%02d",
                     k_wd_en_long[mp_clampi(wd, 0, 6)], st->view_y, st->view_m, st->sel_d);
        }
        mp_font_draw_aligned(fb, MP_FONT_BODY, 124, 371, 248, MP_ALIGN_LEFT,
                             line1, CAL_C_INK, 255u);
        mp_font_draw_aligned(fb, MP_FONT_SM, 124, 404, 248, MP_ALIGN_LEFT,
                             k_almanac[alm_idx].yi_en, CAL_C_SEC, 255u);
    }

    /* Right footer telemetry: day delta + flat '+ 倒数' action */
    int32_t diff = mp_days_between(ty, tm, td, st->view_y, st->view_m, st->sel_d);
    char diff_buf[32];
    if (diff == 0) {
        snprintf(diff_buf, sizeof(diff_buf), "%s", en ? "Today" : "今日");
    } else if (diff > 0) {
        snprintf(diff_buf, sizeof(diff_buf), "+%d%s", (int)diff, en ? "d" : "天");
    } else {
        snprintf(diff_buf, sizeof(diff_buf), "%d%s", (int)diff, en ? "d" : "天");
    }
    mp_font_draw_aligned(fb, MP_FONT_SM, 374, 374, 80, MP_ALIGN_RIGHT,
                         diff_buf, CAL_C_QUIET, 255u);
    mp_font_draw_aligned(fb, MP_FONT_SM, 374, 404, 80, MP_ALIGN_RIGHT,
                         en ? "+ Pin" : "+ 倒数", MP_C_ORANGE, 255u);
}

/* -------------------------------------------------------------------------- */
/* Rendering — Tab 1: Pure-Black Hairline Countdowns & Inline Creator         */
/* -------------------------------------------------------------------------- */
static void cal_render_creator(const mp_ctx_t *ctx, const cal_state_t *st, mp_canvas_t *fb)
{
    bool en = ctx->lang_en;
    cal_draw_chevron_l(fb, 34, 30, 8, 2.0f, CAL_C_INK);
    int bh = mp_font_line_height(MP_FONT_BODY);
    mp_font_draw_aligned(fb, MP_FONT_BODY, 84, 30 - bh / 2, 290, MP_ALIGN_CENTER,
                         en ? "New Countdown" : "新建倒数日", CAL_C_INK, 255u);
    int sh = mp_font_line_height(MP_FONT_SM);
    mp_font_draw_aligned(fb, MP_FONT_SM, 376, 30 - sh / 2, 74, MP_ALIGN_RIGHT,
                         en ? "Cancel" : "取消", CAL_C_SEC, 255u);
    mp_gfx_fill_rect(fb, 24, 52, 432, 1, CAL_C_RULE);

    /* 3-column tabular date picker (Year | Month | Day) */
    const char *col_lbl[3] = {
        en ? "YEAR" : "年",
        en ? "MONTH" : "月",
        en ? "DAY" : "日"
    };
    int vals[3] = {st->new_y, st->new_m, st->new_d};
    for (int col = 0; col < 3; ++col) {
        int x0 = 30 + col * 140;
        int cx = x0 + 70;
        if (col > 0) {
            mp_gfx_fill_rect(fb, x0, 86, 1, 138, CAL_C_RULE_SUB);
        }
        mp_font_draw_aligned(fb, MP_FONT_SM, x0, 68, 140, MP_ALIGN_CENTER,
                             col_lbl[col], CAL_C_QUIET, 255u);
        cal_draw_arrow_v(fb, cx, 108, true, CAL_C_SEC);
        char vbuf[32];
        if (col == 0) snprintf(vbuf, sizeof(vbuf), "%04d", vals[col]);
        else snprintf(vbuf, sizeof(vbuf), "%02d", vals[col]);
        mp_font_id_t fid = (col == 0) ? MP_FONT_LG : MP_FONT_DISP_48;
        int fh = mp_font_line_height(fid);
        mp_font_draw_aligned(fb, fid, x0, 154 - fh / 2, 140, MP_ALIGN_CENTER,
                             vbuf, col == 2 ? MP_C_ORANGE : CAL_C_INK, 255u);
        cal_draw_arrow_v(fb, cx, 206, false, CAL_C_SEC);
    }

    mp_gfx_fill_rect(fb, 24, 240, 432, 1, CAL_C_RULE);

    /* Flat preset label selector row (y=252..308) */
    for (int i = 0; i < CAL_PRESET_COUNT; ++i) {
        int px = 24 + i * 72;
        bool act = ((uint8_t)i == st->new_preset);
        mp_font_draw_aligned(fb, MP_FONT_SM, px, 270, 72, MP_ALIGN_CENTER,
                             en ? k_preset_en[i] : k_preset_zh[i],
                             act ? CAL_C_INK : CAL_C_QUIET, 255u);
        if (act) {
            mp_gfx_fill_rect(fb, px + 22, 298, 28, 2, MP_C_ORANGE);
        }
    }

    /* Quick offset hairline strip (y=316..362) */
    mp_gfx_fill_rect(fb, 24, 314, 432, 1, CAL_C_RULE_SUB);
    const char *q_zh[4] = {"+7天", "+30天", "+100天", "明年"};
    const char *q_en[4] = {"+7d", "+30d", "+100d", "+1y"};
    for (int q = 0; q < 4; ++q) {
        int qx = 24 + q * 108;
        if (q > 0) mp_gfx_fill_rect(fb, qx, 330, 1, 16, CAL_C_RULE_SUB);
        mp_font_draw_aligned(fb, MP_FONT_SM, qx, 329, 108, MP_ALIGN_CENTER,
                             en ? q_en[q] : q_zh[q], CAL_C_SEC, 255u);
    }

    /* Flat bottom confirm bar (y=372..432) */
    mp_gfx_fill_rect(fb, 24, 370, 432, 1, CAL_C_RULE);
    mp_gfx_fill_rect(fb, 240, 384, 1, 36, CAL_C_RULE_SUB);
    mp_font_draw_aligned(fb, MP_FONT_BODY, 24, 388, 216, MP_ALIGN_CENTER,
                         en ? "Cancel" : "取消", CAL_C_SEC, 255u);
    mp_font_draw_aligned(fb, MP_FONT_BODY, 240, 388, 216, MP_ALIGN_CENTER,
                         en ? "Save" : "保存", MP_C_ORANGE, 255u);
}

static void cal_render_countdowns_tab(const mp_ctx_t *ctx, const cal_state_t *st, mp_canvas_t *fb)
{
    if (st->create_mode) {
        cal_render_creator(ctx, st, fb);
        return;
    }

    bool en = ctx->lang_en;
    int ty = 2026, tm = 10, td = 18;
    cal_get_today(ctx, &ty, &tm, &td);

    /* Slim editorial top row (y=12..48): '<' + 倒数日 + flat '+ 新建' + '编辑' */
    cal_draw_chevron_l(fb, 34, 30, 8, 2.0f, CAL_C_INK);
    int lg_h = mp_font_line_height(MP_FONT_LG);
    mp_font_draw_aligned(fb, MP_FONT_LG, 68, 30 - lg_h / 2, 232, MP_ALIGN_LEFT,
                         en ? "Countdowns" : "倒数日", CAL_C_INK, 255u);

    int sm_h = mp_font_line_height(MP_FONT_SM);
    mp_font_draw_aligned(fb, MP_FONT_SM, 308, 30 - sm_h / 2, 82, MP_ALIGN_RIGHT,
                         en ? "+ New" : "+ 新建", MP_C_ORANGE, 255u);
    mp_gfx_fill_rect(fb, 398, 22, 1, 16, CAL_C_RULE);
    mp_font_draw_aligned(fb, MP_FONT_SM, 404, 30 - sm_h / 2, 50, MP_ALIGN_RIGHT,
                         st->edit_mode ? (en ? "Done" : "完成") : (en ? "Edit" : "编辑"),
                         st->edit_mode ? MP_C_ORANGE : CAL_C_SEC, 255u);

    /* Crisp 1px top hairline */
    mp_gfx_fill_rect(fb, 24, 52, 432, 1, CAL_C_RULE);

    int shown = 0;
    int d48_h = mp_font_line_height(MP_FONT_DISP_48);
    int body_h = mp_font_line_height(MP_FONT_BODY);

    if (ctx->store) {
        for (int i = 0; i < MP_COUNTDOWN_MAX; ++i) {
            const mp_countdown_cfg_t *cd = &ctx->store->countdowns[i];
            if (!cd->used) continue;

            int ry = 60 + shown * 60;
            shown++;

            int32_t diff = mp_days_between(ty, tm, td, (int)cd->year, (int)cd->month, (int)cd->day);
            bool upcoming = (diff >= 0);

            /* Left Braun architectural square marker + milestone label + date subline */
            mp_gfx_fill_rect(fb, 28, ry + 18, 5, 5, upcoming ? MP_C_ORANGE : CAL_C_MUTED);
            mp_font_draw_aligned(fb, MP_FONT_BODY, 42, ry + 7, 220, MP_ALIGN_LEFT,
                                 cd->label[0] ? cd->label : (en ? "Milestone" : "纪念日"),
                                 CAL_C_INK, 255u);

            char sub[64];
            mp_lunar_t clu;
            if (!en && mp_lunar_from_gregorian((int)cd->year, (int)cd->month, (int)cd->day, &clu)) {
                char lmd[32];
                cal_format_lunar_md(&clu, lmd, sizeof(lmd));
                snprintf(sub, sizeof(sub), "%04u.%02u.%02u · %s",
                         (unsigned)cd->year, (unsigned)cd->month, (unsigned)cd->day, lmd);
            } else {
                snprintf(sub, sizeof(sub), "%04u.%02u.%02u",
                         (unsigned)cd->year, (unsigned)cd->month, (unsigned)cd->day);
            }
            mp_font_draw_aligned(fb, MP_FONT_SM, 42, ry + 35, 228, MP_ALIGN_LEFT,
                                 sub, CAL_C_QUIET, 255u);

            /* Right side: giant #FF4C01 day count or flat delete trigger in edit mode */
            if (st->edit_mode) {
                mp_gfx_fill_rect(fb, 356, ry + 16, 1, 28, CAL_C_RULE);
                mp_font_draw_aligned(fb, MP_FONT_BODY, 362, ry + 30 - body_h / 2, 92,
                                     MP_ALIGN_CENTER, en ? "Delete" : "删除",
                                     CAL_C_DANGER, 255u);
            } else if (diff == 0) {
                mp_font_draw_aligned(fb, MP_FONT_LG, 280, ry + 30 - lg_h / 2, 172,
                                     MP_ALIGN_RIGHT, en ? "TODAY" : "今日",
                                     MP_C_ORANGE, 255u);
            } else {
                int abs_d = (diff > 0) ? (int)diff : (int)(-diff);
                char num_buf[32];
                snprintf(num_buf, sizeof(num_buf), "%d", abs_d);
                const char *unit = upcoming ? (en ? "d" : "天") : (en ? "d ago" : "天前");
                int unit_w = mp_font_measure(MP_FONT_SM, unit);
                mp_font_id_t nfont = (abs_d < 1000) ? MP_FONT_DISP_48 : MP_FONT_LG;
                int n_h = (nfont == MP_FONT_DISP_48) ? d48_h : lg_h;
                uint16_t ncol = upcoming ? MP_C_ORANGE : CAL_C_QUIET;

                mp_font_draw_aligned(fb, nfont, 274, ry + 30 - n_h / 2,
                                     452 - unit_w - 6 - 274, MP_ALIGN_RIGHT,
                                     num_buf, ncol, 255u);
                mp_font_draw_aligned(fb, MP_FONT_SM, 452 - unit_w, ry + 35 - sm_h / 2,
                                     unit_w + 2, MP_ALIGN_RIGHT, unit,
                                     upcoming ? CAL_C_SEC : CAL_C_MUTED, 255u);
            }

            /* Pure-black 1px hairline row separator (zero chunky rounded boxes!) */
            mp_gfx_fill_rect(fb, 28, ry + 59, 424, 1, CAL_C_RULE_SUB);
        }
    }

    if (shown == 0) {
        mp_font_draw_aligned(fb, MP_FONT_BODY, 32, 184, 416, MP_ALIGN_CENTER,
                             en ? "No countdowns yet" : "暂无倒数日",
                             CAL_C_SEC, 255u);
        mp_font_draw_aligned(fb, MP_FONT_SM, 32, 222, 416, MP_ALIGN_CENTER,
                             en ? "Tap + New above or pin from Calendar" : "点击右上角 + 新建 或在月历添加",
                             CAL_C_QUIET, 255u);
        mp_gfx_fill_rect(fb, 188, 294, 104, 1, MP_C_ORANGE);
        mp_font_draw_aligned(fb, MP_FONT_BODY, 140, 260, 200, MP_ALIGN_CENTER,
                             en ? "+ New" : "+ 新建", MP_C_ORANGE, 255u);
    }
}

static void cal_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb)
{
    const cal_state_t *st = (const cal_state_t *)state;
    if (!ctx || !st || !fb) return;

    mp_canvas_clear(fb, MP_C_BG);
    if (st->tab == 0u) {
        cal_render_month_tab(ctx, st, fb);
    } else {
        cal_render_countdowns_tab(ctx, st, fb);
    }
    cal_draw_bottom_tabs(fb, ctx->lang_en, st->tab);
}

static bool cal_mcp_cmd(mp_ctx_t *ctx, void *state, const char *action,
                        int32_t p1, const char *p2, char *reply, size_t cap)
{
    cal_state_t *st = (cal_state_t *)state;
    if (!ctx || !st || !action) return false;

    if (strcmp(action, "tab") == 0) {
        uint8_t next = (p1 != 0) ? 1u : 0u;
        if (p2 && (strcmp(p2, "countdowns") == 0 || strcmp(p2, "countdown") == 0)) next = 1u;
        else if (p2 && strcmp(p2, "calendar") == 0) next = 0u;
        st->tab = next;
        st->create_mode = false;
        st->edit_mode = false;
        if (reply && cap > 0u) snprintf(reply, cap, "{\"tab\":%u}", (unsigned)st->tab);
        return true;
    }
    if (strcmp(action, "today") == 0) {
        cal_get_today(ctx, &st->view_y, &st->view_m, &st->sel_d);
        st->tab = 0u;
        st->create_mode = false;
        if (reply && cap > 0u) {
            snprintf(reply, cap, "{\"date\":\"%04d-%02d-%02d\"}", st->view_y, st->view_m, st->sel_d);
        }
        return true;
    }
    if (strcmp(action, "pin") == 0) {
        cal_add_countdown(ctx, st->view_y, st->view_m, st->sel_d, (p2 && p2[0]) ? p2 : NULL);
        if (reply && cap > 0u) {
            snprintf(reply, cap, "{\"pinned\":\"%04d-%02d-%02d\"}", st->view_y, st->view_m, st->sel_d);
        }
        return true;
    }
    if (strcmp(action, "new") == 0) {
        st->tab = 1u;
        cal_open_creator(ctx, st);
        if (reply && cap > 0u) snprintf(reply, cap, "{\"create_mode\":true}");
        return true;
    }
    return false;
}

static void save_session(void *dst, const void *state)
{
    memcpy(dst, state, sizeof(cal_state_t));
}

static void restore_session(void *state, const void *src)
{
    memcpy(state, src, sizeof(cal_state_t));
}

const mp_app_desc_t mp_app_calendar = {
    .id = MP_APP_CALENDAR,
    .slug = "calendar",
    .name_zh = "日历",
    .name_en = "Calendar",
    .icon = MP_ICO_CALENDAR,
    .page = 0,
    .slot = 4,
    .flags = MP_APP_FLAG_NONE,
    .save_session = save_session,
    .restore_session = restore_session,
    .state_size = sizeof(cal_state_t),
    .on_enter = cal_enter,
    .on_input = cal_input,
    .on_render = cal_render,
    .on_back = cal_back,
    .on_mcp_cmd = cal_mcp_cmd,
};
