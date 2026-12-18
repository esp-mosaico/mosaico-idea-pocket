// SPDX-License-Identifier: Apache-2.0
/* Shared 480px viewport for the models extracted from s31-3d-gallery. */
#ifdef ESP_PLATFORM
#ifndef LOG_LOCAL_LEVEL
#define LOG_LOCAL_LEVEL ESP_LOG_INFO
#endif
#include "esp_log.h"
#include "esp_timer.h"
#endif
#include "scene.h"
#include "scene_dither.h"
#include "mp_theme.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { NONE, BACK, MINUS, FIT, PLUS, TAB0, TAB1, TAB2 };
enum { ZOOM_X = 252, ZOOM_W = 66, ZOOM_Y = 12, ZOOM_H = 44, SAMPLES = 8 };

static mp_scene_camera_t home_camera(bool car)
{
    return car ? (mp_scene_camera_t){-.71f, .255f, 1.f} : (mp_scene_camera_t){-.73f, .53f, 1.f};
}

void mp_scene_invalidate(mp_scene_t *s)
{
    s->dirty = true;
    s->patch = (mp_rect_t){0};
    s->refining = false;
    s->samples = 0;
    s->idle_ms = 0;
}

void mp_scene_reset_view(mp_scene_t *s)
{
    s->camera = home_camera(s->car);
    mp_scene_invalidate(s);
}

void mp_scene_open(mp_scene_t *s, bool car)
{
    *s = (mp_scene_t){.camera = home_camera(car), .sx = -1, .sy = -1, .car = car, .dirty = true};
    s->mesh = mesh_create(car);
    if (!s->mesh) return;
    /* The model stays interactive even if there is no space for still refinement. */
    s->image = mesh_alloc(STAGE_W * STAGE_H * sizeof(*s->image));
    if (s->image) s->sum = mesh_alloc(STAGE_W * STAGE_H * sizeof(*s->sum));
    mesh_begin_view(s->mesh, car, s->camera.yaw, s->camera.pitch, 1.f, 0, 0);
}

void mp_scene_close(mp_scene_t *s)
{
    mesh_destroy(s->mesh);
    free(s->image);
    free(s->sum);
    *s = (mp_scene_t){0};
}

void mp_scene_tick(mp_scene_t *s, uint32_t ms)
{
    if (!s->sum || s->dirty || s->dragging || s->pinching || s->samples == SAMPLES) return;
    if (s->idle_ms < 120) s->idle_ms += ms > 120 ? 120 : ms;
    if (s->idle_ms >= 120) s->refining = true;
}

mp_box_t mp_scene_tab_box(int index)
{
    return (mp_box_t){MP_TAB_BAR_X + index * 150, MP_TAB_BAR_Y, 140, MP_TAB_BAR_H};
}

static int hit(const mp_scene_t *s, int x, int y)
{
    if (mp_ui_hit_back(x, y)) return BACK;
    if (y < 64 && x >= ZOOM_X && x < ZOOM_X + 3 * ZOOM_W)
        return MINUS + (x - ZOOM_X) / ZOOM_W;
    if (!s->car) {
        for (int i = 0; i < 3; ++i)
            if (mp_box_hit(mp_scene_tab_box(i), x, y)) return TAB0 + i;
        return NONE;
    }
    int tab = mp_ui_hit_bottom_tabs(x, y, 3);
    return tab < 0 ? NONE : TAB0 + tab;
}

int mp_scene_pressed_tab(const mp_scene_t *s)
{
    return s->pressed >= TAB0 ? s->pressed - TAB0 : -1;
}

void mp_scene_orbit(mp_scene_t *s, int x, int y)
{
    if (!s->moved) return;
    float yaw = remainderf(s->yaw0 + (x - s->sx) * .0115f, 6.2831853f);
    float pitch = mp_clampf(s->pitch0 - (y - s->sy) * .009f,
                            s->car ? .08f : -1.42f, s->car ? 1.18f : 1.42f);
    if (yaw == s->camera.yaw && pitch == s->camera.pitch) return;
    s->camera.yaw = yaw;
    s->camera.pitch = pitch;
    mp_scene_invalidate(s);
}

