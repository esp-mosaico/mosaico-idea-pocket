// SPDX-License-Identifier: Apache-2.0
/**
 * Page 2 Slot 5: Real-Time Market Terminal (股市行情 — 乐鑫科技 & A股/美股大盘).
 *
 * Pure #000000 AMOLED financial dashboard for 480x480 RGB565 (R60 safe):
 *  - 100% real-time quotes & curves via mp_market_net (Tencent qt / ifzq APIs):
 *      * Tab 0 (`乐鑫`): Espressif Systems (688018.SH, STAR Market) hero view
 *        with live price, delta pill, full intraday minute chart (prev-close
 *        dashed line, translucent gradient area fill, high/low markers, pulsing
 *        live dot), and 4 real metric cards (今开 / 最高低 / 成交额 / 总市值).
 *      * Tab 1 (`A股`): 4 core A-share indices (上证指数, 深证成指, 创业板指,
 *        科创50) with live sparklines & intraday high-low range bars.
 *      * Tab 2 (`美股`): 3 core US indices (标普500, 纳斯达克, 道琼斯) with
 *        real intraday/daily sparklines & intraday range bars.
 *      * View 3 (Detail): Full-screen index/stock chart + real stats on tap.
 *  - Default A-share Red-Up / Green-Down convention (#FF5252 / #22C55E) with
 *    1-tap header toggle (红涨 <-> 绿涨).
 *  - Auto-refresh: quotes every 15 s, active curves every 60 s; BOOT click,
 *    IMU shake, or tapping header refresh triggers immediate update.
 *  - Zero fictional data, zero double-precision math, zero %f formatting.
 */
#include "mp_apps_decl.h"
#include "mp_audio.h"
#include "mp_font.h"
#include "mp_icons.h"
#include "mp_market_net.h"
#include "mp_stock_query.h"
#include "mp_mcp_tools.h"
#include "mp_theme.h"
#include "mp_ui.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* -------------------------------------------------------------------------- */
/* Palette & Geometry Tokens (Pure #000000 OLED Financial Aesthetic)          */
/* -------------------------------------------------------------------------- */
#define MKT_REFRESH_QUOTE_MS     15000u
#define MKT_REFRESH_CURVE_MS     60000u
#define MKT_PI_F                 3.14159265f

/* Accent RGB888 palette */
#define MKT_RGB_RED              0xFF5252u
#define MKT_RGB_RED_DIM          0x2B1115u
#define MKT_RGB_GREEN            0x22C55Eu
#define MKT_RGB_GREEN_DIM        0x0D2618u
#define MKT_RGB_NEUT             0x9CA3AFu
#define MKT_RGB_NEUT_DIM         0x1C2026u
#define MKT_RGB_LIVE             0x22C55Eu
#define MKT_RGB_SYNC             0xF59E0Bu
#define MKT_RGB_OFFLINE          0x6B7280u
#define MKT_RGB_BRAND_ESP        0xE8362Du

/* OLED surfaces & ink (RGB565) — unified with Pocket neutral graphite */
#define MKT_C_BG                 MP_C_BG
#define MKT_C_SURFACE            MP_C_PAGE
#define MKT_C_CARD               MP_C_CARD
#define MKT_C_PILL_ON            MP_C_HERO
#define MKT_C_PILL_BDR           MP_C_GRAY5
#define MKT_C_BORDER             mp_rgb565(0x28292Bu)
#define MKT_C_GRID               mp_rgb565(0x1C1C1Eu)
#define MKT_C_DASH               mp_rgb565(0x4E5054u)
#define MKT_C_TRACK              MP_C_HERO
#define MKT_C_INK                MP_C_TEXT
#define MKT_C_SEC                MP_C_GRAY3
#define MKT_C_MUTED              MP_C_GRAY4
#define MKT_C_QUIET              mp_rgb565(0x585A5Eu)
#define MKT_C_WHITE              MP_C_WHITE

typedef enum {
    MKT_VIEW_ESP = 0,
    MKT_VIEW_CN  = 1,
    MKT_VIEW_US  = 2,
    MKT_VIEW_DETAIL = MP_STOCK_DETAIL_TAB,
} mkt_view_t;

typedef struct {
    uint8_t view;               /* mkt_view_t */
    uint8_t prev_tab;           /* 0..2 return target from detail */
    uint8_t detail_sym;         /* 0..MP_MKT_SYMBOL_COUNT-1 */
    bool cn_red_up;             /* true: CN red-up (default), false: US green-up */
    bool prev_wifi_online;
    bool daily_mode;            /* false: 分时 (1D), true: 30日K (30D) */
    bool scrubbing;             /* true while touch crosshair is active on chart */
    bool scrub_moved;           /* suppresses trailing swipe/tap after scrubbing */
    int8_t scrub_idx;           /* 0..count-1 snapped curve index, -1=none */
    int16_t scrub_sx;
    int16_t scrub_sy;
    uint32_t anim_ms;
    uint32_t last_quote_ms;
    uint32_t last_curve_ms;
    mp_mkt_snapshot_t snap;
} market_state_t;

_Static_assert(sizeof(market_state_t) <= MP_APP_STATE_ARENA_BYTES,
               "market_state_t exceeds MP_APP_STATE_ARENA_BYTES");

/* Session-persistent convention (default true = A-share red-up / green-down) */
static bool s_cn_red_up = true;

/* -------------------------------------------------------------------------- */
/* Pure-Float & Integer Formatting Helpers (Zero double, Zero %f)             */
/* -------------------------------------------------------------------------- */
static inline float mkt_fabsf(float x)
{
    return (x < 0.0f) ? -x : x;
}

static inline int32_t mkt_iroundf(float v)
{
    float cl = mp_clampf(v, -200000000.0f, 200000000.0f);
    return (cl >= 0.0f) ? (int32_t)mp_ifloorf(cl + 0.5f) : (int32_t)mp_iceilf(cl - 0.5f);
}

static uint32_t mkt_accent_rgb(float pct, bool cn_red_up, uint32_t *out_dim_rgb)
{
    if (mkt_fabsf(pct) < 0.005f) {
        if (out_dim_rgb) *out_dim_rgb = MKT_RGB_NEUT_DIM;
        return MKT_RGB_NEUT;
    }
    bool is_up = (pct > 0.0f);
    bool use_red = cn_red_up ? is_up : !is_up;
    if (out_dim_rgb) *out_dim_rgb = use_red ? MKT_RGB_RED_DIM : MKT_RGB_GREEN_DIM;
    return use_red ? MKT_RGB_RED : MKT_RGB_GREEN;
}

static void mkt_fmt_grouped_u32(char *buf, size_t cap, uint32_t v)
{
    char raw[16];
    snprintf(raw, sizeof(raw), "%u", (unsigned)v);
    size_t len = strlen(raw);
    size_t out = 0u;
    for (size_t i = 0u; i < len && out + 1u < cap; ++i) {
        if (i > 0u && ((len - i) % 3u) == 0u && out + 2u < cap) {
            buf[out++] = ',';
        }
        buf[out++] = raw[i];
    }
    buf[out] = '\0';
}

/* Format price or index level with thousand commas and 0/1/2 decimals */
static void mkt_fmt_num(char *buf, size_t cap, float val, uint8_t decimals,
                        bool grouped, bool show_sign)
{
    if (!buf || cap == 0u) return;
    bool neg = (val < 0.0f);
    float aval = neg ? -val : val;
    if (!show_sign && neg) {
        aval = 0.0f;
        neg = false;
    }

    char whole_buf[20];
    if (decimals == 0u) {
        uint32_t w = (uint32_t)mkt_iroundf(aval);
        const char *sign = (show_sign && w > 0u) ? (neg ? "-" : "+") : "";
        if (grouped) mkt_fmt_grouped_u32(whole_buf, sizeof(whole_buf), w);
        else snprintf(whole_buf, sizeof(whole_buf), "%u", (unsigned)w);
        snprintf(buf, cap, "%s%s", sign, whole_buf);
    } else if (decimals == 1u) {
        uint32_t d10 = (uint32_t)mkt_iroundf(aval * 10.0f);
        const char *sign = (show_sign && d10 > 0u) ? (neg ? "-" : "+") : "";
        uint32_t w = d10 / 10u;
        uint32_t f = d10 % 10u;
        if (grouped) mkt_fmt_grouped_u32(whole_buf, sizeof(whole_buf), w);
        else snprintf(whole_buf, sizeof(whole_buf), "%u", (unsigned)w);
        snprintf(buf, cap, "%s%s.%u", sign, whole_buf, (unsigned)f);
    } else {
        uint32_t d100 = (uint32_t)mkt_iroundf(aval * 100.0f);
        const char *sign = (show_sign && d100 > 0u) ? (neg ? "-" : "+") : "";
        uint32_t w = d100 / 100u;
        uint32_t f = d100 % 100u;
        if (grouped) mkt_fmt_grouped_u32(whole_buf, sizeof(whole_buf), w);
        else snprintf(whole_buf, sizeof(whole_buf), "%u", (unsigned)w);
        snprintf(buf, cap, "%s%s.%02u", sign, whole_buf, (unsigned)f);
    }
}

static void mkt_fmt_pct(char *buf, size_t cap, float pct, bool show_sign)
{
    int32_t bp = mkt_iroundf(pct * 100.0f);
    if (bp > 99999) bp = 99999;
    if (bp < -99999) bp = -99999;
    const char *sign = "";
    if (show_sign) {
        sign = (bp > 0) ? "+" : (bp < 0 ? "-" : "");
    } else if (bp < 0) {
        sign = "-";
    }
    uint32_t abp = (bp < 0) ? (uint32_t)(-bp) : (uint32_t)bp;
    snprintf(buf, cap, "%s%u.%02u%%", sign, (unsigned)(abp / 100u), (unsigned)(abp % 100u));
}

/* Format Chinese 亿元 metric cleanly (e.g. 10.44亿, 357.4亿, 8519亿) */
static void mkt_fmt_yi(char *buf, size_t cap, float yi, bool en)
{
    if (!(yi > 0.0f)) {
        snprintf(buf, cap, "--");
        return;
    }
    char num[20];
    if (yi >= 1000.0f) {
        mkt_fmt_num(num, sizeof(num), yi, 0u, false, false);
    } else if (yi >= 100.0f) {
        mkt_fmt_num(num, sizeof(num), yi, 1u, false, false);
    } else {
        mkt_fmt_num(num, sizeof(num), yi, 2u, false, false);
    }
    snprintf(buf, cap, en ? "%sB" : "%s亿", num);
}

static void mkt_fmt_us_vol(char *buf, size_t cap, float vol_m)
{
    if (!(vol_m > 0.0f)) {
        snprintf(buf, cap, "--");
        return;
    }
    char num[16];
    if (vol_m >= 1000.0f) {
        mkt_fmt_num(num, sizeof(num), vol_m * 0.001f, 2u, false, false);
        snprintf(buf, cap, "%sB", num);
    } else {
        mkt_fmt_num(num, sizeof(num), vol_m, 0u, false, false);
        snprintf(buf, cap, "%sM", num);
    }
}

/* -------------------------------------------------------------------------- */
/* Fast OLED Vector & Typography Helpers                                      */
/* -------------------------------------------------------------------------- */
static void mkt_dashed_hline(mp_canvas_t *c, int x, int y, int w, int dash, int gap,
                             uint16_t col, uint8_t alpha)
{
    int stride = dash + gap;
    if (stride <= 0 || w <= 0) return;
    for (int dx = 0; dx < w; dx += stride) {
        int seg = (dx + dash <= w) ? dash : (w - dx);
        mp_gfx_hline(c, x + dx, y, seg, col, alpha);
    }
}

static void mkt_draw_fit_text(mp_canvas_t *fb, int x, int y, int max_w, mp_align_t align,
                              const char *text, uint16_t color)
{
    mp_font_id_t font = mp_ui_label_font(text, max_w);
    int dy = (mp_font_line_height(MP_TYPE_LABEL) - mp_font_line_height(font)) / 2;
    mp_font_draw_aligned(fb, font, x, y + dy, max_w, align, text, color, 255);
}

