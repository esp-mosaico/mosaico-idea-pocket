// SPDX-License-Identifier: Apache-2.0
#include "app_private.h"
#include "mp_compact_ui.h"
#include "mp_font.h"
#include "mp_gfx.h"
#include "mp_icons.h"
#include "mp_ui.h"

#include <stdio.h>
#include <string.h>

#define NT_PI_F         3.14159265f
#define NT_TWO_PI_F     6.28318531f
#define NT_DEG2RAD_F    0.0174532925f
#define NT_RAD2DEG_F    57.2957795f

#define NT_DIAL_CX      ((float)NT_DIAL_CENTER_X)
#define NT_DIAL_CY      ((float)NT_DIAL_CENTER_Y)
#define NT_DIAL_TRACK_R 111.0f

#define NT_RGB_ORANGE   MP_RGB_ORANGE /* 0xFF4C01u */
#define NT_RGB_CYAN     0x26D8FFu
#define NT_RGB_MINT     0x5CE8C8u
#define NT_RGB_EMERALD  0x22C55Eu
#define NT_RGB_AMBER    0xF59E0Bu
#define NT_RGB_RED      0xEF4444u

#define NT_C_BG         MP_C_BG
#define NT_C_MATTE      mp_rgb565(0x11151Au)
#define NT_C_RULE       mp_rgb565(0x28323Bu)
#define NT_C_LABEL      mp_rgb565(0x7E8E9Cu)
#define NT_C_DIM        mp_rgb565(0x647482u)
#define NT_C_SILVER     mp_rgb565(0x8C9AA6u)
#define NT_C_ORANGE     MP_C_ORANGE
#define NT_C_CYAN       mp_rgb565(NT_RGB_CYAN)
#define NT_C_EMERALD    mp_rgb565(NT_RGB_EMERALD)
#define NT_C_AMBER      mp_rgb565(NT_RGB_AMBER)
#define NT_C_RED        mp_rgb565(NT_RGB_RED)

static inline float nt_fracf(float x)
{
    return x - (float)mp_ifloorf(x);
}

static bool nt_is_busy(mp_nt_state_t s)
{
    return s == MP_NT_PROBING || s == MP_NT_DOWNLOAD || s == MP_NT_UPLOAD;
}

/* Piecewise scale across 0, 2, 5, 10, 25, 50, 100 Mbps -> 0..1 (45 deg per stop) */
static float nt_kbps_to_norm(float kbps)
{
    if (!(kbps > 0.0f)) return 0.0f;
    static const float k_knots[7] = {
        0.0f, 2000.0f, 5000.0f, 10000.0f, 25000.0f, 50000.0f, 100000.0f
    };
    if (kbps >= k_knots[6]) return 1.0f;
    for (int i = 0; i < 6; ++i) {
        if (kbps <= k_knots[i + 1]) {
            float seg = (kbps - k_knots[i]) / (k_knots[i + 1] - k_knots[i]);
            return ((float)i + seg) * (1.0f / 6.0f);
        }
    }
    return 1.0f;
}

static uint32_t nt_lerp_rgb888(uint32_t a, uint32_t b, uint8_t t)
{
    uint32_t inv = 255u - (uint32_t)t;
    uint32_t ra = ((a >> 16) & 0xFFu) * inv + ((b >> 16) & 0xFFu) * t + 128u;
    uint32_t ga = ((a >> 8) & 0xFFu) * inv + ((b >> 8) & 0xFFu) * t + 128u;
    uint32_t ba = (a & 0xFFu) * inv + (b & 0xFFu) * t + 128u;
    uint32_t r = (ra + (ra >> 8)) >> 8;
    uint32_t g = (ga + (ga >> 8)) >> 8;
    uint32_t bl = (ba + (ba >> 8)) >> 8;
    return (r << 16) | (g << 8) | bl;
}

static uint32_t nt_arc_tip_rgb(float u)
{
    u = mp_clampf(u, 0.0f, 1.0f);
    if (u < 0.50f) {
        uint8_t t = (uint8_t)(u * 2.0f * 255.0f + 0.5f);
        return nt_lerp_rgb888(0x00B0F8u, 0x68E8D8u, t);
    }
    if (u < 0.82f) {
        uint8_t t = (uint8_t)(((u - 0.50f) / 0.32f) * 255.0f + 0.5f);
        return nt_lerp_rgb888(0x68E8D8u, 0xF8A450u, t);
    }
    uint8_t t = (uint8_t)(((u - 0.82f) / 0.18f) * 255.0f + 0.5f);
    return nt_lerp_rgb888(0xF8A450u, 0xF85810u, t);
}

static uint32_t nt_spark_rgb(float u)
{
    u = mp_clampf(u, 0.0f, 1.0f);
    if (u < 0.5f) {
        uint8_t t = (uint8_t)(u * 2.0f * 255.0f + 0.5f);
        return nt_lerp_rgb888(NT_RGB_CYAN, NT_RGB_MINT, t);
    }
    uint8_t t = (uint8_t)((u - 0.5f) * 2.0f * 255.0f + 0.5f);
    return nt_lerp_rgb888(NT_RGB_MINT, 0xFF6B2Bu, t);
}

static int nt_rssi_bars4(const mp_sensors_t *s)
{
    if (!s || !s->wifi_online) return 0;
    int8_t r = s->wifi_rssi;
    if (r == 0 || r >= -60) return 4;
    if (r >= -70) return 3;
    if (r >= -80) return 2;
    return 1;
}

static int nt_rssi_bars5(const mp_sensors_t *s)
{
    if (!s || !s->wifi_online) return 0;
    int8_t r = s->wifi_rssi;
    if (r == 0) return 4;
    if (r >= -55) return 5;
    if (r >= -65) return 4;
    if (r >= -75) return 3;
    if (r >= -85) return 2;
    return 1;
}

static void nt_fmt_disp_mbps(uint32_t kbps, bool valid, char *out, size_t cap)
{
    if (!valid) {
        snprintf(out, cap, "--.-");
        return;
    }
    uint32_t tenths = (kbps + 50u) / 100u;
    if (kbps > 0u && tenths == 0u) tenths = 1u;
    if (tenths >= 1000u) {
        uint32_t whole = (kbps + 500u) / 1000u;
        snprintf(out, cap, "%lu", (unsigned long)whole);
    } else {
        snprintf(out, cap, "%lu.%lu",
                 (unsigned long)(tenths / 10u),
                 (unsigned long)(tenths % 10u));
    }
}

static void nt_fmt_rate_card(uint32_t kbps, char *out, size_t cap)
{
    if (kbps == 0u) {
        snprintf(out, cap, "--");
    } else if (kbps >= 100000u) {
        snprintf(out, cap, "%luM", (unsigned long)((kbps + 500u) / 1000u));
    } else if (kbps >= 1000u) {
        uint32_t tenths = (kbps + 50u) / 100u;
        snprintf(out, cap, "%lu.%luM",
                 (unsigned long)(tenths / 10u),
                 (unsigned long)(tenths % 10u));
    } else {
        snprintf(out, cap, "%luK", (unsigned long)kbps);
    }
}

static uint16_t nt_probe_dot_color(const mp_nt_snapshot_t *sp, unsigned i,
                                   float pulse, uint8_t *out_alpha)
{
    const mp_nt_probe_t *pr = &sp->probes[i];
    if (pr->ok) {
        if (out_alpha) *out_alpha = 255u;
        return NT_C_EMERALD;
    }
    if (sp->state == MP_NT_PROBING) {
        if (out_alpha) *out_alpha = (uint8_t)(120.0f + pulse * 135.0f);
        return NT_C_AMBER;
    }
    if (sp->state == MP_NT_DONE || sp->state == MP_NT_ERROR || sp->state == MP_NT_OFFLINE) {
        if (out_alpha) *out_alpha = 255u;
        return NT_C_RED;
    }
    if (out_alpha) *out_alpha = 180u;
    return NT_C_DIM;
}