static void zoom(mp_scene_t *s, float value)
{
    float next = mp_clampf(value, SCENE_MIN_ZOOM, SCENE_MAX_ZOOM);
    if (next == s->camera.zoom) return;
    s->camera.zoom = next;
    mp_scene_invalidate(s);
}

mp_scene_action_t mp_scene_input(mp_scene_t *s, mp_ctx_t *ctx, const mp_input_evt_t *ev)
{
    int x = ev->x, y = ev->y;
    switch (ev->type) {
    case MP_INP_PINCH_BEGIN:
    case MP_INP_CANCEL:
        s->pinching = ev->type == MP_INP_PINCH_BEGIN;
        s->sx = s->sy = -1;
        s->pressed = NONE;
        s->dragging = false;
        s->zoom0 = s->camera.zoom;
        return SCENE_CANCEL;
    case MP_INP_PINCH_UPDATE:
        if (s->pinching) zoom(s, s->zoom0 * (ev->scale_q16 / 65536.f));
        break;
    case MP_INP_PINCH_END:
        s->pinching = false;
        break;
    case MP_INP_DOWN:
        s->sx = x;
        s->sy = y;
        s->moved = false;
        s->pressed = hit(s, x, y);
        s->dragging = s->mesh && y >= 64 && y < STAGE_Y + STAGE_H;
        if (s->dragging) {
            s->yaw0 = s->camera.yaw;
            s->pitch0 = s->camera.pitch;
            return SCENE_DOWN;
        }
        break;
    case MP_INP_MOVE:
    case MP_INP_UP: {
        bool up = ev->type == MP_INP_UP;
        int dx = x - s->sx, dy = y - s->sy;
        if (dx * dx + dy * dy >= 49) s->moved = true;
        if (s->dragging) {
            if (up) s->dragging = false;
            return up ? SCENE_UP : SCENE_MOVE;
        }
        int key = s->pressed;
        if (key != hit(s, x, y)) key = NONE;
        s->pressed = up ? NONE : key;
        if (!up || key <= BACK || !s->mesh) break;
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        if (key >= TAB0) return (mp_scene_action_t)(SCENE_FIRST + key - TAB0);
        if (key == FIT) mp_scene_reset_view(s);
        else zoom(s, s->camera.zoom + (key == MINUS ? -.15f : .15f));
        break;
    }
    case MP_INP_LONG_PRESS:
        if (s->dragging && !s->moved) return SCENE_HOLD;
        break;
    case MP_INP_TAP:
    case MP_INP_DOUBLE_TAP:
        if (hit(s, x, y) == BACK && hit(s, s->sx, s->sy) == BACK) ctx->go_home(ctx);
        break;
    default: break;
    }
    return SCENE_NONE;
}

/* One subpixel sample per idle frame. Publish only complete 4x and 8x images.
 * RGB565 channel sums use disjoint lanes, including three bits of headroom. */
static void refine(mp_scene_t *s, uint16_t *pixels, const int box[4])
{
    unsigned n = ++s->samples;
    unsigned shift = n == 4 ? 2 : 3;
    for (int y = box[1]; y < box[3]; ++y) {
        for (int x = box[0]; x < box[2]; ++x) {
            int i = y * STAGE_W + x;
            uint32_t p = pixels[i];
            uint32_t sum = (p & 31u) | ((p & 0x7e0u) << 4) | ((p & 0xf800u) << 8);
            if (n > 1) sum += s->sum[i];
            s->sum[i] = sum;
            if (n == 4 || n == SAMPLES) {
                sum = (sum + (n >> 1) * ((1u << 19) | (1u << 9) | 1u)) >> shift;
                s->image[i] = (sum & 31u) | ((sum >> 4) & 0x7e0u) | ((sum >> 8) & 0xf800u);
            }
        }
    }
}