/* Fast translucent vertical-gradient area fill under a polyline */
static void mkt_fill_curve_area(mp_canvas_t *fb, const float *xs, const float *ys, int n,
                                int base_y, uint16_t col, uint8_t top_alpha, uint8_t bot_alpha)
{
    if (!fb || !fb->pixels || !xs || !ys || n < 2) return;
    int x_start = mp_clampi(mkt_iroundf(xs[0]), fb->clip.x0, fb->clip.x1 - 1);
    int x_end   = mp_clampi(mkt_iroundf(xs[n - 1]), fb->clip.x0, fb->clip.x1 - 1);
    int y_bot   = mp_clampi(base_y, fb->clip.y0, fb->clip.y1 - 1);
    if (x_end <= x_start) return;

    int seg = 0;
    int dirty_y0 = y_bot;
    for (int px = x_start; px <= x_end; ++px) {
        float fx = (float)px;
        while (seg + 1 < n - 1 && xs[seg + 1] < fx) seg++;
        float x0 = xs[seg];
        float x1 = xs[seg + 1];
        float t = (x1 > x0 + 0.001f) ? mp_clampf((fx - x0) / (x1 - x0), 0.0f, 1.0f) : 0.0f;
        float fy = ys[seg] + (ys[seg + 1] - ys[seg]) * t;

        int y_top = mp_clampi(mkt_iroundf(fy), fb->clip.y0, y_bot);
        if (y_top < dirty_y0) dirty_y0 = y_top;
        int span = y_bot - y_top;
        if (span <= 0) continue;

        float inv_span = 1.0f / (float)span;
        float a_top = (float)top_alpha;
        for (int py = y_top; py <= y_bot; ++py) {
            float u = (float)(py - y_top) * inv_span;
            /* Quadratic falloff for clean OLED glow */
            float w = 1.0f - u;
            uint8_t a = (uint8_t)(bot_alpha + (a_top - (float)bot_alpha) * (w * w));
            if (a > 3u) {
                uint16_t *dst = &fb->pixels[py * fb->width + px];
                *dst = mp_blend565(*dst, col, a);
            }
        }
    }
    mp_canvas_mark_dirty(fb, x_start, dirty_y0, x_end - x_start + 1, y_bot - dirty_y0 + 1);
}

/* -------------------------------------------------------------------------- */
/* Active-View Fetch Orchestration                                            */
/* -------------------------------------------------------------------------- */
static uint8_t mkt_curve_mask_for_view(const market_state_t *st)
{
    if (st->view == MKT_VIEW_ESP) {
        return (uint8_t)(1u << MP_MKT_SYM_ESP);
    }
    if (st->view == MKT_VIEW_CN) {
        return (uint8_t)((1u << MP_MKT_SYM_SH) | (1u << MP_MKT_SYM_SZ) |
                         (1u << MP_MKT_SYM_CYB) | (1u << MP_MKT_SYM_KC50));
    }
    if (st->view == MKT_VIEW_US) {
        return (uint8_t)((1u << MP_MKT_SYM_SPX) | (1u << MP_MKT_SYM_NDX) |
                         (1u << MP_MKT_SYM_DJI));
    }
    int sym = mp_clampi((int)st->detail_sym, 0, MP_MKT_SYMBOL_COUNT - 1);
    return (uint8_t)(1u << sym);
}

static bool mkt_wifi_online_hint(const mp_ctx_t *ctx)
{
    if (!ctx || !ctx->sensors) return false;
    return ctx->sensors->wifi_online;
}

static const mp_mkt_curve_t *mkt_active_curve(const market_state_t *st, int sym_idx)
{
    if (st->daily_mode && (st->view == MKT_VIEW_ESP || st->view == MKT_VIEW_DETAIL)) {
        return &st->snap.daily_curves[sym_idx];
    }
    return &st->snap.curves[sym_idx];
}

static bool mkt_chart_bounds(uint8_t view, int *cx, int *cy, int *cw, int *ch)
{
    if (view == MKT_VIEW_ESP) {
        *cx = 22; *cy = 166; *cw = 436; *ch = 172;
        return true;
    }
    if (view == MKT_VIEW_DETAIL) {
        *cx = 22; *cy = 162; *cw = 436; *ch = 176;
        return true;
    }
    return false;
}

static int mkt_active_chart_sym(const market_state_t *st)
{
    if (st->view == MKT_VIEW_ESP) return MP_MKT_SYM_ESP;
    if (st->view == MKT_VIEW_DETAIL) {
        return mp_clampi((int)st->detail_sym, 0, MP_MKT_SYMBOL_COUNT - 1);
    }
    return -1;
}

static void mkt_scrub_label(const mp_mkt_curve_t *cv, int idx, char *buf, size_t cap)
{
    if (!cv || idx < 0 || idx >= (int)cv->count) {
        snprintf(buf, cap, "--");
        return;
    }
    if (cv->pt_labels[idx][0] != '\0') {
        snprintf(buf, cap, "%s", cv->pt_labels[idx]);
        return;
    }
    if (idx == 0 && cv->start_hm[0] != '\0') {
        snprintf(buf, cap, "%s", cv->start_hm);
    } else if (idx == (int)cv->count - 1 && cv->end_hm[0] != '\0') {
        snprintf(buf, cap, "%s", cv->end_hm);
    } else if (cv->date_str[0] != '\0') {
        snprintf(buf, cap, "%s", cv->date_str);
    } else {
        snprintf(buf, cap, "#%d", idx + 1);
    }
}

static void mkt_clear_scrub(market_state_t *st)
{
    st->scrubbing = false;
    st->scrub_moved = false;
    st->scrub_idx = -1;
}

static void mkt_request_refresh(mp_ctx_t *ctx, market_state_t *st,
                                bool want_quotes, bool want_curves, bool missing_only)
{
    uint32_t flags = want_quotes ? MP_MKT_REQ_QUOTES : 0u;
    uint8_t mask = 0u;
    if (want_curves) {
        bool want_daily = st->daily_mode &&
                          (st->view == MKT_VIEW_ESP || st->view == MKT_VIEW_DETAIL);
        mask = mkt_curve_mask_for_view(st);
        if (missing_only) {
            uint8_t have = want_daily ? st->snap.daily_curve_mask : st->snap.curve_mask;
            mask = (uint8_t)(mask & (uint8_t)(~have));
        }
        if (mask != 0u) {
            flags |= want_daily ? MP_MKT_REQ_CURVE_DAILY : MP_MKT_REQ_CURVE_MASK;
        }
    }
    if (flags != 0u) {
        (void)mp_market_net_request(flags, mask, mkt_wifi_online_hint(ctx));
        mp_market_net_sync(&st->snap);
    }
}

static void mkt_switch_tab(mp_ctx_t *ctx, market_state_t *st, uint8_t next_tab)
{
    if (next_tab > MKT_VIEW_US) next_tab = MKT_VIEW_ESP;
    if (st->view != next_tab) mp_mcp_context_changed();
    st->view = next_tab;
    st->prev_tab = next_tab;
    mkt_clear_scrub(st);
    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
    /* Fetch any curves not yet loaded for this tab */
    mkt_request_refresh(ctx, st, (st->snap.quote_seq == 0u), true, true);
}

static void mkt_open_detail(mp_ctx_t *ctx, market_state_t *st, int sym_idx)
{
    if (sym_idx < 0 || sym_idx >= MP_MKT_SYMBOL_COUNT) return;
    if (st->view != MKT_VIEW_DETAIL || st->detail_sym != sym_idx) mp_mcp_context_changed();
    st->prev_tab = (uint8_t)mp_market_get_meta(sym_idx)->group;
    st->detail_sym = (uint8_t)sym_idx;
    st->view = MKT_VIEW_DETAIL;
    mkt_clear_scrub(st);
    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
    mkt_request_refresh(ctx, st, (st->snap.quote_seq == 0u), true, false);
}

static void mkt_set_daily_mode(mp_ctx_t *ctx, market_state_t *st, bool daily)
{
    if (st->daily_mode == daily) return;
    st->daily_mode = daily;
    mkt_clear_scrub(st);
    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
    mkt_request_refresh(ctx, st, false, true, true);
}

static void mkt_toggle_color(mp_ctx_t *ctx, market_state_t *st)
{
    st->cn_red_up = !st->cn_red_up;
    s_cn_red_up = st->cn_red_up;
    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
    if (ctx && ctx->toast) {
        if (ctx->lang_en) {
            ctx->toast(ctx, st->cn_red_up ? "CN Red-Up" : "US Green-Up");
        } else {
            ctx->toast(ctx, st->cn_red_up ? "红涨绿跌" : "绿涨红跌");
        }
    }
}

/* -------------------------------------------------------------------------- */
/* Shared UI Components (Top Bar, Main Chart, Mini Sparkline, Metric Cards)   */
/* -------------------------------------------------------------------------- */
static bool mkt_fresh(const market_state_t *st, uint8_t mask)
{
    return st->snap.net_state == MP_MKT_NET_LIVE && (st->snap.fresh_mask & mask) == mask;
}

static const char *mkt_stamp(const market_state_t *st, int sym, bool en, char *buf, size_t cap)
{
    const mp_mkt_quote_t *q = &st->snap.quotes[sym];
    if (!q->valid) return st->snap.busy ? (en ? "Syncing" : "同步中") :
                          (st->snap.net_state == MP_MKT_NET_NO_WIFI ? (en ? "Offline" : "离线") :
                           (en ? "No quote" : "暂无报价"));
    if (!mkt_fresh(st, (uint8_t)(1u << sym))) {
        snprintf(buf, cap, "%s %s", en ? "Cached" : "缓存", q->time_str);
        return buf;
    }
    return q->time_str[0] ? q->time_str : "--";
}

static uint16_t mkt_status_dot_color(const market_state_t *st, uint8_t *out_alpha)
{
    uint8_t a = 255u;
    uint16_t col = mp_rgb565(MKT_RGB_OFFLINE);
    if (st->snap.busy || st->snap.net_state == MP_MKT_NET_SYNCING) {
        float pulse = 0.55f + 0.45f * mp_sinf((float)st->anim_ms * 0.008f);
        a = (uint8_t)(pulse * 255.0f);
        col = mp_rgb565(MKT_RGB_SYNC);
    } else if (mkt_fresh(st, mkt_curve_mask_for_view(st))) {
        col = mp_rgb565(MKT_RGB_LIVE);
    }
    if (out_alpha) *out_alpha = a;
    return col;
}

static void mkt_draw_refresh_icon(mp_canvas_t *fb, float cx, float cy, float r,
                                  uint32_t anim_ms, bool spinning, uint16_t col)
{
    float rot = spinning ? (float)(anim_ms % 1200u) * (360.0f / 1200.0f) : 0.0f;
    float start_deg = 220.0f + rot;
    mp_gfx_arc(fb, cx, cy, r, 1.8f, start_deg, 265.0f, col, 230u);
    /* Crisp arrowhead at arc tip */
    float tip_rad = (start_deg + 265.0f) * (MKT_PI_F / 180.0f);
    float tx = cx + mp_cosf(tip_rad) * r;
    float ty = cy + mp_sinf(tip_rad) * r;
    mp_gfx_fill_circle(fb, tx, ty, 2.2f, col, 255u);
}

/* Keep the back action and the three contiguous market segments disjoint. */
enum { MKT_TABS_X = 68, MKT_TAB_W = 72, MKT_TABS_W = MKT_TAB_W * 3 };