/* Crisp procedural 3-arc Wi-Fi emblem with smooth breathing when online */
static void nt_draw_wifi_emblem(mp_canvas_t *fb, float cx, float cy, float scale,
                                float phase, bool online, uint16_t col)
{
    static const float k_rad[3] = {5.4f, 9.6f, 13.8f};
    if (!online) {
        mp_gfx_fill_circle(fb, cx, cy, 1.9f * scale, col, 175u);
        for (int i = 0; i < 3; ++i) {
            mp_gfx_arc(fb, cx, cy, k_rad[i] * scale, 1.8f * scale,
                       -45.0f, 90.0f, col, 85u);
        }
        mp_gfx_line(fb, cx - 8.0f * scale, cy - 12.0f * scale,
                    cx + 8.0f * scale, cy + 2.0f * scale, 1.8f * scale, col, 200u);
        return;
    }

    float s0 = 0.5f + 0.5f * mp_sinf(phase);
    mp_gfx_fill_circle(fb, cx, cy, 2.0f * scale, col, (uint8_t)(210.0f + s0 * 45.0f));
    for (int i = 0; i < 3; ++i) {
        float w = 0.5f + 0.5f * mp_sinf(phase - (float)(i + 1) * 0.90f);
        uint8_t a = (uint8_t)(190.0f + w * 65.0f);
        mp_gfx_arc(fb, cx, cy, k_rad[i] * scale, 1.85f * scale, -45.0f, 90.0f, col, a);
    }
}

/* Outward pulsing cyan highlight arcs along flanking Wi-Fi radiation waves during active testing */
static void nt_draw_bg_waves(const nt_state_t *st, mp_canvas_t *fb)
{
    if (!nt_is_busy(st->snap.state)) return;
    static const float k_radii[3] = {146.0f, 170.0f, 194.0f};
    for (int k = 0; k < 3; ++k) {
        float ph = nt_fracf(st->radar_phase - (float)k * 0.24f);
        float w = mp_sinf(ph * NT_PI_F);
        uint8_t alpha = (uint8_t)(14.0f + w * 50.0f);
        mp_gfx_arc(fb, NT_DIAL_CX, NT_DIAL_CY, k_radii[k], 2.0f,
                   238.0f, 64.0f, NT_C_CYAN, alpha);
        mp_gfx_arc(fb, NT_DIAL_CX, NT_DIAL_CY, k_radii[k], 2.0f,
                   58.0f, 64.0f, NT_C_CYAN, alpha);
    }
}

/* Angularly masked straight-alpha blit of pre-baked 296x296 Gaussian-bloom arc */
static void nt_blit_arc_masked(const nt_state_t *st, mp_canvas_t *fb, float u_fill)
{
    u_fill = mp_clampf(u_fill, 0.0f, 1.0f);
    if (u_fill <= 0.002f) return;

    if (!st->assets.arc_rgb565 || !st->assets.arc_alpha) {
        uint16_t fallback_col = mp_rgb565(nt_arc_tip_rgb(u_fill));
        mp_gfx_arc(fb, NT_DIAL_CX, NT_DIAL_CY, NT_DIAL_TRACK_R, 8.0f,
                   225.0f, u_fill * 270.0f, fallback_col, 255u);
        return;
    }

    const int dst_x0 = NT_DIAL_CENTER_X - (NT_ASSET_ARC_W / 2); /* 92 */
    const int dst_y0 = NT_DIAL_CENTER_Y - (NT_ASSET_ARC_H / 2); /* 72 */
    int x0 = mp_clampi(dst_x0, fb->clip.x0, fb->clip.x1);
    int y0 = mp_clampi(dst_y0, fb->clip.y0, fb->clip.y1);
    int x1 = mp_clampi(dst_x0 + NT_ASSET_ARC_W, fb->clip.x0, fb->clip.x1);
    int y1 = mp_clampi(dst_y0 + NT_ASSET_ARC_H, fb->clip.y0, fb->clip.y1);
    if (x0 >= x1 || y0 >= y1) return;

    const float half_w = (float)(NT_ASSET_ARC_W / 2);
    const float half_h = (float)(NT_ASSET_ARC_H / 2);
    const float inv_270 = 1.0f / 270.0f;
    const float inv_feather = 1.0f / 0.035f;
    const uint16_t *arc_rgb = st->assets.arc_rgb565;
    const uint8_t *arc_a = st->assets.arc_alpha;

    for (int py = y0; py < y1; ++py) {
        int sy = py - dst_y0;
        float dy = (float)sy + 0.5f - half_h;
        uint16_t *row = &fb->pixels[py * fb->width];
        const uint16_t *srgb_row = &arc_rgb[sy * NT_ASSET_ARC_W];
        const uint8_t *sa_row = &arc_a[sy * NT_ASSET_ARC_W];

        for (int px = x0; px < x1; ++px) {
            int sx = px - dst_x0;
            uint8_t raw_a = sa_row[sx];
            if (raw_a <= 2u) continue;

            float dx = (float)sx + 0.5f - half_w;
            float deg = mp_atan2f(dy, dx) * NT_RAD2DEG_F;
            if (deg < 90.0f) deg += 360.0f;

            float u;
            if (deg < 135.0f) {
                if (u_fill <= 0.02f) continue;
                u = 0.0f;
            } else if (deg > 405.0f) {
                if (u_fill <= 0.96f) continue;
                u = 1.0f;
            } else {
                u = (deg - 135.0f) * inv_270;
            }

            float mask = 1.0f;
            if (u > u_fill) {
                float over = u - u_fill;
                if (over >= 0.035f) continue;
                mask = 1.0f - over * inv_feather;
            }

            uint8_t eff_a = (uint8_t)((float)raw_a * mask + 0.5f);
            if (eff_a <= 2u) continue;
            row[px] = mp_blend565(row[px], srgb_row[sx], eff_a);
        }
    }
    mp_canvas_mark_dirty(fb, x0, y0, x1 - x0, y1 - y0);
}