static void draw_stage(mp_scene_t *s, uint16_t *pixels, const void *state, mp_scene_model_fn draw)
{
    static const int8_t jitter[SAMPLES][2] = {
        {-12,-4}, {4,-12}, {12,4}, {-4,12}, {-15,5}, {7,-1}, {13,11}, {-5,-15}
    };
    if (s->dirty || !s->image || s->refining) {
        float dx = 0.f, dy = 0.f;
        if (s->refining) {
            dx = jitter[s->samples][0] / 32.f;
            dy = jitter[s->samples][1] / 32.f;
        }
        mesh_t *m = s->mesh;
        mesh_set_edge_aa(m, !s->refining);
        mesh_set_dither_phase(m, s->refining ? (int)s->samples : -1);
        int *r = s->bounds;
        int patch[] = {s->patch.x0, s->patch.y0, s->patch.x1, s->patch.y1};
        bool local = !s->refining && s->image && patch[2] > patch[0] && patch[3] > patch[1];
        if (!local || !mesh_rebuild_tail(m, state)) {
            mesh_begin_view(m, s->car, s->camera.yaw, s->camera.pitch, s->camera.zoom, dx, dy);
            draw(m, state);
        }
        if (local) {
            /* Rasterize the changed geometry with the usual depth and AA halo.
             * The clean image never contains the shell overlay or edge fades. */
            r = patch;
        } else if (!s->refining) {
            int b[4];
            mesh_bounds(m, b);
            for (int i = 0; i < 4; ++i)
                b[i] = mp_clampi(b[i] + (i < 2 ? -2 : 2), 0, i & 1 ? STAGE_H : STAGE_W);
            mesh_restore_bg(m, s->image ? s->image : pixels, s->image ? r : NULL, b);
            memcpy(r, b, sizeof(b));
        }
        uint16_t *dst = (s->refining || !s->image) ? pixels : s->image;
        mesh_draw(m, r[0], r[1], r[2] - r[0], r[3] - r[1],
                  dst + r[1] * STAGE_W + r[0], STAGE_W);
        s->dirty = false;
        s->patch = (mp_rect_t){0};
        if (!s->image) return;
        /* All jitter samples must cover the same box as the original view. */
        if (s->refining) refine(s, pixels, r);
        s->refining = false;
    }

}

#ifdef ESP_PLATFORM
/* Count freshly rasterized gesture frames only. Idle copies and jittered
 * refinement samples are excluded. Log once, after the gesture ends. */
static void measure_motion(mp_scene_t *s)
{
    bool active = s->pinching || (s->dragging && s->moved);
    if (s->motion.frames && (!active || s->motion.pinch != s->pinching)) {
        uint32_t span = s->motion.last_us - s->motion.first_us;
        if (s->motion.pinch || span >= 250000u) {
            ESP_LOGI("mp_perf", "model=%s gesture=%s frames=%u span_us=%u gap_max_us=%u zoom_start=%u zoom_min=%u zoom_max=%u zoom_end=%u",
                     s->car ? "supercar" : "cube", s->motion.pinch ? "pinch" : "drag",
                     (unsigned)s->motion.frames, (unsigned)span, (unsigned)s->motion.max_gap_us,
                     s->motion.start_pct, s->motion.min_pct, s->motion.max_pct,
                     (unsigned)(s->camera.zoom * 100.f + .5f));
        }
        s->motion.frames = 0;
    }
    if (!active || !s->dirty) return;
    uint32_t now = (uint32_t)esp_timer_get_time();
    unsigned pct = (unsigned)(s->camera.zoom * 100.f + .5f);
    if (!s->motion.frames) {
        s->motion.first_us = now;
        s->motion.max_gap_us = 0;
        s->motion.pinch = s->pinching;
        s->motion.start_pct = s->pinching ? (unsigned)(s->zoom0 * 100.f + .5f) : pct;
        s->motion.min_pct = s->motion.max_pct = s->motion.start_pct;
    } else {
        uint32_t gap = now - s->motion.last_us;
        if (gap > s->motion.max_gap_us) s->motion.max_gap_us = gap;
    }
    if (pct < s->motion.min_pct) s->motion.min_pct = pct;
    if (pct > s->motion.max_pct) s->motion.max_pct = pct;
    s->motion.last_us = now;
    ++s->motion.frames;
}
#endif

/* The static controls, the two fades and the 3D canvas occupy disjoint
 * rows. During motion borrow the idle jitter accumulator for the controls.
 * Always publish every row, even if the Shell drew a notification, conversation
 * overlay or preview over the preceding frame. */
