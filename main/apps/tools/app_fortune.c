// SPDX-License-Identifier: Apache-2.0
/**
 * Daily Fortune (每日灵签) — Direction 02 Matte Vermilion Edition.
 *
 * 1:1 faithful port of `design/mosaico-ui/src/screens/fortune/app.js` + `fortune.css`:
 *  - Quiet charcoal surface (#141312), matte vermilion objects (#D64227), cream type (#ECE7DD)
 *  - All 5 modes: 求签 (100 Guan Di lots), 答案之书 (100 original answers + 24-strip page curl),
 *    塔罗 (full 78-card 1909 RWS deck), 占星问卜 (3-card interactive layered paper spread,
 *    1,728 combinations), 筊杯 (independent flat/convex crescent moon blocks)
 *  - Real studio artwork loaded on demand from `product_assets` (`assets/fortune_pack.bin`)
 *    and decoded into reusable PSRAM buffers via ESP32-S31 silicon ROM tjpgd (0 B main_app Flash,
 *    0 B static internal SRAM, freed cleanly on exit)
 *  - Full-screen scrollable 「白话解签 / 查看解读」 reading sheet, 「由来 / 怎么用」 help sheet,
 *    5-mode choice modal, daily 「收签 -> 再求」 confirmation, and session no-replacement pools.
 */
#include "mp_flick.h"
#include "mp_apps_decl.h"
#include "mp_assets.h"
#include "mp_audio.h"
#include "mp_font.h"
#include "mp_icons.h"
#include "mp_theme.h"
#include "mp_ui.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ============================================================================
 * Direction 02 Matte Vermilion Palette (exact CSS color-mix equivalents)
 * ========================================================================== */
#define FM_C_GROUND      mp_rgb565(0x141312u) /* charcoal surface */
#define FM_C_BOOK_BG     mp_rgb565(0x090909u) /* close-reading book ground */
#define FM_C_SURFACE     mp_rgb565(0x1E1C1Au) /* subtle modal card */
#define FM_C_RULE        mp_rgb565(0x2E2A26u) /* quiet hairline rule */
#define FM_C_INK         mp_rgb565(0xECE7DDu) /* generous cream typography */
#define FM_C_MUTED       mp_rgb565(0x9C958Bu) /* muted warm stone */
#define FM_C_ACCENT      mp_rgb565(0xD64227u) /* matte vermilion */
#define FM_C_ACCENT_BG   mp_rgb565(0x2A1815u) /* 12% vermilion on charcoal */
#define FM_C_PAPER       mp_rgb565(0xEFE9DDu) /* warm paper stock */
#define FM_C_PRINT       mp_rgb565(0x1F1D1Au) /* printed ink on paper/bamboo */
#define FM_C_PRINT_SUB   mp_rgb565(0x524A40u) /* secondary ink on paper */

#define FM_PI            3.14159265f
#define FM_DEG2RAD       (FM_PI / 180.0f)

typedef enum {
    FM_MODE_DAILY = 0,
    FM_MODE_ANSWER,
    FM_MODE_TAROT,
    FM_MODE_ASTRO,
    FM_MODE_JIAOBEI,
    FM_MODE_COUNT
} fm_mode_t;

typedef enum {
    FM_PHASE_READY = 0,
    FM_PHASE_SHAKING,
    FM_PHASE_SETTLING,
    FM_PHASE_RESULT
} fm_phase_t;

typedef enum {
    FM_OVERLAY_NONE = 0,
    FM_OVERLAY_MENU,
    FM_OVERLAY_HELP,
    FM_OVERLAY_READING
} fm_overlay_t;

static const uint16_t k_shake_ms[FM_MODE_COUNT]  = { 860u, 480u, 820u, 1020u, 680u };
static const uint16_t k_settle_ms[FM_MODE_COUNT] = { 620u, 520u, 620u,  760u, 620u };

static const char *const k_mode_title_zh[FM_MODE_COUNT] = {
    "求签", "答案之书", "塔罗", "占星问卜", "筊杯"
};
static const char *const k_mode_title_en[FM_MODE_COUNT] = {
    "Daily Lot", "Answers", "Tarot", "Astrology", "Jiaobei"
};

/* Reusable PSRAM decoded image cache (allocated on enter, freed on exit) */
#define FM_SLOT_BIG_PIX   (416u * 333u) /* >= max(256*376, 264*396, 416*333, 240*240) */
#define FM_SLOT_MED_PIX   (208u * 314u) /* >= max(208*208, 190*314, 188*296) */
#define FM_SLOT_CARD_PIX  (184u * 180u) /* >= max(138*180, 176*168) */

typedef struct {
    uint16_t *pix;
    size_t cap;
    int img_id;
    int w;
    int h;
} fm_img_slot_t;

typedef struct {
    fm_img_slot_t big[2];   /* cylinder/lot, cover/page, or astro-bg + astro-paper */
    fm_img_slot_t med[2];   /* jiaobei flat/convex or tarot back/face */
    fm_img_slot_t card[3];  /* 3 astrology backs or 3 astrology faces */
} fm_cache_t;

typedef struct {
    mp_fortune_pack_t pack;
    bool pack_ok;
    fm_cache_t *cache;      /* PSRAM-allocated on enter, freed on exit */

    uint8_t mode;           /* fm_mode_t 0..4 */
    uint8_t phase;          /* fm_phase_t */
    uint8_t prev_phase;     /* phase before current draw (for cover vs paper curl) */
    uint32_t phase_ms;
    uint32_t anim_ms;
    uint32_t rng;

    /* Per-mode remembered state */
    uint8_t mode_phase[FM_MODE_COUNT];
    uint16_t mode_result[FM_MODE_COUNT];
    uint16_t prev_result;
    bool daily_accepted;

    /* Session without-replacement draw pools */
    uint8_t ans_pool[100];
    uint8_t ans_pos;
    uint8_t tarot_pool[78];
    uint8_t tarot_pos;
    uint16_t astro_recent[16];
    uint8_t astro_recent_n;

    /* Interactive 3-card astrology focus (0=body, 1=sign, 2=house) */
    uint8_t astro_focus;
    uint8_t astro_prev_focus;
    uint32_t astro_focus_ms;

    /* Overlays & scroll state */
    uint8_t overlay;        /* fm_overlay_t */
    uint8_t help_tab;       /* 0=由来, 1=怎么用 */
    mp_flick_t flick;
    int16_t scroll_y;
    int16_t scroll_max;
    bool dragging_scroll;
    int16_t drag_start_y;
    int16_t drag_last_y;
    bool drag_moved;

    /* Haptic rattle pulse cadence */
    uint8_t rattle_step;
} fortune_state_t;

_Static_assert(sizeof(fortune_state_t) <= MP_APP_STATE_ARENA_BYTES,
               "fortune_state_t must fit MP_APP_STATE_ARENA_BYTES");

/* ============================================================================
 * Pure-Float Easing, RNG & Draw Pools
 * ========================================================================== */
static inline float fm_clamp01(float t)
{
    return t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
}

static inline float fm_lerp(float a, float b, float t)
{
    return a + (b - a) * t;
}

static inline float fm_ease_out3(float t)
{
    float u = 1.0f - fm_clamp01(t);
    return 1.0f - u * u * u;
}

static inline float fm_ease_inout(float t)
{
    float c = fm_clamp01(t);
    return c * c * (3.0f - 2.0f * c);
}

static uint32_t fm_rng(fortune_state_t *st, uint32_t salt)
{
    uint32_t x = st->rng ^ (salt * 0x9E3779B9u) ^ 0xA5A55A5Au;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    st->rng = x ? x : 0x2468ACE1u;
    return st->rng;
}

static void fm_shuffle_u8(fortune_state_t *st, uint8_t *arr, int n, uint8_t avoid_first)
{
    for (int i = 0; i < n; ++i) arr[i] = (uint8_t)i;
    for (int i = n - 1; i > 0; --i) {
        int j = (int)(fm_rng(st, (uint32_t)i) % (uint32_t)(i + 1));
        uint8_t tmp = arr[i];
        arr[i] = arr[j];
        arr[j] = tmp;
    }
    if (n > 1 && arr[0] == avoid_first) {
        uint8_t tmp = arr[0];
        arr[0] = arr[n - 1];
        arr[n - 1] = tmp;
    }
}

static uint16_t fm_next_result(fortune_state_t *st, uint8_t mode)
{
    uint16_t cur = st->mode_result[mode];
    bool had_res = (st->phase == FM_PHASE_RESULT);
    if (mode == FM_MODE_DAILY) {
        int n = st->pack_ok ? (int)st->pack.hdr->lot_count : 100;
        if (n < 2) return 0u;
        if (!had_res) return (uint16_t)(fm_rng(st, 11u) % (uint32_t)n);
        uint16_t d = (uint16_t)(fm_rng(st, 13u) % (uint32_t)(n - 1));
        return (d >= cur) ? (uint16_t)(d + 1u) : d;
    }
    if (mode == FM_MODE_ANSWER) {
        int n = st->pack_ok ? (int)st->pack.hdr->answer_count : 100;
        if (n > 100) n = 100;
        if (st->ans_pos >= (uint8_t)n) {
            fm_shuffle_u8(st, st->ans_pool, n, (uint8_t)cur);
            st->ans_pos = 0u;
        }
        return st->ans_pool[st->ans_pos++];
    }
    if (mode == FM_MODE_TAROT) {
        int n = st->pack_ok ? (int)st->pack.hdr->tarot_count : 78;
        if (n > 78) n = 78;
        if (st->tarot_pos >= (uint8_t)n) {
            fm_shuffle_u8(st, st->tarot_pool, n, (uint8_t)cur);
            st->tarot_pos = 0u;
        }
        return st->tarot_pool[st->tarot_pos++];
    }
    if (mode == FM_MODE_ASTRO) {
        /* 12 * 12 * 12 = 1728 combinations; avoid repeating recent 16 triples */
        for (int tries = 0; tries < 24; ++tries) {
            uint16_t cand = (uint16_t)(fm_rng(st, (uint32_t)(31 + tries)) % 1728u);
            bool dup = (had_res && cand == cur);
            for (uint8_t i = 0; !dup && i < st->astro_recent_n; ++i) {
                if (st->astro_recent[i] == cand) dup = true;
            }
            if (!dup) {
                if (st->astro_recent_n < 16u) {
                    st->astro_recent[st->astro_recent_n++] = cand;
                } else {
                    memmove(&st->astro_recent[0], &st->astro_recent[1], 15u * sizeof(uint16_t));
                    st->astro_recent[15] = cand;
                }
                return cand;
            }
        }
        return (uint16_t)((cur + 73u) % 1728u);
    }
    /* JiaoBei: 0=圣杯 (50%), 1=笑杯 (25%), 2=阴杯 (25%) with no immediate repeat when re-casting */
    uint32_t r = fm_rng(st, 53u) & 3u;
    uint16_t out = (r < 2u) ? 0u : ((r == 2u) ? 1u : 2u);
    if (had_res && out == cur) out = (uint16_t)((cur + 1u + (fm_rng(st, 59u) & 1u)) % 3u);
    return out;
}

/* ============================================================================
 * PSRAM Image Cache Management (zero internal SRAM, lazy decode on demand)
 * ========================================================================== */
static void fm_cache_free(fortune_state_t *st)
{
    if (!st || !st->cache) return;
    for (int i = 0; i < 2; ++i) {
        mp_asset_free(st->cache->big[i].pix);
        mp_asset_free(st->cache->med[i].pix);
    }
    for (int i = 0; i < 3; ++i) {
        mp_asset_free(st->cache->card[i].pix);
    }
    mp_asset_free(st->cache);
    st->cache = NULL;
}

static bool fm_cache_init(fortune_state_t *st)
{
    if (st->cache) return true;
    fm_cache_t *c = (fm_cache_t *)mp_asset_alloc_psram(sizeof(fm_cache_t));
    if (!c) return false;
    memset(c, 0, sizeof(*c));
    for (int i = 0; i < 2; ++i) {
        c->big[i].cap = FM_SLOT_BIG_PIX;
        c->big[i].img_id = -1;
        c->med[i].cap = FM_SLOT_MED_PIX;
        c->med[i].img_id = -1;
    }
    for (int i = 0; i < 3; ++i) {
        c->card[i].cap = FM_SLOT_CARD_PIX;
        c->card[i].img_id = -1;
    }
    st->cache = c;
    return true;
}

/* ============================================================================
 * Procedural Synthesis for 45 Geometric / Engraved Fortune Assets
 * (LOT, ANSWER_COVER, ANSWER_PAGE, TAROT_BACK, ASTRO_PAPER, 3 astro backs,
 *  and 36 astro faces; ASTRO_BG is omitted because ground is already #141312.)
 * ========================================================================== */