/* Smooth cyan -> mint -> orange gradient area-filled throughput sparkline wave */
static void nt_draw_waveform(mp_canvas_t *fb, const mp_nt_snapshot_t *sp, float pulse_phase)
{
    const int sx = 144;
    const int sy = 308;
    const int sw = 192;
    const int sh = 34;
    const int x_start = sx + 2;
    const int x_end = sx + sw - 2;
    const int span_x = x_end - x_start;
    const int base_yi = sy + sh - 3;
    const float base_y = (float)base_yi;
    const float chart_h = 26.0f;

    mp_gfx_hline(fb, x_start, base_yi, span_x, mp_rgb565(0x1E2A34u), 185u);

    int cx0 = mp_clampi(x_start, fb->clip.x0, fb->clip.x1);
    int cx1 = mp_clampi(x_end + 1, fb->clip.x0, fb->clip.x1);
    int cy0 = mp_clampi(sy, fb->clip.y0, fb->clip.y1);
    int cy1 = mp_clampi(base_yi, fb->clip.y0, fb->clip.y1);

    if (sp->sample_count >= 2u) {
        uint32_t n = sp->sample_count;
        if (n > MP_NT_SAMPLES_MAX) n = MP_NT_SAMPLES_MAX;
        uint32_t max_v = 200u;
        for (uint32_t i = 0u; i < n; ++i) {
            if (sp->samples[i] > max_v) max_v = sp->samples[i];
        }
        float inv_max = 1.0f / (float)max_v;

        for (int ix = cx0; ix < cx1; ++ix) {
            float u_x = (float)(ix - x_start) / (float)span_x;
            float pos = u_x * (float)(n - 1u);
            uint32_t i0 = (uint32_t)mp_clampi(mp_ifloorf(pos), 0, (int)(n - 1u));
            uint32_t i1 = (i0 + 1u < n) ? (i0 + 1u) : i0;
            float frac = pos - (float)i0;
            float val = (float)sp->samples[i0] + ((float)sp->samples[i1] - (float)sp->samples[i0]) * frac;
            float u = mp_clampf(val * inv_max, 0.0f, 1.0f);
            float fy_top = base_y - u * chart_h;
            int iy_top = mp_clampi(mp_iceilf(fy_top), cy0, cy1);
            int h_col = base_yi - iy_top;
            if (h_col <= 0) continue;

            uint32_t col_rgb = nt_spark_rgb(u_x);
            uint16_t col_top = mp_lerp_rgb(col_rgb, 0xFFFFFFu, 28u);
            uint16_t col_bot = mp_rgb565(col_rgb);
            for (int py = iy_top; py < cy1; ++py) {
                float t = (float)(py - iy_top) / (float)(h_col > 1 ? h_col : 1);
                uint8_t a = (uint8_t)(72.0f * (1.0f - t));
                if (a <= 3u) continue;
                uint16_t gc = (t < 0.35f) ? col_top : col_bot;
                uint16_t *p = &fb->pixels[py * fb->width + ix];
                *p = mp_blend565(*p, gc, a);
            }
        }
        mp_canvas_mark_dirty(fb, x_start, sy, span_x + 2, sh);

        float px = 0.0f, py = 0.0f;
        for (uint32_t i = 0u; i < n; ++i) {
            float u_x = (float)i / (float)(n - 1u);
            float x = (float)x_start + u_x * (float)span_x;
            float u = mp_clampf((float)sp->samples[i] * inv_max, 0.0f, 1.0f);
            float y = base_y - u * chart_h;
            if (i > 0u) {
                float u_mid = ((float)i - 0.5f) / (float)(n - 1u);
                uint32_t seg_rgb = nt_spark_rgb(u_mid);
                uint16_t seg_col = mp_rgb565(seg_rgb);
                uint16_t hi_col = mp_lerp_rgb(seg_rgb, 0xFFFFFFu, 60u);
                mp_gfx_line(fb, px, py, x, y, 4.2f, seg_col, 48u);
                mp_gfx_line(fb, px, py, x, y, 2.0f, hi_col, 245u);
            }
            if (i + 1u == n) {
                uint16_t end_col = mp_rgb565(nt_spark_rgb(1.0f));
                mp_gfx_fill_circle(fb, x, y, 4.4f, end_col, 95u);
                mp_gfx_fill_circle(fb, x, y, 2.1f, MP_C_WHITE, 255u);
            }
            px = x;
            py = y;
        }
        return;
    }

    /* Subtle low-amplitude cyan idle / probing wave with soft vertical gradient fill */
    float amp_scale = (sp->state == MP_NT_PROBING) ? 0.36f : 0.24f;
    for (int ix = cx0; ix < cx1; ++ix) {
        float u_x = (float)(ix - x_start) / (float)span_x;
        float env = mp_sinf(u_x * NT_PI_F);
        float w = 0.5f + 0.5f * mp_sinf(u_x * 9.0f - pulse_phase * 1.45f);
        float val_u = env * (0.14f + amp_scale * w);
        float fy_top = base_y - val_u * chart_h;
        int iy_top = mp_clampi(mp_iceilf(fy_top), cy0, cy1);
        int h_col = base_yi - iy_top;
        if (h_col <= 0) continue;

        uint16_t gc = mp_rgb565(nt_lerp_rgb888(NT_RGB_CYAN, NT_RGB_MINT,
                                               (uint8_t)(u_x * 255.0f + 0.5f)));
        for (int py = iy_top; py < cy1; ++py) {
            float t = (float)(py - iy_top) / (float)(h_col > 1 ? h_col : 1);
            uint8_t a = (uint8_t)(52.0f * (1.0f - t));
            if (a <= 3u) continue;
            uint16_t *p = &fb->pixels[py * fb->width + ix];
            *p = mp_blend565(*p, gc, a);
        }
    }
    mp_canvas_mark_dirty(fb, x_start, sy, span_x + 2, sh);

    const int segs = 24;
    float px = 0.0f, py = 0.0f;
    for (int i = 0; i <= segs; ++i) {
        float u_x = (float)i / (float)segs;
        float env = mp_sinf(u_x * NT_PI_F);
        float w = 0.5f + 0.5f * mp_sinf(u_x * 9.0f - pulse_phase * 1.45f);
        float val_u = env * (0.14f + amp_scale * w);
        float x = (float)x_start + u_x * (float)span_x;
        float y = base_y - val_u * chart_h;
        if (i > 0) {
            uint16_t sc = mp_rgb565(nt_lerp_rgb888(NT_RGB_CYAN, NT_RGB_MINT,
                                                   (uint8_t)(u_x * 255.0f + 0.5f)));
            mp_gfx_line(fb, px, py, x, y, 2.0f, sc, 185u);
        }
        px = x;
        py = y;
    }
}