static void mkt_render_top_bar(const mp_ctx_t *ctx, const market_state_t *st, mp_canvas_t *fb)
{
    bool en = ctx->lang_en;
    static const char *const k_tabs_zh[3] = {"乐鑫", "A股", "美股"};
    static const char *const k_tabs_en[3] = {"ESP", "CN", "US"};

    mp_icon_chevron_left(fb, 34, 35, 18, MP_C_TEXT);
    mp_gfx_fill_round_rect(fb, MKT_TABS_X, 16, MKT_TABS_W, 38, 19, MKT_C_CARD);
    mp_gfx_stroke_round_rect(fb, MKT_TABS_X, 16, MKT_TABS_W, 38, 19, 1, MKT_C_BORDER, 255u);

    int active = (st->view <= MKT_VIEW_US) ? (int)st->view : 0;
    int ax = MKT_TABS_X + active * MKT_TAB_W + 3;
    mp_gfx_fill_round_rect(fb, ax, 19, MKT_TAB_W - 6, 32, 16, MKT_C_PILL_ON);
    mp_gfx_stroke_round_rect(fb, ax, 19, MKT_TAB_W - 6, 32, 16, 1, MKT_C_PILL_BDR, 210u);

    for (int i = 0; i < 3; ++i) {
        const char *lbl = en ? k_tabs_en[i] : k_tabs_zh[i];
        uint16_t tc = (i == active) ? MKT_C_WHITE : MKT_C_MUTED;
        mp_font_draw_aligned(fb, MP_FONT_SM, MKT_TABS_X + i * MKT_TAB_W, 24, MKT_TAB_W,
                             MP_ALIGN_CENTER, lbl, tc, 255u);
    }

    /* Color convention toggle pill: x=288..372, y=16..54 */
    mp_gfx_fill_round_rect(fb, 288, 16, 84, 38, 19, MKT_C_CARD);
    mp_gfx_stroke_round_rect(fb, 288, 16, 84, 38, 19, 1, MKT_C_BORDER, 255u);
    uint16_t conv_dot = mp_rgb565(st->cn_red_up ? MKT_RGB_RED : MKT_RGB_GREEN);
    mp_gfx_fill_circle(fb, 303.0f, 35.0f, 4.0f, conv_dot, 255u);
    const char *conv_lbl = en ? (st->cn_red_up ? "CN" : "US")
                              : (st->cn_red_up ? "红涨" : "绿涨");
    mp_font_draw_aligned(fb, MP_FONT_SM, 312, 24, 54, MP_ALIGN_CENTER, conv_lbl, MKT_C_SEC, 255u);

    /* Live status dot + refresh button pill: x=378..434, y=16..54 */
    mp_gfx_fill_round_rect(fb, 378, 16, 56, 38, 19, MKT_C_CARD);
    mp_gfx_stroke_round_rect(fb, 378, 16, 56, 38, 19, 1, MKT_C_BORDER, 255u);
    uint8_t dot_a = 255u;
    uint16_t dot_c = mkt_status_dot_color(st, &dot_a);
    mp_gfx_fill_circle(fb, 393.0f, 35.0f, 4.5f, dot_c, dot_a);
    mkt_draw_refresh_icon(fb, 416.0f, 35.0f, 6.2f, st->anim_ms, st->snap.busy,
                          st->snap.busy ? mp_rgb565(MKT_RGB_SYNC) : MKT_C_SEC);
}

/* Shared Hero Price + Delta Pill Strip */
static void mkt_render_price_header(const mp_ctx_t *ctx, const market_state_t *st,
                                    mp_canvas_t *fb, int sym_idx, int top_y)
{
    const mp_mkt_meta_t *meta = mp_market_get_meta(sym_idx);
    const mp_mkt_quote_t *q = &st->snap.quotes[sym_idx];
    const mp_mkt_curve_t *cv = mkt_active_curve(st, sym_idx);
    bool en = ctx->lang_en;

    bool scrub_on = st->scrubbing && cv->count >= 2u &&
                    st->scrub_idx >= 0 && st->scrub_idx < (int)cv->count;
    float disp_price = q->price;
    float disp_chg = q->change;
    float disp_pct = q->pct;
    bool disp_valid = q->valid;
    bool disp_delta = q->valid && q->has_delta;
    char scrub_ts[16] = {0};

    if (scrub_on) {
        disp_price = cv->pts[st->scrub_idx];
        float ref = (cv->kind == MP_MKT_CURVE_INTRADAY && q->valid && q->prev_close > 0.0f)
                        ? q->prev_close
                        : cv->pts[0];
        disp_chg = disp_price - ref;
        disp_pct = (ref > 0.001f) ? (disp_chg / ref) * 100.0f : 0.0f;
        disp_valid = true;
        disp_delta = true;
        mkt_scrub_label(cv, st->scrub_idx, scrub_ts, sizeof(scrub_ts));
    }

    uint32_t dim_rgb = MKT_RGB_NEUT_DIM;
    uint32_t acc_rgb = disp_delta ? mkt_accent_rgb(disp_pct, st->cn_red_up, &dim_rgb) : MKT_RGB_NEUT;
    uint16_t acc_c = mp_rgb565(acc_rgb);
    uint16_t dim_c = mp_rgb565(dim_rgb);

    /* Right side first: measure Delta pill so Price never crowds it */
    char delta_str[36];
    if (disp_delta) {
        char chg_s[16], pct_s[16];
        mkt_fmt_num(chg_s, sizeof(chg_s), disp_chg, 2u, false, true);
        mkt_fmt_pct(pct_s, sizeof(pct_s), disp_pct, true);
        snprintf(delta_str, sizeof(delta_str), "%s  %s", chg_s, pct_s);
    } else if (st->snap.busy || st->snap.net_state == MP_MKT_NET_SYNCING) {
        snprintf(delta_str, sizeof(delta_str), "%s", en ? "Syncing..." : "同步中...");
    } else if (st->snap.net_state == MP_MKT_NET_NO_WIFI) {
        snprintf(delta_str, sizeof(delta_str), "%s", en ? "Offline" : "未连网");
    } else {
        snprintf(delta_str, sizeof(delta_str), "--");
    }

    mp_font_id_t dfont = MP_FONT_BODY;
    int dw = mp_font_measure(dfont, delta_str);
    if (dw + 20 > 196) {
        dfont = MP_FONT_SM;
        dw = mp_font_measure(dfont, delta_str);
    }
    int pill_w = mp_clampi(dw + 20, 72, 200);
    int pill_x = 456 - pill_w;
    int pill_y = top_y + 2;
    int pill_h = 34;

    /* Price (left): dynamically sized to guarantee >= 14px breathing gap to pill */
    char price_str[24];
    if (disp_valid) {
        mkt_fmt_num(price_str, sizeof(price_str), disp_price, 2u, !meta->is_stock, false);
    } else {
        snprintf(price_str, sizeof(price_str), "--.--");
    }

    int px = 24;
    if (meta->currency[0] != '\0') {
        /* Draw ¥ in MP_FONT_LG (DISP_48 is ASCII-only) baseline-aligned to DISP_48 */
        mp_font_draw(fb, MP_FONT_LG, px, top_y + 15, meta->currency,
                     disp_valid ? MKT_C_SEC : MKT_C_QUIET, 255u);
        px += mp_font_measure(MP_FONT_LG, meta->currency) + 2;
    }

    int avail_price_w = pill_x - px - 14;
    mp_font_id_t pfont = (mp_font_measure(MP_FONT_DISP_48, price_str) <= avail_price_w)
                             ? MP_FONT_DISP_48
                             : MP_FONT_LG;
    int py_off = (pfont == MP_FONT_DISP_48) ? 0 : 10;
    mp_font_draw(fb, pfont, px, top_y + py_off, price_str,
                 scrub_on ? MP_C_ORANGE : (disp_valid ? MKT_C_INK : MKT_C_QUIET), 255u);

    mp_gfx_fill_round_rect(fb, pill_x, pill_y, pill_w, pill_h, 10, dim_c);
    mp_gfx_stroke_round_rect(fb, pill_x, pill_y, pill_w, pill_h, 10, 1,
                             scrub_on ? MP_C_ORANGE : acc_c, scrub_on ? 215u : 130u);
    int dt_y = pill_y + (pill_h - mp_font_line_height(dfont)) / 2;
    mp_font_draw_aligned(fb, dfont, pill_x, dt_y, pill_w, MP_ALIGN_CENTER, delta_str, acc_c, 255u);

    /* Prev close caption or live crosshair scrub timestamp below delta pill */
    char prev_str[40];
    if (scrub_on) {
        if (cv->kind == MP_MKT_CURVE_DAILY) {
            snprintf(prev_str, sizeof(prev_str), "%s %s",
                     en ? "30D ·" : "30日K ·", scrub_ts);
        } else if (cv->date_str[0] != '\0') {
            snprintf(prev_str, sizeof(prev_str), "%s %s", cv->date_str, scrub_ts);
        } else {
            snprintf(prev_str, sizeof(prev_str), "%s %s", en ? "Time" : "时间", scrub_ts);
        }
        int tw = mp_font_measure(MP_FONT_SM, prev_str);
        mp_gfx_fill_circle(fb, (float)(456 - tw - 10), (float)(top_y + 49), 3.2f, MP_C_ORANGE, 255u);
        mp_font_draw_aligned(fb, MP_FONT_SM, 250, top_y + 40, 206, MP_ALIGN_RIGHT,
                             prev_str, MP_C_ORANGE, 255u);
    } else {
        if (q->valid && q->prev_close > 0.0f) {
            char pc[18];
            mkt_fmt_num(pc, sizeof(pc), q->prev_close, 2u, !meta->is_stock, false);
            snprintf(prev_str, sizeof(prev_str), "%s %s", en ? "Prev" : "昨收", pc);
        } else {
            snprintf(prev_str, sizeof(prev_str), "%s --", en ? "Prev" : "昨收");
        }
        mp_font_draw_aligned(fb, MP_FONT_SM, 250, top_y + 40, 206, MP_ALIGN_RIGHT,
                             prev_str, MKT_C_MUTED, 255u);
    }
}