static uint32_t fm_hash2(int x, int y, uint32_t seed)
{
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u + seed * 1442695041u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

static void fm_draw_diamond(mp_canvas_t *c, float cx, float cy, float rx, float ry,
                            float thick, uint16_t col, uint8_t alpha)
{
    mp_gfx_line(c, cx, cy - ry, cx + rx, cy, thick, col, alpha);
    mp_gfx_line(c, cx + rx, cy, cx, cy + ry, thick, col, alpha);
    mp_gfx_line(c, cx, cy + ry, cx - rx, cy, thick, col, alpha);
    mp_gfx_line(c, cx - rx, cy, cx, cy - ry, thick, col, alpha);
}

static void fm_draw_ellipse(mp_canvas_t *c, float cx, float cy, float rx, float ry,
                            float tilt, float thick, uint16_t col, uint8_t alpha)
{
    const int segs = 36;
    float ct = mp_cosf(tilt), st = mp_sinf(tilt);
    float px = 0.0f, py = 0.0f;
    for (int i = 0; i <= segs; ++i) {
        float a = (float)i * (2.0f * FM_PI / (float)segs);
        float lx = mp_cosf(a) * rx;
        float ly = mp_sinf(a) * ry;
        float x = cx + lx * ct - ly * st;
        float y = cy + lx * st + ly * ct;
        if (i > 0) mp_gfx_line(c, px, py, x, y, thick, col, alpha);
        px = x; py = y;
    }
}

static void fm_draw_star4(mp_canvas_t *c, float cx, float cy, float r_out, float r_in,
                          uint16_t col, uint8_t alpha)
{
    for (int i = 0; i < 4; ++i) {
        float a0 = (float)i * (FM_PI * 0.5f);
        float al = a0 - FM_PI * 0.25f;
        float ar = a0 + FM_PI * 0.25f;
        mp_gfx_fill_tri(c, cx, cy,
                        cx + mp_cosf(a0) * r_out, cy + mp_sinf(a0) * r_out,
                        cx + mp_cosf(al) * r_in, cy + mp_sinf(al) * r_in, col, alpha);
        mp_gfx_fill_tri(c, cx, cy,
                        cx + mp_cosf(a0) * r_out, cy + mp_sinf(a0) * r_out,
                        cx + mp_cosf(ar) * r_in, cy + mp_sinf(ar) * r_in, col, alpha);
    }
}

static void fm_draw_corners(mp_canvas_t *c, int x, int y, int w, int h, int len,
                            uint16_t col, uint8_t alpha)
{
    mp_gfx_hline(c, x, y, len, col, alpha);
    mp_gfx_vline(c, x, y, len, col, alpha);
    mp_gfx_hline(c, x + w - len, y, len, col, alpha);
    mp_gfx_vline(c, x + w - 1, y, len, col, alpha);
    mp_gfx_hline(c, x, y + h - 1, len, col, alpha);
    mp_gfx_vline(c, x, y + h - len, len, col, alpha);
    mp_gfx_hline(c, x + w - len, y + h - 1, len, col, alpha);
    mp_gfx_vline(c, x + w - 1, y + h - len, len, col, alpha);
}

static void fm_draw_astro_frame(mp_canvas_t *c, int w, int h, int top_y,
                                uint16_t ink, uint16_t accent)
{
    int pad = 8;
    int fw = w - pad * 2;
    int fh = h - top_y - pad;
    mp_gfx_stroke_round_rect(c, pad, top_y, fw, fh, 6, 1, ink, 175u);
    mp_gfx_stroke_round_rect(c, pad + 5, top_y + 5, fw - 10, fh - 10, 4, 1, ink, 95u);
    fm_draw_corners(c, pad + 9, top_y + 9, fw - 18, fh - 18, 9, accent, 195u);
    mp_gfx_fill_circle(c, (float)w * 0.5f, (float)(top_y + 2), 2.2f, accent, 210u);
    mp_gfx_fill_circle(c, (float)w * 0.5f, (float)(h - pad - 2), 2.2f, accent, 210u);
}

static bool fm_synth_slot(const fortune_state_t *st, int img_id,
                          uint16_t *pix, size_t cap, int *out_w, int *out_h)
{
    int w = 0, h = 0;
    if (!mp_fp_image_dims(&st->pack, img_id, &w, &h) || w <= 0 || h <= 0) return false;
    if ((size_t)w * (size_t)h > cap) return false;

    mp_canvas_t cv;
    mp_canvas_init(&cv, pix, w, h);

    const uint16_t c_gold   = mp_rgb565(0xC8A464u);
    const uint16_t c_gold_d = mp_rgb565(0x7C643Bu);
    const uint16_t c_ink    = mp_rgb565(0x231F1Au);
    const uint16_t c_ink_m  = mp_rgb565(0x6D6356u);
    const uint16_t c_verm   = mp_rgb565(0xB83A22u);

    if (img_id == MP_FP_IMG_LOT) {
        /* Black background for MP_BLEND_LIGHTEN; warm bamboo slip with notched vermilion head */
        mp_canvas_clear(&cv, 0x0000u);
        int sx = 34, sy = 16, sw = w - 68, sh = h - 32;
        int cap_h = 58;
        const float inv_sh = 1.0f / (float)sh;
        const float inv_sw = 2.0f / (float)sw;
        for (int y = sy; y < sy + sh; ++y) {
            float ty = (float)(y - sy) * inv_sh;
            int taper = (y < sy + 18) ? (sy + 18 - y) : 0;
            int lx = sx + taper, rx = sx + sw - taper;
            bool is_cap = y < sy + cap_h;
            float br = is_cap ? (210.0f - 18.0f * ty) : (235.0f - 18.0f * ty);
            float bg = is_cap ? (66.0f - 8.0f * ty)   : (223.0f - 22.0f * ty);
            float bb = is_cap ? (42.0f - 6.0f * ty)   : (198.0f - 26.0f * ty);
            uint16_t *row = pix + (size_t)y * (size_t)w;
            for (int x = lx; x < rx; ++x) {
                float nx = (float)(x - sx) * inv_sw - 1.0f;
                float edge = 1.0f - 0.16f * nx * nx;
                int grain = (int)(fm_hash2(x, y / 10, 7u) & 7u) - 3;
                int g2 = is_cap ? (grain / 2) : grain;
                int r = (int)(br * edge) + grain;
                int g = (int)(bg * edge) + g2;
                int b = (int)(bb * edge) + g2;
                row[x] = mp_rgb565_rgb(
                    (uint8_t)mp_clampi(r, 0, 255),
                    (uint8_t)mp_clampi(g, 0, 255),
                    (uint8_t)mp_clampi(b, 0, 255));
            }
        }
        mp_gfx_hline(&cv, sx + 1, sy + cap_h, sw - 2, mp_rgb565(0x8C2B19u), 240u);
        mp_gfx_stroke_round_rect(&cv, sx + 14, sy + cap_h + 16, sw - 28, sh - cap_h - 34,
                                 4, 1, mp_rgb565(0xA99778u), 190u);
        fm_draw_corners(&cv, sx + 19, sy + cap_h + 21, sw - 38, sh - cap_h - 44,
                        10, c_verm, 175u);
        mp_gfx_fill_circle(&cv, (float)w * 0.5f, (float)(sy + 30), 6.0f, mp_rgb565(0xEFE4CEu), 140u);
        mp_gfx_stroke_circle(&cv, (float)w * 0.5f, (float)(sy + 30), 10.0f, 1.2f, mp_rgb565(0xEFE4CEu), 120u);
    } else if (img_id == MP_FP_IMG_ANSWER_COVER) {
        mp_canvas_clear(&cv, FM_C_BOOK_BG);
        /* Layered cream page edge peeking on right & bottom */
        mp_gfx_fill_round_rect(&cv, 34, 16, 366, 304, 10, mp_rgb565(0xD8D0C0u));
        for (int y = 24; y < 312; y += 3) {
            mp_gfx_hline(&cv, 390, y, 8, mp_rgb565(0xB6AC99u), 200u);
        }
        /* Matte charcoal hardcover with leather vertical shading + spine ridge at x=50 */
        mp_gfx_fill_vgrad_round_rect(&cv, 22, 10, 368, 308, 10, 0x262320u, 0x191715u);
        mp_gfx_fill_rect(&cv, 22, 10, 28, 308, mp_rgb565(0x161412u));
        mp_gfx_vline(&cv, 49, 14, 300, mp_rgb565(0x0D0C0Bu), 240u);
        mp_gfx_vline(&cv, 51, 14, 300, mp_rgb565(0x3A3530u), 180u);
        mp_gfx_vline(&cv, 56, 18, 292, c_gold_d, 140u);
        /* Spine foil bands */
        for (int i = 0; i < 4; ++i) {
            int by = 48 + i * 74;
            mp_gfx_fill_rect(&cv, 26, by, 20, 2, c_gold_d);
        }
        mp_gfx_stroke_round_rect(&cv, 22, 10, 368, 308, 10, 1, mp_rgb565(0x3E3832u), 200u);
        mp_gfx_stroke_round_rect(&cv, 72, 28, 296, 272, 6, 1, c_gold, 170u);
        mp_gfx_stroke_round_rect(&cv, 78, 34, 284, 260, 4, 1, c_gold_d, 120u);
        fm_draw_corners(&cv, 84, 40, 272, 248, 14, c_gold, 210u);
        /* Central embossed crest & gold title */
        float bcx = 220.0f;
        fm_draw_diamond(&cv, bcx, 104.0f, 18.0f, 18.0f, 1.4f, c_gold, 210u);
        fm_draw_star4(&cv, bcx, 104.0f, 9.0f, 2.8f, FM_C_ACCENT, 230u);
        mp_font_draw_aligned(&cv, MP_FONT_LG, 88, 144, 264, MP_ALIGN_CENTER, "答案之书", FM_C_INK, 255u);
        mp_gfx_hline(&cv, 168, 188, 104, c_gold_d, 190u);
        mp_font_draw_aligned(&cv, MP_FONT_SM, 88, 202, 264, MP_ALIGN_CENTER,
                             "THE BOOK OF ANSWERS", c_gold, 210u);
        mp_gfx_fill_circle(&cv, bcx, 244.0f, 3.0f, FM_C_ACCENT, 220u);
    } else if (img_id == MP_FP_IMG_ANSWER_PAGE) {
        mp_canvas_clear(&cv, FM_C_BOOK_BG);
        mp_gfx_fill_round_rect(&cv, 22, 10, 376, 313, 10, mp_rgb565(0x1D1B18u));
        mp_gfx_fill_round_rect(&cv, 32, 14, 362, 304, 6, mp_rgb565(0xD3CBBBu));
        mp_gfx_fill_round_rect(&cv, 46, 17, 344, 297, 4, mp_rgb565(0xE1D9C9u));
        mp_gfx_fill_rect(&cv, 50, 20, 338, 290, FM_C_PAPER);
        /* Subtle left spine gutter gradient (x=50..82) */
        for (int dx = 0; dx < 32; ++dx) {
            uint8_t a = (uint8_t)(((32 - dx) * (32 - dx) * 90) / (32 * 32));
            mp_gfx_vline(&cv, 50 + dx, 20, 290, mp_rgb565(0x2A231Bu), a);
        }
        /* Subtle top/bottom editorial rules leaving text box (x=82..358, y=90..260) clear */
        mp_gfx_hline(&cv, 84, 52, 276, mp_rgb565(0xC9BFAEu), 200u);
        mp_gfx_hline(&cv, 84, 282, 276, mp_rgb565(0xC9BFAEu), 200u);
        mp_gfx_fill_circle(&cv, 222.0f, 52.0f, 2.5f, c_verm, 180u);
        mp_gfx_fill_circle(&cv, 222.0f, 282.0f, 2.5f, c_verm, 180u);
    } else if (img_id == MP_FP_IMG_TAROT_BACK) {
        mp_gfx_fill_vgrad_round_rect(&cv, 0, 0, w, h, 8, 0x201D1Au, 0x151311u);
        mp_gfx_stroke_round_rect(&cv, 7, 7, w - 14, h - 14, 6, 1, c_gold, 210u);
        mp_gfx_stroke_round_rect(&cv, 13, 13, w - 26, h - 26, 4, 1, c_gold_d, 150u);
        fm_draw_corners(&cv, 18, 18, w - 36, h - 36, 14, c_gold, 220u);
        float cx = (float)w * 0.5f, cy = (float)h * 0.5f;
        fm_draw_diamond(&cv, cx, cy, 62.0f, 114.0f, 1.3f, c_gold, 190u);
        fm_draw_diamond(&cv, cx, cy, 50.0f, 94.0f, 1.0f, c_gold_d, 140u);
        mp_gfx_stroke_circle(&cv, cx, cy, 42.0f, 1.4f, c_gold, 210u);
        mp_gfx_stroke_circle(&cv, cx, cy, 30.0f, 1.0f, c_gold_d, 155u);
        for (int i = 0; i < 12; ++i) {
            float a = (float)i * (FM_PI / 6.0f);
            float r0 = (i % 3 == 0) ? 18.0f : 31.0f;
            mp_gfx_line(&cv, cx + mp_cosf(a) * r0, cy + mp_sinf(a) * r0,
                        cx + mp_cosf(a) * 41.0f, cy + mp_sinf(a) * 41.0f,
                        (i % 3 == 0) ? 1.4f : 1.0f, c_gold, 190u);
        }
        fm_draw_star4(&cv, cx, cy, 20.0f, 5.5f, c_gold, 235u);
        mp_gfx_fill_circle(&cv, cx, cy, 4.0f, FM_C_ACCENT, 255u);
        /* Top & bottom crescent accents */
        fm_draw_star4(&cv, cx, 48.0f, 8.0f, 2.5f, c_gold, 210u);
        fm_draw_star4(&cv, cx, (float)h - 48.0f, 8.0f, 2.5f, c_gold, 210u);
        mp_gfx_fill_circle(&cv, 30.0f, 30.0f, 2.2f, FM_C_ACCENT, 200u);
        mp_gfx_fill_circle(&cv, (float)w - 30.0f, 30.0f, 2.2f, FM_C_ACCENT, 200u);
        mp_gfx_fill_circle(&cv, 30.0f, (float)h - 30.0f, 2.2f, FM_C_ACCENT, 200u);
        mp_gfx_fill_circle(&cv, (float)w - 30.0f, (float)h - 30.0f, 2.2f, FM_C_ACCENT, 200u);
    } else if (img_id == MP_FP_IMG_ASTRO_BG) {
        return false; /* Ground is already cleared to FM_C_GROUND (#141312). */
    } else if (img_id == MP_FP_IMG_ASTRO_PAPER) {
        mp_canvas_clear(&cv, FM_C_GROUND);
        mp_gfx_fill_vgrad_round_rect(&cv, 0, 0, w, h, 10, 0xF3EDE2u, 0xE7DFCFu);
        mp_gfx_stroke_round_rect(&cv, 0, 0, w, h, 10, 1, mp_rgb565(0xCEC4B2u), 240u);
        mp_gfx_stroke_round_rect(&cv, 6, 6, w - 12, h - 12, 7, 1, mp_rgb565(0xC2B6A1u), 190u);
        mp_gfx_fill_circle(&cv, 14.0f, 14.0f, 1.8f, c_verm, 150u);
        mp_gfx_fill_circle(&cv, (float)w - 14.0f, 14.0f, 1.8f, c_verm, 150u);
        mp_gfx_fill_circle(&cv, 14.0f, (float)h - 14.0f, 1.8f, c_verm, 150u);
        mp_gfx_fill_circle(&cv, (float)w - 14.0f, (float)h - 14.0f, 1.8f, c_verm, 150u);
    } else if (img_id == MP_FP_IMG_ASTRO_BACK_BODY ||
               img_id == MP_FP_IMG_ASTRO_BACK_SIGN ||
               img_id == MP_FP_IMG_ASTRO_BACK_HOUSE) {
        /* Pure white background for MP_BLEND_MULTIPLY over warm astro paper */
        mp_canvas_clear(&cv, 0xFFFFu);
        fm_draw_astro_frame(&cv, w, h, 26, c_ink, c_verm);
        float cx = (float)w * 0.5f, cy = (float)h * 0.5f + 12.0f;
        if (img_id == MP_FP_IMG_ASTRO_BACK_BODY) {
            mp_gfx_stroke_circle(&cv, cx, cy, 40.0f, 1.4f, c_ink, 220u);
            fm_draw_ellipse(&cv, cx, cy, 40.0f, 16.0f, 0.45f, 1.2f, c_ink_m, 200u);
            fm_draw_ellipse(&cv, cx, cy, 40.0f, 16.0f, -0.45f, 1.2f, c_ink_m, 200u);
            fm_draw_ellipse(&cv, cx, cy, 16.0f, 40.0f, 0.0f, 1.1f, c_ink, 175u);
            fm_draw_star4(&cv, cx, cy, 14.0f, 4.0f, c_verm, 235u);
            mp_gfx_fill_circle(&cv, cx + 31.0f, cy - 22.0f, 3.0f, c_ink, 230u);
            mp_gfx_fill_circle(&cv, cx - 32.0f, cy + 20.0f, 2.5f, c_ink, 220u);
        } else if (img_id == MP_FP_IMG_ASTRO_BACK_SIGN) {
            mp_gfx_stroke_circle(&cv, cx, cy, 42.0f, 1.4f, c_ink, 220u);
            mp_gfx_stroke_circle(&cv, cx, cy, 32.0f, 1.0f, c_ink_m, 180u);
            for (int i = 0; i < 12; ++i) {
                float a = (float)i * (FM_PI / 6.0f);
                mp_gfx_line(&cv, cx + mp_cosf(a) * 32.0f, cy + mp_sinf(a) * 32.0f,
                            cx + mp_cosf(a) * 42.0f, cy + mp_sinf(a) * 42.0f, 1.1f, c_ink, 210u);
            }
            fm_draw_diamond(&cv, cx, cy, 24.0f, 24.0f, 1.2f, c_ink, 195u);
            fm_draw_star4(&cv, cx, cy, 22.0f, 5.0f, c_ink, 225u);
            mp_gfx_fill_circle(&cv, cx, cy, 4.0f, c_verm, 240u);
        } else {
            /* Architectural temple arch & 12-house horizon */
            mp_gfx_stroke_round_rect(&cv, (int)cx - 34, (int)cy - 34, 68, 76, 30, 1, c_ink, 220u);
            mp_gfx_stroke_round_rect(&cv, (int)cx - 26, (int)cy - 26, 52, 62, 22, 1, c_ink_m, 180u);
            mp_gfx_hline(&cv, (int)cx - 38, (int)cy + 42, 76, c_ink, 230u);
            mp_gfx_hline(&cv, (int)cx - 34, (int)cy + 4, 68, c_ink_m, 180u);
            for (int i = 0; i <= 6; ++i) {
                float a = FM_PI + (float)i * (FM_PI / 6.0f);
                mp_gfx_line(&cv, cx, cy + 4.0f,
                            cx + mp_cosf(a) * 26.0f, cy + 4.0f + mp_sinf(a) * 26.0f,
                            1.0f, c_ink_m, 170u);
            }
            mp_gfx_fill_circle(&cv, cx, cy - 10.0f, 5.5f, c_verm, 220u);
            mp_gfx_vline(&cv, (int)cx - 12, (int)cy + 8, 28, c_ink, 190u);
            mp_gfx_vline(&cv, (int)cx + 12, (int)cy + 8, 28, c_ink, 190u);
        }
    } else if (img_id >= MP_FP_IMG_ASTRO_FACE_BASE && img_id < MP_FP_IMG_ASTRO_FACE_BASE + 36) {
        /* Pure white background for MP_BLEND_MULTIPLY; keep emblem in lower-center below glyph */
        mp_canvas_clear(&cv, 0xFFFFu);
        int idx = img_id - MP_FP_IMG_ASTRO_FACE_BASE;
        int kind = idx / 12;
        int sub = idx % 12;
        fm_draw_astro_frame(&cv, w, h, 10, c_ink, c_verm);
        float cx = (float)w * 0.5f;
        float cy = (float)h * 0.5f + 16.0f;

        if (kind == 0) {
            /* 12 Celestial bodies: concentric orbits + phase/ray/ring engraving */
            mp_gfx_stroke_circle(&cv, cx, cy, 46.0f, 1.3f, c_ink, 210u);
            mp_gfx_stroke_circle(&cv, cx, cy, 34.0f, 1.0f, c_ink_m, 145u);
            if (sub == 0) {
                /* Sun: 16 alternating rays */
                for (int i = 0; i < 16; ++i) {
                    float a = (float)i * (FM_PI / 8.0f);
                    float r1 = (i & 1) ? 33.0f : 44.0f;
                    mp_gfx_line(&cv, cx + mp_cosf(a) * 18.0f, cy + mp_sinf(a) * 18.0f,
                                cx + mp_cosf(a) * r1, cy + mp_sinf(a) * r1,
                                (i & 1) ? 1.1f : 1.7f, (i & 1) ? c_ink : c_verm, 225u);
                }
                mp_gfx_fill_circle(&cv, cx, cy, 13.0f, c_verm, 220u);
                mp_gfx_stroke_circle(&cv, cx, cy, 16.0f, 1.3f, c_ink, 230u);
            } else if (sub == 1) {
                /* Moon: crescent phase */
                mp_gfx_fill_circle(&cv, cx - 2.0f, cy, 20.0f, c_ink, 225u);
                mp_gfx_fill_circle(&cv, cx + 8.0f, cy - 3.0f, 17.0f, 0xFFFFu, 255u);
                fm_draw_star4(&cv, cx + 18.0f, cy - 12.0f, 7.0f, 2.0f, c_verm, 220u);
            } else if (sub == 6 || sub == 7) {
                /* Saturn / Uranus: tilted double ring */
                mp_gfx_fill_circle(&cv, cx, cy, 14.0f, c_ink, 210u);
                float tilt = (sub == 6) ? -0.36f : 1.25f;
                fm_draw_ellipse(&cv, cx, cy, 34.0f, 10.0f, tilt, 1.8f, c_verm, 225u);
                fm_draw_ellipse(&cv, cx, cy, 27.0f, 7.5f, tilt, 1.1f, c_ink, 200u);
            } else {
                float tilt = -0.8f + (float)sub * 0.24f;
                fm_draw_ellipse(&cv, cx, cy, 42.0f, 16.0f, tilt, 1.2f, c_ink_m, 190u);
                if (sub & 1) fm_draw_ellipse(&cv, cx, cy, 42.0f, 16.0f, -tilt, 1.0f, c_ink_m, 150u);
                mp_gfx_fill_circle(&cv, cx, cy, 10.0f + (float)(sub % 4) * 2.0f, c_ink, 215u);
                mp_gfx_stroke_circle(&cv, cx, cy, 18.0f + (float)(sub % 3) * 3.0f, 1.1f, c_verm, 200u);
                int moons = 2 + (sub % 4);
                for (int m = 0; m < moons; ++m) {
                    float a = (float)m * (2.0f * FM_PI / (float)moons) + tilt;
                    mp_gfx_fill_circle(&cv, cx + mp_cosf(a) * 34.0f, cy + mp_sinf(a) * 34.0f,
                                       3.2f, (m == 0) ? c_verm : c_ink, 225u);
                }
            }
            /* Subtle engraved star dots */
            for (int k = 0; k < 6; ++k) {
                float a = (float)(k * 60 + sub * 17) * FM_DEG2RAD;
                mp_gfx_fill_circle(&cv, cx + mp_cosf(a) * 56.0f, cy + mp_sinf(a) * 38.0f,
                                   1.8f, c_ink_m, 175u);
            }
        } else if (kind == 1) {
            /* 12 Zodiac signs: 12-tick ecliptic ring + alchemical element triangle */
            mp_gfx_stroke_circle(&cv, cx, cy, 46.0f, 1.3f, c_ink, 215u);
            mp_gfx_stroke_circle(&cv, cx, cy, 36.0f, 1.0f, c_ink_m, 165u);
            for (int i = 0; i < 12; ++i) {
                float a = -FM_PI * 0.5f + (float)i * (FM_PI / 6.0f);
                bool hi = (i == sub);
                mp_gfx_line(&cv, cx + mp_cosf(a) * (hi ? 31.0f : 36.0f),
                            cy + mp_sinf(a) * (hi ? 31.0f : 36.0f),
                            cx + mp_cosf(a) * 46.0f, cy + mp_sinf(a) * 46.0f,
                            hi ? 2.8f : 1.1f, hi ? c_verm : c_ink, hi ? 250u : 195u);
            }
            float ha = -FM_PI * 0.5f + (float)sub * (FM_PI / 6.0f);
            mp_gfx_fill_circle(&cv, cx + mp_cosf(ha) * 41.0f, cy + mp_sinf(ha) * 41.0f,
                               3.6f, c_verm, 240u);
            /* 0=Fire (up), 1=Earth (down+bar), 2=Air (up+bar), 3=Water (down) */
            int elem = sub & 3;
            bool up = (elem == 0 || elem == 2);
            bool bar = (elem == 1 || elem == 2);
            float r = 24.0f;
            float y_tip = up ? (cy - r) : (cy + r);
            float y_base = up ? (cy + r * 0.65f) : (cy - r * 0.65f);
            float dx = r * 0.92f;
            mp_gfx_line(&cv, cx, y_tip, cx - dx, y_base, 2.0f, c_ink, 230u);
            mp_gfx_line(&cv, cx, y_tip, cx + dx, y_base, 2.0f, c_ink, 230u);
            mp_gfx_line(&cv, cx - dx, y_base, cx + dx, y_base, 2.0f, c_ink, 230u);
            if (bar) {
                float yb = up ? (cy - 4.0f) : (cy + 4.0f);
                mp_gfx_line(&cv, cx - dx * 0.78f, yb, cx + dx * 0.78f, yb, 1.8f, c_verm, 225u);
            }
            mp_gfx_fill_circle(&cv, cx, cy, 3.0f, c_verm, 220u);
        } else {
            /* 12 Houses: astrolabe wheel with active 30-deg sector + Roman numeral */
            static const char *const k_roman[12] = {
                "I", "II", "III", "IV", "V", "VI", "VII", "VIII", "IX", "X", "XI", "XII"
            };
            mp_gfx_stroke_circle(&cv, cx, cy, 46.0f, 1.4f, c_ink, 215u);
            mp_gfx_stroke_circle(&cv, cx, cy, 26.0f, 1.2f, c_ink_m, 185u);
            for (int i = 0; i < 12; ++i) {
                float a = -FM_PI * 0.5f + (float)i * (FM_PI / 6.0f);
                mp_gfx_line(&cv, cx + mp_cosf(a) * 26.0f, cy + mp_sinf(a) * 26.0f,
                            cx + mp_cosf(a) * 46.0f, cy + mp_sinf(a) * 46.0f,
                            1.0f, c_ink_m, 175u);
            }
            float deg0 = -90.0f + (float)sub * 30.0f;
            mp_gfx_arc(&cv, cx, cy, 36.0f, 14.0f, deg0, 30.0f, c_verm, 155u);
            mp_gfx_arc(&cv, cx, cy, 46.0f, 2.4f, deg0, 30.0f, c_verm, 240u);
            mp_font_draw_aligned(&cv, MP_FONT_BODY, (int)cx - 26, (int)cy - 12, 52,
                                 MP_ALIGN_CENTER, k_roman[sub], c_ink, 240u);
        }
    } else {
        return false;
    }

    *out_w = w;
    *out_h = h;
    return true;
}

static const uint16_t *fm_slot_get(fortune_state_t *st, fm_img_slot_t *slot,
                                   int img_id, int *out_w, int *out_h)
{
    if (!st || !st->pack_ok || !slot || img_id < 0 || img_id == MP_FP_IMG_ASTRO_BG) return NULL;
    if (slot->pix && slot->img_id == img_id && slot->w > 0 && slot->h > 0) {
        if (out_w) *out_w = slot->w;
        if (out_h) *out_h = slot->h;
        return slot->pix;
    }
    if (!slot->pix) {
        slot->pix = (uint16_t *)mp_asset_alloc_psram(slot->cap * sizeof(uint16_t));
        if (!slot->pix) return NULL;
    }
    int w = 0, h = 0;
    if (!mp_fp_decode_image(&st->pack, img_id, slot->pix, slot->cap, &w, &h) &&
        !fm_synth_slot(st, img_id, slot->pix, slot->cap, &w, &h)) {
        slot->img_id = -1;
        return NULL;
    }
    slot->img_id = img_id;
    slot->w = w;
    slot->h = h;
    if (out_w) *out_w = w;
    if (out_h) *out_h = h;
    return slot->pix;
}

static void fm_preload_mode_assets(fortune_state_t *st)
{
    if (!st || !st->pack_ok || !fm_cache_init(st)) return;
    fm_cache_t *c = st->cache;
    uint16_t res = st->mode_result[st->mode];
    switch (st->mode) {
    case FM_MODE_DAILY:
        (void)fm_slot_get(st, &c->big[0], MP_FP_IMG_CYLINDER, NULL, NULL);
        (void)fm_slot_get(st, &c->big[1], MP_FP_IMG_LOT, NULL, NULL);
        break;
    case FM_MODE_ANSWER:
        (void)fm_slot_get(st, &c->big[0], MP_FP_IMG_ANSWER_COVER, NULL, NULL);
        (void)fm_slot_get(st, &c->big[1], MP_FP_IMG_ANSWER_PAGE, NULL, NULL);
        break;
    case FM_MODE_TAROT:
        (void)fm_slot_get(st, &c->med[0], MP_FP_IMG_TAROT_BACK, NULL, NULL);
        if (st->phase != FM_PHASE_READY) {
            int tid = MP_FP_IMG_TAROT_BASE + (int)(res % 78u);
            (void)fm_slot_get(st, &c->med[1], tid, NULL, NULL);
        }
        break;
    case FM_MODE_ASTRO: {
        (void)fm_slot_get(st, &c->big[0], MP_FP_IMG_ASTRO_BG, NULL, NULL);
        (void)fm_slot_get(st, &c->med[0], MP_FP_IMG_ASTRO_PAPER, NULL, NULL);
        bool show_faces = (st->phase == FM_PHASE_SETTLING || st->phase == FM_PHASE_RESULT);
        if (show_faces) {
            int b = (int)((res / 144u) % 12u);
            int s = (int)((res / 12u) % 12u);
            int h = (int)(res % 12u);
            (void)fm_slot_get(st, &c->card[0], MP_FP_IMG_ASTRO_FACE_BASE + b, NULL, NULL);
            (void)fm_slot_get(st, &c->card[1], MP_FP_IMG_ASTRO_FACE_BASE + 12 + s, NULL, NULL);
            (void)fm_slot_get(st, &c->card[2], MP_FP_IMG_ASTRO_FACE_BASE + 24 + h, NULL, NULL);
        } else {
            (void)fm_slot_get(st, &c->card[0], MP_FP_IMG_ASTRO_BACK_BODY, NULL, NULL);
            (void)fm_slot_get(st, &c->card[1], MP_FP_IMG_ASTRO_BACK_SIGN, NULL, NULL);
            (void)fm_slot_get(st, &c->card[2], MP_FP_IMG_ASTRO_BACK_HOUSE, NULL, NULL);
        }
        break;
    }
    case FM_MODE_JIAOBEI:
        (void)fm_slot_get(st, &c->med[0], MP_FP_IMG_JIAOBEI_FLAT, NULL, NULL);
        (void)fm_slot_get(st, &c->med[1], MP_FP_IMG_JIAOBEI_CONVEX, NULL, NULL);
        break;
    default:
        break;
    }
}

/* ============================================================================
 * Audio & Haptic Cues
 * ========================================================================== */
static void fm_haptic(mp_ctx_t *ctx, mp_haptic_t pat)
{
    if (ctx && ctx->haptic) ctx->haptic(ctx, pat);
}

static void fm_sfx(mp_ctx_t *ctx, float hz, uint16_t ms, float vol)
{
    if (ctx && ctx->audio) mp_audio_note(ctx->audio, MP_WAVE_TRI, hz, hz, ms, vol);
}

/* ============================================================================
 * Mode Switching & Draw Triggers (exact HTML contract)
 * ========================================================================== */
static void fm_switch_mode(mp_ctx_t *ctx, fortune_state_t *st, uint8_t next_mode)
{
    if (next_mode >= FM_MODE_COUNT) next_mode = 0u;
    st->overlay = FM_OVERLAY_NONE;
    st->scroll_y = 0;
    if (next_mode == st->mode) return;

    /* Leaving during transient reveal safely restores READY (HTML contract) */
    if (st->phase == FM_PHASE_SHAKING || st->phase == FM_PHASE_SETTLING) {
        st->mode_phase[st->mode] = FM_PHASE_READY;
    } else {
        st->mode_phase[st->mode] = st->phase;
    }

    st->mode = next_mode;
    st->phase = st->mode_phase[next_mode];
    st->phase_ms = 0u;
    fm_preload_mode_assets(st);
    fm_haptic(ctx, MP_HAPTIC_TICK);
    fm_sfx(ctx, 520.0f + (float)next_mode * 35.0f, 18u, 0.08f);
}

static void fm_step_mode(mp_ctx_t *ctx, fortune_state_t *st, int delta)
{
    int next = ((int)st->mode + delta + FM_MODE_COUNT) % FM_MODE_COUNT;
    fm_switch_mode(ctx, st, (uint8_t)next);
}

static bool fm_trigger_draw(mp_ctx_t *ctx, fortune_state_t *st, bool from_imu)
{
    if (!st || st->overlay != FM_OVERLAY_NONE) return false;
    if (st->phase == FM_PHASE_SHAKING || st->phase == FM_PHASE_SETTLING) return false;

    /* HTML rule: Daily lot must be accepted ("收签") before shaking again */
    if (st->mode == FM_MODE_DAILY && st->phase == FM_PHASE_RESULT && !st->daily_accepted) {
        if (from_imu && ctx && ctx->toast) {
            ctx->toast(ctx, ctx->lang_en ? "Accept today's lot first" : "请先收下今日签，再求下一签");
        }
        fm_haptic(ctx, MP_HAPTIC_TICK);
        return false;
    }

    st->prev_phase = st->phase;
    st->prev_result = st->mode_result[st->mode];
    st->mode_result[st->mode] = fm_next_result(st, st->mode);
    if (st->mode == FM_MODE_DAILY) st->daily_accepted = false;
    if (st->mode == FM_MODE_ASTRO) {
        st->astro_focus = 0u; /* body front center on reveal */
        st->astro_prev_focus = 0u;
        st->astro_focus_ms = 300u;
    }
    st->phase = FM_PHASE_SHAKING;
    st->phase_ms = 0u;
    st->rattle_step = 0u;
    st->scroll_y = 0;

    /* Pre-decode target artwork while animation starts */
    fm_preload_mode_assets(st);
    fm_haptic(ctx, MP_HAPTIC_CLICK);
    fm_sfx(ctx, (st->mode == FM_MODE_ANSWER) ? 340.0f : 440.0f, 24u, 0.10f);
    return true;
}

static void fm_open_reading(mp_ctx_t *ctx, fortune_state_t *st)
{
    if (st->phase != FM_PHASE_RESULT) return;
    st->overlay = FM_OVERLAY_READING;
    st->scroll_y = 0;
    st->scroll_max = 0;
    fm_haptic(ctx, MP_HAPTIC_TICK);
}

/* ============================================================================
 * Lifecycle & Tick
 * ========================================================================== */
static void fortune_enter(mp_ctx_t *ctx, void *state, uint8_t tab)
{
    fortune_state_t *st = (fortune_state_t *)state;
    memset(st, 0, sizeof(*st));
    st->rng = (ctx ? ctx->now_ms : 12345u) ^ 0x5F3759DFu;
    if (ctx && ctx->sensors) {
        st->rng ^= (ctx->sensors->epoch_s * 2654435761u) ^ ((uint32_t)ctx->sensors->second << 16);
    }
    st->pack_ok = mp_assets_get_fortune_pack(&st->pack);
    st->mode = (tab < FM_MODE_COUNT) ? tab : FM_MODE_DAILY;
    st->phase = FM_PHASE_READY;
    st->astro_focus = 1u;
    st->astro_prev_focus = 1u;
    st->astro_focus_ms = 300u;
    st->ans_pos = 100u;   /* triggers initial shuffle on first draw */
    st->tarot_pos = 78u;  /* triggers initial shuffle on first draw */
    fm_preload_mode_assets(st);
}

static void fortune_exit(mp_ctx_t *ctx, void *state)
{
    (void)ctx;
    fortune_state_t *st = (fortune_state_t *)state;
    fm_cache_free(st);
    mp_assets_release_fortune_pack();
    if (st) st->pack_ok = false;
}

static bool fortune_back(mp_ctx_t *ctx, void *state)
{
    fortune_state_t *st = (fortune_state_t *)state;
    if (st->overlay != FM_OVERLAY_NONE) {
        st->overlay = FM_OVERLAY_NONE;
        st->scroll_y = 0;
        fm_haptic(ctx, MP_HAPTIC_TICK);
        return true;
    }
    return false;
}

static void fortune_tick(mp_ctx_t *ctx, void *state, uint32_t dt_ms)
{
    fortune_state_t *st = (fortune_state_t *)state;
    if (dt_ms > 100u) dt_ms = 100u;
    if (st->overlay == FM_OVERLAY_HELP || st->overlay == FM_OVERLAY_READING)
        mp_flick_tick(&st->flick, &st->scroll_y, dt_ms);
    else st->flick.running = false;
    st->anim_ms += dt_ms;
    if (st->astro_focus_ms < 300u) {
        st->astro_focus_ms += dt_ms;
        if (st->astro_focus_ms > 300u) st->astro_focus_ms = 300u;
    }

    if (st->phase == FM_PHASE_SHAKING) {
        st->phase_ms += dt_ms;
        uint32_t dur = k_shake_ms[st->mode];
        /* Rhythmic rattle haptics matching physical object motion */
        uint8_t step = (uint8_t)(st->phase_ms / 180u);
        if (step > st->rattle_step && st->phase_ms < dur) {
            st->rattle_step = step;
            if (st->mode == FM_MODE_DAILY || st->mode == FM_MODE_JIAOBEI) {
                fm_haptic(ctx, MP_HAPTIC_SOFT);
                fm_sfx(ctx, 280.0f + (float)(step % 3u) * 45.0f, 16u, 0.08f);
            } else if (st->mode == FM_MODE_TAROT || st->mode == FM_MODE_ASTRO) {
                fm_haptic(ctx, MP_HAPTIC_SOFT);
            }
        }
        if (st->phase_ms >= dur) {
            st->phase = FM_PHASE_SETTLING;
            st->phase_ms = 0u;
            /* Decode revealed faces when entering SETTLING (e.g., Astrology / Tarot) */
            fm_preload_mode_assets(st);
            fm_haptic(ctx, MP_HAPTIC_TICK);
        }
    } else if (st->phase == FM_PHASE_SETTLING) {
        st->phase_ms += dt_ms;
        uint32_t dur = k_settle_ms[st->mode];
        if (st->phase_ms >= dur) {
            st->phase = FM_PHASE_RESULT;
            st->mode_phase[st->mode] = FM_PHASE_RESULT;
            st->phase_ms = 0u;
            fm_haptic(ctx, MP_HAPTIC_DOUBLE);
            fm_sfx(ctx, (st->mode == FM_MODE_JIAOBEI && st->mode_result[FM_MODE_JIAOBEI] == 0u)
                            ? 660.0f : 528.0f, 70u, 0.14f);
        }
    }
}

/* ============================================================================
 * Vector Micro-Icons (crisp Tabler-style geometry matching fortune.css)
 * ========================================================================== */
static void fm_icon_caret_down(mp_canvas_t *fb, int cx, int cy, uint16_t col)
{
    mp_gfx_fill_tri(fb, (float)(cx - 6), (float)(cy - 3),
                    (float)(cx + 6), (float)(cy - 3),
                    (float)cx, (float)(cy + 4), col, 255u);
}

static void fm_icon_edge_tri(mp_canvas_t *fb, int cx, int cy, bool right, uint16_t col)
{
    if (right) {
        mp_gfx_fill_tri(fb, (float)(cx - 4), (float)(cy - 7),
                        (float)(cx - 4), (float)(cy + 7),
                        (float)(cx + 5), (float)cy, col, 230u);
    } else {
        mp_gfx_fill_tri(fb, (float)(cx + 4), (float)(cy - 7),
                        (float)(cx + 4), (float)(cy + 7),
                        (float)(cx - 5), (float)cy, col, 230u);
    }
}

static void fm_icon_help_bang(mp_canvas_t *fb, int cx, int cy, uint16_t col)
{
    mp_gfx_stroke_circle(fb, (float)cx, (float)cy, 12.5f, 2.0f, col, 240u);
    mp_gfx_line(fb, (float)cx, (float)(cy - 6), (float)cx, (float)(cy + 1), 2.2f, col, 255u);
    mp_gfx_fill_circle(fb, (float)cx, (float)(cy + 6), 1.6f, col, 255u);
}

static void fm_icon_close_x(mp_canvas_t *fb, int cx, int cy, uint16_t col)
{
    mp_gfx_line(fb, (float)(cx - 8), (float)(cy - 8), (float)(cx + 8), (float)(cy + 8), 2.4f, col, 255u);
    mp_gfx_line(fb, (float)(cx + 8), (float)(cy - 8), (float)(cx - 8), (float)(cy + 8), 2.4f, col, 255u);
}

static void fm_icon_mode(mp_canvas_t *fb, uint8_t mode, int cx, int cy, uint16_t col)
{
    switch (mode) {
    case FM_MODE_DAILY: /* 4-point sparkle */
        mp_gfx_line(fb, (float)cx, (float)(cy - 10), (float)cx, (float)(cy + 10), 2.2f, col, 255u);
        mp_gfx_line(fb, (float)(cx - 10), (float)cy, (float)(cx + 10), (float)cy, 2.2f, col, 255u);
        mp_gfx_fill_circle(fb, (float)cx, (float)cy, 3.2f, col, 255u);
        break;
    case FM_MODE_ANSWER: /* open book */
        mp_gfx_stroke_round_rect(fb, cx - 10, cy - 8, 10, 16, 2, 2, col, 255u);
        mp_gfx_stroke_round_rect(fb, cx, cy - 8, 10, 16, 2, 2, col, 255u);
        break;
    case FM_MODE_TAROT: /* overlapping tarot cards */
        mp_gfx_stroke_round_rect(fb, cx - 9, cy - 10, 13, 18, 2, 2, col, 180u);
        mp_gfx_fill_round_rect(fb, cx - 3, cy - 6, 13, 18, 2, FM_C_GROUND);
        mp_gfx_stroke_round_rect(fb, cx - 3, cy - 6, 13, 18, 2, 2, col, 255u);
        break;
    case FM_MODE_ASTRO: /* celestial astrolabe ring */
        mp_gfx_stroke_circle(fb, (float)cx, (float)cy, 10.0f, 2.0f, col, 255u);
        mp_gfx_stroke_circle(fb, (float)cx, (float)cy, 4.0f, 1.6f, col, 220u);
        mp_gfx_line(fb, (float)(cx - 10), (float)cy, (float)(cx + 10), (float)cy, 1.5f, col, 180u);
        break;
    default: /* crescent jiaobei pair */
        mp_gfx_arc(fb, (float)(cx - 3), (float)(cy - 2), 8.0f, 2.6f, 210.0f, 160.0f, col, 255u);
        mp_gfx_arc(fb, (float)(cx + 3), (float)(cy + 3), 8.0f, 2.6f, 30.0f, 160.0f, col, 255u);
        break;
    }
}

static void fm_icon_action(mp_canvas_t *fb, int kind, int cx, int cy, uint16_t col)
{
    /* kind: 0=tap/shake, 1=book reading, 2=refresh, 3=check */
    if (kind == 1) {
        mp_gfx_stroke_round_rect(fb, cx - 9, cy - 7, 9, 14, 2, 2, col, 255u);
        mp_gfx_stroke_round_rect(fb, cx, cy - 7, 9, 14, 2, 2, col, 255u);
    } else if (kind == 2) {
        mp_gfx_arc(fb, (float)cx, (float)cy, 8.5f, 2.2f, 40.0f, 285.0f, col, 255u);
        mp_gfx_fill_tri(fb, (float)(cx + 5), (float)(cy - 10),
                        (float)(cx + 10), (float)(cy - 3),
                        (float)(cx + 2), (float)(cy - 3), col, 255u);
    } else if (kind == 3) {
        mp_gfx_line(fb, (float)(cx - 8), (float)(cy + 1), (float)(cx - 2), (float)(cy + 7), 2.5f, col, 255u);
        mp_gfx_line(fb, (float)(cx - 2), (float)(cy + 7), (float)(cx + 9), (float)(cy - 6), 2.5f, col, 255u);
    } else {
        /* 4-point ritual spark / tap cue */
        mp_gfx_arc(fb, (float)cx, (float)cy, 9.0f, 2.0f, 210.0f, 120.0f, col, 255u);
        mp_gfx_arc(fb, (float)cx, (float)cy, 9.0f, 2.0f, 30.0f, 120.0f, col, 255u);
        mp_gfx_fill_circle(fb, (float)cx, (float)cy, 3.2f, col, 255u);
    }
}

/* ============================================================================
 * Mode Renderers (1:1 Direction 02 Matte Vermilion Geometry & Motion)
 * ========================================================================== */
static void fm_draw_header_and_edges(mp_canvas_t *fb, const fortune_state_t *st, bool en)
{
    /* Top-left: R60-safe back chevron + Mode Title + downward caret */
    mp_icon_chevron_left(fb, 34, 38, 17, FM_C_MUTED);
    const char *title = en ? k_mode_title_en[st->mode] : k_mode_title_zh[st->mode];
    mp_font_draw(fb, MP_FONT_LG, 54, 21, title, FM_C_INK, 255u);
    int tw = mp_font_measure(MP_FONT_LG, title);
    fm_icon_caret_down(fb, 54 + tw + 14, 38, FM_C_MUTED);

    /* Top-right: circled exclamation help trigger */
    fm_icon_help_bang(fb, 434, 38, FM_C_MUTED);

    /* Left/Right vertical-center edge mode-step triangles */
    fm_icon_edge_tri(fb, 18, 240, false, FM_C_MUTED);
    fm_icon_edge_tri(fb, 462, 240, true, FM_C_MUTED);
}

static void fm_draw_bottom_bar(mp_canvas_t *fb, const fortune_state_t *st, bool en)
{
    if (st->phase == FM_PHASE_RESULT) {
        /* Left primary action: 白话解签 / 查看解读 */
        const char *pri = (st->mode == FM_MODE_DAILY)
                              ? (en ? "Reading" : "白话解签")
                              : (en ? "Reading" : "查看解读");
        bool wide_right = (st->mode == FM_MODE_ANSWER || st->mode == FM_MODE_ASTRO);
        int left_x = 46;
        int left_w = wide_right ? 210 : 284;
        int tw = mp_font_measure(MP_FONT_BODY, pri);
        int tx = left_x + (left_w - (tw + 30)) / 2;
        fm_icon_action(fb, 1, tx + 10, 438, FM_C_ACCENT);
        mp_font_draw(fb, MP_FONT_BODY, tx + 28, 424, pri, FM_C_INK, 255u);

        /* Right secondary action: 收签 (if unaccepted daily) or 再求 / 再翻一页 / 再抽 / 再问 / 再掷 */
        int sec_icon = 2;
        const char *sec_lbl = "";
        if (st->mode == FM_MODE_DAILY && !st->daily_accepted) {
            sec_icon = 3;
            sec_lbl = en ? "Accept" : "收签";
        } else {
            static const char *const k_rep_zh[FM_MODE_COUNT] = { "再求", "再翻一页", "再抽", "再问", "再掷" };
            static const char *const k_rep_en[FM_MODE_COUNT] = { "Again", "Next", "Again", "Again", "Again" };
            sec_lbl = en ? k_rep_en[st->mode] : k_rep_zh[st->mode];
        }
        uint16_t sec_col = (sec_icon == 3) ? FM_C_ACCENT : FM_C_MUTED;
        int rw = mp_font_measure(MP_FONT_BODY, sec_lbl);
        int rx = 428 - (rw + 24);
        if (rx < 280) rx = 280;
        fm_icon_action(fb, sec_icon, rx + 8, 438, sec_col);
        mp_font_draw(fb, MP_FONT_BODY, rx + 24, 424, sec_lbl, sec_col, 255u);
        return;
    }

    /* Ready / Shaking / Settling single centered action cue at y=424..456 */
    const char *lbl = "";
    int ikind = 0;
    if (st->phase == FM_PHASE_SHAKING) {
        static const char *const k_sh_zh[FM_MODE_COUNT] = { "摇签中", "翻页中", "洗牌中", "抽取签牌", "掷筊中" };
        static const char *const k_sh_en[FM_MODE_COUNT] = { "Shaking...", "Turning...", "Shuffling...", "Dealing...", "Tossing..." };
        lbl = en ? k_sh_en[st->mode] : k_sh_zh[st->mode];
        ikind = 2;
    } else if (st->phase == FM_PHASE_SETTLING) {
        static const char *const k_st_zh[FM_MODE_COUNT] = { "签文落定", "答案显现", "翻开牌面", "即将揭晓", "筊杯落定" };
        static const char *const k_st_en[FM_MODE_COUNT] = { "Settling...", "Revealing...", "Flipping...", "Revealing...", "Landing..." };
        lbl = en ? k_st_en[st->mode] : k_st_zh[st->mode];
        ikind = 0;
    } else {
        static const char *const k_rd_zh[FM_MODE_COUNT] = {
            "摇一摇，求一签", "翻开这一页", "抽一张牌", "轻点或摇一摇", "摇一摇，掷筊杯"
        };
        static const char *const k_rd_en[FM_MODE_COUNT] = {
            "Tap or Shake", "Open This Page", "Draw a Card", "Tap or Shake", "Tap or Shake"
        };
        lbl = en ? k_rd_en[st->mode] : k_rd_zh[st->mode];
        ikind = (st->mode == FM_MODE_ANSWER) ? 1 : 0;
    }
    int tw = mp_font_measure(MP_FONT_BODY, lbl);
    int sx = (MP_LCD_W - (tw + 30)) / 2;
    fm_icon_action(fb, ikind, sx + 10, 438, FM_C_ACCENT);
    mp_font_draw(fb, MP_FONT_BODY, sx + 28, 424, lbl, FM_C_INK, 255u);
}

/* --- Mode 0: Daily Guan Di Lots (求签) --- */
static void fm_render_daily(mp_canvas_t *fb, fortune_state_t *st, bool en)
{
    int cw = 0, ch = 0, lw = 0, lh = 0;
    const uint16_t *cyl = st->cache ? fm_slot_get(st, &st->cache->big[0], MP_FP_IMG_CYLINDER, &cw, &ch) : NULL;
    const uint16_t *lot = st->cache ? fm_slot_get(st, &st->cache->big[1], MP_FP_IMG_LOT, &lw, &lh) : NULL;

    if (st->phase == FM_PHASE_READY) {
        if (cyl) mp_blit_rgb565_ex(fb, cyl, cw, ch, 176, 34, MP_BLEND_LIGHTEN, 255u);
        mp_font_draw(fb, MP_FONT_LG, 46, 290, en ? "Think of" : "静心，", FM_C_INK, 255u);
        mp_font_draw(fb, MP_FONT_LG, 46, 330, en ? "a question" : "想一个问题", FM_C_INK, 255u);
        return;
    }

    if (st->phase == FM_PHASE_SHAKING) {
        float t = fm_clamp01((float)st->phase_ms / (float)k_shake_ms[FM_MODE_DAILY]);
        float ang = mp_sinf(t * 4.0f * FM_PI) * (7.0f * FM_DEG2RAD);
        float dy = -2.0f * fabsf(mp_sinf(t * 4.0f * FM_PI));
        if (cyl) {
            mp_blit_rgb565_xform(fb, cyl, cw, ch, 176.0f + 128.0f, 34.0f + 188.0f + dy,
                                 1.0f, 1.0f, ang, MP_BLEND_LIGHTEN, 255u);
        }
        mp_font_draw(fb, MP_FONT_BODY, 46, 334, en ? "Rattling..." : "签筒摇动中", FM_C_MUTED, 255u);
        return;
    }

    /* SETTLING or RESULT */
    float p = (st->phase == FM_PHASE_RESULT)
                  ? 1.0f
                  : fm_ease_out3((float)st->phase_ms / (float)k_settle_ms[FM_MODE_DAILY]);
    if (st->phase == FM_PHASE_SETTLING && cyl) {
        float cf = fm_clamp01((float)st->phase_ms / ((float)k_settle_ms[FM_MODE_DAILY] * 0.55f));
        if (cf < 0.99f) {
            float sc = fm_lerp(1.0f, 0.88f, cf);
            uint8_t ca = (uint8_t)((1.0f - cf) * 255.0f);
            mp_blit_rgb565_xform(fb, cyl, cw, ch, 176.0f + 128.0f, 34.0f + 188.0f + 50.0f * cf,
                                 sc, sc, 0.0f, MP_BLEND_LIGHTEN, ca);
        }
    }

    /* Broad bamboo slip scales smoothly from cylinder into place (152, 4, 264x396) */
    if (lot) {
        float sc = fm_lerp(0.22f, 1.0f, p);
        float cx = fm_lerp(152.0f + 132.0f + 30.0f, 152.0f + 132.0f, p);
        float cy = fm_lerp(4.0f + 198.0f + 70.0f, 4.0f + 198.0f, p);
        uint8_t la = (p < 0.2f) ? (uint8_t)(p * 5.0f * 255.0f) : 255u;
        mp_blit_rgb565_xform(fb, lot, lw, lh, cx, cy, sc, sc, 0.0f, MP_BLEND_LIGHTEN, la);
    }

    /* Reveal 4 vertical 7-character Traditional poem lines & left-side grade */
    uint8_t ink_a = 255u;
    if (st->phase == FM_PHASE_SETTLING) {
        float it = ((float)st->phase_ms - 280.0f) / 240.0f;
        if (it <= 0.0f) return;
        ink_a = (uint8_t)(fm_clamp01(it) * 255.0f);
    }

    const mp_fp_lot_t *dl = st->pack_ok ? mp_fp_lot(&st->pack, (int)st->mode_result[FM_MODE_DAILY]) : NULL;
    if (dl) {
        /* 4 right-to-left vertical columns centered inside the bamboo face (x=194..374, y=102..338) */
        static const int k_col_x[4] = { 346, 304, 262, 220 };
        uint16_t ink_col = lot ? FM_C_PRINT : FM_C_INK;
        for (int i = 0; i < 4; ++i) {
            const char *line = mp_fp_str(&st->pack, dl->poem_off[i]);
            mp_font_draw_vertical(fb, MP_FONT_BODY, k_col_x[i], 106, 30, line, ink_col, ink_a);
        }

        /* Left column: vertical grade ("上上签") + "第001签" + provenance */
        char grade_buf[24];
        snprintf(grade_buf, sizeof(grade_buf), "%s签", mp_fp_str(&st->pack, dl->grade_off));
        mp_font_draw_vertical(fb, MP_FONT_LG, 80, 114, 38, grade_buf, FM_C_INK, ink_a);

        char num_buf[24];
        snprintf(num_buf, sizeof(num_buf), "第%03u签", (unsigned)dl->number);
        mp_font_draw(fb, MP_FONT_BODY, 40, 250, num_buf, FM_C_INK, ink_a);
        mp_font_draw_wrapped(fb, MP_FONT_SM, 40, 286, 108, 3, "關帝百籤\n清刊原文", FM_C_MUTED, ink_a);
    }
}

/* --- Mode 1: Book of Answers (答案之书 with exact 24-strip book-curl.js!) --- */
static void fm_draw_answer_text(mp_canvas_t *fb, const fortune_state_t *st, int idx, uint8_t alpha)
{
    if (!st->pack_ok || alpha < 4u) return;
    const mp_fp_answer_t *ans = mp_fp_answer(&st->pack, idx);
    if (!ans) return;
    const char *title = mp_fp_str(&st->pack, ans->title_off);
    const char *copy = mp_fp_str(&st->pack, ans->copy_off);
    /* fortune.css: .fortune-book-copy { top: 76+88=164, left: 32+86=118, width: 272 } */
    int tx = 114, tw = 276;
    mp_font_draw_wrapped(fb, MP_FONT_LG, tx, 166, tw, 3, title, FM_C_PRINT, alpha);
    int th = mp_font_measure_wrapped_h(MP_FONT_LG, tw, title);
    mp_font_draw_wrapped(fb, MP_FONT_BODY, tx, 166 + th + 16, tw, 5, copy, FM_C_PRINT_SUB, alpha);
}

static void fm_render_answer(mp_canvas_t *fb, fortune_state_t *st, bool en)
{
    (void)en;
    int cw = 0, ch = 0, pw = 0, ph = 0;
    const uint16_t *cover = st->cache ? fm_slot_get(st, &st->cache->big[0], MP_FP_IMG_ANSWER_COVER, &cw, &ch) : NULL;
    const uint16_t *page  = st->cache ? fm_slot_get(st, &st->cache->big[1], MP_FP_IMG_ANSWER_PAGE, &pw, &ph) : NULL;
    const int bx = 32, by = 76;

    if (st->phase == FM_PHASE_READY) {
        if (cover) {
            mp_blit_rgb565_ex(fb, cover, cw, ch, bx, by, MP_BLEND_OPAQUE, 255u);
        } else {
            mp_gfx_fill_round_rect(fb, 68, 92, 344, 300, 12, FM_C_SURFACE);
            mp_font_draw_aligned(fb, MP_FONT_LG, 68, 220, 344, MP_ALIGN_CENTER, "答案之书", FM_C_INK, 255u);
        }
        return;
    }

    if (st->phase == FM_PHASE_RESULT) {
        if (page) mp_blit_rgb565_ex(fb, page, pw, ph, bx, by, MP_BLEND_OPAQUE, 255u);
        else mp_gfx_fill_round_rect(fb, 68, 92, 344, 300, 8, FM_C_PAPER);
        fm_draw_answer_text(fb, st, (int)st->mode_result[FM_MODE_ANSWER], 255u);
        return;
    }

    /* Continuous 1000ms timeline across 480ms SHAKING + 520ms SETTLING */
    uint32_t elapsed = (st->phase == FM_PHASE_SETTLING) ? (k_shake_ms[FM_MODE_ANSWER] + st->phase_ms) : st->phase_ms;
    float t = fm_clamp01((float)elapsed / 1000.0f);

    /* Next open page & new answer lie underneath */
    if (page) mp_blit_rgb565_ex(fb, page, pw, ph, bx, by, MP_BLEND_OPAQUE, 255u);
    fm_draw_answer_text(fb, st, (int)st->mode_result[FM_MODE_ANSWER], 255u);

    /* Cast shadow on newly exposed right leaf near spine (fades as leaf turns) */
    if (t < 0.78f) {
        int sh_w = (int)(36.0f * (1.0f - t * 1.15f));
        if (sh_w > 2) {
            mp_gfx_fill_rect_a(fb, bx + 54, by + 20, sh_w, 290, mp_rgb565(0x000000u),
                               (uint8_t)(85.0f * mp_sinf(t * FM_PI)));
        }
    }

    if (st->prev_phase != FM_PHASE_RESULT && cover) {
        /* Opening hardcover book: hinge sweep around spine x = bx + 50 (12% of 416) */
        float ang = fm_ease_inout(t) * (172.0f * FM_DEG2RAD);
        float cos_a = mp_cosf(ang);
        int hinge_x = bx + 50;
        if (cos_a > 0.04f) {
            float dw = (float)(cw - 50) * cos_a;
            uint16_t shade = (uint16_t)(256.0f * (1.0f - 0.24f * mp_sinf(ang)));
            mp_blit_rgb565_strip(fb, cover, cw, ch, 50, cw, 0, ch,
                                 (float)hinge_x, (float)by, dw, (float)ch, shade);
        } else if (cos_a < -0.04f && page) {
            float dw = (float)(pw - 50) * (-cos_a);
            uint16_t shade = (uint16_t)(256.0f * (1.0f - 0.18f * mp_sinf(ang)));
            mp_blit_rgb565_strip(fb, page, pw, ph, 54, pw - 20, 18, ph - 22,
                                 (float)hinge_x - dw, (float)(by + 18), dw, (float)(ph - 40), shade);
        }
    } else if (page) {
        /* Exact 24-strip physical bending paper curl from `book-curl.js`! */
        const int SEGS = 24;
        const float leaf_w = 336.0f;
        const float leaf_h = 290.0f;
        const float step = leaf_w / (float)SEGS;
        float eased = fm_ease_inout(t);
        float px_acc = 0.0f;
        float z_acc = 0.0f;
        for (int i = 0; i < SEGS; ++i) {
            float s = ((float)i + 0.5f) / (float)SEGS;
            float expo = 1.0f + 2.2f * s * s;
            float base = 1.0f - eased;
            float p_val = (base <= 0.0001f) ? 0.0f : powf(base, expo);
            float angle = FM_PI * (1.0f - p_val);
            float a = mp_cosf(angle);
            float rise = mp_sinf(angle) * step;
            float depth = z_acc + rise * 0.5f;
            float d = 1.0f + depth * 0.00015f;
            float dst_x = (float)(bx + 54) + px_acc;
            float dst_y = (float)(by + 20) - z_acc * 0.063f - (d - 1.0f) * leaf_h * 0.5f;
            float dst_w = a * step;
            float dst_h = leaf_h * d;
            uint16_t shade = (uint16_t)(256.0f * (1.0f - mp_sinf(angle) * 0.24f));

            int sx0 = 54 + (i * 336) / SEGS;
            int sx1 = 54 + ((i + 1) * 336) / SEGS;
            if (fabsf(dst_w) >= 0.8f && t < 0.94f) {
                mp_blit_rgb565_strip(fb, page, pw, ph, sx0, sx1, 20, 310,
                                     dst_x, dst_y, dst_w, dst_h, shade);
            }
            px_acc += dst_w;
            z_acc += rise;
        }
    }
}

/* --- Mode 2: 78-Card 1909 Rider-Waite-Smith Tarot (塔罗) --- */
static void fm_render_tarot(mp_canvas_t *fb, fortune_state_t *st, bool en)
{
    int bw = 0, bh = 0, fw = 0, fh = 0;
    const uint16_t *back = st->cache ? fm_slot_get(st, &st->cache->med[0], MP_FP_IMG_TAROT_BACK, &bw, &bh) : NULL;
    int tid = MP_FP_IMG_TAROT_BASE + (int)(st->mode_result[FM_MODE_TAROT] % 78u);
    const uint16_t *face = (st->cache && st->phase != FM_PHASE_READY)
                               ? fm_slot_get(st, &st->cache->med[1], tid, &fw, &fh)
                               : NULL;

    /* Card center: left=234, top=90, w=190, h=314 => center (329, 247) */
    const float ccx = 329.0f, ccy = 247.0f;

    if (st->phase == FM_PHASE_READY) {
        if (back) mp_blit_rgb565_scaled(fb, back, bw, bh, 234, 90, 190, 314, MP_BLEND_OPAQUE, 255u);
        mp_gfx_stroke_round_rect(fb, 234, 90, 190, 314, 6, 1, FM_C_RULE, 180u);
        mp_font_draw(fb, MP_FONT_LG, 46, 220, en ? "Now," : "此刻，", FM_C_INK, 255u);
        mp_font_draw(fb, MP_FONT_LG, 46, 260, en ? "draw a card" : "抽一张启示", FM_C_INK, 255u);
        return;
    }

    if (st->phase == FM_PHASE_SHAKING) {
        float t = fm_clamp01((float)st->phase_ms / (float)k_shake_ms[FM_MODE_TAROT]);
        float dx = 0.0f, ang = 0.0f, sx = 1.0f;
        if (t < 0.25f) {
            float u = t / 0.25f;
            dx = -12.0f * u; ang = -5.0f * FM_DEG2RAD * u;
        } else if (t < 0.65f) {
            float u = (t - 0.25f) / 0.40f;
            dx = fm_lerp(-12.0f, 8.0f, u); ang = fm_lerp(-5.0f, 4.0f, u) * FM_DEG2RAD;
        } else {
            float u = (t - 0.65f) / 0.35f;
            dx = fm_lerp(8.0f, 0.0f, u); ang = fm_lerp(4.0f, 0.0f, u) * FM_DEG2RAD;
            sx = mp_cosf(u * 85.0f * FM_DEG2RAD);
        }
        if (back) {
            mp_blit_rgb565_xform(fb, back, bw, bh, ccx + dx, ccy,
                                 (190.0f / (float)bw) * sx, 314.0f / (float)bh,
                                 ang, MP_BLEND_OPAQUE, 255u);
        }
        mp_font_draw(fb, MP_FONT_BODY, 46, 232, en ? "Shuffling..." : "牌阵洗牌中", FM_C_MUTED, 255u);
        return;
    }

    /* SETTLING / RESULT */
    float p = (st->phase == FM_PHASE_RESULT)
                  ? 1.0f
                  : fm_ease_out3((float)st->phase_ms / (float)k_settle_ms[FM_MODE_TAROT]);
    float sx = (st->phase == FM_PHASE_RESULT) ? 1.0f : mp_cosf((1.0f - p) * 85.0f * FM_DEG2RAD);
    if (face) {
        mp_blit_rgb565_xform(fb, face, fw, fh, ccx, ccy,
                             (190.0f / (float)fw) * sx, 314.0f / (float)fh,
                             0.0f, MP_BLEND_OPAQUE, 255u);
    }
    if (st->phase == FM_PHASE_RESULT) {
        mp_gfx_stroke_round_rect(fb, 234, 90, 190, 314, 4, 1, FM_C_RULE, 200u);
    }

    uint8_t ta = (st->phase == FM_PHASE_RESULT) ? 255u : (uint8_t)(fm_clamp01((p - 0.35f) * 1.6f) * 255.0f);
    const mp_fp_tarot_t *tc = st->pack_ok ? mp_fp_tarot(&st->pack, (int)st->mode_result[FM_MODE_TAROT]) : NULL;
    if (tc && ta > 4u) {
        const char *t_title = mp_fp_str(&st->pack, tc->title_off);
        const char *t_val   = mp_fp_str(&st->pack, tc->value_off);
        const char *t_meta  = mp_fp_str(&st->pack, tc->meta_off);
        const char *t_copy  = mp_fp_str(&st->pack, tc->copy_off);
        mp_font_draw_wrapped(fb, MP_FONT_LG, 46, 128, 178, 2, t_title, FM_C_INK, ta);
        int th = mp_font_measure_wrapped_h(MP_FONT_LG, 178, t_title);
        char mbuf[48];
        snprintf(mbuf, sizeof(mbuf), "%s · %s", t_meta, t_val);
        mp_font_draw_wrapped(fb, MP_FONT_SM, 46, 128 + th + 8, 178, 2, mbuf, FM_C_MUTED, ta);
        int mh = mp_font_measure_wrapped_h(MP_FONT_SM, 178, mbuf);
        mp_font_draw_wrapped(fb, MP_FONT_BODY, 46, 128 + th + 8 + mh + 12, 178, 6, t_copy, FM_C_INK, ta);
    }
}

/* --- Mode 3: 3-Card Interactive Layered Paper Astrology Spread (占星问卜) --- */
static int fm_astro_slot_pos(int kind, int focus)
{
    /* Returns 0=left, 1=center, 2=right matching HTML astroPosition() */
    if (kind == focus) return 1;
    int others[2];
    int oi = 0;
    for (int k = 0; k < 3; ++k) {
        if (k != focus) others[oi++] = k;
    }
    return (kind == others[0]) ? 0 : 2;
}

static void fm_draw_astro_card(mp_canvas_t *fb, fortune_state_t *st,
                               int kind, float cx, float cy, float cw, float ch,
                               float flip_cos, float rot_rad, bool is_center, bool revealed)
{
    float abs_c = fabsf(flip_cos);
    if (abs_c < 0.04f) return;

    int pw = 0, ph = 0;
    const uint16_t *paper = st->cache ? fm_slot_get(st, &st->cache->med[0], MP_FP_IMG_ASTRO_PAPER, &pw, &ph) : NULL;

    /* Subtle drop shadow under paper card */
    int dw = (int)(cw * abs_c + 0.5f);
    int dh = (int)(ch + 0.5f);
    int rx = (int)(cx - (float)dw * 0.5f);
    int ry = (int)(cy - (float)dh * 0.5f);
    mp_gfx_fill_round_rect_a(fb, rx + 2, ry + 6, dw, dh, 10, mp_rgb565(0x000000u), 85u);

    /* Paper stock base */
    if (paper) {
        mp_blit_rgb565_xform(fb, paper, pw, ph, cx, cy,
                             (cw / (float)pw) * abs_c, ch / (float)ph,
                             rot_rad, MP_BLEND_OPAQUE, 255u);
    } else {
        mp_gfx_fill_round_rect(fb, rx, ry, dw, dh, 10, FM_C_PAPER);
    }

    int aw = 0, ah = 0;
    uint16_t res = st->mode_result[FM_MODE_ASTRO];
    int b_idx = (int)((res / 144u) % 12u);
    int s_idx = (int)((res / 12u) % 12u);
    int h_idx = (int)(res % 12u);

    if (!revealed || flip_cos < 0.0f) {
        /* Concealed engraved back */
        int bk_id = (kind == 0) ? MP_FP_IMG_ASTRO_BACK_BODY
                                : ((kind == 1) ? MP_FP_IMG_ASTRO_BACK_SIGN : MP_FP_IMG_ASTRO_BACK_HOUSE);
        const uint16_t *bk = st->cache ? fm_slot_get(st, &st->cache->card[kind], bk_id, &aw, &ah) : NULL;
        if (bk) {
            float sc = (cw / 160.0f);
            mp_blit_rgb565_xform(fb, bk, aw, ah, cx, cy + 16.0f * sc,
                                 sc * 0.92f * abs_c, sc * 0.92f,
                                 rot_rad, MP_BLEND_MULTIPLY, 224u);
        }
        if (abs_c > 0.65f) {
            static const char *const k_dim[3] = { "星体", "星座", "宫位" };
            mp_font_draw_aligned(fb, MP_FONT_BODY, rx, ry + 12, dw, MP_ALIGN_CENTER,
                                 k_dim[kind], FM_C_PRINT, 255u);
        }
    } else {
        /* Revealed illustrated face + Zodiac/Planet glyph + name + keyword */
        int face_id = (kind == 0) ? (MP_FP_IMG_ASTRO_FACE_BASE + b_idx)
                                  : ((kind == 1) ? (MP_FP_IMG_ASTRO_FACE_BASE + 12 + s_idx)
                                                 : (MP_FP_IMG_ASTRO_FACE_BASE + 24 + h_idx));
        const uint16_t *art = st->cache ? fm_slot_get(st, &st->cache->card[kind], face_id, &aw, &ah) : NULL;
        float sc = cw / 188.0f;
        if (art) {
            mp_blit_rgb565_xform(fb, art, aw, ah, cx, cy + 10.0f * sc,
                                 (cw * 0.96f / (float)aw) * abs_c,
                                 (ch * (is_center ? 0.56f : 0.64f)) / (float)ah,
                                 rot_rad, MP_BLEND_MULTIPLY, 225u);
        }
        if (abs_c > 0.55f && st->pack_ok) {
            const char *name = "";
            const char *kw = "";
            int glyph_idx = -1;
            if (kind == 0) {
                const mp_fp_astro_body_t *b = mp_fp_astro_body(&st->pack, b_idx);
                if (b) { name = mp_fp_str(&st->pack, b->name_off); kw = mp_fp_str(&st->pack, b->keyword_off); }
                glyph_idx = b_idx;
            } else if (kind == 1) {
                const mp_fp_astro_sign_t *s = mp_fp_astro_sign(&st->pack, s_idx);
                if (s) { name = mp_fp_str(&st->pack, s->name_off); kw = mp_fp_str(&st->pack, s->keyword_off); }
                glyph_idx = 12 + s_idx;
            } else {
                const mp_fp_astro_house_t *h = mp_fp_astro_house(&st->pack, h_idx);
                if (h) { name = mp_fp_str(&st->pack, h->name_off); kw = mp_fp_str(&st->pack, h->keyword_off); }
            }
            /* Name header */
            mp_font_draw_aligned(fb, MP_FONT_BODY, rx + 6, ry + 10, dw - 12, MP_ALIGN_CENTER,
                                 name, FM_C_PRINT, 255u);
            /* Zodiac/Planet SVG glyph or House number */
            if (glyph_idx >= 0) {
                int gw = 0, gh = 0;
                const uint8_t *gmask = mp_fp_glyph(&st->pack, glyph_idx, &gw, &gh);
                if (gmask) {
                    mp_blit_alpha4_glyph(fb, gmask, gw, gh,
                                         (int)cx - gw / 2, ry + 38, FM_C_PRINT, 240u);
                }
            } else {
                char hnum[8];
                snprintf(hnum, sizeof(hnum), "%d", h_idx + 1);
                mp_font_draw_aligned(fb, MP_FONT_LG, rx, ry + 40, dw, MP_ALIGN_CENTER,
                                     hnum, FM_C_PRINT, 255u);
            }
            /* Bottom keyword on center-focused card */
            if (is_center) {
                mp_font_draw_aligned(fb, MP_FONT_BODY, rx + 8, ry + dh - 40, dw - 16, MP_ALIGN_CENTER,
                                     kw, FM_C_PRINT, 255u);
            }
        }
    }
}

static void fm_render_astro(mp_canvas_t *fb, fortune_state_t *st, bool en)
{
    /* Charcoal paper stock full background */
    int bw = 0, bh = 0;
    const uint16_t *bg = st->cache ? fm_slot_get(st, &st->cache->big[0], MP_FP_IMG_ASTRO_BG, &bw, &bh) : NULL;
    if (bg) {
        mp_blit_rgb565_scaled(fb, bg, bw, bh, 0, 0, MP_LCD_W, MP_LCD_H, MP_BLEND_OPAQUE, 255u);
    }

    if (st->phase == FM_PHASE_READY) {
        mp_font_draw_aligned(fb, MP_FONT_LG, 40, 76, 400, MP_ALIGN_CENTER,
                             en ? "What is on your mind?" : "此刻，想问什么？", FM_C_INK, 255u);
        /* 3 fanned paper backs (left=body, center=sign, right=house) */
        const float xs[3]   = { 134.0f, 240.0f, 346.0f };
        const float ys[3]   = { 275.0f, 253.0f, 275.0f };
        const float rots[3] = { -8.0f * FM_DEG2RAD, 0.0f, 8.0f * FM_DEG2RAD };
        fm_draw_astro_card(fb, st, 0, xs[0], ys[0], 160.0f, 250.0f, 1.0f, rots[0], false, false);
        fm_draw_astro_card(fb, st, 2, xs[2], ys[2], 160.0f, 250.0f, 1.0f, rots[2], false, false);
        fm_draw_astro_card(fb, st, 1, xs[1], ys[1], 160.0f, 250.0f, 1.0f, rots[1], true,  false);
        return;
    }

    if (st->phase == FM_PHASE_SHAKING) {
        float t = fm_clamp01((float)st->phase_ms / (float)k_shake_ms[FM_MODE_ASTRO]);
        /* Cards gather to center stack and wiggle */
        float g = fm_ease_inout(fm_clamp01(t * 1.4f));
        float wig = mp_sinf(t * 3.0f * FM_PI) * 4.0f * FM_DEG2RAD * (1.0f - t);
        const float sx0[3] = { 134.0f, 240.0f, 346.0f };
        for (int pass = 0; pass < 3; ++pass) {
            int k = (pass == 0) ? 0 : ((pass == 1) ? 2 : 1);
            float cx = fm_lerp(sx0[k], 240.0f, g);
            float cy = fm_lerp(262.0f, 224.0f, g) - 10.0f * mp_sinf(t * FM_PI);
            fm_draw_astro_card(fb, st, k, cx, cy, 152.0f, 238.0f, 1.0f, wig, k == 1, false);
        }
        return;
    }

    /* SETTLING or RESULT: 3-card interactive spread at y=72..368 */
    float settle_t = (st->phase == FM_PHASE_RESULT)
                         ? 1.0f
                         : fm_clamp01((float)st->phase_ms / (float)k_settle_ms[FM_MODE_ASTRO]);
    float deal_e = fm_ease_out3(fm_clamp01(settle_t / 0.42f));
    float foc_e  = fm_ease_out3(fm_clamp01((float)st->astro_focus_ms / 300.0f));

    /* Target geometry for positions 0=left, 1=center, 2=right */
    const float pos_x[3]   = { 108.0f, 240.0f, 372.0f };
    const float pos_y[3]   = { 234.0f, 220.0f, 234.0f };
    const float pos_sc[3]  = {  0.84f,   1.0f,  0.84f };
    const float pos_rot[3] = { -5.0f * FM_DEG2RAD, 0.0f, 5.0f * FM_DEG2RAD };

    /* Draw side cards first, center focused card last so it sits cleanly on top */
    int draw_order[3];
    int oi = 0;
    for (int k = 0; k < 3; ++k) {
        if (k != (int)st->astro_focus) draw_order[oi++] = k;
    }
    draw_order[2] = (int)st->astro_focus;

    for (int i = 0; i < 3; ++i) {
        int k = draw_order[i];
        int p_now = fm_astro_slot_pos(k, (int)st->astro_focus);
        int p_prv = fm_astro_slot_pos(k, (int)st->astro_prev_focus);
        float tx = fm_lerp(pos_x[p_prv], pos_x[p_now], foc_e);
        float ty = fm_lerp(pos_y[p_prv], pos_y[p_now], foc_e);
        float sc = fm_lerp(pos_sc[p_prv], pos_sc[p_now], foc_e);
        float rt = fm_lerp(pos_rot[p_prv], pos_rot[p_now], foc_e);

        float cx = fm_lerp(240.0f, tx, deal_e);
        float cy = fm_lerp(224.0f, ty, deal_e);
        float cw = 188.0f * fm_lerp(0.84f, sc, deal_e);
        float ch = 296.0f * fm_lerp(0.84f, sc, deal_e);

        /* Staggered flip: card 0 @ 0ms, card 1 @ 120ms, card 2 @ 240ms */
        float flip_cos = 1.0f;
        bool rev = true;
        if (st->phase == FM_PHASE_SETTLING) {
            float ft = ((float)st->phase_ms - (float)(k * 120)) / 480.0f;
            float u = fm_ease_inout(fm_clamp01(ft));
            float ang = u * FM_PI;
            flip_cos = -mp_cosf(ang); /* <0 back, >0 face */
            rev = (flip_cos >= 0.0f);
        }
        fm_draw_astro_card(fb, st, k, cx, cy, cw, ch, flip_cos, rt * deal_e,
                           k == (int)st->astro_focus, rev);
    }

    /* Bottom combined interpretation sentence at y=378 */
    if (st->phase == FM_PHASE_RESULT && st->pack_ok) {
        uint16_t res = st->mode_result[FM_MODE_ASTRO];
        const mp_fp_astro_body_t *b = mp_fp_astro_body(&st->pack, (int)((res / 144u) % 12u));
        const mp_fp_astro_sign_t *s = mp_fp_astro_sign(&st->pack, (int)((res / 12u) % 12u));
        if (b && s) {
            char cap[96];
            snprintf(cap, sizeof(cap), "%s，%s。",
                     mp_fp_str(&st->pack, s->manner_off),
                     mp_fp_str(&st->pack, b->action_off));
            mp_font_draw_aligned(fb, MP_FONT_BODY, 36, 378, 408, MP_ALIGN_CENTER,
                                 cap, FM_C_INK, 255u);
        }
    }
}

/* --- Mode 4: Independent Crescent JiaoBei Moon Blocks (筊杯) --- */
static void fm_render_jiaobei(mp_canvas_t *fb, fortune_state_t *st, bool en)
{
    int fw = 0, fh = 0, cw = 0, ch = 0;
    const uint16_t *img_flat = st->cache ? fm_slot_get(st, &st->cache->med[0], MP_FP_IMG_JIAOBEI_FLAT, &fw, &fh) : NULL;
    const uint16_t *img_conv = st->cache ? fm_slot_get(st, &st->cache->med[1], MP_FP_IMG_JIAOBEI_CONVEX, &cw, &ch) : NULL;

    uint16_t out = st->mode_result[FM_MODE_JIAOBEI] % 3u;
    bool show_out = (st->phase == FM_PHASE_SETTLING || st->phase == FM_PHASE_RESULT);
    /* 0=圣杯 (flat+convex), 1=笑杯 (flat+flat), 2=阴杯 (convex+convex) */
    const uint16_t *left_img  = (show_out && out == 2u) ? img_conv : img_flat;
    const uint16_t *right_img = (show_out && out == 1u) ? img_flat : img_conv;
    int lw = (left_img == img_conv) ? cw : fw;
    int lh = (left_img == img_conv) ? ch : fh;
    int rw = (right_img == img_conv) ? cw : fw;
    int rh = (right_img == img_conv) ? ch : fh;

    /* Base centers: left (118+104=222, 184+104=288), right (260+95=355, 214+95=309) */
    float lcx = 222.0f, lcy = 288.0f, lsx = 1.0f, lang = 0.0f;
    float rcx = 355.0f, rcy = 309.0f, rsx = 190.0f / 208.0f, rang = 0.0f;
    float rsy = 190.0f / 208.0f;

    if (st->phase == FM_PHASE_SHAKING) {
        float t = fm_clamp01((float)st->phase_ms / (float)k_shake_ms[FM_MODE_JIAOBEI]);
        if (t < 0.45f) {
            float u = fm_ease_inout(t / 0.45f);
            lcx -= 14.0f * u; lcy -= 54.0f * u; lang = -25.0f * FM_DEG2RAD * u;
            rcx += 12.0f * u; rcy -= 62.0f * u; rang =  30.0f * FM_DEG2RAD * u;
        } else {
            float u = fm_ease_inout((t - 0.45f) / 0.55f);
            lcx -= fm_lerp(14.0f, 8.0f, u); lcy -= fm_lerp(54.0f, 26.0f, u);
            lang = fm_lerp(-25.0f, -12.0f, u) * FM_DEG2RAD;
            lsx  = fm_lerp(1.0f, 0.14f, u);
            rcx += fm_lerp(12.0f, 8.0f, u); rcy -= fm_lerp(62.0f, 34.0f, u);
            rang = fm_lerp(30.0f, 18.0f, u) * FM_DEG2RAD;
            rsx  = (190.0f / 208.0f) * fm_lerp(1.0f, 0.14f, u);
        }
    } else if (st->phase == FM_PHASE_SETTLING) {
        float t = fm_clamp01((float)st->phase_ms / (float)k_settle_ms[FM_MODE_JIAOBEI]);
        if (t < 0.52f) {
            float u = fm_ease_out3(t / 0.52f);
            lcx -= 8.0f * (1.0f - u); lcy += fm_lerp(-26.0f, 3.0f, u);
            lang = fm_lerp(-12.0f, 2.0f, u) * FM_DEG2RAD;
            lsx  = fm_lerp(0.14f, 1.0f, u);
            rcx += 8.0f * (1.0f - u); rcy += fm_lerp(-34.0f, 4.0f, u);
            rang = fm_lerp(18.0f, -2.0f, u) * FM_DEG2RAD;
            rsx  = (190.0f / 208.0f) * fm_lerp(0.14f, 1.0f, u);
        } else {
            float u = (t - 0.52f) / 0.48f;
            float b = -6.0f * mp_sinf(u * FM_PI) * (1.0f - u * 0.4f);
            lcy += b;
            rcy += b * 0.85f;
        }
    }

    /* Composite each crescent block independently with LIGHTEN -> zero rectangular seam! */
    if (left_img) {
        mp_blit_rgb565_xform(fb, left_img, lw, lh, lcx, lcy, lsx, 1.0f, lang, MP_BLEND_LIGHTEN, 255u);
    }
    if (right_img) {
        mp_blit_rgb565_xform(fb, right_img, rw, rh, rcx, rcy, rsx, rsy, rang, MP_BLEND_LIGHTEN, 255u);
    }

    if (st->phase == FM_PHASE_READY) {
        mp_font_draw(fb, MP_FONT_LG, 48, 118, en ? "Hold a wish," : "心有所问，", FM_C_INK, 255u);
        mp_font_draw(fb, MP_FONT_LG, 48, 158, en ? "cast the blocks" : "掷筊请示", FM_C_INK, 255u);
    } else if (st->phase == FM_PHASE_SHAKING) {
        mp_font_draw(fb, MP_FONT_BODY, 48, 128, en ? "Casting..." : "筊杯摇动中", FM_C_MUTED, 255u);
    } else if (st->phase == FM_PHASE_RESULT) {
        static const char *const k_val_zh[3]  = { "圣杯", "笑杯", "阴杯" };
        static const char *const k_val_en[3]  = { "SHENG", "XIAO", "YIN" };
        static const char *const k_meta_zh[3] = { "一平一凸", "两面皆平", "两面皆凸" };
        static const char *const k_meta_en[3] = { "1 Flat · 1 Convex", "Both Flat", "Both Convex" };
        static const char *const k_sub_zh[3]  = { "此问得允", "换个问法", "暂缓一步" };
        static const char *const k_sub_en[3]  = { "Favorable", "Ask clearer", "Pause & wait" };
        mp_font_draw(fb, MP_FONT_DISP_48, 48, 92, en ? k_val_en[out] : k_val_zh[out], FM_C_INK, 255u);
        mp_font_draw(fb, MP_FONT_BODY, 48, 154, en ? k_meta_en[out] : k_meta_zh[out], FM_C_ACCENT, 255u);
        mp_font_draw(fb, MP_FONT_BODY, 48, 188, en ? k_sub_en[out] : k_sub_zh[out], FM_C_MUTED, 255u);
    }
}

/* ============================================================================
 * Modals: 5-Mode Choice Menu, Scrollable Help Sheet, Scrollable Reading Sheet
 * ========================================================================== */
static void fm_draw_scrollbar(mp_canvas_t *fb, int top_y, int view_h, int scroll_y, int scroll_max)
{
    if (scroll_max <= 0) return;
    int total_h = view_h + scroll_max;
    int th = (view_h * view_h) / total_h;
    if (th < 28) th = 28;
    int ty = top_y + ((view_h - th) * scroll_y) / scroll_max;
    mp_gfx_fill_round_rect(fb, 464, top_y, 4, view_h, 2, FM_C_SURFACE);
    mp_gfx_fill_round_rect(fb, 464, ty, 4, th, 2, FM_C_MUTED);
}

static void fm_render_menu_overlay(mp_canvas_t *fb, const fortune_state_t *st, bool en)
{
    mp_canvas_clear(fb, FM_C_GROUND);
    mp_font_draw(fb, MP_FONT_LG, 40, 26, en ? "Choose Mode" : "选择玩法", FM_C_INK, 255u);
    fm_icon_close_x(fb, 434, 42, FM_C_MUTED);

    /* 2x3 grid of 5 modes (each cell 198x84, matching fortune.css .fortune-mode-grid) */
    for (int i = 0; i < FM_MODE_COUNT; ++i) {
        int col = i & 1;
        int row = i >> 1;
        int x = 36 + col * 210;
        int y = 104 + row * 96;
        bool active = (i == (int)st->mode);
        mp_gfx_fill_round_rect(fb, x, y, 198, 84, 16, active ? FM_C_ACCENT_BG : FM_C_SURFACE);
        if (active) mp_gfx_stroke_round_rect(fb, x, y, 198, 84, 16, 1, FM_C_ACCENT, 200u);
        fm_icon_mode(fb, (uint8_t)i, x + 32, y + 42, active ? FM_C_ACCENT : FM_C_INK);
        mp_font_draw(fb, MP_FONT_BODY, x + 58, y + 29,
                     en ? k_mode_title_en[i] : k_mode_title_zh[i],
                     active ? FM_C_ACCENT : FM_C_INK, 255u);
    }

    mp_font_draw(fb, MP_FONT_SM, 40, 412,
                 en ? "Hold a question, choose freely" : "心有所问，随心而选", FM_C_MUTED, 255u);
}

static int fm_draw_section_block(mp_canvas_t *fb, int x, int y, int w,
                                 const char *heading, const char *body,
                                 int view_top, int view_bot)
{
    int cur = y;
    if (heading && heading[0]) {
        if (cur + 30 >= view_top && cur <= view_bot) {
            mp_font_draw(fb, MP_FONT_SM, x, cur, heading, FM_C_ACCENT, 255u);
        }
        cur += 28;
    }
    if (body && body[0]) {
        int bh = mp_font_measure_wrapped_h(MP_FONT_BODY, w, body);
        if (cur + bh >= view_top && cur <= view_bot) {
            mp_font_draw_wrapped(fb, MP_FONT_BODY, x, cur, w, 40, body, FM_C_INK, 255u);
        }
        cur += bh + 20;
    }
    return cur;
}

static void fm_render_help_overlay(mp_canvas_t *fb, fortune_state_t *st, bool en)
{
    mp_canvas_clear(fb, FM_C_GROUND);
    const char *title = en ? k_mode_title_en[st->mode] : k_mode_title_zh[st->mode];
    mp_font_draw(fb, MP_FONT_LG, 40, 22, title, FM_C_INK, 255u);
    fm_icon_close_x(fb, 434, 38, FM_C_MUTED);

    /* Two underline tabs: 由来 | 怎么用 (y=76..132) */
    const char *t0 = en ? "Origin" : "由来";
    const char *t1 = en ? "How to Use" : "怎么用";
    mp_font_draw_aligned(fb, MP_FONT_BODY, 40, 90, 194, MP_ALIGN_CENTER, t0,
                         st->help_tab == 0u ? FM_C_INK : FM_C_MUTED, 255u);
    mp_font_draw_aligned(fb, MP_FONT_BODY, 246, 90, 194, MP_ALIGN_CENTER, t1,
                         st->help_tab == 1u ? FM_C_INK : FM_C_MUTED, 255u);
    mp_gfx_hline(fb, 40, 130, 400, FM_C_RULE, 200u);
    mp_gfx_fill_rect(fb, st->help_tab == 0u ? 40 : 246, 128, 194, 3, FM_C_ACCENT);

    /* Scrollable content viewport y=144..424 */
    const int vtop = 144, vbot = 424, vh = vbot - vtop;
    mp_canvas_set_clip(fb, 32, vtop, 424, vh);
    int y = vtop + 8 - (int)st->scroll_y;
    const mp_fp_help_t *hp = st->pack_ok ? mp_fp_help(&st->pack, (int)st->mode) : NULL;
    if (hp) {
        if (st->help_tab == 0u) {
            y = fm_draw_section_block(fb, 40, y, 384, NULL, mp_fp_str(&st->pack, hp->origin_off), vtop, vbot);
            const char *cr = mp_fp_str(&st->pack, hp->credit_off);
            int ch = mp_font_measure_wrapped_h(MP_FONT_SM, 384, cr);
            if (y + ch >= vtop && y <= vbot) {
                mp_font_draw_wrapped(fb, MP_FONT_SM, 40, y, 384, 12, cr, FM_C_MUTED, 255u);
            }
            y += ch + 16;
        } else {
            y = fm_draw_section_block(fb, 40, y, 384, "用来做什么", mp_fp_str(&st->pack, hp->purpose_off), vtop, vbot);
            y = fm_draw_section_block(fb, 40, y, 384, "这样体验", mp_fp_str(&st->pack, hp->how_off), vtop, vbot);
            const char *nt = mp_fp_str(&st->pack, hp->note_off);
            int nh = mp_font_measure_wrapped_h(MP_FONT_SM, 384, nt);
            if (y + nh >= vtop && y <= vbot) {
                mp_font_draw_wrapped(fb, MP_FONT_SM, 40, y, 384, 10, nt, FM_C_MUTED, 255u);
            }
            y += nh + 16;
        }
    }
    mp_canvas_reset_clip(fb);

    int content_h = (y + (int)st->scroll_y) - vtop;
    st->scroll_max = (content_h > vh) ? (int16_t)(content_h - vh) : 0;
    if (st->scroll_y > st->scroll_max) st->scroll_y = st->scroll_max;
    fm_draw_scrollbar(fb, vtop, vh, st->scroll_y, st->scroll_max);

    mp_font_draw(fb, MP_FONT_SM, 40, 434, en ? "Swipe up/down to read" : "上下滑动阅读", FM_C_MUTED, 255u);
}

static void fm_render_reading_overlay(mp_canvas_t *fb, fortune_state_t *st, bool en)
{
    mp_canvas_clear(fb, FM_C_GROUND);
    mp_icon_chevron_left(fb, 42, 40, 18, FM_C_INK);
    static const char *const k_hdr_zh[FM_MODE_COUNT] = {
        "签文解读", "答案解读", "牌意解读", "问卜解读", "筊杯解读"
    };
    static const char *const k_hdr_en[FM_MODE_COUNT] = {
        "Lot Reading", "Answer Guide", "Tarot Guide", "Astrology Guide", "Jiaobei Guide"
    };
    mp_font_draw(fb, MP_FONT_LG, 76, 23, en ? k_hdr_en[st->mode] : k_hdr_zh[st->mode], FM_C_INK, 255u);
    mp_gfx_hline(fb, 40, 74, 400, FM_C_RULE, 180u);

    const int vtop = 84, vbot = 428, vh = vbot - vtop;
    mp_canvas_set_clip(fb, 32, vtop, 424, vh);
    int y = vtop + 6 - (int)st->scroll_y;
    const int x = 40, w = 384;
    uint16_t res = st->mode_result[st->mode];

    if (st->mode == FM_MODE_DAILY && st->pack_ok) {
        const mp_fp_lot_t *dl = mp_fp_lot(&st->pack, (int)res);
        if (dl) {
            char eb[48];
            snprintf(eb, sizeof(eb), "第%03u签 · %s签", (unsigned)dl->number, mp_fp_str(&st->pack, dl->grade_off));
            if (y + 24 >= vtop && y <= vbot) mp_font_draw(fb, MP_FONT_SM, x, y, eb, FM_C_ACCENT, 255u);
            y += 28;
            const char *lt = mp_fp_str(&st->pack, dl->title_off);
            int lth = mp_font_measure_wrapped_h(MP_FONT_LG, w, lt);
            if (y + lth >= vtop && y <= vbot) mp_font_draw_wrapped(fb, MP_FONT_LG, x, y, w, 4, lt, FM_C_INK, 255u);
            y += lth + 12;
            y = fm_draw_section_block(fb, x, y, w, NULL, mp_fp_str(&st->pack, dl->overview_off), vtop, vbot);

            /* 逐句白话 (01..04) */
            if (y + 26 >= vtop && y <= vbot) mp_font_draw(fb, MP_FONT_SM, x, y, "逐句白话", FM_C_ACCENT, 255u);
            y += 30;
            for (int i = 0; i < 4; ++i) {
                char num_s[8];
                snprintf(num_s, sizeof(num_s), "%02d", i + 1);
                const char *orig = mp_fp_str(&st->pack, dl->poem_off[i]);
                const char *tran = mp_fp_str(&st->pack, dl->trans_off[i]);
                if (y + 28 >= vtop && y <= vbot) {
                    mp_font_draw(fb, MP_FONT_SM, x, y + 4, num_s, FM_C_ACCENT, 255u);
                    mp_font_draw(fb, MP_FONT_BODY, x + 32, y, orig, FM_C_MUTED, 255u);
                }
                y += 32;
                int trh = mp_font_measure_wrapped_h(MP_FONT_BODY, w, tran);
                if (y + trh >= vtop && y <= vbot) {
                    mp_font_draw_wrapped(fb, MP_FONT_BODY, x, y, w, 6, tran, FM_C_INK, 255u);
                }
                y += trh + 16;
            }
            y = fm_draw_section_block(fb, x, y, w, "词句与背景", mp_fp_str(&st->pack, dl->context_off), vtop, vbot);
            y = fm_draw_section_block(fb, x, y, w, "留给自己的问题", mp_fp_str(&st->pack, dl->reflection_off), vtop, vbot);

            char foot[192];
            snprintf(foot, sizeof(foot), "原签题名：%s。原文据《關聖帝君靈籤》清刊本，白话为现代原创释义。",
                     mp_fp_str(&st->pack, dl->story_off));
            if (y + 4 >= vtop && y <= vbot) mp_gfx_hline(fb, x, y, w, FM_C_RULE, 200u);
            y += 12;
            int fh = mp_font_measure_wrapped_h(MP_FONT_SM, w, foot);
            if (y + fh >= vtop && y <= vbot) mp_font_draw_wrapped(fb, MP_FONT_SM, x, y, w, 8, foot, FM_C_MUTED, 255u);
            y += fh + 16;
        }
    } else if (st->mode == FM_MODE_ANSWER && st->pack_ok) {
        const mp_fp_answer_t *a = mp_fp_answer(&st->pack, (int)res);
        if (a) {
            const char *at = mp_fp_str(&st->pack, a->title_off);
            const char *ac = mp_fp_str(&st->pack, a->copy_off);
            const char *am = mp_fp_str(&st->pack, a->meta_off);
            if (y + 24 >= vtop && y <= vbot) mp_font_draw(fb, MP_FONT_SM, x, y, am, FM_C_ACCENT, 255u);
            y += 28;
            int lth = mp_font_measure_wrapped_h(MP_FONT_LG, w, at);
            if (y + lth >= vtop && y <= vbot) mp_font_draw_wrapped(fb, MP_FONT_LG, x, y, w, 4, at, FM_C_INK, 255u);
            y += lth + 10;
            y = fm_draw_section_block(fb, x, y, w, NULL, ac, vtop, vbot);
            char sec1[180];
            snprintf(sec1, sizeof(sec1), "读到“%s”时，你最先想到的是谁或哪件事？那个联想可以帮助你看见自己的关注点。", at);
            y = fm_draw_section_block(fb, x, y, w, "这句话与你的关联", sec1, vtop, vbot);
            y = fm_draw_section_block(fb, x, y, w, "让问题更清楚一点",
                                      "把当下已知的事实、仍在担心的可能，以及最想得到的结果分开写，看看这句话回应了哪一部分。", vtop, vbot);
            y = fm_draw_section_block(fb, x, y, w, "给自己保留选择",
                                      "挑选一句真正有用的提醒，转成一件可回退的小行动；不贴合的部分可以直接放下。", vtop, vbot);
        }
    } else if (st->mode == FM_MODE_TAROT && st->pack_ok) {
        const mp_fp_tarot_t *tc = mp_fp_tarot(&st->pack, (int)res);
        if (tc) {
            const char *tt = mp_fp_str(&st->pack, tc->title_off);
            const char *tm = mp_fp_str(&st->pack, tc->meta_off);
            const char *tcp = mp_fp_str(&st->pack, tc->copy_off);
            const char *refl = (tc->suit_id == 0u)
                                   ? mp_fp_major_refl(&st->pack, (int)tc->card_num)
                                   : mp_fp_suit_ctx(&st->pack, (int)(tc->suit_id - 1u));
            if (y + 24 >= vtop && y <= vbot) mp_font_draw(fb, MP_FONT_SM, x, y, tm, FM_C_ACCENT, 255u);
            y += 28;
            if (y + 34 >= vtop && y <= vbot) mp_font_draw(fb, MP_FONT_LG, x, y, tt, FM_C_INK, 255u);
            y += 40;
            y = fm_draw_section_block(fb, x, y, w, NULL, tcp, vtop, vbot);
            y = fm_draw_section_block(fb, x, y, w, "可以这样理解", refl, vtop, vbot);
            y = fm_draw_section_block(fb, x, y, w, "把启示变成小行动",
                                      "写下一件你能自主完成的小事，以及完成后想观察的变化；不贴合处可保留疑问。", vtop, vbot);
            if (y + 4 >= vtop && y <= vbot) mp_gfx_hline(fb, x, y, w, FM_C_RULE, 200u);
            y += 12;
            const char *ft = "采用 1909 莱德—韦特—史密斯公共领域牌面；本页为原创正位阅读提示。";
            int fh = mp_font_measure_wrapped_h(MP_FONT_SM, w, ft);
            if (y + fh >= vtop && y <= vbot) mp_font_draw_wrapped(fb, MP_FONT_SM, x, y, w, 6, ft, FM_C_MUTED, 255u);
            y += fh + 16;
        }
    } else if (st->mode == FM_MODE_ASTRO && st->pack_ok) {
        const mp_fp_astro_body_t *b  = mp_fp_astro_body(&st->pack, (int)((res / 144u) % 12u));
        const mp_fp_astro_sign_t *s  = mp_fp_astro_sign(&st->pack, (int)((res / 12u) % 12u));
        const mp_fp_astro_house_t *h = mp_fp_astro_house(&st->pack, (int)(res % 12u));
        if (b && s && h) {
            if (y + 24 >= vtop && y <= vbot) mp_font_draw(fb, MP_FONT_SM, x, y, "占星问卜 · 随机象征", FM_C_ACCENT, 255u);
            y += 28;
            char lead[64];
            snprintf(lead, sizeof(lead), "%s · %s · %s",
                     mp_fp_str(&st->pack, b->name_off),
                     mp_fp_str(&st->pack, s->name_off),
                     mp_fp_str(&st->pack, h->name_off));
            int lh2 = mp_font_measure_wrapped_h(MP_FONT_LG, w, lead);
            if (y + lh2 >= vtop && y <= vbot) mp_font_draw_wrapped(fb, MP_FONT_LG, x, y, w, 3, lead, FM_C_INK, 255u);
            y += lh2 + 10;

            char ov[220];
            snprintf(ov, sizeof(ov), "把这组符号连起来读：在“%s”这件事上，可以%s，%s。",
                     mp_fp_str(&st->pack, h->topic_off),
                     mp_fp_str(&st->pack, s->manner_off),
                     mp_fp_str(&st->pack, b->action_off));
            y = fm_draw_section_block(fb, x, y, w, NULL, ov, vtop, vbot);

            char h1[48], h2[48], h3[48];
            snprintf(h1, sizeof(h1), "%s · 关注什么", mp_fp_str(&st->pack, b->name_off));
            snprintf(h2, sizeof(h2), "%s · 怎样面对", mp_fp_str(&st->pack, s->name_off));
            snprintf(h3, sizeof(h3), "%s · 哪个领域", mp_fp_str(&st->pack, h->name_off));
            y = fm_draw_section_block(fb, x, y, w, h1, mp_fp_str(&st->pack, b->meaning_off), vtop, vbot);
            y = fm_draw_section_block(fb, x, y, w, h2, mp_fp_str(&st->pack, s->meaning_off), vtop, vbot);
            y = fm_draw_section_block(fb, x, y, w, h3, mp_fp_str(&st->pack, h->meaning_off), vtop, vbot);
            y = fm_draw_section_block(fb, x, y, w, "联系刚才的问题", mp_fp_str(&st->pack, h->question_off), vtop, vbot);
            y = fm_draw_section_block(fb, x, y, w, "试着做一件小事", mp_fp_str(&st->pack, b->practice_off), vtop, vbot);
        }
    } else if (st->mode == FM_MODE_JIAOBEI) {
        int o = (int)(res % 3u);
        static const char *const k_eb[3] = { "一平一凸", "两面皆平", "两面皆凸" };
        static const char *const k_tt[3] = { "圣杯", "笑杯", "阴杯" };
        static const char *const k_ov[3] = {
            "两枚筊杯朝上的面，一枚为平面，一枚为凸面。在常见民俗解释中，称为圣杯，表达对所问之事的允可。",
            "两枚筊杯的平面都朝上。在常见民俗解释中，称为笑杯，常被理解为问题不够清楚或尚未得到明确答复。",
            "两枚筊杯的凸面都朝上。在常见民俗解释中，称为阴杯，常表达否定或暂不允可，并不表示你这个人不好。"
        };
        static const char *const k_mn[3] = {
            "先回想刚才的问题是否明确。把这份允可当作整理心意的民俗体验；是否行动，仍要检查事实与条件。",
            "把问题说得更具体：一次只问一件事，区分已经知道的事实与真正拿不准的部分。",
            "可以先停一下，重新看看问题、条件与顾虑。无需为得到想要的结果而反复掷筊。"
        };
        if (y + 24 >= vtop && y <= vbot) mp_font_draw(fb, MP_FONT_SM, x, y, k_eb[o], FM_C_ACCENT, 255u);
        y += 28;
        if (y + 34 >= vtop && y <= vbot) mp_font_draw(fb, MP_FONT_LG, x, y, k_tt[o], FM_C_INK, 255u);
        y += 40;
        y = fm_draw_section_block(fb, x, y, w, NULL, k_ov[o], vtop, vbot);
        y = fm_draw_section_block(fb, x, y, w, "怎样看待这一掷", k_mn[o], vtop, vbot);
        y = fm_draw_section_block(fb, x, y, w, "不必急着再问",
                                  "先读懂刚才的结果，再决定是否结束体验。阅读期间摇动不会重掷，返回后仍保留当前结果。", vtop, vbot);
    }

    mp_canvas_reset_clip(fb);
    int content_h = (y + (int)st->scroll_y) - vtop;
    st->scroll_max = (content_h > vh) ? (int16_t)(content_h - vh) : 0;
    if (st->scroll_y > st->scroll_max) st->scroll_y = st->scroll_max;
    fm_draw_scrollbar(fb, vtop, vh, st->scroll_y, st->scroll_max);

    mp_font_draw(fb, MP_FONT_SM, 40, 436,
                 en ? "Scroll · Back keeps result" : "上下滑动 · 返回保留结果", FM_C_MUTED, 255u);
}

/* ============================================================================
 * Master Render & Input Router
 * ========================================================================== */
static void fortune_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb)
{
    if (!ctx || !state || !fb || !fb->pixels) return;
    fortune_state_t *st = (fortune_state_t *)state;
    bool en = ctx->lang_en;

    if (st->overlay == FM_OVERLAY_MENU) {
        fm_render_menu_overlay(fb, st, en);
        return;
    }
    if (st->overlay == FM_OVERLAY_HELP) {
        fm_render_help_overlay(fb, st, en);
        return;
    }
    if (st->overlay == FM_OVERLAY_READING) {
        fm_render_reading_overlay(fb, st, en);
        return;
    }

    mp_canvas_clear(fb, (st->mode == FM_MODE_ANSWER) ? FM_C_BOOK_BG : FM_C_GROUND);
    switch (st->mode) {
    case FM_MODE_DAILY:   fm_render_daily(fb, st, en);   break;
    case FM_MODE_ANSWER:  fm_render_answer(fb, st, en);  break;
    case FM_MODE_TAROT:   fm_render_tarot(fb, st, en);   break;
    case FM_MODE_ASTRO:   fm_render_astro(fb, st, en);   break;
    case FM_MODE_JIAOBEI: fm_render_jiaobei(fb, st, en); break;
    default:              fm_render_daily(fb, st, en);   break;
    }
    fm_draw_header_and_edges(fb, st, en);
    fm_draw_bottom_bar(fb, st, en);
}