enum {
    HEADER = 60, FOOTER = 357, FADE = 12,
    CENTER = HEADER + FADE, END = FOOTER - FADE,
    ROW_BYTES = STAGE_W * sizeof(uint16_t)
};
_Static_assert(MP_LCD_H * ROW_BYTES <= STAGE_W * STAGE_H * sizeof(uint32_t),
               "Temporary control cache exceeds the idle accumulator");

static void draw_header(mp_scene_t *s, mp_canvas_t *fb, const char *title)
{
    mp_icon_chevron_left(fb, 42, 34, 22, s->pressed == BACK ? MP_C_ORANGE : MP_C_TEXT);
    mp_ui_label(fb, (mp_box_t){76, 4, 170, 60}, MP_TYPE_LABEL, MP_ALIGN_LEFT, title, MP_C_TEXT);
    mp_gfx_fill_round_rect(fb, ZOOM_X, ZOOM_Y, ZOOM_W * 3, ZOOM_H, ZOOM_H / 2, MP_C_CARD);
    mp_gfx_stroke_round_rect(fb, ZOOM_X, ZOOM_Y, ZOOM_W * 3, ZOOM_H, ZOOM_H / 2, 1,
                             MP_C_GRAY5, MP_BORDER_FLOAT_A);
    if (s->pressed >= MINUS && s->pressed <= PLUS)
        mp_gfx_fill_round_rect(fb, ZOOM_X + ZOOM_W * (s->pressed - MINUS), ZOOM_Y, ZOOM_W,
                               ZOOM_H, ZOOM_H / 2, MP_C_GRAY5);
    char scale[10];
    snprintf(scale, sizeof(scale), "%d%%", (int)(s->camera.zoom * 100.f + .5f));
    mp_ui_label(fb, (mp_box_t){ZOOM_X + ZOOM_W, ZOOM_Y, ZOOM_W, ZOOM_H},
                MP_FONT_SM, MP_ALIGN_CENTER, scale, MP_C_TEXT);
    for (int i = 0; i < 2; ++i) {
        int cx = ZOOM_X + ZOOM_W / 2 + 2 * i * ZOOM_W;
        bool off = i ? s->camera.zoom >= SCENE_MAX_ZOOM : s->camera.zoom <= SCENE_MIN_ZOOM;
        uint16_t ink = off ? MP_C_GRAY5 : MP_C_ORANGE;
        mp_gfx_line(fb, cx - 8, 34, cx + 8, 34, 2.6f, ink, 255);
        if (i) mp_gfx_line(fb, cx, 26, cx, 42, 2.6f, ink, 255);
    }
}

static void draw_footer(mp_scene_t *s, mp_canvas_t *fb, const mp_scene_controls_t *controls)
{
    if (s->car) {
        mp_ui_bottom_tabs(fb, controls->labels, 3, controls->active);
    } else {
        int pressed = mp_scene_pressed_tab(s);
        for (int i = 0; i < 3; ++i)
            mp_ui_action(fb, mp_scene_tab_box(i), controls->labels[i], controls->styles[i], i == pressed);
    }
}

static bool same_controls(const mp_scene_controls_t *a, const mp_scene_controls_t *b)
{
    if (a->active != b->active) return false;
    for (int i = 0; i < 3; ++i)
        if (a->labels[i] != b->labels[i] || a->styles[i] != b->styles[i]) return false;
    return true;
}

static void copy_rows(void *dst, const void *src, int first, int end)
{
    memcpy((uint8_t *)dst + first * ROW_BYTES, (const uint8_t *)src + first * ROW_BYTES,
           (size_t)(end - first) * ROW_BYTES);
}

static void copy_rect(uint16_t *dst, const uint16_t *src, int x0, int y0, int x1, int y1)
{
    if (x0 >= x1 || y0 >= y1) return;
    if (x0 == 0 && x1 == STAGE_W) {
        copy_rows(dst, src, y0, y1);
        return;
    }
    size_t row_bytes = (size_t)(x1 - x0) * sizeof(uint16_t);
    for (int y = y0; y < y1; ++y)
        memcpy(dst + y * STAGE_W + x0, src + y * STAGE_W + x0, row_bytes);
}