/* Full-width Bloomberg/Apple-Stocks OLED Intraday / Daily Curve Panel */
static void mkt_render_main_chart(const mp_ctx_t *ctx, const market_state_t *st,
                                  mp_canvas_t *fb, int sym_idx,
                                  int cx, int cy, int cw, int ch)
{
    const mp_mkt_meta_t *meta = mp_market_get_meta(sym_idx);
    const mp_mkt_quote_t *q = &st->snap.quotes[sym_idx];
    const mp_mkt_curve_t *cv = mkt_active_curve(st, sym_idx);
    bool en = ctx->lang_en;

    mp_gfx_fill_round_rect(fb, cx, cy, cw, ch, 16, MKT_C_SURFACE);
    mp_gfx_stroke_round_rect(fb, cx, cy, cw, ch, 16, 1, MKT_C_BORDER, 255u);

    /* Chart header strip: left title/date + right 1D | 30D segmented toggle pill */
    char title_l[36];
    if (st->daily_mode) {
        if (cv->count >= 2u && cv->start_hm[0] && cv->end_hm[0]) {
            snprintf(title_l, sizeof(title_l), "%s %s~%s",
                     en ? "30D" : "30日K", cv->start_hm, cv->end_hm);
        } else {
            snprintf(title_l, sizeof(title_l), "%s", en ? "30D K-Line" : "近30日K线");
        }
    } else if (cv->count >= 2u && cv->kind == MP_MKT_CURVE_DAILY) {
        snprintf(title_l, sizeof(title_l), "%s %s",
                 en ? "30D Trend" : "近30日走势", cv->date_str);
    } else if (cv->count >= 2u && cv->date_str[0]) {
        snprintf(title_l, sizeof(title_l), "%s · %s",
                 en ? "Intraday" : "分时走势", cv->date_str);
    } else {
        snprintf(title_l, sizeof(title_l), "%s", en ? "Intraday" : "分时走势");
    }
    mp_font_draw(fb, MP_FONT_SM, cx + 14, cy + 7, title_l, MKT_C_MUTED, 255u);

    /* Segmented toggle pill: 分时 | 30日K (1D | 30D) at right of chart header */
    const int tg_w = 132;
    const int tg_h = 26;
    const int tg_x = cx + cw - 12 - tg_w;
    const int tg_y = cy + 4;
    const int seg_w = tg_w / 2;
    mp_gfx_fill_round_rect(fb, tg_x, tg_y, tg_w, tg_h, 13, MKT_C_CARD);
    mp_gfx_stroke_round_rect(fb, tg_x, tg_y, tg_w, tg_h, 13, 1, MKT_C_BORDER, 240u);
    int act_x = tg_x + (st->daily_mode ? seg_w : 0) + 1;
    mp_gfx_fill_round_rect(fb, act_x, tg_y + 1, seg_w - 2, tg_h - 2, 12, MKT_C_PILL_ON);
    mp_gfx_stroke_round_rect(fb, act_x, tg_y + 1, seg_w - 2, tg_h - 2, 12, 1, MP_C_ORANGE, 200u);
    mp_font_draw_aligned(fb, MP_FONT_SM, tg_x, tg_y + 3, seg_w, MP_ALIGN_CENTER,
                         en ? "1D" : "分时", !st->daily_mode ? MKT_C_WHITE : MKT_C_MUTED, 255u);
    mp_font_draw_aligned(fb, MP_FONT_SM, tg_x + seg_w, tg_y + 3, seg_w, MP_ALIGN_CENTER,
                         en ? "30D" : "30日K", st->daily_mode ? MKT_C_WHITE : MKT_C_MUTED, 255u);

    /* Plot bounds */
    int px = cx + 14;
    int py = cy + 34;
    int pw = cw - 28;
    int ph = ch - 62;

    /* Subtle horizontal guide lines */
    mp_gfx_hline(fb, px, py, pw, MKT_C_GRID, 255u);
    mp_gfx_hline(fb, px, py + ph / 2, pw, MKT_C_GRID, 255u);
    mp_gfx_hline(fb, px, py + ph, pw, MKT_C_GRID, 255u);

    /* Case 1: Real curve data loaded (>= 2 real samples) */
    if (cv->count >= 2u) {
        uint32_t dim_rgb = MKT_RGB_NEUT_DIM;
        float dir_pct = q->valid ? q->pct : (cv->pts[cv->count - 1u] - cv->pts[0]);
        uint32_t acc_rgb = mkt_accent_rgb(dir_pct, st->cn_red_up, &dim_rgb);
        uint16_t acc_c = mp_rgb565(acc_rgb);

        float lo = cv->min_v;
        float hi = cv->max_v;
        bool show_prev = (cv->kind == MP_MKT_CURVE_INTRADAY && q->valid && q->prev_close > 0.0f);
        if (show_prev) {
            if (q->prev_close < lo) lo = q->prev_close;
            if (q->prev_close > hi) hi = q->prev_close;
        }
        float span = hi - lo;
        float min_span = (hi > 0.0f) ? (hi * 0.004f) : 1.0f;
        if (span < min_span) {
            float mid = 0.5f * (hi + lo);
            lo = mid - 0.5f * min_span;
            hi = mid + 0.5f * min_span;
            span = min_span;
        }
        /* Top/bottom 22% breathing headroom so peak/trough callouts sit cleanly off the line */
        lo -= span * 0.22f;
        hi += span * 0.24f;
        float inv_span = 1.0f / (hi - lo);

        /* Prev-close dashed baseline */
        if (show_prev) {
            float yt = (q->prev_close - lo) * inv_span;
            int y_prev = py + ph - mkt_iroundf(mp_clampf(yt, 0.0f, 1.0f) * (float)ph);
            mkt_dashed_hline(fb, px, y_prev, pw, 5, 4, MKT_C_DASH, 220u);
        }

        /* Project curve points to screen coordinates */
        float xs[MP_MKT_CURVE_MAX_PTS] = {0};
        float ys[MP_MKT_CURVE_MAX_PTS] = {0};
        int n = mp_clampi((int)cv->count, 2, MP_MKT_CURVE_MAX_PTS);
        int idx_hi = 0;
        int idx_lo = 0;
        for (int i = 0; i < n; ++i) {
            float u = (float)i / (float)(n - 1);
            float yn = mp_clampf((cv->pts[i] - lo) * inv_span, 0.0f, 1.0f);
            xs[i] = (float)px + u * (float)pw;
            ys[i] = (float)(py + ph) - yn * (float)ph;
            if (cv->pts[i] > cv->pts[idx_hi]) idx_hi = i;
            if (cv->pts[i] < cv->pts[idx_lo]) idx_lo = i;
        }

        /* Gradient translucent area fill + crisp AA polyline */
        mkt_fill_curve_area(fb, xs, ys, n, py + ph, acc_c, 68u, 4u);
        for (int i = 0; i + 1 < n; ++i) {
            mp_gfx_line(fb, xs[i], ys[i], xs[i + 1], ys[i + 1], 2.3f, acc_c, 255u);
        }

        /* High / Low floating value markers with subtle dark pill backdrop */
        char hi_s[20], lo_s[20];
        mkt_fmt_num(hi_s, sizeof(hi_s), cv->pts[idx_hi], 2u, false, false);
        mkt_fmt_num(lo_s, sizeof(lo_s), cv->pts[idx_lo], 2u, false, false);

        int hw = mp_font_measure(MP_FONT_SM, hi_s);
        int hx = mp_clampi(mkt_iroundf(xs[idx_hi]) - hw / 2, px + 4, px + pw - hw - 4);
        int hy = mp_clampi(mkt_iroundf(ys[idx_hi]) - 22, py - 2, py + ph - 22);
        mp_gfx_fill_circle(fb, xs[idx_hi], ys[idx_hi], 2.8f, acc_c, 255u);
        mp_gfx_fill_round_rect_a(fb, hx - 4, hy, hw + 8, 20, 6, MKT_C_SURFACE, 215u);
        mp_font_draw(fb, MP_FONT_SM, hx, hy - 1, hi_s, MKT_C_SEC, 245u);

        if (idx_lo != idx_hi) {
            int lw = mp_font_measure(MP_FONT_SM, lo_s);
            int lx = mp_clampi(mkt_iroundf(xs[idx_lo]) - lw / 2, px + 4, px + pw - lw - 4);
            int ly = mp_clampi(mkt_iroundf(ys[idx_lo]) + 4, py + 2, py + ph - 19);
            if (mkt_fabsf((float)(ly - hy)) < 20.0f && mkt_fabsf((float)(lx - hx)) < (float)(hw + 12)) {
                ly = py + ph - 19;
            }
            mp_gfx_fill_circle(fb, xs[idx_lo], ys[idx_lo], 2.8f, acc_c, 255u);
            mp_gfx_fill_round_rect_a(fb, lx - 4, ly, lw + 8, 20, 6, MKT_C_SURFACE, 215u);
            mp_font_draw(fb, MP_FONT_SM, lx, ly - 1, lo_s, MKT_C_MUTED, 245u);
        }

        /* Pulsing live beacon on rightmost point, or active crosshair scrub overlay */
        if (st->scrubbing && st->scrub_idx >= 0 && st->scrub_idx < n) {
            int sidx = st->scrub_idx;
            float sx_f = xs[sidx];
            float sy_f = ys[sidx];
            int sx_i = mkt_iroundf(sx_f);
            int sy_i = mkt_iroundf(sy_f);
            mkt_dashed_hline(fb, px, sy_i, pw, 4, 4, MP_C_ORANGE, 105u);
            mp_gfx_vline(fb, sx_i, py, ph, MP_C_ORANGE, 235u);
            mp_gfx_fill_circle(fb, sx_f, sy_f, 9.5f, MP_C_ORANGE, 76u);
            mp_gfx_fill_circle(fb, sx_f, sy_f, 4.6f, MP_C_ORANGE, 255u);
            mp_gfx_fill_circle(fb, sx_f, sy_f, 2.0f, MKT_C_WHITE, 255u);

            char lbl[16];
            mkt_scrub_label(cv, sidx, lbl, sizeof(lbl));
            int lw = mp_font_measure(MP_FONT_SM, lbl) + 10;
            int lx = mp_clampi(sx_i - lw / 2, px, px + pw - lw);
            int ly = (sy_i > py + ph / 2) ? (py + 2) : (py + ph - 21);
            mp_gfx_fill_round_rect_a(fb, lx, ly, lw, 19, 6, MKT_C_CARD, 235u);
            mp_gfx_stroke_round_rect(fb, lx, ly, lw, 19, 6, 1, MP_C_ORANGE, 210u);
            mp_font_draw_aligned(fb, MP_FONT_SM, lx, ly - 1, lw, MP_ALIGN_CENTER,
                                 lbl, MP_C_ORANGE, 255u);
        } else {
            float ex = xs[n - 1];
            float ey = ys[n - 1];
            float pulse = 0.5f + 0.5f * mp_sinf((float)st->anim_ms * 0.0055f);
            mp_gfx_fill_circle(fb, ex, ey, 5.5f + pulse * 4.5f, acc_c, (uint8_t)(85.0f - pulse * 55.0f));
            mp_gfx_fill_circle(fb, ex, ey, 3.6f, acc_c, 255u);
            mp_gfx_fill_circle(fb, ex, ey, 1.8f, MKT_C_WHITE, 255u);
        }

        /* X-axis time stamps (xs[] spans start_hm..end_hm linearly) */
        int ty = py + ph + 4;
        mp_font_draw(fb, MP_FONT_SM, px, ty, cv->start_hm, MKT_C_QUIET, 255u);
        if (cv->kind == MP_MKT_CURVE_INTRADAY) {
            char mid_buf[8];
            const char *mid_lbl = NULL;
            int sh = 0, sm = 0, eh = 0, em = 0;
            if (sscanf(cv->start_hm, "%d:%d", &sh, &sm) == 2 &&
                sscanf(cv->end_hm, "%d:%d", &eh, &em) == 2) {
                int s_min = sh * 60 + sm;
                int e_min = eh * 60 + em;
                if (meta->is_us) {
                    if (e_min >= 15 * 60 + 45) {
                        mid_lbl = "12:45";
                    } else if (e_min - s_min >= 40) {
                        int mm = (s_min + e_min) / 2;
                        snprintf(mid_buf, sizeof(mid_buf), "%02d:%02d", (mm / 60) % 24, mm % 60);
                        mid_lbl = mid_buf;
                    }
                } else if (s_min <= 9 * 60 + 35 && e_min >= 14 * 60 + 45) {
                    mid_lbl = "11:30/13:00";
                } else {
                    int ts = (s_min <= 690) ? s_min : ((s_min >= 780) ? (s_min - 90) : 690);
                    int te = (e_min <= 690) ? e_min : ((e_min >= 780) ? (e_min - 90) : 690);
                    if (te - ts >= 40) {
                        int tm = (ts + te) / 2;
                        if (tm == 690 && e_min >= 780) {
                            mid_lbl = "11:30/13:00";
                        } else {
                            int wm = (tm >= 690 && e_min >= 780) ? (tm + 90) : tm;
                            snprintf(mid_buf, sizeof(mid_buf), "%02d:%02d", (wm / 60) % 24, wm % 60);
                            mid_lbl = mid_buf;
                        }
                    }
                }
            }
            if (mid_lbl) {
                mp_font_draw_aligned(fb, MP_FONT_SM, px, ty, pw, MP_ALIGN_CENTER,
                                     mid_lbl, MKT_C_QUIET, 255u);
            }
        }
        mp_font_draw_aligned(fb, MP_FONT_SM, px, ty, pw, MP_ALIGN_RIGHT,
                             cv->end_hm, MKT_C_QUIET, 255u);
        return;
    }

    /* Case 2: Quote loaded, curve loading -> real 3-point anchor (intraday only) */
    if (!st->daily_mode && q->valid && q->has_ohl && q->prev_close > 0) {
        uint32_t acc_rgb = mkt_accent_rgb(q->pct, st->cn_red_up, NULL);
        uint16_t acc_c = mp_rgb565(acc_rgb);
        float p0 = (q->prev_close > 0.0f) ? q->prev_close : q->price;
        float p1 = (q->open > 0.0f) ? q->open : p0;
        float p2 = q->price;
        float lo = p0;
        float hi = p0;
        if (p1 < lo) lo = p1;
        if (p2 < lo) lo = p2;
        if (p1 > hi) hi = p1;
        if (p2 > hi) hi = p2;
        float span = (hi - lo > 0.01f) ? (hi - lo) : 1.0f;
        lo -= span * 0.35f;
        hi += span * 0.35f;
        float inv = 1.0f / (hi - lo);

        float ax[3] = { (float)px, (float)px + (float)pw * 0.25f, (float)(px + pw) };
        float ay[3] = {
            (float)(py + ph) - mp_clampf((p0 - lo) * inv, 0.0f, 1.0f) * (float)ph,
            (float)(py + ph) - mp_clampf((p1 - lo) * inv, 0.0f, 1.0f) * (float)ph,
            (float)(py + ph) - mp_clampf((p2 - lo) * inv, 0.0f, 1.0f) * (float)ph,
        };
        mkt_dashed_hline(fb, px, mkt_iroundf(ay[0]), pw, 5, 4, MKT_C_DASH, 180u);
        mp_gfx_line(fb, ax[0], ay[0], ax[1], ay[1], 1.8f, acc_c, 150u);
        mp_gfx_line(fb, ax[1], ay[1], ax[2], ay[2], 1.8f, acc_c, 180u);
        mp_gfx_fill_circle(fb, ax[2], ay[2], 3.5f, acc_c, 255u);

        const char *msg = st->snap.busy
                              ? (en ? "Loading curve..." : "正在加载分时曲线...")
                              : (en ? "Tap to load curve" : "点按刷新分时曲线");
        int mw = mp_font_measure(MP_FONT_SM, msg) + 24;
        int mx = cx + (cw - mw) / 2;
        int my = py + ph / 2 - 15;
        mp_gfx_fill_round_rect_a(fb, mx, my, mw, 30, 15, MKT_C_CARD, 225u);
        mp_gfx_stroke_round_rect(fb, mx, my, mw, 30, 15, 1, MKT_C_BORDER, 220u);
        mp_font_draw_aligned(fb, MP_FONT_SM, mx, my + 4, mw, MP_ALIGN_CENTER, msg, MKT_C_SEC, 255u);
        return;
    }

    /* Case 3: Initial syncing state (no data yet, busy) */
    if (st->snap.busy || st->snap.net_state == MP_MKT_NET_SYNCING) {
        int mid_y = py + ph / 2;
        float phase = (float)st->anim_ms * 0.007f;
        for (int i = 0; i < 3; ++i) {
            float a = 0.35f + 0.65f * (0.5f + 0.5f * mp_sinf(phase - (float)i * 1.1f));
            mp_gfx_fill_circle(fb, (float)(cx + cw / 2 - 18 + i * 18), (float)(mid_y - 16),
                               4.0f, mp_rgb565(MKT_RGB_SYNC), (uint8_t)(a * 255.0f));
        }
        mp_font_draw_aligned(fb, MP_FONT_BODY, cx + 16, mid_y + 2, cw - 32, MP_ALIGN_CENTER,
                             en ? "Fetching real-time quotes..." : "正在获取真实行情...",
                             MKT_C_SEC, 255u);
        return;
    }

    /* Case 4: Offline / No Wi-Fi / Network Error (NEVER fabricate fake curve!) */
    int mid_y = py + ph / 2;
    mp_icon_wifi(fb, cx + cw / 2, mid_y - 26, 22, MKT_C_MUTED, false);
    const char *l1 = (st->snap.net_state == MP_MKT_NET_NO_WIFI)
                         ? (en ? "Connect Wi-Fi for live quotes" : "连接 Wi-Fi 获取真实行情")
                         : (en ? "Market feed unreachable" : "暂时无法连接行情服务");
    const char *l2 = en ? "Tap here or press BOOT to retry" : "点按刷新 · 或按 BOOT 键重试";
    mp_font_draw_aligned(fb, MP_FONT_BODY, cx + 12, mid_y - 4, cw - 24, MP_ALIGN_CENTER,
                         l1, MKT_C_INK, 255u);
    mp_font_draw_aligned(fb, MP_FONT_SM, cx + 12, mid_y + 28, cw - 24, MP_ALIGN_CENTER,
                         l2, MKT_C_MUTED, 255u);
}