static void nt_draw_speedometer(mp_ctx_t *ctx, const nt_state_t *st, mp_canvas_t *fb)
{
    bool en = ctx && ctx->lang_en;
    const mp_nt_snapshot_t *sp = &st->snap;
    bool busy = nt_is_busy(sp->state);
    bool probing = (sp->state == MP_NT_PROBING);
    bool offline_or_err = (sp->state == MP_NT_OFFLINE || sp->state == MP_NT_ERROR);
    bool idle_fresh = (sp->state == MP_NT_IDLE && st->prefs.last_down_kbps == 0u);

    float show_kbps = 0.0f;
    if (sp->state == MP_NT_DOWNLOAD || sp->state == MP_NT_UPLOAD) {
        show_kbps = st->disp_kbps;
    } else if (sp->state == MP_NT_DONE) {
        show_kbps = (st->disp_kbps > 0.5f) ? st->disp_kbps : (float)sp->down_kbps;
    } else if (sp->state == MP_NT_IDLE && st->prefs.last_down_kbps > 0u) {
        show_kbps = (st->disp_kbps > 0.5f) ? st->disp_kbps : (float)st->prefs.last_down_kbps;
    }

    float u_fill;
    if (idle_fresh) {
        u_fill = 0.10f + 0.04f * mp_sinf(st->pulse_phase);
    } else if (probing) {
        u_fill = 0.16f + 0.05f * mp_sinf(st->pulse_phase);
    } else if (offline_or_err) {
        u_fill = 0.0f;
    } else {
        u_fill = nt_kbps_to_norm(show_kbps);
    }
    u_fill = mp_clampf(u_fill, 0.0f, 1.0f);

    /* 1. Unlit precision dark bezel outer rim & unlit dark track */
    mp_gfx_arc(fb, NT_DIAL_CX, NT_DIAL_CY, 124.0f, 1.2f, 225.0f, 270.0f,
               mp_rgb565(0x1D2730u), 235u);
    mp_gfx_arc(fb, NT_DIAL_CX, NT_DIAL_CY, NT_DIAL_TRACK_R, 8.0f, 225.0f, 270.0f,
               mp_rgb565(0x162028u), 245u);

    /* 2. Precision radial ticks (48 steps -> major ticks aligned at 45-deg stops 0, 2, 5, 10, 25, 50) */
    for (int i = 0; i <= 48; ++i) {
        float u = (float)i * (1.0f / 48.0f);
        float rad = (135.0f + u * 270.0f) * NT_DEG2RAD_F;
        float ca = mp_cosf(rad);
        float sa = mp_sinf(rad);
        bool major = (i % 8 == 0 && i <= 40);
        bool lit = (u_fill > 0.005f) && (u <= u_fill + 0.005f);

        float r_in = major ? 97.0f : 100.0f;
        float r_out = major ? 106.0f : 105.0f;
        float tw = major ? 1.8f : 1.1f;
        uint16_t tcol;
        uint8_t ta;
        if (lit) {
            uint32_t tip_rgb = nt_arc_tip_rgb(u);
            tcol = major ? MP_C_WHITE : mp_lerp_rgb(0x506270u, tip_rgb, 175u);
            ta = major ? 245u : 210u;
        } else {
            tcol = major ? mp_rgb565(0x506270u) : mp_rgb565(0x32404Cu);
            ta = major ? 225u : 185u;
        }
        mp_gfx_line(fb, NT_DIAL_CX + ca * r_in, NT_DIAL_CY + sa * r_in,
                    NT_DIAL_CX + ca * r_out, NT_DIAL_CY + sa * r_out, tw, tcol, ta);
    }

    /* 3. Inner tabular scale labels 0, 2, 5, 10 (12:00), 25, 50 (3:00) at r=84; 360..405 is overdrive tail */
    static const char *const k_scale_lbl[6] = {"0", "2", "5", "10", "25", "50"};
    int sm_lh = mp_font_line_height(MP_FONT_SM);
    for (int k = 0; k < 6; ++k) {
        float u = (float)k * (1.0f / 6.0f);
        float rad = (135.0f + u * 270.0f) * NT_DEG2RAD_F;
        int lx = (int)(NT_DIAL_CX + mp_cosf(rad) * 84.0f + 0.5f);
        int ly = (int)(NT_DIAL_CY + mp_sinf(rad) * 84.0f + 0.5f);
        int lw = mp_font_measure(MP_FONT_SM, k_scale_lbl[k]);
        bool reached = !idle_fresh && !probing && !offline_or_err && (u_fill >= u - 0.01f);
        uint16_t lcol = reached ? MP_C_WHITE : mp_rgb565(0x788996u);
        mp_font_draw(fb, MP_FONT_SM, lx - lw / 2, ly - sm_lh / 2, k_scale_lbl[k], lcol, 240u);
    }

    /* 4. Pre-baked Gaussian-bloom arc sprite masked smoothly to u_fill */
    nt_blit_arc_masked(st, fb, u_fill);

    /* 5. Warm concentric inner trail arcs + physical glowing speedometer needle (active / done / last run only) */
    if (!offline_or_err && !idle_fresh && !probing && u_fill > 0.01f) {
        uint32_t tip_rgb = nt_arc_tip_rgb(u_fill);
        uint16_t tip_col = mp_rgb565(tip_rgb);

        float u_trail0 = mp_clampf(u_fill - 0.14f, 0.0f, 1.0f);
        float sweep_trail = (u_fill - u_trail0) * 270.0f;
        if (sweep_trail > 0.5f) {
            float start_trail = 225.0f + u_trail0 * 270.0f;
            mp_gfx_arc(fb, NT_DIAL_CX, NT_DIAL_CY, 70.0f, 2.0f,
                       start_trail, sweep_trail, tip_col, 55u);
            mp_gfx_arc(fb, NT_DIAL_CX, NT_DIAL_CY, 58.0f, 1.6f,
                       start_trail, sweep_trail, tip_col, 32u);
        }

        float nrad = (135.0f + u_fill * 270.0f) * NT_DEG2RAD_F;
        float ca = mp_cosf(nrad);
        float sa = mp_sinf(nrad);
        float bx = NT_DIAL_CX + ca * 56.0f;
        float by = NT_DIAL_CY + sa * 56.0f;
        float mx = NT_DIAL_CX + ca * 90.0f;
        float my = NT_DIAL_CY + sa * 90.0f;
        float tx = NT_DIAL_CX + ca * 115.0f;
        float ty = NT_DIAL_CY + sa * 115.0f;
        float kx = NT_DIAL_CX + ca * NT_DIAL_TRACK_R;
        float ky = NT_DIAL_CY + sa * NT_DIAL_TRACK_R;

        mp_gfx_line(fb, bx, by, tx, ty, 5.5f, tip_col, 85u);
        mp_gfx_line(fb, bx, by, mx, my, 2.8f, MP_C_WHITE, 250u);
        mp_gfx_line(fb, mx, my, tx, ty, 1.9f, MP_C_WHITE, 250u);
        mp_gfx_fill_circle(fb, kx, ky, 8.5f, tip_col, 90u);
        mp_gfx_fill_circle(fb, kx, ky, 4.2f, MP_C_WHITE, 250u);
    }

    /* 6. Center Speed Readout (cx=240, unobstructed inside 0..50 inner scale ring) */
    bool has_speed = (sp->state == MP_NT_DOWNLOAD || sp->state == MP_NT_UPLOAD ||
                      sp->state == MP_NT_DONE ||
                      (sp->state == MP_NT_IDLE && st->prefs.last_down_kbps > 0u));
    uint32_t disp_u = (show_kbps >= 0.0f) ? (uint32_t)(show_kbps + 0.5f) : 0u;
    char big[16];
    if (idle_fresh) {
        snprintf(big, sizeof(big), "0.0");
    } else {
        nt_fmt_disp_mbps(disp_u, has_speed, big, sizeof(big));
    }

    mp_font_id_t df = MP_FONT_DISP_48;
    int dy = 166;
    if (mp_font_measure(MP_FONT_DISP_48, big) > 132) {
        df = MP_FONT_LG;
        dy = 174;
    }
    uint16_t digit_col = has_speed ? MP_C_WHITE : mp_rgb565(0x7B8C9Au);
    mp_font_draw_aligned(fb, df, 174, dy, 132, MP_ALIGN_CENTER, big, digit_col, 255u);
    mp_font_draw_aligned(fb, MP_FONT_SM, 176, 222, 128, MP_ALIGN_CENTER,
                         "Mbps", mp_rgb565(0x96A6B4u), 255u);

    /* Sleek frosted status pill underneath at y=250 (>= 10px below Mbps, generous air above y=308) */
    const char *status_txt;
    uint16_t status_col;
    uint16_t rim_col;
    switch (sp->state) {
    case MP_NT_DOWNLOAD:
        status_txt = en ? "↓ Downloading" : "↓ 下载测速中";
        status_col = MP_C_WHITE;
        rim_col = NT_C_CYAN;
        break;
    case MP_NT_UPLOAD:
        status_txt = en ? "↑ Uploading" : "↑ 上传中";
        status_col = MP_C_WHITE;
        rim_col = NT_C_ORANGE;
        break;
    case MP_NT_PROBING:
        status_txt = en ? "Ping..." : "延迟测试";
        status_col = NT_C_AMBER;
        rim_col = NT_C_AMBER;
        break;
    case MP_NT_DONE:
        status_txt = en ? "Complete" : "测速完成";
        status_col = MP_C_WHITE;
        rim_col = NT_C_EMERALD;
        break;
    case MP_NT_OFFLINE:
        status_txt = en ? "Offline" : "未连接 Wi-Fi";
        status_col = NT_C_AMBER;
        rim_col = NT_C_AMBER;
        break;
    case MP_NT_ERROR:
        status_txt = en ? "Test Failed" : "测速异常";
        status_col = NT_C_RED;
        rim_col = NT_C_RED;
        break;
    default:
        if (st->prefs.last_down_kbps > 0u) {
            status_txt = en ? "Last Result" : "上次实测";
            status_col = mp_rgb565(0xB4E8F8u);
        } else {
            status_txt = en ? "Ready" : "点击测速";
            status_col = mp_rgb565(0xB4E8F8u);
        }
        rim_col = mp_rgb565(0x2B4958u);
        break;
    }

    bool dial_pressed = (!busy && st->pressed_id == NT_PRESS_GO);
    int stw = mp_font_measure(MP_FONT_SM, status_txt);
    int max_spw = idle_fresh ? 116 : 146;
    int spw = mp_clampi(stw + 22, 84, max_spw);
    int spx = 240 - spw / 2;
    int spy = 250;
    mp_gfx_fill_round_rect_a(fb, spx, spy, spw, 24, 12,
                             dial_pressed ? mp_rgb565(0x1E3240u) : mp_rgb565(0x142029u),
                             220u);
    mp_gfx_stroke_round_rect(fb, spx, spy, spw, 24, 12, 1,
                             dial_pressed ? NT_C_ORANGE : rim_col,
                             dial_pressed ? 240u : 180u);
    mp_ui_label(fb, (mp_box_t){spx + 6, spy, spw - 12, 24},
                MP_FONT_SM, MP_ALIGN_CENTER, status_txt,
                dial_pressed ? MP_C_WHITE : status_col);

    /* 7. Gradient area-filled sparkline wave in lower jaw (y=308..342) */
    nt_draw_waveform(fb, sp, st->pulse_phase);
}