static bool draw_view(mp_scene_t *s, mp_canvas_t *fb, const void *state,
                      mp_scene_model_fn draw, bool cache, bool keep)
{
    uint16_t *pixels = fb->pixels + STAGE_Y * STAGE_W;
    bool was_dirty = s->dirty;
    bool had_patch = was_dirty && s->patch.x1 > s->patch.x0 && s->patch.y1 > s->patch.y0;
    mp_rect_t patch = s->patch;
    int old_b[4];
    memcpy(old_b, s->bounds, sizeof(old_b));
    bool edges = (s->ui.edges && cache) || (keep && !was_dirty);
    if (s->dirty) {
        /* Both exposed pixels of the old model and the incoming shape can
         * change a fade. A mouth patch is bounded independently of the body. */
        if (s->patch.y1 > s->patch.y0) {
            if (s->patch.y0 < CENTER-STAGE_Y || s->patch.y1 > END-STAGE_Y)
                edges = false;
        } else {
            if (s->bounds[1] < CENTER-STAGE_Y || s->bounds[3] > END-STAGE_Y)
                edges = false;
        }
    }
    bool full = s->dirty && s->patch.y1 <= s->patch.y0;
    draw_stage(s, pixels, state, draw);
    if (full && (s->bounds[1] < CENTER-STAGE_Y || s->bounds[3] > END-STAGE_Y)) edges = false;
    bool changed = !keep;
    if (s->image) {
        if (keep) {
            if (was_dirty) {
                int ux0, uy0, ux1, uy1;
                if (had_patch) {
                    ux0 = patch.x0; uy0 = patch.y0; ux1 = patch.x1; uy1 = patch.y1;
                } else {
                    ux0 = STAGE_W; uy0 = STAGE_H; ux1 = 0; uy1 = 0;
                    if (old_b[2] > old_b[0] && old_b[3] > old_b[1]) {
                        ux0 = old_b[0]; uy0 = old_b[1]; ux1 = old_b[2]; uy1 = old_b[3];
                    }
                    if (s->bounds[2] > s->bounds[0] && s->bounds[3] > s->bounds[1]) {
                        if (s->bounds[0] < ux0) ux0 = s->bounds[0];
                        if (s->bounds[1] < uy0) uy0 = s->bounds[1];
                        if (s->bounds[2] > ux1) ux1 = s->bounds[2];
                        if (s->bounds[3] > uy1) uy1 = s->bounds[3];
                    }
                }
                ux0 = mp_clampi(ux0, 0, STAGE_W);
                ux1 = mp_clampi(ux1, 0, STAGE_W);
                uy0 = mp_clampi(uy0, CENTER - STAGE_Y, END - STAGE_Y);
                uy1 = mp_clampi(uy1, CENTER - STAGE_Y, END - STAGE_Y);
                if (ux0 < ux1 && uy0 < uy1) {
                    copy_rect(pixels, s->image, ux0, uy0, ux1, uy1);
                    mp_canvas_mark_dirty(fb, ux0, uy0 + STAGE_Y, ux1 - ux0, uy1 - uy0);
                    changed = true;
                }
            }
        } else {
            /* Do not stream the 35 rows hidden by the two opaque panels. */
            if (cache) copy_rows(pixels,s->image,CENTER-STAGE_Y,END-STAGE_Y);
            else copy_rows(pixels,s->image,0,STAGE_H);
        }
    } else {
        changed = true;
    }
    if (edges) {
        if (!keep) {
            copy_rows(fb->pixels,s->sum,HEADER,CENTER);
            copy_rows(fb->pixels,s->sum,END,FOOTER);
        }
    } else {
        const uint16_t *src = s->image ? s->image : pixels;
        for (int i=0; i<FADE; ++i) {
            int top = (HEADER+i-STAGE_Y)*STAGE_W, bottom = (FOOTER-1-i-STAGE_Y)*STAGE_W;
            for (int x=0; x<STAGE_W; ++x) {
                pixels[top+x] = scene_dim565(src[top+x],16+20*i,scene_noise_at(x,i+23));
                pixels[bottom+x] = scene_dim565(src[bottom+x],16+20*i,scene_noise_at(x,40-i));
            }
        }
        if (cache) {
            copy_rows(s->sum,fb->pixels,HEADER,CENTER);
            copy_rows(s->sum,fb->pixels,END,FOOTER);
        }
        if (keep) {
            mp_canvas_mark_dirty(fb, 0, HEADER, STAGE_W, FADE);
            mp_canvas_mark_dirty(fb, 0, END, STAGE_W, FADE);
            changed = true;
        }
    }
    s->ui.edges = cache;
    return changed;
}