/* Mini real sparkline inside A-share / US index list cards */
static void mkt_render_sparkline(const market_state_t *st, mp_canvas_t *fb, int sym_idx,
                                 int sx, int sy, int sw, int sh)
{
    const mp_mkt_quote_t *q = &st->snap.quotes[sym_idx];
    const mp_mkt_curve_t *cv = &st->snap.curves[sym_idx];

    uint32_t acc_rgb = q->valid && q->has_delta ? mkt_accent_rgb(q->pct, st->cn_red_up, NULL) : MKT_RGB_NEUT;
    uint16_t acc_c = mp_rgb565(acc_rgb);

    if (cv->count >= 2u) {
        float lo = cv->min_v;
        float hi = cv->max_v;
        bool show_prev = (cv->kind == MP_MKT_CURVE_INTRADAY && q->valid && q->prev_close > 0.0f);
        if (show_prev) {
            if (q->prev_close < lo) lo = q->prev_close;
            if (q->prev_close > hi) hi = q->prev_close;
        }
        float span = hi - lo;
        if (span < 1e-4f) span = 1.0f;
        lo -= span * 0.12f;
        hi += span * 0.12f;
        float inv = 1.0f / (hi - lo);

        if (show_prev) {
            int y_prev = sy + sh - mkt_iroundf(mp_clampf((q->prev_close - lo) * inv, 0.0f, 1.0f) * (float)sh);
            mkt_dashed_hline(fb, sx, y_prev, sw, 3, 3, MKT_C_DASH, 180u);
        }

        float xs[MP_MKT_CURVE_MAX_PTS] = {0};
        float ys[MP_MKT_CURVE_MAX_PTS] = {0};
        int n = mp_clampi((int)cv->count, 2, MP_MKT_CURVE_MAX_PTS);
        for (int i = 0; i < n; ++i) {
            float u = (float)i / (float)(n - 1);
            float yn = mp_clampf((cv->pts[i] - lo) * inv, 0.0f, 1.0f);
            xs[i] = (float)sx + u * (float)sw;
            ys[i] = (float)(sy + sh) - yn * (float)sh;
        }
        mkt_fill_curve_area(fb, xs, ys, n, sy + sh, acc_c, 48u, 2u);
        for (int i = 0; i + 1 < n; ++i) {
            mp_gfx_line(fb, xs[i], ys[i], xs[i + 1], ys[i + 1], 1.8f, acc_c, 255u);
        }
        mp_gfx_fill_circle(fb, xs[n - 1], ys[n - 1], 2.5f, acc_c, 255u);
    } else {
        /* Subtle dashed flat placeholder while curve is fetching or offline */
        mkt_dashed_hline(fb, sx, sy + sh / 2, sw, 4, 4, MKT_C_GRID, 255u);
    }
}

/* Intraday High-Low range indicator bar */
static void mkt_render_range_bar(mp_canvas_t *fb, int x, int y, int w, int h,
                                 const mp_mkt_quote_t *q, uint16_t acc_c)
{
    int r = h / 2;
    if (r < 1) r = 1;
    mp_gfx_fill_round_rect(fb, x, y, w, h, r, MKT_C_TRACK);
    if (!q->valid || !q->has_ohl || !(q->high > q->low)) return;

    float pos = mp_clampf((q->price - q->low) / (q->high - q->low), 0.0f, 1.0f);
    int fw = mkt_iroundf(pos * (float)w);
    if (fw > 2) {
        mp_gfx_fill_round_rect_a(fb, x, y, fw, h, r, acc_c, 150u);
    }
    float dot_x = (float)x + mp_clampf(pos, 0.04f, 0.96f) * (float)w;
    mp_gfx_fill_circle(fb, dot_x, (float)y + (float)h * 0.5f, (float)h * 0.72f + 1.0f, acc_c, 255u);
}

/* Single bottom metric cell (101 x 84, R60 safe) */
static void mkt_draw_stat_card(mp_canvas_t *fb, int x, int y, int w, int h,
                               const char *title, const char *val1, uint16_t c1,
                               const char *val2, uint16_t c2)
{
    mp_gfx_fill_round_rect(fb, x, y, w, h, 14, MKT_C_CARD);
    mp_gfx_stroke_round_rect(fb, x, y, w, h, 14, 1, MKT_C_BORDER, 255u);
    mp_font_draw_aligned(fb, MP_FONT_SM, x + 4, y + 7, w - 8, MP_ALIGN_CENTER,
                         title, MKT_C_MUTED, 255u);
    mkt_draw_fit_text(fb, x + 4, y + 31, w - 8, MP_ALIGN_CENTER,
                      val1, c1);
    if (val2 && val2[0]) {
        mp_font_draw_aligned(fb, MP_FONT_SM, x + 4, y + 60, w - 8, MP_ALIGN_CENTER,
                             val2, c2, 255u);
    }
}