static void fortune_input(mp_ctx_t *ctx, void *state, const mp_input_evt_t *ev)
{
    if (!ctx || !state || !ev) return;
    fortune_state_t *st = (fortune_state_t *)state;

    if (ev->type == MP_INP_DOWN) mp_flick_begin(&st->flick, ev->now_ms);

    /* 1. Handle modal overlays first (traps focus & pauses IMU shake) */
    if (st->overlay == FM_OVERLAY_MENU) {
        if (ev->type != MP_INP_TAP && ev->type != MP_INP_DOUBLE_TAP) return;
        if (ev->y < 84 && ev->x >= 380) {
            st->overlay = FM_OVERLAY_NONE;
            fm_haptic(ctx, MP_HAPTIC_TICK);
            return;
        }
        for (int i = 0; i < FM_MODE_COUNT; ++i) {
            int col = i & 1;
            int row = i >> 1;
            int x = 36 + col * 210;
            int y = 104 + row * 96;
            if (mp_ui_hit_rect(ev->x, ev->y, x, y, 198, 84)) {
                fm_switch_mode(ctx, st, (uint8_t)i);
                return;
            }
        }
        return;
    }

    if (st->overlay == FM_OVERLAY_HELP || st->overlay == FM_OVERLAY_READING) {
        if (ev->type == MP_INP_DOWN) {
            st->dragging_scroll = true;
            st->drag_start_y = ev->y;
            st->drag_last_y = ev->y;
            st->drag_moved = false;
            return;
        }
        if (ev->type == MP_INP_MOVE && st->dragging_scroll) {
            int dy = (int)ev->y - (int)st->drag_last_y;
            st->drag_last_y = ev->y;
            if (abs((int)ev->y - (int)st->drag_start_y) > 8) st->drag_moved = true;
            mp_flick_move(&st->flick, &st->scroll_y, st->scroll_y - dy, st->scroll_max, ev->now_ms);
            return;
        }
        if (ev->type == MP_INP_UP) {
            st->dragging_scroll = false;
            return;
        }
        if (ev->type == MP_INP_SWIPE_UP || ev->type == MP_INP_SWIPE_DOWN) {
            mp_flick_release(&st->flick, ev->now_ms);
            return;
        }
        if (ev->type == MP_INP_TAP || ev->type == MP_INP_DOUBLE_TAP) {
            if (st->drag_moved) { st->drag_moved = false; return; }
            if (st->overlay == FM_OVERLAY_HELP) {
                if (ev->y < 84 && ev->x >= 380) {
                    st->overlay = FM_OVERLAY_NONE;
                    fm_haptic(ctx, MP_HAPTIC_TICK);
                    return;
                }
                if (ev->y >= 74 && ev->y <= 138) {
                    uint8_t nt = (ev->x < 240) ? 0u : 1u;
                    if (nt != st->help_tab) {
                        st->help_tab = nt;
                        st->scroll_y = 0;
                        fm_haptic(ctx, MP_HAPTIC_TICK);
                    }
                    return;
                }
            } else {
                if (ev->y < 80 && ev->x < 112) {
                    st->overlay = FM_OVERLAY_NONE;
                    fm_haptic(ctx, MP_HAPTIC_TICK);
                    return;
                }
            }
        }
        return;
    }

    /* 2. Physical controls & IMU shake on primary oracle stage */
    if (ev->type == MP_INP_IMU_SHAKE) {
        (void)fm_trigger_draw(ctx, st, true);
        return;
    }
    if (ev->type == MP_INP_BOOT_CLICK) {
        if (st->phase == FM_PHASE_RESULT && st->mode == FM_MODE_DAILY && !st->daily_accepted) {
            st->daily_accepted = true;
            fm_haptic(ctx, MP_HAPTIC_DOUBLE);
            if (ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Lot Accepted" : "今日签已收下");
        } else {
            (void)fm_trigger_draw(ctx, st, false);
        }
        return;
    }
    if (ev->type == MP_INP_INTERACT_LEFT) {
        fm_step_mode(ctx, st, -1);
        return;
    }
    if (ev->type == MP_INP_INTERACT_RIGHT) {
        fm_step_mode(ctx, st, 1);
        return;
    }
    if (ev->type == MP_INP_SWIPE_LEFT) {
        fm_step_mode(ctx, st, 1);
        return;
    }
    if (ev->type == MP_INP_SWIPE_RIGHT) {
        fm_step_mode(ctx, st, -1);
        return;
    }

    if (ev->type != MP_INP_TAP && ev->type != MP_INP_DOUBLE_TAP) return;

    /* 3. Top header hit targets (y=0..76) */
    if (ev->y < 76) {
        if (ev->x < 54) {
            if (ctx->go_home) ctx->go_home(ctx);
            return;
        }
        if (ev->x < 260) {
            st->overlay = FM_OVERLAY_MENU;
            fm_haptic(ctx, MP_HAPTIC_TICK);
            return;
        }
        if (ev->x >= 384) {
            st->overlay = FM_OVERLAY_HELP;
            st->help_tab = 0u;
            st->scroll_y = 0;
            fm_haptic(ctx, MP_HAPTIC_TICK);
            return;
        }
        return;
    }

    /* 4. Edge prev/next mode triangles (y=186..294) */
    if (ev->y >= 186 && ev->y <= 294) {
        if (ev->x < 48) { fm_step_mode(ctx, st, -1); return; }
        if (ev->x > 432) { fm_step_mode(ctx, st, 1); return; }
    }

    /* 5. Interactive Astrology side-card focus (Result phase, y=72..372) */
    if (st->mode == FM_MODE_ASTRO && st->phase == FM_PHASE_RESULT && ev->y >= 72 && ev->y <= 372) {
        int hit_pos = (ev->x < 156) ? 0 : ((ev->x > 324) ? 2 : 1);
        if (hit_pos != 1) {
            for (int k = 0; k < 3; ++k) {
                if (fm_astro_slot_pos(k, (int)st->astro_focus) == hit_pos) {
                    st->astro_prev_focus = st->astro_focus;
                    st->astro_focus = (uint8_t)k;
                    st->astro_focus_ms = 0u;
                    fm_haptic(ctx, MP_HAPTIC_TICK);
                    return;
                }
            }
        }
    }

    /* 6. Result secondary repeat / confirm button (bottom right) */
    if (st->phase == FM_PHASE_RESULT) {
        bool wide_right = (st->mode == FM_MODE_ANSWER || st->mode == FM_MODE_ASTRO);
        int rx0 = wide_right ? 276 : 336;
        if (ev->y >= 396 && ev->x >= rx0) {
            if (st->mode == FM_MODE_DAILY && !st->daily_accepted) {
                st->daily_accepted = true;
                fm_haptic(ctx, MP_HAPTIC_DOUBLE);
                if (ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Lot Accepted" : "今日签已收下");
            } else {
                (void)fm_trigger_draw(ctx, st, false);
            }
            return;
        }
        /* Primary tap on stage or bottom-left action opens full Reading Sheet */
        fm_open_reading(ctx, st);
        return;
    }

    /* 7. Ready stage tap starts complete automatic draw sequence */
    (void)fm_trigger_draw(ctx, st, false);
}

static bool fortune_mcp_cmd(mp_ctx_t *ctx, void *state, const char *action,
                            int32_t p1, const char *p2, char *reply, size_t cap)
{
    fortune_state_t *st = (fortune_state_t *)state;
    if (!ctx || !st || !action) return false;
    if (strcmp(action, "mode") == 0 || strcmp(action, "draw") == 0 || strcmp(action, "shake") == 0) {
        uint8_t target = st->mode;
        if (p2 && p2[0]) {
            if (strcmp(p2, "daily") == 0 || strcmp(p2, "lot") == 0) target = FM_MODE_DAILY;
            else if (strcmp(p2, "answer") == 0 || strcmp(p2, "book") == 0) target = FM_MODE_ANSWER;
            else if (strcmp(p2, "tarot") == 0) target = FM_MODE_TAROT;
            else if (strcmp(p2, "astrolabe") == 0 || strcmp(p2, "astro") == 0) target = FM_MODE_ASTRO;
            else if (strcmp(p2, "jiaobei") == 0) target = FM_MODE_JIAOBEI;
        } else if (p1 >= 0 && p1 < FM_MODE_COUNT) {
            target = (uint8_t)p1;
        }
        fm_switch_mode(ctx, st, target);
        if (strcmp(action, "draw") == 0 || strcmp(action, "shake") == 0) {
            if (st->mode == FM_MODE_DAILY) st->daily_accepted = true;
            (void)fm_trigger_draw(ctx, st, false);
        }
        if (reply && cap > 0u) {
            snprintf(reply, cap, "{\"mode\":\"%s\",\"phase\":%u}",
                     k_mode_title_zh[st->mode], (unsigned)st->phase);
        }
        return true;
    }
    return false;
}

static void save_session(void *dst, const void *state)
{
    fortune_state_t *v = dst;
    size_t off = offsetof(fortune_state_t, cache);
    size_t next = off + sizeof(v->cache);
    memcpy(dst, state, off);
    v->flick = (mp_flick_t){0};
    memcpy((uint8_t *)dst + next, (const uint8_t *)state + next, sizeof(*v) - next);
    v->dragging_scroll = v->drag_moved = false;
}

static void restore_session(void *state, const void *src)
{
    fortune_state_t *v = state;
    fm_cache_t *cache = v->cache;
    memcpy(state, src, sizeof(*v));
    v->cache = cache;
}

const mp_app_desc_t mp_app_ear = {
    .id = MP_APP_EAR,
    .slug = "fortune",
    .name_zh = "每日灵签",
    .name_en = "Fortune",
    .icon = MP_ICO_EAR,
    .page = 3,
    .slot = 5,
    .flags = MP_APP_FLAG_NEEDS_IMU,
    .save_session = save_session,
    .restore_session = restore_session,
    .state_size = sizeof(fortune_state_t),
    .on_enter = fortune_enter,
    .on_exit = fortune_exit,
    .on_input = fortune_input,
    .on_tick = fortune_tick,
    .on_render = fortune_render,
    .on_back = fortune_back,
    .on_mcp_cmd = fortune_mcp_cmd,
};