void mp_scene_render(mp_scene_t *s, mp_canvas_t *fb, const void *state, mp_scene_model_fn draw,
                     const char *title, const char *hint, bool en, const mp_scene_controls_t *controls)
{
    if (fb->width != STAGE_W || fb->height < MP_LCD_H) return;
    if (!s->mesh) {
        mp_canvas_clear(fb, MP_C_BG);
        mp_ui_label(fb, (mp_box_t){32, 152, 416, 124}, MP_FONT_BODY, MP_ALIGN_CENTER,
                    en ? "Low memory. Reopen this app." : "内存不足，请重新打开应用", MP_C_TEXT);
        draw_header(s,fb,title);
        draw_footer(s,fb,controls);
        s->ui.fb_synced = false;
        return;
    }
#ifdef ESP_PLATFORM
    measure_motion(s);
#endif
    bool unclipped = !fb->clip.x0 && !fb->clip.y0 && fb->clip.x1 == STAGE_W && fb->clip.y1 >= MP_LCD_H;
    bool cache = s->sum && !s->samples && !s->refining && unclipped;
    bool keep = unclipped && !s->refining && fb->preserved && s->ui.fb_synced && s->image != NULL;
#ifdef MP_UI_INSPECT
    cache = false; /* Design review records every label and action call. */
    keep = false;
#endif
    if (!cache) s->ui.header = s->ui.footer = s->ui.edges = false;
    bool changed = draw_view(s,fb,state,draw,cache,keep);
    if (!keep) mp_canvas_mark_dirty(fb,0,0,STAGE_W,MP_LCD_H);
    bool same_press = s->ui.pressed == s->pressed;
    s->ui.pressed = s->pressed;
    bool same_hdr = same_press && s->ui.zoom == s->camera.zoom && !strcmp(title,s->ui.title);
    if (keep && s->ui.fb_header && same_hdr) {
        /* Preserved framebuffer already carries the exact header pixels. */
    } else if (cache && s->ui.header && same_hdr) {
        copy_rows(fb->pixels,s->sum,0,HEADER);
        s->ui.fb_header = unclipped;
    } else {
        mp_gfx_fill_rect(fb,0,0,STAGE_W,HEADER,MP_C_BG);
        draw_header(s,fb,title);
        changed = true;
        bool fits = unclipped && strlen(title) < sizeof(s->ui.title);
        s->ui.fb_header = fits;
        s->ui.header = cache && fits;
        if (fits) {
            strcpy(s->ui.title,title);
            s->ui.zoom = s->camera.zoom;
            if (s->ui.header) copy_rows(s->sum,fb->pixels,0,HEADER);
        }
    }
    bool same_ftr = same_press && same_controls(controls,&s->ui.controls) && !strcmp(hint,s->ui.hint);
    if (keep && s->ui.fb_footer && same_ftr) {
        /* Preserved framebuffer already carries the exact footer pixels. */
    } else if (cache && s->ui.footer && same_ftr) {
        copy_rows(fb->pixels,s->sum,FOOTER,MP_LCD_H);
        s->ui.fb_footer = unclipped;
    } else {
        mp_gfx_fill_rect(fb,0,FOOTER,STAGE_W,MP_LCD_H-FOOTER,MP_C_BG);
        mp_ui_label(fb,(mp_box_t){16,358,448,30},MP_FONT_SM,MP_ALIGN_CENTER,hint,MP_C_TEXT_TER);
        draw_footer(s,fb,controls);
        changed = true;
        bool fits = unclipped && strlen(hint) < sizeof(s->ui.hint);
        s->ui.fb_footer = fits;
        s->ui.footer = cache && fits;
        if (fits) {
            strcpy(s->ui.hint,hint);
            s->ui.controls = *controls;
            if (s->ui.footer) copy_rows(s->sum,fb->pixels,FOOTER,MP_LCD_H);
        }
    }
    s->ui.fb_synced = (s->image != NULL) && unclipped;
    if (!changed && !fb->dirty_valid) fb->no_change = true;
}