static void mkt_render_stat_strip(const mp_ctx_t *ctx, const market_state_t *st,
                                  mp_canvas_t *fb, int sym_idx, int y)
{
    const mp_mkt_meta_t *meta = mp_market_get_meta(sym_idx);
    const mp_mkt_quote_t *q = &st->snap.quotes[sym_idx];
    bool en = ctx->lang_en;

    uint16_t up_c = mp_rgb565(st->cn_red_up ? MKT_RGB_RED : MKT_RGB_GREEN);
    uint16_t dn_c = mp_rgb565(st->cn_red_up ? MKT_RGB_GREEN : MKT_RGB_RED);

    const int x0 = 26;
    const int cw = 101;
    const int ch = 86;
    const int gap = 8;

    char v0a[20] = "--", v0b[20] = "";
    char v1a[20] = "--", v1b[20] = "--";
    char v2a[20] = "--", v2b[20] = "";
    char v3a[20] = "--", v3b[20] = "";
    uint16_t c0a = MKT_C_INK;
    uint16_t c1a = MKT_C_INK, c1b = MKT_C_MUTED;

    if (q->valid && q->has_ohl) {
        bool grp = !meta->is_stock;
        uint8_t dec = (q->price >= 10000.0f) ? 1u : 2u;
        mkt_fmt_num(v0a, sizeof(v0a), q->open, meta->is_stock ? 2u : dec, grp, false);
        if (q->prev_close > 0.0f && mkt_fabsf(q->open - q->prev_close) > 0.005f) {
            c0a = (q->open > q->prev_close) ? up_c : dn_c;
        }
        if (q->amplitude > 0.0f) {
            char as[12];
            mkt_fmt_pct(as, sizeof(as), q->amplitude, false);
            snprintf(v0b, sizeof(v0b), "%s%s", en ? "A " : "振", as);
        }

        mkt_fmt_num(v1a, sizeof(v1a), q->high, meta->is_stock ? 2u : dec, grp, false);
        mkt_fmt_num(v1b, sizeof(v1b), q->low, meta->is_stock ? 2u : dec, grp, false);
        c1a = up_c;
        c1b = dn_c;
    }

    if (meta->is_stock) {
        /* Espressif 688018: 今开 | 最高/低 | 成交额 | 总市值 */
        if (q->valid) {
            mkt_fmt_yi(v2a, sizeof(v2a), q->turnover_yi, en);
            if (q->turnover_rate > 0.0f) {
                char tr[12];
                mkt_fmt_pct(tr, sizeof(tr), q->turnover_rate, false);
                snprintf(v2b, sizeof(v2b), "%s%s", en ? "T " : "换", tr);
            }
            mkt_fmt_yi(v3a, sizeof(v3a), q->mcap_yi, en);
            if (q->pe > 0.0f) {
                char pes[12];
                mkt_fmt_num(pes, sizeof(pes), q->pe, 1u, false, false);
                snprintf(v3b, sizeof(v3b), "PE %s", pes);
            }
        }
        mkt_draw_stat_card(fb, x0 + (cw + gap) * 0, y, cw, ch,
                           en ? "Open" : "今开", v0a, c0a, v0b, MKT_C_MUTED);
        mkt_draw_stat_card(fb, x0 + (cw + gap) * 1, y, cw, ch,
                           en ? "Hi / Lo" : "最高/低", v1a, c1a, v1b, c1b);
        mkt_draw_stat_card(fb, x0 + (cw + gap) * 2, y, cw, ch,
                           en ? "Amount" : "成交额", v2a, MKT_C_INK, v2b, MKT_C_MUTED);
        mkt_draw_stat_card(fb, x0 + (cw + gap) * 3, y, cw, ch,
                           en ? "Mkt Cap" : "总市值", v3a, MKT_C_INK, v3b, MKT_C_MUTED);
    } else if (!meta->is_us) {
        /* A-share Index: 今开 | 昨收 | 最高/低 | 成交额 */
        char v_chg[20] = "";
        uint16_t c_chg = MKT_C_MUTED;
        if (q->valid) {
            uint8_t dec = (q->price >= 10000.0f) ? 1u : 2u;
            if (q->prev_close > 0) mkt_fmt_num(v2a, sizeof(v2a), q->prev_close, dec, true, false);
            if (q->has_delta) mkt_fmt_num(v_chg, sizeof(v_chg), q->change, 2u, false, true);
            c_chg = mp_rgb565(mkt_accent_rgb(q->pct, st->cn_red_up, NULL));
            mkt_fmt_yi(v3a, sizeof(v3a), q->turnover_yi, en);
            if (q->has_ohl && q->prev_close > 0.0f) {
                float gap_pct = ((q->open - q->prev_close) / q->prev_close) * 100.0f;
                mkt_fmt_pct(v0b, sizeof(v0b), gap_pct, true);
            }
            if (q->amplitude > 0.0f) {
                char as[12];
                mkt_fmt_pct(as, sizeof(as), q->amplitude, false);
                snprintf(v3b, sizeof(v3b), "%s%s", en ? "A " : "振", as);
            }
        }
        mkt_draw_stat_card(fb, x0 + (cw + gap) * 0, y, cw, ch,
                           en ? "Open" : "今开", v0a, c0a, v0b, MKT_C_MUTED);
        mkt_draw_stat_card(fb, x0 + (cw + gap) * 1, y, cw, ch,
                           en ? "Prev" : "昨收", v2a, MKT_C_SEC, v_chg, c_chg);
        mkt_draw_stat_card(fb, x0 + (cw + gap) * 2, y, cw, ch,
                           en ? "Hi / Lo" : "最高/低", v1a, c1a, v1b, c1b);
        mkt_draw_stat_card(fb, x0 + (cw + gap) * 3, y, cw, ch,
                           en ? "Amount" : "成交额", v3a, MKT_C_INK, v3b, MKT_C_MUTED);
    } else {
        /* US Index: 今开 | 昨收 | 最高/低 | 52周高低 (or Volume) */
        char v_chg[20] = "";
        uint16_t c_chg = MKT_C_MUTED;
        if (q->valid) {
            uint8_t dec = (q->price >= 10000.0f) ? 1u : 2u;
            if (q->prev_close > 0) mkt_fmt_num(v2a, sizeof(v2a), q->prev_close, dec, true, false);
            if (q->has_delta) mkt_fmt_num(v_chg, sizeof(v_chg), q->change, 2u, false, true);
            c_chg = mp_rgb565(mkt_accent_rgb(q->pct, st->cn_red_up, NULL));
            if (q->w52_high > 0.0f && q->w52_low > 0.0f) {
                mkt_fmt_num(v3a, sizeof(v3a), q->w52_high, 0u, true, false);
                mkt_fmt_num(v3b, sizeof(v3b), q->w52_low, 0u, true, false);
            } else {
                mkt_fmt_us_vol(v3a, sizeof(v3a), q->volume_m);
            }
        }
        mkt_draw_stat_card(fb, x0 + (cw + gap) * 0, y, cw, ch,
                           en ? "Open" : "今开", v0a, c0a, v0b, MKT_C_MUTED);
        mkt_draw_stat_card(fb, x0 + (cw + gap) * 1, y, cw, ch,
                           en ? "Prev" : "昨收", v2a, MKT_C_SEC, v_chg, c_chg);
        mkt_draw_stat_card(fb, x0 + (cw + gap) * 2, y, cw, ch,
                           en ? "Hi / Lo" : "最高/低", v1a, c1a, v1b, c1b);
        mkt_draw_stat_card(fb, x0 + (cw + gap) * 3, y, cw, ch,
                           en ? "52W H/L" : "52周高低", v3a, MKT_C_SEC, v3b, MKT_C_MUTED);
    }
}

/* -------------------------------------------------------------------------- */
/* 4 Views: Tab 0 乐鑫 / Tab 1 A股 / Tab 2 美股 / View 3 Detail               */
/* -------------------------------------------------------------------------- */

static void mkt_render_view_esp(const mp_ctx_t *ctx, const market_state_t *st, mp_canvas_t *fb)
{
    const mp_mkt_meta_t *meta = mp_market_get_meta(MP_MKT_SYM_ESP);
    bool en = ctx->lang_en;

    mkt_render_top_bar(ctx, st, fb);

    /* Identity & timestamp row: y=62..90 */
    mp_gfx_fill_round_rect(fb, 24, 68, 6, 18, 3, mp_rgb565(MKT_RGB_BRAND_ESP));
    const char *name = en ? meta->name_en : meta->name_zh;
    mp_font_draw(fb, MP_FONT_BODY, 38, 62, name, MKT_C_INK, 255u);
    int nw = mp_font_measure(MP_FONT_BODY, name);

    char sub[32];
    snprintf(sub, sizeof(sub), "%s · %s", meta->disp_code, en ? meta->sub_en : meta->sub_zh);
    char stamp[40];
    const char *ts = mkt_stamp(st, MP_MKT_SYM_ESP, en, stamp, sizeof(stamp));
    int sx = 38 + nw + 10;
    int tw = mp_font_measure(MP_FONT_SM, ts);
    if (sx + mp_font_measure(MP_FONT_SM, sub) + 10 + tw > 456)
        snprintf(sub, sizeof(sub), "%s", meta->disp_code);
    if (sx + mp_font_measure(MP_FONT_SM, sub) + 10 + tw <= 456)
        mp_font_draw(fb, MP_FONT_SM, sx, 67, sub, MKT_C_MUTED, 255u);
    mp_font_draw(fb, MP_FONT_SM, 456 - tw, 67, ts, MKT_C_MUTED, 255u);

    /* Hero Price + Delta Pill: y=96..158 */
    mkt_render_price_header(ctx, st, fb, MP_MKT_SYM_ESP, 96);

    /* Core Intraday Chart: y=166..338 (436 x 172) */
    mkt_render_main_chart(ctx, st, fb, MP_MKT_SYM_ESP, 22, 166, 436, 172);

    /* Bottom 4 Metric Cards: y=346..432 */
    mkt_render_stat_strip(ctx, st, fb, MP_MKT_SYM_ESP, 346);
}

static void mkt_list_header(const market_state_t *st, mp_canvas_t *fb, int sym,
                            bool en, const char *label)
{
    char stamp[40];
    const char *ts = mkt_stamp(st, sym, en, stamp, sizeof(stamp));
    const char *hint = en ? "Tap for details" : "点按看走势";
    char text[64];
    snprintf(text, sizeof(text), "%s · %s", ts, hint);
    int x = 26 + mp_font_measure(MP_FONT_SM, label) + 12;
    mp_font_draw(fb, MP_FONT_SM, 26, 58, label, MKT_C_MUTED, 255u);
    mp_font_draw_aligned(fb, MP_FONT_SM, x, 58, 454 - x, MP_ALIGN_RIGHT,
                         mp_font_measure(MP_FONT_SM, text) <= 454 - x ? text : ts, MKT_C_QUIET, 255u);
}

static void mkt_render_view_cn(const mp_ctx_t *ctx, const market_state_t *st, mp_canvas_t *fb)
{
    bool en = ctx->lang_en;
    mkt_render_top_bar(ctx, st, fb);

    mkt_list_header(st, fb, MP_MKT_SYM_SH, en, en ? "A-share indices" : "A股核心大盘");

    /* 4 horizontal index cards: y=84..430 (4 x 82 + 3 x 6 = 346) */
    for (int row = 0; row < 4; ++row) {
        int sym = MP_MKT_SYM_SH + row;
        const mp_mkt_meta_t *meta = mp_market_get_meta(sym);
        const mp_mkt_quote_t *q = &st->snap.quotes[sym];

        int cy = 84 + row * 88;
        int cx = 24;
        int cw = 432;
        int ch = 82;

        uint32_t dim_rgb = MKT_RGB_NEUT_DIM;
        uint32_t acc_rgb = q->valid && q->has_delta ? mkt_accent_rgb(q->pct, st->cn_red_up, &dim_rgb) : MKT_RGB_NEUT;
        uint16_t acc_c = mp_rgb565(acc_rgb);
        uint16_t dim_c = mp_rgb565(dim_rgb);

        mp_gfx_fill_round_rect(fb, cx, cy, cw, ch, 16, MKT_C_CARD);
        mp_gfx_stroke_round_rect(fb, cx, cy, cw, ch, 16, 1, MKT_C_BORDER, 255u);
        mp_gfx_fill_round_rect(fb, cx + 4, cy + 17, 4, 48, 2, q->valid ? acc_c : MKT_C_QUIET);

        /* Left: Index name + code */
        mkt_draw_fit_text(fb, cx + 16, cy + 12, 120, MP_ALIGN_LEFT,
                          en ? meta->name_en : meta->name_zh, MKT_C_INK);
        bool cached = q->valid && !mkt_fresh(st, (uint8_t)(1u << sym));
        mp_font_draw(fb, MP_FONT_SM, cx + 16, cy + 46, cached ? (en ? "Cached" : "缓存") :
                     meta->disp_code, MKT_C_MUTED, 255u);

        /* Middle: Real mini sparkline + intraday low-high range bar */
        mkt_render_sparkline(st, fb, sym, cx + 144, cy + 11, 92, 42);
        mkt_render_range_bar(fb, cx + 144, cy + 62, 92, 5, q, acc_c);

        /* Right: Live index value + delta & % capsule */
        char val_s[20];
        if (q->valid) {
            mkt_fmt_num(val_s, sizeof(val_s), q->price, 2u, true, false);
        } else {
            snprintf(val_s, sizeof(val_s), "--.--");
        }
        mkt_draw_fit_text(fb, cx + 266, cy + 11, 154, MP_ALIGN_RIGHT,
                          val_s, mkt_fresh(st, (uint8_t)(1u << sym)) ? MKT_C_INK : MKT_C_QUIET);

        char pct_s[16];
        if (q->valid && q->has_delta) {
            mkt_fmt_pct(pct_s, sizeof(pct_s), q->pct, true);
        } else {
            snprintf(pct_s, sizeof(pct_s), "--");
        }
        int pw = mp_clampi(mp_font_measure(MP_FONT_SM, pct_s) + 16, 78, 104);
        int px = cx + cw - 12 - pw;
        int py = cy + 44;
        mp_gfx_fill_round_rect(fb, px, py, pw, 28, 8, dim_c);
        mp_gfx_stroke_round_rect(fb, px, py, pw, 28, 8, 1, acc_c, 120u);
        mp_font_draw_aligned(fb, MP_FONT_SM, px, py + 3, pw, MP_ALIGN_CENTER, pct_s, acc_c, 255u);

        if (q->valid && q->has_delta) {
            char chg_s[16];
            int left = cx + 244;
            int width = px - left - 10;
            mkt_fmt_num(chg_s, sizeof(chg_s), q->change, 2u, false, true);
            if (mp_font_measure(MP_FONT_SM, chg_s) <= width) {
                mp_font_draw_aligned(fb, MP_FONT_SM, left, py + 3, width, MP_ALIGN_RIGHT,
                                     chg_s, acc_c, 210u);
            }
        }
    }
}