static void nt_draw_cta_pill(mp_canvas_t *fb, mp_box_t box, const char *label,
                             mp_font_id_t font, bool danger, bool pressed)
{
    if (pressed) {
        box.x += 1;
        box.y += 1;
        box.w -= 2;
        box.h -= 2;
    }
    int r = box.h / 2;
    uint16_t glow_col = danger ? NT_C_RED : NT_C_ORANGE;
    mp_gfx_fill_round_rect_a(fb, box.x - 2, box.y + 3, box.w + 4, box.h + 2, r + 1,
                             glow_col, pressed ? 72u : 46u);

    uint32_t top_rgb = danger ? (pressed ? 0xD92B25u : 0xEF4444u)
                              : (pressed ? 0xD94508u : 0xFF5810u);
    uint32_t bot_rgb = danger ? (pressed ? 0x991B1Bu : 0xB91C1Cu)
                              : (pressed ? 0xB82E00u : 0xE03D00u);
    mp_gfx_fill_vgrad_round_rect(fb, box.x, box.y, box.w, box.h, r, top_rgb, bot_rgb);
    mp_gfx_hline(fb, box.x + r, box.y + 1, box.w - r * 2,
                 MP_C_WHITE, pressed ? 45u : 85u);
    mp_ui_label(fb, (mp_box_t){box.x + 10, box.y, box.w - 20, box.h},
                font, MP_ALIGN_CENTER, label, MP_C_WHITE);
}

static void nt_render_main(mp_ctx_t *ctx, const nt_state_t *st, mp_canvas_t *fb)
{
    bool en = ctx && ctx->lang_en;
    const mp_sensors_t *sen = ctx ? ctx->sensors : NULL;
    bool online = sen && sen->wifi_online;
    const mp_nt_snapshot_t *sp = &st->snap;
    bool busy = nt_is_busy(sp->state);

    /* 0. Subtle outward cyan radiation wave highlight during active test */
    nt_draw_bg_waves(st, fb);

    /* 1. Top Bar (y=0..46) */
    mp_icon_chevron_left(fb, 34, 24, 20, MP_C_TEXT);
    mp_ui_header_title(fb, en ? "Net Speed" : "网络测速", 24, true);

    const char *pname = mp_nettest_preset_name(st->prefs.preset, true);
    bool preset_pressed = (!busy && st->pressed_id == NT_PRESS_PRESET);
    mp_box_t cap = {330, 10, 126, 28};
    if (preset_pressed) {
        cap.x += 1; cap.y += 1; cap.w -= 2; cap.h -= 2;
    }
    mp_gfx_fill_round_rect_a(fb, cap.x, cap.y, cap.w, cap.h, 14,
                             preset_pressed ? mp_rgb565(0x1C2732u) : mp_rgb565(0x131B22u), 225u);
    mp_gfx_stroke_round_rect(fb, cap.x, cap.y, cap.w, cap.h, 14, 1,
                             preset_pressed ? NT_C_ORANGE : mp_rgb565(0x2B4958u),
                             preset_pressed ? 240u : (busy ? 110u : 195u));

    uint16_t preset_col = busy ? mp_rgb565(0x506270u)
                               : (preset_pressed ? MP_C_WHITE : mp_rgb565(0xB8C8D6u));
    int sm_lh = mp_font_line_height(MP_FONT_SM);
    mp_font_draw_ellipsized(fb, MP_FONT_SM, cap.x + 8, cap.y + (cap.h - sm_lh) / 2,
                            cap.w - 26, MP_ALIGN_CENTER, pname, preset_col);
    float tri_x = (float)(cap.x + cap.w - 13);
    float tri_y = (float)(cap.y + cap.h / 2 - 2);
    mp_gfx_fill_tri(fb, tri_x - 3.5f, tri_y, tri_x + 3.5f, tri_y, tri_x, tri_y + 4.5f,
                    preset_pressed ? NT_C_ORANGE : preset_col, busy ? 140u : 235u);

    /* 2. Frosted Glass Wi-Fi RF Status Pill (x=28, y=50, w=424, h=38, r=19) */
    mp_gfx_fill_round_rect_a(fb, 28, 50, 424, 38, 19, mp_rgb565(0x111920u), 225u);
    mp_gfx_stroke_round_rect(fb, 28, 50, 424, 38, 19, 1, mp_rgb565(0x2B4958u), 175u);

    int bars4 = nt_rssi_bars4(sen);
    int8_t rssi = online ? sen->wifi_rssi : 0;
    uint16_t vivid_cyan = mp_rgb565(0x2CE0FFu);
    uint16_t wifi_col = online ? vivid_cyan : NT_C_DIM;
    nt_draw_wifi_emblem(fb, 52.0f, 74.5f, 0.90f, st->pulse_phase, online, wifi_col);

    char ssid_line[64];
    if (online && sen->wifi_ssid[0]) {
        snprintf(ssid_line, sizeof(ssid_line), "Wi-Fi · %s", sen->wifi_ssid);
    } else if (online) {
        snprintf(ssid_line, sizeof(ssid_line), "%s", en ? "Wi-Fi · Ready" : "Wi-Fi · 已连接");
    } else {
        snprintf(ssid_line, sizeof(ssid_line), "%s", en ? "Offline" : "未连接 Wi-Fi");
    }
    mp_font_draw_ellipsized(fb, MP_FONT_SM, 74, 69 - sm_lh / 2, 224, MP_ALIGN_LEFT,
                            ssid_line, online ? MP_C_WHITE : NT_C_SILVER);

    for (int b = 0; b < 4; ++b) {
        int bh = 5 + b * 3;
        int bx = 326 + b * 6;
        int by = 76 - bh;
        uint16_t bc = (b < bars4) ? vivid_cyan : mp_rgb565(0x243340u);
        mp_gfx_fill_round_rect(fb, bx, by, 3, bh, 1, bc);
    }

    char s_rssi_num[12];
    const char *s_rssi_unit = " dBm";
    if (online && rssi < 0) {
        snprintf(s_rssi_num, sizeof(s_rssi_num), "%d", (int)rssi);
    } else {
        snprintf(s_rssi_num, sizeof(s_rssi_num), "--");
    }
    int unit_w = mp_font_measure(MP_FONT_SM, s_rssi_unit);
    int num_w = mp_font_measure(MP_FONT_SM, s_rssi_num);
    int unit_x = 436 - unit_w;
    int num_x = unit_x - num_w;
    int rf_ty = 69 - sm_lh / 2;
    mp_font_draw(fb, MP_FONT_SM, num_x, rf_ty, s_rssi_num,
                 online ? MP_C_WHITE : NT_C_DIM, 255u);
    mp_font_draw(fb, MP_FONT_SM, unit_x, rf_ty, s_rssi_unit,
                 online ? mp_rgb565(0x8EA0AEu) : NT_C_DIM, 255u);

    /* 3. Photorealistic 270-deg Watch Bezel + Pre-Baked Bloom Arc Speedometer */
    nt_draw_speedometer(ctx, st, fb);

    /* 4. Bottom Frosted 3-Column Telemetry Card (x=28, y=354, w=424, h=54, r=16) */
    uint16_t rtt = (sp->state == MP_NT_IDLE && sp->rtt_ms == 0u) ? st->prefs.last_rtt_ms : sp->rtt_ms;
    uint32_t dn = (sp->state == MP_NT_IDLE && sp->down_kbps == 0u) ? st->prefs.last_down_kbps : sp->down_kbps;
    uint32_t up = (sp->state == MP_NT_IDLE && sp->up_kbps == 0u) ? st->prefs.last_up_kbps : sp->up_kbps;

    char s_rtt[20], s_dn[20], s_up[20];
    if (rtt) snprintf(s_rtt, sizeof(s_rtt), "%u ms", (unsigned)rtt);
    else snprintf(s_rtt, sizeof(s_rtt), "--");
    nt_fmt_rate_card(dn, s_dn, sizeof(s_dn));
    if (sp->state == MP_NT_DONE && !sp->up_supported) snprintf(s_up, sizeof(s_up), "N/A");
    else nt_fmt_rate_card(up, s_up, sizeof(s_up));

    bool strip_pressed = (st->pressed_id == NT_PRESS_STRIP);
    mp_gfx_fill_round_rect_a(fb, 28, 354, 424, 54, 16, NT_C_MATTE, 230u);
    mp_gfx_stroke_round_rect(fb, 28, 354, 424, 54, 16, 1,
                             strip_pressed ? mp_rgb565(0x466378u) : NT_C_RULE,
                             strip_pressed ? 245u : 210u);
    mp_gfx_vline(fb, 169, 364, 34, NT_C_RULE, 190u);
    mp_gfx_vline(fb, 311, 364, 34, NT_C_RULE, 190u);

    const char *c_lbl[3] = {
        en ? "Ping" : "延迟",
        en ? "↓ Down" : "↓ 下载",
        en ? "↑ Up" : "↑ 上传",
    };
    const char *c_val[3] = {s_rtt, s_dn, s_up};
    const uint16_t c_lbl_col[3] = {
        (sp->state == MP_NT_PROBING) ? NT_C_AMBER : NT_C_LABEL,
        (sp->state == MP_NT_DOWNLOAD) ? mp_rgb565(0x2CD8FFu) : mp_rgb565(0x56A7C2u),
        (sp->state == MP_NT_UPLOAD) ? mp_rgb565(0xFF7A2Fu) : mp_rgb565(0xC27A56u),
    };
    const uint16_t c_val_col[3] = {
        rtt ? MP_C_WHITE : NT_C_DIM,
        dn ? mp_rgb565(0x2CD8FFu) : NT_C_DIM,
        (up && !(sp->state == MP_NT_DONE && !sp->up_supported)) ? mp_rgb565(0xFF7A2Fu) : NT_C_DIM,
    };
    static const int k_col_x[3] = {28, 169, 311};
    static const int k_col_w[3] = {141, 142, 141};
    for (int i = 0; i < 3; ++i) {
        mp_font_draw_aligned(fb, MP_FONT_SM, k_col_x[i] + 4, 359, k_col_w[i] - 8, MP_ALIGN_CENTER,
                             c_lbl[i], c_lbl_col[i], 255u);
        mp_font_draw_aligned(fb, MP_FONT_BODY, k_col_x[i] + 4, 379, k_col_w[i] - 8, MP_ALIGN_CENTER,
                             c_val[i], c_val_col[i], 255u);
    }

    /* 5. Bottom Action Row (y=418..460): Centered CTA dead-on x=240 + right Diag pill */
    const char *cta = busy ? (en ? "Stop" : "停止测速")
                           : ((sp->state == MP_NT_DONE) ? (en ? "Test Again" : "重新测速")
                                                        : (en ? "Start Test" : "开始测速"));
    nt_draw_cta_pill(fb, (mp_box_t){150, 418, 180, 42}, cta, MP_FONT_BODY,
                     busy, st->pressed_id == NT_PRESS_ACTION);

    bool diag_pressed = (st->pressed_id == NT_PRESS_DIAG_BTN);
    mp_box_t db = {340, 418, 108, 42};
    if (diag_pressed) {
        db.x += 1; db.y += 1; db.w -= 2; db.h -= 2;
    }
    mp_gfx_fill_round_rect_a(fb, db.x, db.y, db.w, db.h, db.h / 2,
                             diag_pressed ? mp_rgb565(0x1E2630u) : mp_rgb565(0x151B22u), 240u);
    mp_gfx_stroke_round_rect(fb, db.x, db.y, db.w, db.h, db.h / 2, 1,
                             diag_pressed ? NT_C_CYAN : mp_rgb565(0x303B46u),
                             diag_pressed ? 225u : 195u);

    float icx = (float)(db.x + 19);
    float icy = (float)(db.y + db.h / 2);
    mp_gfx_fill_circle(fb, icx, icy, 11.0f, mp_rgb565(0x1B2530u), 255u);
    mp_gfx_stroke_circle(fb, icx, icy, 11.0f, 1.0f,
                         diag_pressed ? NT_C_CYAN : mp_rgb565(0x354B5Cu), 220u);
    mp_gfx_line(fb, icx - 7.0f, icy, icx - 3.5f, icy, 1.4f, NT_C_CYAN, 235u);
    mp_gfx_line(fb, icx - 3.5f, icy, icx - 1.5f, icy - 4.0f, 1.4f, NT_C_CYAN, 250u);
    mp_gfx_line(fb, icx - 1.5f, icy - 4.0f, icx + 1.5f, icy + 4.0f, 1.4f, NT_C_CYAN, 250u);
    mp_gfx_line(fb, icx + 1.5f, icy + 4.0f, icx + 3.5f, icy - 2.0f, 1.4f, NT_C_CYAN, 250u);
    mp_gfx_line(fb, icx + 3.5f, icy - 2.0f, icx + 5.0f, icy, 1.4f, NT_C_CYAN, 235u);
    mp_gfx_line(fb, icx + 5.0f, icy, icx + 7.5f, icy, 1.4f, NT_C_CYAN, 235u);

    mp_ui_label(fb, (mp_box_t){db.x + 32, db.y, db.w - 40, db.h}, MP_FONT_SM, MP_ALIGN_CENTER,
                en ? "Diag" : "诊断", diag_pressed ? MP_C_WHITE : mp_rgb565(0xD4DCE4u));
}