static void mkt_render_view_us(const mp_ctx_t *ctx, const market_state_t *st, mp_canvas_t *fb)
{
    bool en = ctx->lang_en;
    mkt_render_top_bar(ctx, st, fb);

    mkt_list_header(st, fb, MP_MKT_SYM_NDX, en, en ? "US indices" : "美股三大指数");

    /* 3 spacious US cards: y=86..430 (3 x 108 + 2 x 10 = 344) */
    for (int row = 0; row < 3; ++row) {
        int sym = MP_MKT_SYM_SPX + row;
        const mp_mkt_meta_t *meta = mp_market_get_meta(sym);
        const mp_mkt_quote_t *q = &st->snap.quotes[sym];

        int cy = 86 + row * 118;
        int cx = 24;
        int cw = 432;
        int ch = 108;

        uint32_t dim_rgb = MKT_RGB_NEUT_DIM;
        uint32_t acc_rgb = q->valid && q->has_delta ? mkt_accent_rgb(q->pct, st->cn_red_up, &dim_rgb) : MKT_RGB_NEUT;
        uint16_t acc_c = mp_rgb565(acc_rgb);
        uint16_t dim_c = mp_rgb565(dim_rgb);

        mp_gfx_fill_round_rect(fb, cx, cy, cw, ch, 18, MKT_C_CARD);
        mp_gfx_stroke_round_rect(fb, cx, cy, cw, ch, 18, 1, MKT_C_BORDER, 255u);
        mp_gfx_fill_round_rect(fb, cx + 4, cy + 20, 4, 68, 2, q->valid ? acc_c : MKT_C_QUIET);

        /* Left column: ZH name + EN/code + amplitude */
        mkt_draw_fit_text(fb, cx + 16, cy + 12, 120, MP_ALIGN_LEFT,
                          en ? meta->name_en : meta->name_zh, MKT_C_INK);
        char sub[28];
        bool cached = q->valid && !mkt_fresh(st, (uint8_t)(1u << sym));
        snprintf(sub, sizeof(sub), "%s", cached ? (en ? "Cached" : "缓存") : meta->disp_code);
        mp_font_draw(fb, MP_FONT_SM, cx + 16, cy + 45, sub, MKT_C_MUTED, 255u);

        char amp_line[24];
        if (q->valid && q->amplitude > 0.0f) {
            char as[12];
            mkt_fmt_pct(as, sizeof(as), q->amplitude, false);
            snprintf(amp_line, sizeof(amp_line), "%s %s", en ? "Amp" : "振幅", as);
        } else {
            snprintf(amp_line, sizeof(amp_line), "%s", en ? "US Index" : "美股指数");
        }
        mp_font_draw(fb, MP_FONT_SM, cx + 16, cy + 74, amp_line, MKT_C_QUIET, 255u);

        /* Middle column: Real sparkline + intraday range bar */
        mkt_render_sparkline(st, fb, sym, cx + 158, cy + 14, 108, 56);
        mkt_render_range_bar(fb, cx + 158, cy + 82, 108, 6, q, acc_c);

        /* Right column: Index value + signed point change + % capsule */
        char val_s[20];
        if (q->valid) {
            mkt_fmt_num(val_s, sizeof(val_s), q->price, 2u, true, false);
        } else {
            snprintf(val_s, sizeof(val_s), "--.--");
        }
        mkt_draw_fit_text(fb, cx + 272, cy + 12, 148, MP_ALIGN_RIGHT,
                          val_s, mkt_fresh(st, (uint8_t)(1u << sym)) ? MKT_C_INK : MKT_C_QUIET);

        char chg_s[18];
        if (q->valid && q->has_delta) {
            mkt_fmt_num(chg_s, sizeof(chg_s), q->change, 2u, false, true);
        } else {
            snprintf(chg_s, sizeof(chg_s), "--");
        }
        mp_font_draw_aligned(fb, MP_FONT_SM, cx + 272, cy + 44, 148, MP_ALIGN_RIGHT,
                             chg_s, q->valid ? acc_c : MKT_C_QUIET, 235u);

        char pct_s[16];
        if (q->valid && q->has_delta) {
            mkt_fmt_pct(pct_s, sizeof(pct_s), q->pct, true);
        } else {
            snprintf(pct_s, sizeof(pct_s), "--");
        }
        int pw = 92;
        int px = cx + cw - 12 - pw;
        int py = cy + 70;
        mp_gfx_fill_round_rect(fb, px, py, pw, 28, 8, dim_c);
        mp_gfx_stroke_round_rect(fb, px, py, pw, 28, 8, 1, acc_c, 125u);
        mp_font_draw_aligned(fb, MP_FONT_SM, px, py + 3, pw, MP_ALIGN_CENTER, pct_s, acc_c, 255u);
    }
}

static void mkt_render_view_detail(const mp_ctx_t *ctx, const market_state_t *st, mp_canvas_t *fb)
{
    int sym = mp_clampi((int)st->detail_sym, 0, MP_MKT_SYMBOL_COUNT - 1);
    const mp_mkt_meta_t *meta = mp_market_get_meta(sym);
    bool en = ctx->lang_en;

    /* R60-safe Detail Top Bar: x=46..434, y=16..54 */
    mp_gfx_fill_round_rect(fb, 46, 16, 84, 38, 19, MKT_C_CARD);
    mp_gfx_stroke_round_rect(fb, 46, 16, 84, 38, 19, 1, MKT_C_BORDER, 255u);
    mp_gfx_line(fb, 66.0f, 29.0f, 59.0f, 35.0f, 2.0f, MKT_C_SEC, 255u);
    mp_gfx_line(fb, 59.0f, 35.0f, 66.0f, 41.0f, 2.0f, MKT_C_SEC, 255u);
    mp_font_draw(fb, MP_FONT_SM, 74, 24, en ? "Back" : "返回", MKT_C_SEC, 255u);

    mp_font_draw_aligned(fb, MP_FONT_BODY, 134, 20, 196, MP_ALIGN_CENTER,
                         en ? meta->name_en : meta->name_zh, MKT_C_INK, 255u);

    /* Right pill: color toggle + live dot */
    mp_gfx_fill_round_rect(fb, 336, 16, 98, 38, 19, MKT_C_CARD);
    mp_gfx_stroke_round_rect(fb, 336, 16, 98, 38, 19, 1, MKT_C_BORDER, 255u);
    uint8_t dot_a = 255u;
    uint16_t dot_c = mkt_status_dot_color(st, &dot_a);
    mp_gfx_fill_circle(fb, 352.0f, 35.0f, 4.2f, dot_c, dot_a);
    const char *conv_lbl = en ? (st->cn_red_up ? "CN" : "US")
                              : (st->cn_red_up ? "红涨" : "绿涨");
    mp_font_draw_aligned(fb, MP_FONT_SM, 362, 24, 66, MP_ALIGN_CENTER, conv_lbl, MKT_C_SEC, 255u);

    /* Identity & timestamp row: y=62..88 */
    char sub[40];
    snprintf(sub, sizeof(sub), "%s · %s", meta->disp_code, en ? meta->sub_en : meta->sub_zh);
    mp_font_draw(fb, MP_FONT_SM, 24, 64, sub, MKT_C_MUTED, 255u);

    char stamp[40];
    const char *ts = mkt_stamp(st, sym, en, stamp, sizeof(stamp));
    mp_font_draw_aligned(fb, MP_FONT_SM, 240, 64, 216, MP_ALIGN_RIGHT, ts, MKT_C_MUTED, 255u);

    /* Hero price + delta pill: y=92..154 */
    mkt_render_price_header(ctx, st, fb, sym, 92);

    /* Large chart panel: y=162..338 (436 x 176) */
    mkt_render_main_chart(ctx, st, fb, sym, 22, 162, 436, 176);

    /* Bottom 4 real metric cards: y=346..432 */
    mkt_render_stat_strip(ctx, st, fb, sym, 346);
}

/* -------------------------------------------------------------------------- */
/* App Lifecycle Callbacks                                                    */
/* -------------------------------------------------------------------------- */
static uint8_t mkt_session_tab(const void *state)
{
    const market_state_t *st = state;
    return st->view == MKT_VIEW_DETAIL ? MKT_VIEW_DETAIL + st->detail_sym : st->view;
}

static void mkt_enter(mp_ctx_t *ctx, void *state, uint8_t tab)
{
    market_state_t *st = (market_state_t *)state;
    if (!st) return;

    memset(st, 0, sizeof(*st));
    st->cn_red_up = s_cn_red_up;
    st->scrub_idx = -1;
    st->view = (tab <= MKT_VIEW_US) ? tab : MKT_VIEW_ESP;
    st->prev_tab = st->view;
    st->detail_sym = MP_MKT_SYM_ESP;
    if (tab >= MKT_VIEW_DETAIL && tab < MKT_VIEW_DETAIL + MP_MKT_SYMBOL_COUNT) {
        st->view = MKT_VIEW_DETAIL;
        st->detail_sym = tab - MKT_VIEW_DETAIL;
        st->prev_tab = (uint8_t)mp_market_get_meta(st->detail_sym)->group;
    }
    st->prev_wifi_online = mkt_wifi_online_hint(ctx);

    st->last_quote_ms = st->last_curve_ms = ctx->now_ms;
    mp_market_net_init();
    mp_market_net_sync(&st->snap);

    /* Immediately fetch fresh quotes + curve(s) for active tab */
    mkt_request_refresh(ctx, st, true, true, false);
}

static void mkt_exit(mp_ctx_t *ctx, void *state)
{
    (void)ctx;
    (void)state;
    mp_market_net_stop();
}

static void mkt_tick(mp_ctx_t *ctx, void *state, uint32_t dt_ms)
{
    market_state_t *st = (market_state_t *)state;
    if (!st) return;

    st->anim_ms += dt_ms;
    mp_market_net_sync(&st->snap);
    bool wifi_now = mkt_wifi_online_hint(ctx);
    bool reconnect = wifi_now && !st->prev_wifi_online;
    st->prev_wifi_online = wifi_now;

    /* Use elapsed monotonic time even when a system overlay suspended this app. */
    bool quotes = reconnect || ctx->now_ms - st->last_quote_ms >= MKT_REFRESH_QUOTE_MS;
    bool curves = reconnect || ctx->now_ms - st->last_curve_ms >= MKT_REFRESH_CURVE_MS;
    if (quotes) st->last_quote_ms = ctx->now_ms;
    if (curves) st->last_curve_ms = ctx->now_ms;
    if (quotes || curves) mkt_request_refresh(ctx, st, quotes, curves, false);
}

static void mkt_trigger_manual_refresh(mp_ctx_t *ctx, market_state_t *st)
{
    st->last_quote_ms = st->last_curve_ms = ctx->now_ms;
    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
    if (ctx && ctx->audio) {
        mp_audio_note(ctx->audio, MP_WAVE_CLICK, 920.0f, 440.0f, 16u, 0.12f);
    }
    mkt_request_refresh(ctx, st, true, true, false);
}