static void nt_render_diagnostics(mp_ctx_t *ctx, const nt_state_t *st, mp_canvas_t *fb)
{
    bool en = ctx && ctx->lang_en;
    const mp_nt_snapshot_t *sp = &st->snap;
    bool busy = nt_is_busy(sp->state);
    float pulse = 0.5f + 0.5f * mp_sinf(st->pulse_phase);

    /* 0. Top Header Matching Speedometer (frosted capsule at {368, 10, 88, 28}) */
    mp_icon_chevron_left(fb, 34, 24, 20, MP_C_TEXT);
    mp_ui_header_title(fb, en ? "Node Diagnostics" : "连通与节点诊断", 24, true);

    bool run_pressed = (st->pressed_id == NT_PRESS_DIAG_RUN);
    mp_box_t rcap = {368, 10, 88, 28};
    if (run_pressed) {
        rcap.x += 1; rcap.y += 1; rcap.w -= 2; rcap.h -= 2;
    }
    uint16_t r_rim = run_pressed ? (busy ? NT_C_RED : NT_C_ORANGE)
                                 : (busy ? NT_C_RED : mp_rgb565(0x2B4958u));
    uint8_t r_rim_a = run_pressed ? 240u : (busy ? 215u : 195u);
    mp_gfx_fill_round_rect_a(fb, rcap.x, rcap.y, rcap.w, rcap.h, 14,
                             run_pressed ? mp_rgb565(0x1C2732u) : mp_rgb565(0x131B22u), 225u);
    mp_gfx_stroke_round_rect(fb, rcap.x, rcap.y, rcap.w, rcap.h, 14, 1, r_rim, r_rim_a);

    const char *r_lbl = busy ? (en ? "Stop" : "停止") : (en ? "Test" : "重测");
    uint16_t r_col = run_pressed ? MP_C_WHITE
                                 : (busy ? MP_C_DANGER_TEXT : mp_rgb565(0xB8C8D6u));
    mp_ui_label(fb, (mp_box_t){rcap.x + 8, rcap.y, rcap.w - 16, rcap.h},
                MP_FONT_SM, MP_ALIGN_CENTER, r_lbl, r_col);
    mp_gfx_hline(fb, 36, 48, 408, mp_rgb565(0x2B4958u), 110u);

    /* 1. Frosted Teal-Rimmed Wi-Fi RF Telemetry Card (24, 58, 432, 96, r=18) */
    const mp_sensors_t *sen = ctx ? ctx->sensors : NULL;
    bool online = sen && sen->wifi_online;
    int bars = nt_rssi_bars5(sen);
    int8_t rssi = online ? sen->wifi_rssi : 0;
    uint16_t vivid_cyan = mp_rgb565(0x2CE0FFu);
    uint16_t wifi_col = online ? vivid_cyan : NT_C_DIM;
    uint16_t sig_col = !online ? NT_C_DIM
                       : ((bars >= 4) ? vivid_cyan : ((bars >= 3) ? NT_C_AMBER : NT_C_RED));

    mp_gfx_fill_round_rect_a(fb, 24, 58, 432, 96, 18, mp_rgb565(0x101820u), 230u);
    mp_gfx_hline(fb, 42, 59, 396, mp_rgb565(0xB4E8F8u), 42u);
    mp_gfx_stroke_round_rect(fb, 24, 58, 432, 96, 18, 1, mp_rgb565(0x2B4958u), 185u);

    nt_draw_wifi_emblem(fb, 48.0f, 88.0f, 0.92f, st->pulse_phase, online, wifi_col);
    const char *ssid = (online && sen->wifi_ssid[0]) ? sen->wifi_ssid
                       : (online ? "Wi-Fi" : (en ? "Wi-Fi Disconnected" : "未连接 Wi-Fi"));
    mp_font_draw_ellipsized(fb, MP_FONT_BODY, 72, 67, 224, MP_ALIGN_LEFT,
                            ssid, online ? MP_C_WHITE : NT_C_DIM);

    for (int b = 0; b < 5; ++b) {
        int bh = 5 + b * 3;
        int bx = 308 + b * 7;
        int by = 89 - bh;
        mp_gfx_fill_round_rect(fb, bx, by, 4, bh, 1,
                               (b < bars) ? sig_col : mp_rgb565(0x1D2B36u));
    }

    int rf_ty = 71;
    if (online && rssi < 0) {
        char s_num[12];
        const char *s_unit = " dBm";
        snprintf(s_num, sizeof(s_num), "%d", (int)rssi);
        int unit_w = mp_font_measure(MP_FONT_SM, s_unit);
        int num_w = mp_font_measure(MP_FONT_SM, s_num);
        int unit_x = 440 - unit_w;
        int num_x = unit_x - num_w;
        mp_font_draw(fb, MP_FONT_SM, num_x, rf_ty, s_num, MP_C_WHITE, 255u);
        mp_font_draw(fb, MP_FONT_SM, unit_x, rf_ty, s_unit, mp_rgb565(0x8EA0AEu), 255u);
    } else {
        const char *rf_s = online ? (en ? "Online" : "在线") : (en ? "Offline" : "离线");
        mp_font_draw_aligned(fb, MP_FONT_SM, 352, rf_ty, 88, MP_ALIGN_RIGHT,
                             rf_s, online ? MP_C_WHITE : NT_C_DIM, 255u);
    }

    mp_gfx_hline(fb, 40, 107, 400, mp_rgb565(0x243644u), 150u);

    char ip_line[48];
    if (online && sen->wifi_ipv4[0]) {
        snprintf(ip_line, sizeof(ip_line), "IP  %s", sen->wifi_ipv4);
    } else {
        snprintf(ip_line, sizeof(ip_line), "IP  --");
    }
    mp_font_draw_ellipsized(fb, MP_FONT_SM, 40, 119, 210, MP_ALIGN_LEFT,
                            ip_line, mp_rgb565(0x8EA0AEu));

    char node_line[48];
    snprintf(node_line, sizeof(node_line), "%s · %s",
             en ? "Node" : "节点", mp_nettest_preset_name(st->prefs.preset, true));
    int nw = mp_font_measure(MP_FONT_SM, node_line);
    int tag_w = mp_clampi(nw + 20, 84, 184);
    int tag_x = 440 - tag_w;
    int tag_y = 116;
    mp_gfx_fill_round_rect_a(fb, tag_x, tag_y, tag_w, 28, 10, mp_rgb565(0x26150Cu), 225u);
    mp_gfx_stroke_round_rect(fb, tag_x, tag_y, tag_w, 28, 10, 1, mp_rgb565(0x5A2E18u), 165u);
    mp_ui_label(fb, (mp_box_t){tag_x + 8, tag_y, tag_w - 16, 28},
                MP_FONT_SM, MP_ALIGN_CENTER, node_line, mp_rgb565(0xFF7A2Fu));

    /* 2. Section label */
    mp_font_draw(fb, MP_FONT_SM, 28, 162,
                 en ? "HTTPS ENDPOINT PROBES" : "HTTPS 节点连通探测",
                 mp_rgb565(0x8294A4u), 255u);
    unsigned ok_cnt = 0u;
    for (unsigned i = 0u; i < MP_NT_PROBES; ++i) {
        if (sp->probes[i].ok) ok_cnt++;
    }
    char sum[32];
    uint16_t sum_col = NT_C_DIM;
    if (sp->state == MP_NT_PROBING) {
        snprintf(sum, sizeof(sum), "%s", en ? "Probing..." : "探测中...");
        sum_col = NT_C_AMBER;
    } else if (ok_cnt > 0u) {
        snprintf(sum, sizeof(sum), en ? "%u/%u Reachable" : "%u/%u 可达",
                 ok_cnt, (unsigned)MP_NT_PROBES);
        sum_col = (ok_cnt == MP_NT_PROBES) ? NT_C_EMERALD : NT_C_AMBER;
    } else if (sp->state == MP_NT_DONE || sp->state == MP_NT_ERROR || sp->state == MP_NT_OFFLINE) {
        snprintf(sum, sizeof(sum), en ? "0/%u Reachable" : "0/%u 可达", (unsigned)MP_NT_PROBES);
        sum_col = NT_C_RED;
    } else {
        snprintf(sum, sizeof(sum), "%s", en ? "Standby" : "待探测");
    }
    mp_font_draw_aligned(fb, MP_FONT_SM, 260, 162, 192, MP_ALIGN_RIGHT, sum, sum_col, 255u);

    /* 3. Three Frosted Teal-Rimmed HTTPS Endpoint Cards (24, ry, 432, 58, r=15) */
    static const char *const k_def_zh[MP_NT_PROBES] = {
        "Open-Meteo 天气", "电台目录接口", "连通性检测"
    };
    static const char *const k_def_en[MP_NT_PROBES] = {
        "Open-Meteo Weather", "Radio Catalog", "Connectivity Check"
    };
    static const char *const k_hosts[MP_NT_PROBES] = {
        "api.open-meteo.com", "de1.api.radio-browser.info", "platform.hicloud.com"
    };

    for (unsigned i = 0u; i < MP_NT_PROBES; ++i) {
        int ry = 186 + (int)i * 62;
        const mp_nt_probe_t *pr = &sp->probes[i];
        uint8_t da = 255u;
        uint16_t dc = nt_probe_dot_color(sp, i, pulse, &da);

        uint16_t card_rim = mp_rgb565(0x263B48u);
        uint8_t card_rim_a = 175u;
        if (pr->ok) {
            card_rim = mp_rgb565(0x1F5A46u);
            card_rim_a = 205u;
        } else if (sp->state == MP_NT_PROBING) {
            card_rim = mp_rgb565(0x524020u);
            card_rim_a = 195u;
        } else if (sp->state == MP_NT_DONE || sp->state == MP_NT_ERROR || sp->state == MP_NT_OFFLINE) {
            card_rim = mp_rgb565(0x582428u);
            card_rim_a = 195u;
        }

        mp_gfx_fill_round_rect_a(fb, 24, ry, 432, 54, 15, mp_rgb565(0x101820u), 228u);
        mp_gfx_stroke_round_rect(fb, 24, ry, 432, 54, 15, 1, card_rim, card_rim_a);
        mp_gfx_fill_round_rect_a(fb, 30, ry + 11, 3, 32, 1, dc, da);

        if (pr->ok || sp->state == MP_NT_PROBING) {
            mp_gfx_fill_circle(fb, 46.0f, (float)(ry + 27), 8.0f, dc, (uint8_t)(da / 5u));
        }
        mp_gfx_fill_circle(fb, 46.0f, (float)(ry + 27), 3.8f, dc, da);

        const char *pn = en ? pr->label_en : pr->label_zh;
        if (!pn || !*pn) pn = en ? k_def_en[i] : k_def_zh[i];
        mp_font_draw_ellipsized(fb, MP_FONT_SM, 62, ry + 6, 246, MP_ALIGN_LEFT, pn, MP_C_WHITE);

        uint32_t vc_rgb = 0x647482u;
        uint16_t vc = NT_C_DIM;
        if (pr->ok) {
            if (pr->rtt_ms <= 120u) vc_rgb = 0x22C55Eu;
            else if (pr->rtt_ms <= 260u) vc_rgb = NT_RGB_AMBER;
            else vc_rgb = 0xFF6B2Bu;
            vc = mp_rgb565(vc_rgb);

            char pnum[12];
            const char *punit = " ms";
            snprintf(pnum, sizeof(pnum), "%u", (unsigned)pr->rtt_ms);
            int uw = mp_font_measure(MP_FONT_SM, punit);
            int nw_ms = mp_font_measure(MP_FONT_SM, pnum);
            int ux = 440 - uw;
            int nx = ux - nw_ms;
            mp_font_draw(fb, MP_FONT_SM, nx, ry + 6, pnum, MP_C_WHITE, 255u);
            mp_font_draw(fb, MP_FONT_SM, ux, ry + 6, punit, mp_rgb565(0x8EA0AEu), 255u);
        } else {
            char pv[24];
            if (sp->state == MP_NT_PROBING) {
                snprintf(pv, sizeof(pv), "%s", en ? "..." : "探测中");
                vc = NT_C_AMBER;
            } else if (sp->state == MP_NT_DONE || sp->state == MP_NT_ERROR || sp->state == MP_NT_OFFLINE) {
                snprintf(pv, sizeof(pv), "%s", en ? "Fail" : "不可达");
                vc = NT_C_RED;
            } else {
                snprintf(pv, sizeof(pv), "--");
            }
            mp_font_draw_aligned(fb, MP_FONT_SM, 320, ry + 6, 120, MP_ALIGN_RIGHT, pv, vc, 255u);
        }

        mp_font_draw_ellipsized(fb, MP_FONT_SM, 62, ry + 29, 224, MP_ALIGN_LEFT,
                                k_hosts[i], mp_rgb565(0x6A7C8Cu));

        const int bx = 296;
        const int by = ry + 37;
        const int bw = 144;
        mp_gfx_fill_round_rect(fb, bx, by, bw, 5, 2, mp_rgb565(0x16222Bu));
        if (pr->ok) {
            float frac = mp_clampf((float)pr->rtt_ms / 400.0f, 0.08f, 1.0f);
            int fw = mp_clampi((int)(frac * (float)bw + 0.5f), 10, bw);
            int gx0 = mp_clampi(bx, fb->clip.x0, fb->clip.x1);
            int gx1 = mp_clampi(bx + fw, fb->clip.x0, fb->clip.x1);
            int gy0 = mp_clampi(by, fb->clip.y0, fb->clip.y1);
            int gy1 = mp_clampi(by + 5, fb->clip.y0, fb->clip.y1);
            for (int px = gx0; px < gx1; ++px) {
                uint8_t t = (fw > 1) ? (uint8_t)(((px - bx) * 255) / (fw - 1)) : 255u;
                uint16_t gc = mp_lerp_rgb(NT_RGB_CYAN, vc_rgb, t);
                bool edge_x = (px == bx || px == bx + fw - 1);
                for (int py = gy0; py < gy1; ++py) {
                    if (edge_x && (py == by || py == by + 4)) continue;
                    fb->pixels[py * fb->width + px] = gc;
                }
            }
            mp_canvas_mark_dirty(fb, bx, by, fw, 5);
            mp_gfx_fill_circle(fb, (float)(bx + fw - 2), (float)by + 2.5f, 3.2f, vc, 215u);
        } else if (sp->state == MP_NT_PROBING) {
            float scan_u = nt_fracf(st->radar_phase + (float)i * 0.28f);
            float ping = 0.5f - 0.5f * mp_cosf(scan_u * NT_TWO_PI_F);
            int scan_w = 36;
            int sx = mp_clampi(bx + (int)(ping * (float)(bw - scan_w) + 0.5f),
                               bx, bx + bw - scan_w);
            mp_gfx_fill_round_rect_a(fb, sx, by, scan_w, 5, 2, NT_C_CYAN, 195u);
        }
    }

    /* 4. Caption + Bottom Action Button (k_nt_diag_bar = {48, 412, 384, 44}) */
    mp_font_draw_aligned(fb, MP_FONT_SM, 24, 385, 432, MP_ALIGN_CENTER,
                         en ? "Real ESP32-S31 Wi-Fi co-processor throughput"
                            : "测量板端 ESP32-S31 Wi-Fi 真实吞吐",
                         NT_C_SILVER, 220u);

    const char *diag_cta = busy ? (en ? "Stop Test" : "停止测速")
                                : ((sp->state == MP_NT_DONE) ? (en ? "Run Again" : "重新测速")
                                                             : (en ? "Start Test" : "开始测速"));
    nt_draw_cta_pill(fb, k_nt_diag_bar, diag_cta, MP_FONT_BODY,
                     busy, st->pressed_id == NT_PRESS_ACTION || st->pressed_id == NT_PRESS_DIAG_RUN);
}