static void mkt_input(mp_ctx_t *ctx, void *state, const mp_input_evt_t *ev)
{
    market_state_t *st = (market_state_t *)state;
    if (!ctx || !st || !ev) return;

    /* Interactive crosshair scrubbing on main chart (MKT_VIEW_ESP / MKT_VIEW_DETAIL) */
    int chart_sym = mkt_active_chart_sym(st);
    int cx = 0, cy = 0, cw = 0, ch = 0;
    bool has_chart = (chart_sym >= 0) && mkt_chart_bounds(st->view, &cx, &cy, &cw, &ch);
    if (has_chart) {
        const mp_mkt_curve_t *cv = mkt_active_curve(st, chart_sym);
        int plot_px = cx + 14;
        int plot_pw = cw - 28;
        if (ev->type == MP_INP_DOWN) {
            st->scrub_moved = false;
            if (cv->count >= 2u &&
                ev->x >= cx && ev->x <= cx + cw &&
                ev->y >= cy + 32 && ev->y <= cy + ch) {
                int n = mp_clampi((int)cv->count, 2, MP_MKT_CURVE_MAX_PTS);
                float u = mp_clampf((float)(ev->x - plot_px) / (float)plot_pw, 0.0f, 1.0f);
                int idx = mp_clampi(mkt_iroundf(u * (float)(n - 1)), 0, n - 1);
                st->scrubbing = true;
                st->scrub_idx = (int8_t)idx;
                st->scrub_sx = ev->x;
                st->scrub_sy = ev->y;
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_SOFT);
                return;
            }
        } else if (ev->type == MP_INP_MOVE && st->scrubbing) {
            if (cv->count >= 2u) {
                int n = mp_clampi((int)cv->count, 2, MP_MKT_CURVE_MAX_PTS);
                int dx = (int)ev->x - (int)st->scrub_sx;
                int dy = (int)ev->y - (int)st->scrub_sy;
                if (dx * dx + dy * dy > 36) st->scrub_moved = true;
                float u = mp_clampf((float)(ev->x - plot_px) / (float)plot_pw, 0.0f, 1.0f);
                int idx = mp_clampi(mkt_iroundf(u * (float)(n - 1)), 0, n - 1);
                if (idx != st->scrub_idx) {
                    st->scrub_idx = (int8_t)idx;
                    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_SOFT);
                }
            }
            return;
        } else if (ev->type == MP_INP_UP || ev->type == MP_INP_CANCEL) {
            if (st->scrubbing) {
                st->scrubbing = false;
                st->scrub_idx = -1;
                if (ev->type == MP_INP_CANCEL) st->scrub_moved = false;
                return;
            }
        }
    } else if (ev->type == MP_INP_UP || ev->type == MP_INP_CANCEL) {
        mkt_clear_scrub(st);
    }

    if (st->scrub_moved &&
        (ev->type == MP_INP_SWIPE_LEFT || ev->type == MP_INP_SWIPE_RIGHT ||
         ev->type == MP_INP_SWIPE_UP || ev->type == MP_INP_SWIPE_DOWN)) {
        st->scrub_moved = false;
        return;
    }

    /* The prompt intentionally omits the symbol. The tool resolves the foreground view. */
    if (ev->type == MP_INP_LONG_PRESS && ev->y >= 62 && !st->scrub_moved && ctx->trigger_xiaozhi) {
        st->scrubbing = false;
        st->scrub_idx = -1;
        const char *question = st->view == MKT_VIEW_ESP ? "查当前股价" :
                               st->view == MKT_VIEW_DETAIL ? "查当前指数" :
                               "查当前大盘";
        if (ctx->trigger_xiaozhi(ctx, question) && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        return;
    }

    /* Hardware manual refresh: BOOT click or IMU shake */
    if (ev->type == MP_INP_BOOT_CLICK || ev->type == MP_INP_IMU_SHAKE) {
        mkt_trigger_manual_refresh(ctx, st);
        return;
    }

    /* Browse sibling indices without leaving the detail chart. */
    if (st->view == MKT_VIEW_DETAIL && st->detail_sym != MP_MKT_SYM_ESP &&
        (ev->type == MP_INP_SWIPE_UP || ev->type == MP_INP_SWIPE_DOWN)) {
        bool us = st->prev_tab == MKT_VIEW_US;
        int first = us ? MP_MKT_SYM_SPX : MP_MKT_SYM_SH;
        int count = us ? 3 : 4;
        int step = ev->type == MP_INP_SWIPE_UP ? 1 : count - 1;
        mkt_open_detail(ctx, st, first + (st->detail_sym - first + step) % count);
        return;
    }
    /* Interaction subboard L/R & Horizontal swipes */
    if (ev->type == MP_INP_INTERACT_LEFT || ev->type == MP_INP_SWIPE_RIGHT) {
        if (st->view == MKT_VIEW_DETAIL) {
            mkt_switch_tab(ctx, st, st->prev_tab);
        } else if (st->view > MKT_VIEW_ESP) {
            mkt_switch_tab(ctx, st, (uint8_t)(st->view - 1u));
        } else if (ev->type == MP_INP_INTERACT_LEFT) {
            mkt_switch_tab(ctx, st, MKT_VIEW_US);
        }
        return;
    }
    if (ev->type == MP_INP_INTERACT_RIGHT || ev->type == MP_INP_SWIPE_LEFT) {
        if (st->view < MKT_VIEW_US) {
            mkt_switch_tab(ctx, st, (uint8_t)(st->view + 1u));
        } else if (ev->type == MP_INP_INTERACT_RIGHT && st->view == MKT_VIEW_US) {
            mkt_switch_tab(ctx, st, MKT_VIEW_ESP);
        }
        return;
    }

    if (ev->type != MP_INP_TAP && ev->type != MP_INP_DOUBLE_TAP) return;
    if (st->scrub_moved) {
        st->scrub_moved = false;
        return;
    }

    /* Detail view touch hits */
    if (st->view == MKT_VIEW_DETAIL) {
        if (mp_ui_hit_rect(ev->x, ev->y, 0, 0, 140, 66)) {
            mkt_switch_tab(ctx, st, st->prev_tab);
            return;
        }
        if (mp_ui_hit_rect(ev->x, ev->y, 326, 0, 154, 66)) {
            mkt_toggle_color(ctx, st);
            return;
        }
        if (mp_ui_hit_rect(ev->x, ev->y, 308, 162, 150, 34)) {
            bool want_daily = (ev->x >= 380);
            if (want_daily == st->daily_mode) want_daily = !st->daily_mode;
            mkt_set_daily_mode(ctx, st, want_daily);
            return;
        }
        if (mp_ui_hit_rect(ev->x, ev->y, 20, 66, 440, 274)) {
            mkt_trigger_manual_refresh(ctx, st);
            return;
        }
        return;
    }

    /* Shared Top Bar hits for Tabs 0..2 */
    if (ev->y < 62) {
        if (mp_ui_hit_rect(ev->x, ev->y, 0, 0, MKT_TABS_X, 62)) {
            if (ctx->go_home) ctx->go_home(ctx);
            return;
        }
        if (mp_ui_hit_rect(ev->x, ev->y, MKT_TABS_X, 0, MKT_TABS_W, 62)) {
            mkt_switch_tab(ctx, st, (uint8_t)((ev->x - MKT_TABS_X) / MKT_TAB_W));
            return;
        }
        if (mp_ui_hit_rect(ev->x, ev->y, 284, 0, 92, 62)) {
            mkt_toggle_color(ctx, st);
            return;
        }
        if (mp_ui_hit_rect(ev->x, ev->y, 376, 0, 104, 62)) {
            mkt_trigger_manual_refresh(ctx, st);
            return;
        }
    }

    /* Tab-specific content hits */
    if (st->view == MKT_VIEW_ESP) {
        /* Segmented 分时 | 30日K (1D | 30D) pill in chart header */
        if (mp_ui_hit_rect(ev->x, ev->y, 308, 166, 150, 34)) {
            bool want_daily = (ev->x >= 380);
            if (want_daily == st->daily_mode) want_daily = !st->daily_mode;
            mkt_set_daily_mode(ctx, st, want_daily);
            return;
        }
        /* Tap price or chart area -> manual refresh */
        if (mp_ui_hit_rect(ev->x, ev->y, 20, 62, 440, 280)) {
            mkt_trigger_manual_refresh(ctx, st);
            return;
        }
    } else if (st->view == MKT_VIEW_CN) {
        for (int row = 0; row < 4; ++row) {
            int cy = 84 + row * 88;
            if (mp_ui_hit_rect(ev->x, ev->y, 20, cy, 440, 84)) {
                mkt_open_detail(ctx, st, MP_MKT_SYM_SH + row);
                return;
            }
        }
    } else if (st->view == MKT_VIEW_US) {
        for (int row = 0; row < 3; ++row) {
            int cy = 86 + row * 118;
            if (mp_ui_hit_rect(ev->x, ev->y, 20, cy, 440, 110)) {
                mkt_open_detail(ctx, st, MP_MKT_SYM_SPX + row);
                return;
            }
        }
    }
}

static bool mkt_back(mp_ctx_t *ctx, void *state)
{
    market_state_t *st = (market_state_t *)state;
    if (!st) return false;
    if (st->view == MKT_VIEW_DETAIL) {
        mkt_switch_tab(ctx, st, st->prev_tab);
        return true;
    }
    return false;
}

mp_stock_request_t mp_markets_read(void *state, const char *code, char *out, size_t cap)
{
    market_state_t *st = state;
    if (!st) return mp_stock_prepare(code, 0, NULL, out, cap);
    /* Voice overlays can pause an app tick while a quote batch completes. */
    mp_market_net_sync(&st->snap);
    return mp_stock_prepare(code, mkt_curve_mask_for_view(st), &st->snap, out, cap);
}

static bool mkt_mcp_cmd(mp_ctx_t *ctx, void *state, const char *action,
                        int32_t p1, const char *p2, char *reply, size_t cap)
{
    market_state_t *st = (market_state_t *)state;
    if (!ctx || !st || !action) return false;
    if (strcmp(action, "refresh") == 0 || strcmp(action, "tick") == 0) {
        mkt_trigger_manual_refresh(ctx, st);
        (void)mp_markets_read(st, NULL, reply, cap);
        return true;
    }
    if (!strcmp(action, "status") || !strcmp(action, "quote")) {
        (void)mp_markets_read(st, p2, reply, cap);
        return true;
    }
    if (strcmp(action, "select") == 0) {
        if (p1 < 0 || p1 >= MP_MKT_SYMBOL_COUNT) return false;
        int idx = (int)p1;
        const mp_mkt_meta_t *meta = mp_market_get_meta(idx);
        if (idx == MP_MKT_SYM_ESP) {
            mkt_switch_tab(ctx, st, MKT_VIEW_ESP);
        } else {
            mkt_open_detail(ctx, st, idx);
        }
        if (reply && cap > 0u && meta) {
            snprintf(reply, cap, "Selected %s (%s)", meta->name_zh, meta->disp_code);
        }
        return true;
    }
    if (strcmp(action, "toggle_color") == 0) {
        mkt_toggle_color(ctx, st);
        if (reply && cap > 0u) {
            snprintf(reply, cap, "%s", st->cn_red_up ? "CN red-up" : "US green-up");
        }
        return true;
    }
    if (strcmp(action, "view") == 0 || strcmp(action, "tab") == 0) {
        if (p1 >= 0 && p1 <= MKT_VIEW_US) {
            mkt_switch_tab(ctx, st, (uint8_t)p1);
            if (reply && cap > 0u) snprintf(reply, cap, "Tab %d", (int)p1);
            return true;
        }
        if (p1 == MKT_VIEW_DETAIL) {
            mkt_open_detail(ctx, st, (int)st->detail_sym);
            if (reply && cap > 0u) snprintf(reply, cap, "Detail %u", (unsigned)st->detail_sym);
            return true;
        }
    }
    return false;
}

static void mkt_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb)
{
    if (!ctx || !state || !fb || !fb->pixels) return;
    const market_state_t *st = (const market_state_t *)state;

    mp_canvas_clear(fb, MKT_C_BG);

    if (st->view == MKT_VIEW_ESP) {
        mkt_render_view_esp(ctx, st, fb);
    } else if (st->view == MKT_VIEW_CN) {
        mkt_render_view_cn(ctx, st, fb);
    } else if (st->view == MKT_VIEW_US) {
        mkt_render_view_us(ctx, st, fb);
    } else {
        mkt_render_view_detail(ctx, st, fb);
    }
    mp_font_draw_aligned(fb, MP_FONT_SM, 40, 438, 400, MP_ALIGN_CENTER,
                         ctx->lang_en ? "Hold for XiaoZhi" : "长按问小智", MKT_C_MUTED, 255);
}

const mp_app_desc_t mp_app_streak = {
    .id = MP_APP_STREAK,
    .slug = "stocks",
    .name_zh = "股市行情",
    .name_en = "Markets",
    .icon = MP_ICO_STREAK,
    .page = 1,
    .slot = 4,
    .flags = 0,
    .state_size = sizeof(market_state_t),
    .session_tab = mkt_session_tab,
    .on_enter = mkt_enter,
    .on_exit = mkt_exit,
    .on_input = mkt_input,
    .on_tick = mkt_tick,
    .on_render = mkt_render,
    .on_back = mkt_back,
    .on_mcp_cmd = mkt_mcp_cmd,
};