void nettest_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb)
{
    nt_state_t *st = (nt_state_t *)state;
    if (!st || !fb || !fb->pixels) return;

    (void)nt_assets_ensure(&st->assets);
    if (st->assets.bg_rgb565) {
        if (fb->width == NT_ASSET_BG_W && fb->height == NT_ASSET_BG_H &&
            fb->clip.x0 == 0 && fb->clip.y0 == 0 &&
            fb->clip.x1 == NT_ASSET_BG_W && fb->clip.y1 == NT_ASSET_BG_H) {
            memcpy(fb->pixels, st->assets.bg_rgb565,
                   (size_t)NT_ASSET_BG_W * NT_ASSET_BG_H * sizeof(uint16_t));
            mp_canvas_mark_dirty(fb, 0, 0, MP_LCD_W, MP_LCD_H);
        } else {
            mp_gfx_blit_rgb565_fit(fb, 0, 0, MP_LCD_W, MP_LCD_H,
                                    st->assets.bg_rgb565, NT_ASSET_BG_W, NT_ASSET_BG_H);
        }
    } else {
        mp_canvas_clear(fb, NT_C_BG);
    }

    if (st->show_probes) {
        if (st->assets.bg_rgb565) mp_gfx_dim_rect(fb, 0, 0, MP_LCD_W, MP_LCD_H, 135u);
        nt_render_diagnostics(ctx, st, fb);
    } else {
        nt_render_main(ctx, st, fb);
    }
}
