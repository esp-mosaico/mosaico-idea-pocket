// SPDX-License-Identifier: Apache-2.0
/**
 * Page 1 Slot 2: Camera (Leica M Rangefinder x Vision Lab).
 *
 * 4 hardware-faithful modes (preserving legacy test/MCP tab indices):
 *   Tab 0: Photo  - Rangefinder bright-frame, live 16-bin histogram,
 *                   Laplacian focus peaking, optical EV scale, shutter wipe.
 *   Tab 1: Motion - hello-mosaico 3-Gaussian RGB mixture background subtraction,
 *                   IMU handheld motion gating, dynamic orange tracking boxes,
 *                   and armed Sentry auto-capture.
 *   Tab 2: Color  - Draggable/tappable eyedropper, live 4x circular pixel loupe,
 *                   RGB/HSV/WB colorimetry, perceptual ZH/EN design color names,
 *                   matching color-region brackets & 4-slot pinned palette.
 *   Tab 3: Vision - Real-time multi-object salient segmentation, geometric shape
 *                   & pattern classifier, sharpness/contrast/edge telemetry,
 *                   freeze-frame Vision Report & AI XiaoZhi handoff.
 *
 * Pure #000000 OLED chassis, pure float/integer math (zero double, zero %f),
 * strict R60 corner safety, zero chunky pill clutter.
 */
#include "mp_apps_decl.h"
#include "mp_compact_ui.h"
#include "mp_audio.h"
#include "mp_font.h"
#include "mp_hw_bridge.h"
#include "mp_camera_vision.h"
#include "mp_photo_save.h"
#include "mp_store.h"
#include "mp_theme.h"
#include "mp_tz.h"
#include "mp_ui.h"
#include "mp_vision_engine.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#endif

#ifndef ESP_PLATFORM
extern void mp_sim_camera_set_scene(uint8_t scene);
extern uint8_t mp_sim_camera_get_scene(void);
#endif

/* Palette tokens (Leica M Rangefinder + Braun Optical Instrument true-black OLED) */
#define CAM_C_BG            MP_C_BG                  /* #000000 pure OLED */
#define CAM_C_RULE          mp_rgb565(0x24262Au)     /* 1px hairline divider */
#define CAM_C_BEZEL         mp_rgb565(0x2D3037u)     /* anodized optical bezel */
#define CAM_C_MUTED         mp_rgb565(0x7A7E86u)     /* quiet inactive label */
#define CAM_C_RED           mp_rgb565(0xE8362Du)     /* Leica red / ARMED LED */
#define CAM_C_CHROME        mp_rgb565(0xD4D8DFu)     /* machined shutter ring */
#define CAM_C_CHROME_MID    mp_rgb565(0x8A8F99u)     /* machined chamfer ring */
#define CAM_C_IVORY         mp_rgb565(0xF2F0EAu)     /* Pantone specimen footer */
#define CAM_C_INK           mp_rgb565(0x111214u)     /* crisp ink on ivory */
#define CAM_C_CARD          mp_rgb565(0x101114u)     /* Braun instrument card */
#define CAM_C_BAR_R         mp_rgb565(0xE8362Du)     /* R channel */
#define CAM_C_BAR_G         mp_rgb565(0x63C270u)     /* G channel */
#define CAM_C_BAR_B         mp_rgb565(0x3B82F6u)     /* B channel */
#define CAM_C_AMBER         mp_rgb565(0xFDA711u)     /* motion heat / warning */

/* Geometry tokens (480x480 R60-safe layout) */
#define CAM_VF_X            18
#define CAM_VF_Y            50
#define CAM_VF_W            444
#define CAM_VF_H            306
#define CAM_COL_VF_H        176
#define CAM_VIS_VF_H        228
#define CAM_DECK_CY         398
#define CAM_SHUTTER_CX      240

#define CAM_FROZEN_W        160
#define CAM_FROZEN_H        120

typedef struct {
    mp_vis_engine_t vis;
    mp_vis_motion_result_t mot_res;
    mp_vis_scene_report_t vis_live;
    mp_vis_scene_report_t vis_frozen;
    mp_vis_color_result_t col_res;

    uint8_t tab;                  /* 0=Photo, 1=Motion, 2=Color, 3=Vision */
    bool flash_on;
    bool mirror_x;
    bool prev_hinge_front;
    bool sentry_armed;
    uint8_t sentry_sens;          /* 1=Low, 2=Mid, 3=High */
    bool vision_frozen;
    bool uniform_fallback;

    const uint16_t *last_frame;
    int last_fw, last_fh;
    uint32_t frame_seq;
    uint32_t last_vis_seq;
    uint32_t last_color_ms;
    bool color_regions_dirty;

    uint8_t hist16[16];
    uint8_t mean_luma;
    uint8_t focus_score;
    int8_t ev_x10;
    uint32_t shutter_start_ms;
    uint32_t shutter_end_ms;
    uint32_t sentry_alert_until_ms;
    uint32_t last_sentry_cap_ms;

    /* Tab 2 draggable eyedropper & 4-slot pinned palette */
    float pick_nx;
    float pick_ny;
    bool dragging_picker;
    bool picker_moved;
    bool inspect_pinned;
    uint8_t active_pin_slot;
    uint32_t pinned_rgb[4];
    uint8_t pinned_count;

    /* Tab 3 sharp 160x120 PSRAM frozen frame + real XiaoZhi Cloud Vision state */
    uint16_t *frozen_img;
    int frozen_src_fw, frozen_src_fh;
    bool frozen_mirror_x;
    bool frozen_thumb_valid;
    mp_vision_state_t ai_state;
    uint32_t ai_seq;
    uint32_t ai_started_ms;
    char ai_text[320];
#ifndef MP_UI_INSPECT
    bool rend_valid;
    uint8_t rend_tab;
    const uint16_t *rend_frame;
    int rend_fw, rend_fh;
    uint32_t rend_seq;
    bool rend_mirror;
    bool rend_flash;
    bool rend_uniform;
    bool rend_streaming;
    bool rend_shutter;
    bool rend_en;
    int rend_photos;
    uint8_t rend_focus;
    int8_t rend_ev;
#ifndef ESP_PLATFORM
    uint8_t rend_sim_scene;
#endif
#endif
} cam_state_t;

_Static_assert(sizeof(cam_state_t) <= MP_APP_STATE_ARENA_BYTES,
               "cam_state_t must fit MP_APP_STATE_ARENA_BYTES");

static void cam_reset_motion(cam_state_t *st)
{
    mp_vis_reset_motion(&st->vis);
    st->mot_res.status = MP_VIS_STATUS_LEARNING;
    st->mot_res.box_count = 0u;
    st->mot_res.motion_pct = 0.0f;
}

static bool cam_is_uniform_buffer(const uint16_t *frame, int fw, int fh)
{
    return mp_hw_camera_is_uniform(frame, fw, fh);
}

static void cam_set_color_from_rgb(cam_state_t *st, uint32_t rgb)
{
    uint8_t r = (uint8_t)((rgb >> 16u) & 0xFFu);
    uint8_t g = (uint8_t)((rgb >> 8u) & 0xFFu);
    uint8_t b = (uint8_t)(rgb & 0xFFu);
    st->col_res.rgb888 = rgb & 0xFFFFFFu;
    st->col_res.r = r;
    st->col_res.g = g;
    st->col_res.b = b;
    mp_vis_rgb_to_hsv_hsl(r, g, b, &st->col_res.h, &st->col_res.s, &st->col_res.v, &st->col_res.l);
    st->col_res.tone = mp_vis_classify_tone(r, g, b, &st->col_res.kelvin_est);
    uint16_t c565 = mp_rgb565(rgb);
    for (unsigned i = 0u; i < MP_VIS_LOUPE_N * MP_VIS_LOUPE_N; ++i) st->col_res.loupe[i] = c565;
    st->col_res.match_count = 0u;
}

static void cam_sync_pinned_from_store(mp_ctx_t *ctx, cam_state_t *st)
{
    if (!ctx || !ctx->store) return;
    int sw_n = (int)ctx->store->swatch_count;
    int start = (sw_n > 4) ? (sw_n - 4) : 0;
    st->pinned_count = 0u;
    for (int i = start; i < sw_n && st->pinned_count < 4u; ++i) {
        st->pinned_rgb[st->pinned_count++] = ctx->store->swatches[i].rgb888 & 0xFFFFFFu;
    }
}

static void cam_free_frozen_img(cam_state_t *st)
{
    if (!st) return;
    if (st->frozen_img) {
#ifdef ESP_PLATFORM
        heap_caps_free(st->frozen_img);
#else
        free(st->frozen_img);
#endif
        st->frozen_img = NULL;
    }
    st->frozen_thumb_valid = false;
}

static void cam_copy_frozen_thumb(cam_state_t *st, const uint16_t *frame, int fw, int fh)
{
    if (!frame || fw <= 0 || fh <= 0) {
        st->frozen_thumb_valid = false;
        return;
    }
    if (!st->frozen_img) {
        size_t bytes = (size_t)CAM_FROZEN_W * CAM_FROZEN_H * sizeof(uint16_t);
#ifdef ESP_PLATFORM
        st->frozen_img = (uint16_t *)heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
        st->frozen_img = (uint16_t *)malloc(bytes);
#endif
        if (!st->frozen_img) {
            st->frozen_thumb_valid = false;
            return;
        }
    }
    for (int y = 0; y < CAM_FROZEN_H; ++y) {
        int sy = (y * fh) / CAM_FROZEN_H;
        for (int x = 0; x < CAM_FROZEN_W; ++x) {
            int sx = (x * fw) / CAM_FROZEN_W;
            if (st->mirror_x) sx = (fw - 1) - sx;
            st->frozen_img[y * CAM_FROZEN_W + x] = frame[sy * fw + sx];
        }
    }
    st->frozen_src_fw = fw;
    st->frozen_src_fh = fh;
    st->frozen_mirror_x = st->mirror_x;
    st->frozen_thumb_valid = true;
}

static void cam_seed_initial_frame(mp_ctx_t *ctx, cam_state_t *st)
{
    if (!ctx || !ctx->camera_grab_frame) return;
    const uint16_t *frame = NULL;
    int fw = 0, fh = 0;
    uint32_t seq = 0u;
    if (!ctx->camera_grab_frame(ctx, &frame, &fw, &fh, &seq) || !frame || fw <= 0 || fh <= 0) {
        return;
    }
    st->last_frame = frame;
    st->last_fw = fw;
    st->last_fh = fh;
    st->frame_seq = seq;
    st->uniform_fallback = cam_is_uniform_buffer(frame, fw, fh);
    if (st->uniform_fallback) return;

    if (st->tab == 0u) {
        mp_vis_analyze_photometry(frame, (unsigned)fw, (unsigned)fh,
                                  st->hist16, &st->mean_luma, &st->focus_score, &st->ev_x10);
    } else if (st->tab == 1u) {
        mp_vis_process_motion(&st->vis, frame, (unsigned)fw, (unsigned)fh,
                              st->sentry_sens, 0u, ctx->now_ms, &st->mot_res);
    } else if (st->tab == 2u) {
        mp_vis_sample_color_and_regions(&st->vis, frame, (unsigned)fw, (unsigned)fh,
                                        st->pick_nx, st->pick_ny, st->mirror_x, &st->col_res);
        st->last_color_ms = ctx->now_ms;
        st->color_regions_dirty = false;
    } else {
        mp_vis_analyze_scene(&st->vis, frame, (unsigned)fw, (unsigned)fh,
                             ctx->now_ms, true, &st->vis_live);
    }
    st->last_vis_seq = seq;
}

static void cam_enter(mp_ctx_t *ctx, void *state, uint8_t tab)
{
    cam_state_t *st = (cam_state_t *)state;
    st->tab = (tab <= 3u) ? tab : 0u;
    st->sentry_sens = 2u;
    st->ev_x10 = 0;
    st->focus_score = 0u;
    st->pick_nx = 0.50f;
    st->pick_ny = 0.50f;
    st->uniform_fallback = true;
    st->ai_state = MP_VISION_IDLE;
    st->ai_seq = 0u;
    st->ai_started_ms = 0u;
    st->ai_text[0] = '\0';
    mp_vision_cancel();
    if (ctx && ctx->sensors) {
        st->prev_hinge_front = ctx->sensors->camera_front_facing;
        st->mirror_x = st->prev_hinge_front;
    }
    mp_vis_reset(&st->vis);
    cam_set_color_from_rgb(st, MP_RGB_ORANGE);
    cam_sync_pinned_from_store(ctx, st);
    cam_seed_initial_frame(ctx, st);
}

static void cam_exit(mp_ctx_t *ctx, void *state)
{
    cam_state_t *st = (cam_state_t *)state;
    if (st->flash_on && ctx->camera_set_flash) ctx->camera_set_flash(ctx, false);
    cam_free_frozen_img(st);
    mp_vision_cancel();
}

static uint16_t *cam_alloc_snap_buf(void)
{
    const size_t bytes = 240u * 180u * sizeof(uint16_t);
#ifdef ESP_PLATFORM
    return (uint16_t *)heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    return (uint16_t *)malloc(bytes);
#endif
}

static void cam_capture_now(mp_ctx_t *ctx, cam_state_t *st, bool is_sentry)
{
    if (mp_photo_save_full() || (mp_photo_save_pending() &&
        (is_sentry || (st->shutter_end_ms && ctx->now_ms - st->shutter_start_ms < 220u)))) {
        if (!is_sentry && ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Saving..." : "照片保存中");
        return;
    }
    uint16_t *snap = ctx->camera_grab_frame ? cam_alloc_snap_buf() : NULL;
    int fw = 0, fh = 0;
    uint32_t seq = 0u;
    if (!snap || !mp_hw_camera_copy_latest(ctx, snap, 240u * 180u, &fw, &fh, &seq)) {
        free(snap);
        if (ctx->toast) {
            const mp_sensors_t *s = ctx->sensors;
            if (s && s->camera_wrong_slot) {
                ctx->toast(ctx, ctx->lang_en ? "Use Left Slot" : "相机请插左侧插槽");
            } else if (s && s->camera_ready && !s->camera_streaming) {
                ctx->toast(ctx, ctx->lang_en ? "Starting Camera..." : "相机启动中...");
            } else {
                ctx->toast(ctx, ctx->lang_en ? "Insert Left Camera" : "请插入左侧相机模块");
            }
        }
        return;
    }
    if (cam_is_uniform_buffer(snap, fw, fh)) {
        free(snap);
        if (!is_sentry && ctx->toast) {
            ctx->toast(ctx, ctx->lang_en ? "Sensor calibrating..." : "画面曝光校准中，请稍候");
        }
        return;
    }
    bool started = mp_photo_save_start(ctx, snap, fw, fh, st->mirror_x, is_sentry);
    free(snap);
    if (!started) {
        if (!is_sentry && ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Save failed" : "照片保存失败");
        return;
    }
    st->shutter_start_ms = ctx->now_ms;
    st->shutter_end_ms = ctx->now_ms + 170u;
    mp_audio_sfx(ctx->audio, is_sentry ? MP_SFX_ALERT : MP_SFX_SHUTTER);
    if (ctx->haptic) ctx->haptic(ctx, is_sentry ? MP_HAPTIC_ALERT : MP_HAPTIC_CLICK);
    if (is_sentry) st->sentry_alert_until_ms = ctx->now_ms + 1200u;
}

static void cam_lock_swatch(mp_ctx_t *ctx, cam_state_t *st)
{
    uint32_t rgb = st->col_res.rgb888 & 0xFFFFFFu;
    if (st->pinned_count < 4u) {
        st->pinned_rgb[st->pinned_count++] = rgb;
    } else {
        memmove(&st->pinned_rgb[0], &st->pinned_rgb[1], sizeof(uint32_t) * 3u);
        st->pinned_rgb[3] = rgb;
    }
    st->active_pin_slot = (uint8_t)(st->pinned_count - 1u);

    mp_store_t *cfg = ctx->store;
    int idx;
    if (cfg->swatch_count < MP_SWATCH_MAX) {
        idx = cfg->swatch_count++;
    } else {
        memmove(&cfg->swatches[0], &cfg->swatches[1],
                sizeof(mp_color_swatch_t) * (MP_SWATCH_MAX - 1));
        idx = MP_SWATCH_MAX - 1;
    }
    cfg->swatches[idx].rgb888 = rgb;
    snprintf(cfg->swatches[idx].name, sizeof(cfg->swatches[idx].name),
             "#%06X", (unsigned)rgb);
    if (ctx->request_save) ctx->request_save(ctx);
    mp_audio_sfx(ctx->audio, MP_SFX_POP);
    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
    if (ctx->toast) {
        char msg[64];
        snprintf(msg, sizeof(msg), "%s #%06X",
                 ctx->lang_en ? "Locked" : "已锁色", (unsigned)rgb);
        ctx->toast(ctx, msg);
    }
}

static void cam_unfreeze_vision(cam_state_t *st)
{
    st->vision_frozen = false;
    cam_free_frozen_img(st);
    st->last_vis_seq = 0u;
    st->ai_state = MP_VISION_IDLE;
    st->ai_text[0] = '\0';
    st->ai_started_ms = 0u;
    mp_vision_cancel();
}

static bool cam_freeze_current_frame(mp_ctx_t *ctx, cam_state_t *st,
                                     uint16_t *out_full, int *out_w, int *out_h)
{
    if (!ctx->camera_grab_frame) return false;
    uint16_t *snap = out_full ? out_full : cam_alloc_snap_buf();
    if (!snap) return false;
    int w = 0, h = 0;
    uint32_t seq = 0u;
    bool ok = mp_hw_camera_copy_latest(ctx, snap, 240u * 180u, &w, &h, &seq) &&
              w > 0 && h > 0 && !cam_is_uniform_buffer(snap, w, h);
    if (ok) {
        st->last_fw = w;
        st->last_fh = h;
        st->frame_seq = seq;
        mp_vis_analyze_scene(&st->vis, snap, (unsigned)w, (unsigned)h,
                             ctx->now_ms, true, &st->vis_live);
        st->vis_frozen = st->vis_live;
        cam_copy_frozen_thumb(st, snap, w, h);
        st->vision_frozen = true;
        st->ai_state = MP_VISION_IDLE;
        st->ai_text[0] = '\0';
        st->ai_started_ms = 0u;
        mp_vision_cancel();
        if (out_w) *out_w = w;
        if (out_h) *out_h = h;
    }
    if (!out_full) free(snap);
    return ok;
}

static void cam_trigger_vision_freeze(mp_ctx_t *ctx, cam_state_t *st)
{
    if (st->vision_frozen || st->ai_state == MP_VISION_BUSY) {
        cam_unfreeze_vision(st);
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        return;
    }
    if (cam_freeze_current_frame(ctx, st, NULL, NULL, NULL)) {
        mp_audio_sfx(ctx->audio, MP_SFX_SUCCESS);
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
    } else {
        if (ctx->toast) {
            const mp_sensors_t *s = ctx->sensors;
            if (s && s->camera_wrong_slot) {
                ctx->toast(ctx, ctx->lang_en ? "Use Left Slot" : "相机请插左侧插槽");
            } else if (s && s->camera_ready && !s->camera_streaming) {
                ctx->toast(ctx, ctx->lang_en ? "Starting Camera..." : "相机启动中...");
            } else {
                ctx->toast(ctx, ctx->lang_en ? "Wait for live view" : "请先对准目标等待画面稳定");
            }
        }
    }
}

static void cam_vision_failed(mp_ctx_t *ctx, cam_state_t *st, mp_vision_state_t cause)
{
    cam_unfreeze_vision(st);
    bool en = ctx->lang_en;
    const char *hint = en ? "Vision failed. Try again" : "识图失败，请重试";
    if (!ctx->sensors || !ctx->sensors->wifi_online)
        hint = en ? "Connect Wi-Fi first" : "请先连接 Wi-Fi";
    else if (cause == MP_VISION_NO_SERVICE)
        hint = en ? "XiaoZhi vision not ready" : "小智识图服务未就绪";
    else if (cause == MP_VISION_TIMEOUT)
        hint = en ? "Vision timed out. Retry" : "识图超时，请重试";
    if (ctx->toast) ctx->toast(ctx, hint);
}

static void cam_handoff_xiaozhi(mp_ctx_t *ctx, cam_state_t *st)
{
    if (st->ai_state == MP_VISION_BUSY) {
        cam_unfreeze_vision(st);
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        return;
    }
    const mp_sensors_t *s = ctx->sensors;
    if (!s || !s->wifi_online) {
        cam_vision_failed(ctx, st, MP_VISION_ERR);
        return;
    }
    if (s->xiaozhi_binding_state == (uint8_t)MP_XZ_BIND_REQUIRED || s->xiaozhi_activation_code[0]) {
        cam_unfreeze_vision(st);
        if (ctx->open_voice_activation) ctx->open_voice_activation(ctx);
        else if (ctx->open_app) ctx->open_app(ctx, MP_APP_XIAOZHI, 0u);
        return;
    }

    /* Save what was on screen at the tap, not whatever is in front of the
     * lens when the server eventually calls the tool. Preview stays live. */
    bool manual = st->vision_frozen;
    uint16_t *snap = manual ? NULL : cam_alloc_snap_buf();
    int snap_w = 0, snap_h = 0;
    if ((!manual && (!snap || !cam_freeze_current_frame(ctx, st, snap, &snap_w, &snap_h))) ||
        !st->frozen_thumb_valid) {
        free(snap);
        cam_unfreeze_vision(st);
        if (ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Wait for live view" : "请先等待相机画面清晰");
        return;
    }
    st->vision_frozen = false;
    uint32_t session = mp_vision_session();
    st->ai_seq = mp_vision_stage(manual ? st->frozen_img : snap,
                                 manual ? CAM_FROZEN_W : snap_w,
                                 manual ? CAM_FROZEN_H : snap_h,
                                 !manual && st->mirror_x, ctx->lang_en, ctx->now_ms, session);
    free(snap);
    if (!st->ai_seq) {
        cam_vision_failed(ctx, st, MP_VISION_ERR);
        return;
    }
    st->ai_state = MP_VISION_BUSY;
    st->ai_started_ms = ctx->now_ms;
    st->ai_text[0] = 0;
    if (session) {
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
        return;
    }
    /* Request-scoped servers still require the voice tool callback. */
    char prompt[180];
    snprintf(prompt, sizeof(prompt), ctx->lang_en
        ? "What do you see through my camera? Identify the object in frame P%lu: one photo only."
        : "请用相机看看我眼前是什么，识别画面 P%lu: 只看这一张，简短回答。",
        (unsigned long)st->ai_seq);
#ifndef ESP_PLATFORM
    if (!ctx->trigger_xiaozhi) {
        bool blocked;
        mp_vision_frame_t *f = mp_vision_claim(st->ai_seq, ctx->now_ms, &blocked);
        mp_vision_finish(f, MP_VISION_DONE, ctx->lang_en ? "Simulator test scene." : "模拟器测试场景。");
    } else
#endif
    if (!ctx->trigger_xiaozhi || !ctx->trigger_xiaozhi(ctx, prompt)) {
        cam_vision_failed(ctx, st, MP_VISION_NO_SERVICE);
        return;
    }
    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
}

#ifndef ESP_PLATFORM
static void cam_cycle_sim_scene(mp_ctx_t *ctx, cam_state_t *st)
{
    uint8_t next = (uint8_t)((mp_sim_camera_get_scene() + 1u) % 4u);
    mp_sim_camera_set_scene(next);
    mp_vis_reset(&st->vis);
    cam_unfreeze_vision(st);
    st->inspect_pinned = false;
    st->last_vis_seq = 0u;
    st->last_color_ms = 0u;
    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
}

static const char *cam_sim_scene_name(uint8_t scene, bool en)
{
    switch (scene % 4u) {
    case 1u: return en ? "Colors" : "色块阵";
    case 2u: return en ? "Motion" : "动态场";
    case 3u: return en ? "Target" : "标定卡";
    case 0u:
    default: return en ? "Studio" : "静物台";
    }
}
#endif

static void cam_update_picker_pos(mp_ctx_t *ctx, cam_state_t *st, int touch_x, int touch_y)
{
    float nx = (float)(touch_x - (CAM_VF_X + 2)) / (float)(CAM_VF_W - 4);
    float ny = (float)(touch_y - (CAM_VF_Y + 2)) / (float)(CAM_COL_VF_H - 4);
    st->pick_nx = mp_clampf(nx, 0.04f, 0.96f);
    st->pick_ny = mp_clampf(ny, 0.06f, 0.94f);
    st->inspect_pinned = false;
    st->picker_moved = true;
    if (st->last_frame && !st->uniform_fallback && st->last_fw > 0 && st->last_fh > 0) {
        /* Always refresh live 5x5 RGB swatch + 11x11 loupe immediately on touch */
        mp_vis_sample_color_patch(st->last_frame, (unsigned)st->last_fw, (unsigned)st->last_fh,
                                  st->pick_nx, st->pick_ny, st->mirror_x, &st->col_res);
        if (st->last_color_ms == 0u || (ctx->now_ms - st->last_color_ms) >= 65u) {
            mp_vis_match_color_regions(&st->vis, st->last_frame,
                                       (unsigned)st->last_fw, (unsigned)st->last_fh, &st->col_res);
            st->last_color_ms = ctx->now_ms;
            st->color_regions_dirty = false;
        } else {
            st->color_regions_dirty = true;
        }
    }
}

static void cam_tick(mp_ctx_t *ctx, void *state, uint32_t dt_ms)
{
    cam_state_t *st = (cam_state_t *)state;

    (void)dt_ms;
    if (st->ai_state == MP_VISION_BUSY) {
        mp_vision_state_t result = mp_vision_poll(st->ai_seq, st->ai_text, sizeof(st->ai_text));
        if (result == MP_VISION_DONE) {
            st->ai_state = MP_VISION_DONE;
            st->vision_frozen = true;
            mp_audio_sfx(ctx->audio, MP_SFX_SUCCESS);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
        } else if (result == MP_VISION_IDLE) {
            cam_unfreeze_vision(st);
        } else if (result != MP_VISION_BUSY || !ctx->sensors || !ctx->sensors->wifi_online) {
            cam_vision_failed(ctx, st, result);
        } else if ((uint32_t)(ctx->now_ms - st->ai_started_ms) >= MP_VISION_TIMEOUT_MS) {
            cam_vision_failed(ctx, st, MP_VISION_TIMEOUT);
        }
    }

    /* Edge-detect magnetic hinge flip so manual mirror toggle still works */
    if (ctx->sensors) {
        bool cur_front = ctx->sensors->camera_front_facing;
        if (cur_front != st->prev_hinge_front) {
            st->prev_hinge_front = cur_front;
            st->mirror_x = cur_front;
            cam_reset_motion(st);
            st->last_vis_seq = 0u;
            st->last_color_ms = 0u;
        }
    }

    const uint16_t *frame = NULL;
    int fw = 0, fh = 0;
    uint32_t seq = 0u;
    if (!ctx->camera_grab_frame || !ctx->camera_grab_frame(ctx, &frame, &fw, &fh, &seq) || !frame) {
        st->last_frame = NULL;
        st->uniform_fallback = true;
        st->last_vis_seq = 0u;
        st->ev_x10 = st->flash_on ? 6 : -2;
        return;
    }

    /* Frame-sequence deduplication: skip heavy CV analysis when no new DVP frame arrived */
    bool same_frame = (seq != 0u && seq == st->last_vis_seq &&
                       frame == st->last_frame && fw == st->last_fw && fh == st->last_fh);

    st->last_frame = frame;
    st->last_fw = fw;
    st->last_fh = fh;
    st->frame_seq = seq;

    if (same_frame) {
        if (!st->uniform_fallback) {
            if (st->tab == 1u && ctx->sensors) {
                unsigned imu_lvl = mp_vis_imu_camera_motion(&st->vis.imu_mot,
                                                            ctx->sensors->imu_valid,
                                                            ctx->sensors->ax_g, ctx->sensors->ay_g, ctx->sensors->az_g,
                                                            ctx->sensors->gx_dps, ctx->sensors->gy_dps, ctx->sensors->gz_dps,
                                                            ctx->now_ms);
                if (imu_lvl >= 2u) {
                    mp_vis_reset_motion(&st->vis);
                    st->mot_res.status = MP_VIS_STATUS_SCENE_CHANGED;
                    st->mot_res.box_count = 0u;
                    st->mot_res.motion_pct = 0.0f;
                }
            } else if (st->tab == 2u && !st->inspect_pinned && st->color_regions_dirty &&
                       (st->last_color_ms == 0u || (ctx->now_ms - st->last_color_ms) >= 65u)) {
                mp_vis_match_color_regions(&st->vis, frame, (unsigned)fw, (unsigned)fh, &st->col_res);
                st->last_color_ms = ctx->now_ms;
                st->color_regions_dirty = false;
            }
        }
        return;
    }

    st->uniform_fallback = cam_is_uniform_buffer(frame, fw, fh);

    if (st->uniform_fallback) {
        st->last_vis_seq = seq;
        int base_ev = 0;
        if (ctx->sensors->interact_ready) {
            base_ev = mp_clampi(((int)ctx->sensors->interact_lux - 340) / 45, -12, 12);
        }
        st->ev_x10 = (int8_t)mp_clampi(base_ev + (st->flash_on ? 6 : 0), -20, 20);
        return;
    }

    st->last_vis_seq = seq;

    /* Route live frame into the active vision pipeline */
    if (st->tab == 0u) {
        mp_vis_analyze_photometry(frame, (unsigned)fw, (unsigned)fh,
                                  st->hist16, &st->mean_luma, &st->focus_score, &st->ev_x10);
    } else if (st->tab == 1u) {
        unsigned imu_lvl = mp_vis_imu_camera_motion(&st->vis.imu_mot,
                                                    ctx->sensors->imu_valid,
                                                    ctx->sensors->ax_g, ctx->sensors->ay_g, ctx->sensors->az_g,
                                                    ctx->sensors->gx_dps, ctx->sensors->gy_dps, ctx->sensors->gz_dps,
                                                    ctx->now_ms);
        mp_vis_process_motion(&st->vis, frame, (unsigned)fw, (unsigned)fh,
                              st->sentry_sens, imu_lvl, ctx->now_ms, &st->mot_res);
        float trig_pct = (st->sentry_sens >= 3u) ? 1.2f : ((st->sentry_sens == 2u) ? 2.0f : 4.0f);
        if (st->sentry_armed && st->mot_res.status == MP_VIS_STATUS_READY &&
            st->mot_res.box_count > 0u && st->mot_res.motion_pct >= trig_pct &&
            (ctx->now_ms - st->last_sentry_cap_ms >= 3200u)) {
            st->last_sentry_cap_ms = ctx->now_ms;
            cam_capture_now(ctx, st, true);
        }
    } else if (st->tab == 2u) {
        if (!st->inspect_pinned) {
            /* Fast 5x5 crosshair RGB swatch + 11x11 loupe every new frame */
            mp_vis_sample_color_patch(frame, (unsigned)fw, (unsigned)fh,
                                      st->pick_nx, st->pick_ny, st->mirror_x, &st->col_res);
            /* Throttle full 80x60 color-cluster region analysis to <= ~15 Hz (65 ms) */
            if (st->last_color_ms == 0u || (ctx->now_ms - st->last_color_ms) >= 65u) {
                mp_vis_match_color_regions(&st->vis, frame, (unsigned)fw, (unsigned)fh, &st->col_res);
                st->last_color_ms = ctx->now_ms;
                st->color_regions_dirty = false;
            } else {
                st->color_regions_dirty = true;
            }
        }
    } else if (st->tab == 3u) {
        if (!st->vision_frozen) {
            mp_vis_analyze_scene(&st->vis, frame, (unsigned)fw, (unsigned)fh,
                                 ctx->now_ms, false, &st->vis_live);
        }
    }
}

static bool cam_back(mp_ctx_t *ctx, void *state);

static void cam_input(mp_ctx_t *ctx, void *state, const mp_input_evt_t *ev)
{
    cam_state_t *st = (cam_state_t *)state;

    /* Physical BOOT action key maps to primary action in every mode */
    if (ev->type == MP_INP_BOOT_CLICK) {
        if (st->tab == 0u) {
            cam_capture_now(ctx, st, false);
        } else if (st->tab == 1u) {
            st->sentry_armed = !st->sentry_armed;
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
        } else if (st->tab == 2u) {
            cam_lock_swatch(ctx, st);
        } else {
            cam_trigger_vision_freeze(ctx, st);
        }
        return;
    }

    /* Draggable Eyedropper tracking in Tab 2 viewfinder */
    if (st->tab == 2u) {
        if (ev->type == MP_INP_DOWN &&
            mp_ui_hit_rect(ev->x, ev->y, CAM_VF_X, CAM_VF_Y, CAM_VF_W, CAM_COL_VF_H)) {
            st->dragging_picker = true;
            cam_update_picker_pos(ctx, st, ev->x, ev->y);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_SOFT);
            return;
        }
        if (ev->type == MP_INP_MOVE && st->dragging_picker) {
            cam_update_picker_pos(ctx, st, ev->x, ev->y);
            return;
        }
        if (ev->type == MP_INP_UP) {
            st->dragging_picker = false;
            return;
        }
    }

    /* Long-press Vault deck shortcut (Tab 0/1) -> jump directly to Wireless Phone Transfer */
    if (ev->type == MP_INP_LONG_PRESS && st->tab <= 1u &&
        ev->y >= 360 && ev->y < MP_COMPACT_TAB_TOP && ev->x >= 290) {
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
        if (ctx->open_app) ctx->open_app(ctx, MP_APP_VAULT, 2u);
        return;
    }

    bool swipe = ev->type == MP_INP_SWIPE_LEFT || ev->type == MP_INP_SWIPE_RIGHT;
    if (swipe && (st->tab == 2u || ev->y - ev->dy < 48 || ev->y - ev->dy >= 360)) return;
    if (!swipe && ev->type != MP_INP_TAP && ev->type != MP_INP_DOUBLE_TAP) return;

    /* Slim top header hit targets (y=0..48) */
    if (!swipe && mp_compact_hit_back(ev->x, ev->y)) {
        if (cam_back(ctx, st)) return;
        if (ctx->go_home) ctx->go_home(ctx);
        return;
    }
    if (!swipe && mp_compact_hit_right(ev->x, ev->y)) {
        if (st->tab == 0u) {
            st->mirror_x = !st->mirror_x;
            cam_reset_motion(st);
            st->last_vis_seq = 0u;
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        } else if (st->tab == 1u) {
            cam_reset_motion(st);
            st->last_vis_seq = 0u;
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            if (ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Background Reset" : "已重校准画面");
        } else if (st->tab == 2u) {
            st->pick_nx = 0.50f;
            st->pick_ny = 0.50f;
            st->inspect_pinned = false;
            st->last_vis_seq = 0u;
            st->last_color_ms = 0u;
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        } else if (ctx->open_app) {
            ctx->open_app(ctx, MP_APP_VAULT, 0u);
        }
        return;
    }

    int tapped = mp_compact_tab_at(ev->x, ev->y, 4);
    if (swipe || tapped >= 0) {
        uint8_t next_tab = swipe
            ? (uint8_t)mp_clampi((int)st->tab + (ev->type == MP_INP_SWIPE_LEFT ? 1 : -1), 0, 3)
            : (uint8_t)tapped;
        if (next_tab != st->tab) {
            if (st->tab == 3u) cam_unfreeze_vision(st);
            st->tab = next_tab;
            st->dragging_picker = false;
            st->inspect_pinned = false;
            st->last_vis_seq = 0u;
            st->last_color_ms = 0u;
            if (next_tab == 1u) {
                cam_reset_motion(st);
                cam_seed_initial_frame(ctx, st);
            }
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        }
        return;
    }

    /* Tactile mechanical shutter & action deck (y=360..432) */
    if (ev->y >= 360 && ev->y < MP_COMPACT_TAB_TOP) {
        /* Center concentric shutter / action ring */
        if (ev->x >= 196 && ev->x < 284) {
            if (st->tab == 0u) {
                cam_capture_now(ctx, st, false);
            } else if (st->tab == 1u) {
                st->sentry_armed = !st->sentry_armed;
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
            } else if (st->tab == 2u) {
                cam_lock_swatch(ctx, st);
            } else {
                cam_trigger_vision_freeze(ctx, st);
            }
            return;
        }

        /* Left flanking control */
        if (ev->x < 190) {
            if (st->tab <= 1u) {
                st->flash_on = !st->flash_on;
                if (ctx->camera_set_flash) ctx->camera_set_flash(ctx, st->flash_on);
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            } else if (st->tab == 2u) {
                /* Recall one of the 4 pinned palette slots */
                int slot = (ev->x - 24) / 36;
                if (slot >= 0 && slot < (int)st->pinned_count) {
                    st->active_pin_slot = (uint8_t)slot;
                    st->inspect_pinned = true;
                    cam_set_color_from_rgb(st, st->pinned_rgb[slot]);
                    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                }
            } else {
                if (st->vision_frozen) {
                    cam_unfreeze_vision(st);
                    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                } else {
#ifndef ESP_PLATFORM
                    cam_cycle_sim_scene(ctx, st);
#else
                    st->flash_on = !st->flash_on;
                    if (ctx->camera_set_flash) ctx->camera_set_flash(ctx, st->flash_on);
                    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
#endif
                }
            }
            return;
        }

        /* Right flanking control */
        if (ev->x >= 290) {
            if (st->tab <= 1u) {
                if (ctx->open_app) ctx->open_app(ctx, MP_APP_VAULT, 0u);
            } else if (st->tab == 2u) {
                cam_lock_swatch(ctx, st);
            } else {
                cam_handoff_xiaozhi(ctx, st);
            }
            return;
        }
    }

    /* In-viewfinder interactive zones */
#ifndef ESP_PLATFORM
    /* Top-left simulator scene switcher badge in Photo / Vision / Motion */
    if (st->tab != 2u && mp_ui_hit_rect(ev->x, ev->y, 24, 52, 132, 34)) {
        cam_cycle_sim_scene(ctx, st);
        return;
    }
#endif

    if (st->tab == 1u) {
        /* Sensitivity ruler (LOW / MID / HIGH) inside lower viewfinder (y=304..356) */
        if (mp_ui_hit_rect(ev->x, ev->y, 24, 304, 432, 54)) {
            if (ev->x < 126) {
                st->sentry_sens = (uint8_t)((st->sentry_sens % 3u) + 1u);
            } else if (ev->x < 234) {
                st->sentry_sens = 1u;
            } else if (ev->x < 342) {
                st->sentry_sens = 2u;
            } else {
                st->sentry_sens = 3u;
            }
            st->last_vis_seq = 0u;
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            return;
        }
    } else if (st->tab == 2u) {
        /* Tap Colorimeter specimen card to return to live sampling if inspecting pinned swatch */
        if (st->inspect_pinned && mp_ui_hit_rect(ev->x, ev->y, CAM_VF_X, 232, CAM_VF_W, 124)) {
            st->inspect_pinned = false;
            st->last_vis_seq = 0u;
            st->last_color_ms = 0u;
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            return;
        }
    } else if (st->tab == 3u && st->vision_frozen) {
        /* Tap frozen thumbnail to unfreeze */
        if (mp_ui_hit_rect(ev->x, ev->y, CAM_VF_X, CAM_VF_Y, 188, 142)) {
            cam_unfreeze_vision(st);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            return;
        }
    }
}

/* ---------- Drawing Primitives ---------- */

static void draw_corner_brackets(mp_canvas_t *fb, int x0, int y0, int x1, int y1,
                                 int arm, int thick, uint16_t col, uint8_t alpha)
{
    if (x1 - x0 < arm * 2) arm = mp_clampi((x1 - x0) / 3, 4, arm);
    if (y1 - y0 < arm * 2) arm = mp_clampi((y1 - y0) / 3, 4, arm);

    mp_gfx_fill_rect_a(fb, x0, y0, arm, thick, col, alpha);
    mp_gfx_fill_rect_a(fb, x0, y0, thick, arm, col, alpha);

    mp_gfx_fill_rect_a(fb, x1 - arm, y0, arm, thick, col, alpha);
    mp_gfx_fill_rect_a(fb, x1 - thick, y0, thick, arm, col, alpha);

    mp_gfx_fill_rect_a(fb, x0, y1 - thick, arm, thick, col, alpha);
    mp_gfx_fill_rect_a(fb, x0, y1 - arm, thick, arm, col, alpha);

    mp_gfx_fill_rect_a(fb, x1 - arm, y1 - thick, arm, thick, col, alpha);
    mp_gfx_fill_rect_a(fb, x1 - thick, y1 - arm, thick, arm, col, alpha);
}

static void draw_standby_backdrop(mp_canvas_t *fb, int vx, int vy, int vw, int vh, bool flash_on)
{
    mp_rect_t saved = fb->clip;
    mp_canvas_set_clip(fb, vx, vy, vw, vh);
    mp_gfx_fill_vgrad_round_rect(fb, vx, vy, vw, vh, 10,
                                 flash_on ? 0x202228u : 0x111318u,
                                 flash_on ? 0x14161Bu : 0x090A0Du);
    float cx = (float)(vx + vw / 2);
    float cy = (float)(vy + vh / 2);
    mp_gfx_stroke_circle(fb, cx, cy, 46.0f, 1.5f, mp_rgb565(0x343844u), 200);
    mp_gfx_stroke_circle(fb, cx, cy, 24.0f, 1.2f, mp_rgb565(0x282C36u), 190);
    mp_gfx_fill_circle(fb, cx, cy, 4.0f, MP_C_ORANGE, 220);
    fb->clip = saved;
}

static void draw_camera_status_banner(mp_canvas_t *fb, const mp_sensors_t *s,
                                      int vx, int y, int vw, bool en)
{
    if (s && s->camera_wrong_slot) {
        const char *msg = en ? "USE LEFT SLOT" : "相机请插左侧插槽";
        const int bw = 248;
        const int bx = vx + (vw - bw) / 2;
        mp_gfx_fill_round_rect_a(fb, bx, y - 4, bw, 30, 8, mp_rgb565(0x281B04u), 235);
        mp_gfx_stroke_round_rect(fb, bx, y - 4, bw, 30, 8, 1, CAM_C_AMBER, 250);
        mp_font_draw_aligned(fb, MP_FONT_SM, bx + 6, y, bw - 12, MP_ALIGN_CENTER,
                             msg, CAM_C_AMBER, 255);
    } else if (s && s->camera_ready && !s->camera_streaming) {
        mp_font_draw_aligned(fb, MP_FONT_SM, vx + 16, y, vw - 32, MP_ALIGN_CENTER,
                             en ? "STARTING CAMERA..." : "相机启动中...", MP_C_ORANGE, 235);
    } else {
        mp_font_draw_aligned(fb, MP_FONT_SM, vx + 16, y, vw - 32, MP_ALIGN_CENTER,
                             en ? "INSERT LEFT CAMERA" : "请插入左侧相机模块", MP_C_ORANGE, 225);
    }
}

static void blit_viewfinder(mp_canvas_t *fb, int vx, int vy, int vw, int vh,
                            const cam_state_t *st, const uint16_t *frame, int fw, int fh, bool has_cam)
{
    mp_gfx_fill_round_rect(fb, vx, vy, vw, vh, 12, mp_rgb565(0x0C0D11u));
    if (has_cam && !st->uniform_fallback) {
        mp_gfx_blit_rgb565_fit_ex(fb, vx + 2, vy + 2, vw - 4, vh - 4, frame, fw, fh, st->mirror_x);
    } else {
        draw_standby_backdrop(fb, vx + 2, vy + 2, vw - 4, vh - 4, st->flash_on);
    }
}

static void map_box_to_vf(const mp_vis_box_t *b, int fw, int fh,
                          int vx, int vy, int vw, int vh, bool mirror_x,
                          int *ox0, int *oy0, int *ox1, int *oy1)
{
    int bx = (int)b->x;
    int bw = (int)b->w;
    if (mirror_x) bx = fw - (bx + bw);
    int x0 = vx + (bx * vw) / (fw > 0 ? fw : 1);
    int y0 = vy + ((int)b->y * vh) / (fh > 0 ? fh : 1);
    int x1 = vx + ((bx + bw) * vw) / (fw > 0 ? fw : 1);
    int y1 = vy + (((int)b->y + (int)b->h) * vh) / (fh > 0 ? fh : 1);
    *ox0 = mp_clampi(x0, vx + 2, vx + vw - 16);
    *oy0 = mp_clampi(y0, vy + 2, vy + vh - 16);
    *ox1 = mp_clampi(x1, *ox0 + 16, vx + vw - 2);
    *oy1 = mp_clampi(y1, *oy0 + 16, vy + vh - 2);
}

static void draw_ev_meter_scale(mp_canvas_t *fb, int8_t ev_x10)
{
    const int rail_x = 445;
    const int y_top = 92;
    const int y_bot = 308;
    const int y_mid = 200;

    mp_font_draw_aligned(fb, MP_FONT_SM, 414, 57, 42, MP_ALIGN_RIGHT, "EV", MP_C_TEXT_SEC, 235);

    for (int i = 0; i <= 12; ++i) {
        int ty = y_top + i * 18;
        bool major = (i % 3 == 0);
        bool zero = (i == 6);
        int tw = zero ? 12 : (major ? 9 : 5);
        uint16_t tc = zero ? MP_C_ORANGE : (major ? MP_C_TEXT : mp_rgb565(0x787C88u));
        mp_gfx_fill_rect_a(fb, rail_x - tw + 10, ty, tw, zero ? 2 : 1, tc, major ? 235u : 175u);
    }

    static const char *const k_ev_lbl[5] = {"+2", "+1", "0", "-1", "-2"};
    for (int m = 0; m < 5; ++m) {
        int ly = y_top + m * 54 - 11;
        mp_font_draw_aligned(fb, MP_FONT_SM, 404, ly, 34, MP_ALIGN_RIGHT,
                             k_ev_lbl[m], (m == 2) ? MP_C_ORANGE : mp_rgb565(0xB4B8C2u), 230);
    }

    int clamped = mp_clampi((int)ev_x10, -20, 20);
    int py = mp_clampi(y_mid - (clamped * (y_mid - y_top)) / 20, y_top, y_bot);
    mp_gfx_fill_tri(fb, (float)(rail_x - 3), (float)(py - 5),
                    (float)(rail_x - 3), (float)(py + 5),
                    (float)(rail_x + 4), (float)py, MP_C_ORANGE, 255);
}

static void draw_live_histogram(mp_canvas_t *fb, int x, int y, const uint8_t hist16[16])
{
    const int w = 92;
    const int h = 34;
    mp_gfx_fill_round_rect_a(fb, x, y, w, h, 4, CAM_C_BG, 185);
    mp_gfx_stroke_round_rect(fb, x, y, w, h, 4, 1, mp_rgb565(0x30343Eu), 190);
    for (int i = 0; i < 16; ++i) {
        int bh = ((int)hist16[i] * (h - 8)) / 100;
        if (bh < 2 && hist16[i] > 0u) bh = 2;
        uint16_t bc = (i >= 13) ? MP_C_ORANGE : ((i <= 2) ? mp_rgb565(0x6E7482u) : MP_C_TEXT);
        if (bh > 0) {
            mp_gfx_fill_rect_a(fb, x + 6 + i * 5, y + h - 4 - bh, 4, bh, bc, 225);
        }
    }
}

/* ---------- Tab 0: Photo (Leica Rangefinder) ---------- */

static void render_tab_photo(mp_canvas_t *fb, const cam_state_t *st, const mp_sensors_t *s,
                             const uint16_t *frame, int fw, int fh,
                             bool has_cam, uint32_t now_ms, bool en)
{
    bool live = has_cam && (!s || s->camera_streaming);
    blit_viewfinder(fb, CAM_VF_X, CAM_VF_Y, CAM_VF_W, CAM_VF_H, st, frame, fw, fh, live);
    mp_gfx_stroke_round_rect(fb, CAM_VF_X, CAM_VF_Y, CAM_VF_W, CAM_VF_H, 12, 1, CAM_C_BEZEL, 240);

    /* Top-left clean optical telemetry + PC sim scene cue */
#ifndef ESP_PLATFORM
    {
        char sc_lbl[32];
        snprintf(sc_lbl, sizeof(sc_lbl), "[%s]", cam_sim_scene_name(mp_sim_camera_get_scene(), en));
        mp_gfx_fill_round_rect_a(fb, 26, 56, 86, 22, 4, CAM_C_BG, 175);
        mp_gfx_stroke_round_rect(fb, 26, 56, 86, 22, 4, 1, mp_rgb565(0x3B404Cu), 210);
        mp_font_draw_aligned(fb, MP_FONT_SM, 28, 56, 82, MP_ALIGN_CENTER, sc_lbl, MP_C_ORANGE, 245);
        mp_font_draw(fb, MP_FONT_SM, 120, 57,
                     st->flash_on ? "35mm f/2 LED" : "35mm f/2 1/125",
                     MP_C_TEXT_TER, 230);
    }
#else
    mp_font_draw(fb, MP_FONT_SM, 32, 57,
                 st->flash_on ? "35mm  f/2.0  LED" : "35mm  f/2.0  1/125",
                 MP_C_TEXT_TER, 230);
#endif
    if (!live || st->uniform_fallback) {
        draw_camera_status_banner(fb, s, CAM_VF_X, 286, CAM_VF_W, en);
    }

    /* Leica M bright-frame corner brackets */
    draw_corner_brackets(fb, 44, 86, 396, 322, 24, 2, MP_C_TEXT, 225);
    mp_gfx_fill_rect_a(fb, 52, 94, 8, 1, MP_C_TEXT, 145);
    mp_gfx_fill_rect_a(fb, 52, 94, 1, 8, MP_C_TEXT, 145);

    /* Center split-image rangefinder reticle + live Laplacian focus peaking ring */
    const float rcx = 220.0f;
    const float rcy = 204.0f;
    uint16_t focus_col = (st->focus_score >= 52u) ? MP_C_OK
                       : ((st->focus_score >= 28u) ? CAM_C_AMBER : MP_C_TEXT_SEC);
    mp_gfx_stroke_circle(fb, rcx, rcy, 25.0f, 1.5f, MP_C_TEXT, 195);
    if (st->focus_score > 5u) {
        float sweep = (float)st->focus_score * 3.6f;
        mp_gfx_arc(fb, rcx, rcy, 29.0f, 1.8f, 0.0f, sweep, focus_col, 210);
    }
    mp_gfx_hline(fb, (int)rcx - 21, (int)rcy, 42, MP_C_TEXT, 120);
    mp_gfx_line(fb, rcx - 38.0f, rcy, rcx - 31.0f, rcy, 1.5f, MP_C_TEXT, 210);
    mp_gfx_line(fb, rcx + 31.0f, rcy, rcx + 38.0f, rcy, 1.5f, MP_C_TEXT, 210);
    mp_gfx_line(fb, rcx, rcy - 38.0f, rcx, rcy - 31.0f, 1.5f, MP_C_TEXT, 210);
    mp_gfx_line(fb, rcx, rcy + 31.0f, rcx, rcy + 38.0f, 1.5f, MP_C_TEXT, 210);
    mp_gfx_fill_circle(fb, rcx, rcy, 2.5f, MP_C_ORANGE, 245);

    /* Right-edge optical EV exposure scale */
    draw_ev_meter_scale(fb, st->ev_x10);

    /* Bottom-left live 16-bin luminance histogram + focus peaking score */
    if (has_cam && !st->uniform_fallback) {
        draw_live_histogram(fb, 28, 314, st->hist16);
        char af_s[32];
        snprintf(af_s, sizeof(af_s), "%s %u", en ? "AF" : "清度", (unsigned)st->focus_score);
        mp_gfx_fill_round_rect_a(fb, 126, 326, 76, 22, 4, CAM_C_BG, 180);
        mp_font_draw_aligned(fb, MP_FONT_SM, 128, 326, 72, MP_ALIGN_CENTER, af_s, focus_col, 245);
    }

    /* Mechanical Leica focal-plane shutter wipe + flash curtain */
    if (now_ms < st->shutter_end_ms && st->shutter_end_ms > st->shutter_start_ms) {
        uint32_t el = now_ms - st->shutter_start_ms;
        uint32_t dur = st->shutter_end_ms - st->shutter_start_ms;
        if (el < dur / 2u) {
            int curtain_h = (int)(((CAM_VF_H - 4) / 2) * (int)el / (int)(dur / 2u));
            mp_gfx_fill_rect(fb, CAM_VF_X + 2, CAM_VF_Y + 2, CAM_VF_W - 4, curtain_h, CAM_C_BG);
            mp_gfx_fill_rect(fb, CAM_VF_X + 2, CAM_VF_Y + CAM_VF_H - 2 - curtain_h,
                             CAM_VF_W - 4, curtain_h, CAM_C_BG);
        } else {
            uint8_t fa = (uint8_t)(210u * (dur - el) / (dur / 2u + 1u));
            mp_gfx_fill_rect_a(fb, CAM_VF_X + 2, CAM_VF_Y + 2,
                               CAM_VF_W - 4, CAM_VF_H - 4, MP_C_WHITE, fa);
        }
    }
}

/* ---------- Tab 1: Motion (hello-mosaico GMM + Tracking Boxes + Sentry) ---------- */

static void render_tab_motion(mp_canvas_t *fb, const cam_state_t *st, const mp_sensors_t *s,
                              const mp_store_t *store,
                              const uint16_t *frame, int fw, int fh,
                              bool has_cam, uint32_t sentry_total,
                              uint32_t sentry_epoch_s, uint32_t now_ms, bool en)
{
    bool live = has_cam && (!s || s->camera_streaming);
    blit_viewfinder(fb, CAM_VF_X, CAM_VF_Y, CAM_VF_W, CAM_VF_H, st, frame, fw, fh, live);

    const int vf_x = CAM_VF_X + 2;
    const int vf_y = CAM_VF_Y + 2;
    const int vf_w = CAM_VF_W - 4;
    const int vf_h = CAM_VF_H - 4;

    /* Dynamic multi-target orange tracking bounding boxes only (no coarse
     * 40x30 raw-activity mosaic overlay, which turns sensor noise/AE drift
     * into yellow blocks over the live video). */
    if (has_cam && !st->uniform_fallback && st->vis.active_mode == 1u &&
        st->vis.mot_ready && st->mot_res.status == MP_VIS_STATUS_READY) {
        for (unsigned i = 0u; i < st->mot_res.box_count && i < MP_VIS_MAX_BOXES; ++i) {
            int bx0, by0, bx1, by1;
            map_box_to_vf(&st->mot_res.boxes[i], fw, fh,
                          vf_x, vf_y, vf_w, vf_h,
                          st->mirror_x, &bx0, &by0, &bx1, &by1);
            if (by1 <= 92 || by0 >= 300) continue;
            if (by0 < 92) by0 = 92;
            if (by1 > 300) by1 = 300;
            if (by1 < by0 + 18) by1 = mp_clampi(by0 + 18, 110, 300);
            mp_gfx_stroke_round_rect(fb, bx0 - 1, by0 - 1, bx1 - bx0 + 2, by1 - by0 + 2,
                                     3, 1, CAM_C_BG, 180);
            mp_gfx_stroke_round_rect(fb, bx0, by0, bx1 - bx0, by1 - by0,
                                     2, 1, MP_C_ORANGE, 140);
            draw_corner_brackets(fb, bx0, by0, bx1, by1, 12, 2, MP_C_ORANGE, 255);

            char tag[32];
            snprintf(tag, sizeof(tag), "M%u %u%%", i + 1u, (unsigned)st->mot_res.boxes[i].activity_pct);
            int ty = (by0 >= 116) ? (by0 - 22) : (by0 + 4);
            ty = mp_clampi(ty, 94, 278);
            mp_gfx_fill_round_rect_a(fb, bx0, ty, 74, 20, 3, CAM_C_BG, 205);
            mp_font_draw(fb, MP_FONT_SM, bx0 + 5, ty, tag, MP_C_ORANGE, 255);
        }
    }

    bool alert_flash = (now_ms < st->sentry_alert_until_ms) && (((now_ms / 120u) & 1u) == 0u);
    mp_gfx_stroke_round_rect(fb, CAM_VF_X, CAM_VF_Y, CAM_VF_W, CAM_VF_H, 12,
                             alert_flash ? 2 : 1,
                             (st->sentry_armed || alert_flash) ? CAM_C_RED : CAM_C_BEZEL, 245);

    /* Top HUD bar: ARMED / STANDBY / LEARNING / IMU-RESET LED + motion telemetry */
    mp_gfx_fill_rect_a(fb, CAM_VF_X + 2, CAM_VF_Y + 2, CAM_VF_W - 4, 32, CAM_C_BG, 160);
    bool pulse = ((now_ms / 420u) & 1u) == 0u;
    if (st->sentry_armed) {
        mp_gfx_fill_circle(fb, 34.0f, 67.0f, 8.0f, CAM_C_RED, pulse ? 90u : 45u);
        mp_gfx_fill_circle(fb, 34.0f, 67.0f, 4.2f, CAM_C_RED, 255u);
    } else {
        mp_gfx_fill_circle(fb, 34.0f, 67.0f, 4.2f,
                           st->mot_res.box_count > 0u ? MP_C_ORANGE : mp_rgb565(0x5E626Cu), 240u);
    }

    const char *st_lbl;
    uint16_t st_col;
    if (st->mot_res.status == MP_VIS_STATUS_LEARNING) {
        st_lbl = en ? "LEARNING" : "校准中";
        st_col = CAM_C_AMBER;
    } else if (st->mot_res.status == MP_VIS_STATUS_SCENE_CHANGED) {
        st_lbl = en ? "SETTLING" : "重校准";
        st_col = CAM_C_AMBER;
    } else if (st->sentry_armed) {
        st_lbl = en ? "ARMED" : "布防中";
        st_col = CAM_C_RED;
    } else {
        st_lbl = en ? "STANDBY" : "待命";
        st_col = MP_C_TEXT_TER;
    }
    mp_font_draw(fb, MP_FONT_SM, 46, 56, st_lbl, st_col, 255);

    int m10 = (st->mot_res.motion_pct >= 0.0f) ? (int)(st->mot_res.motion_pct * 10.0f + 0.5f) : 0;
    if (m10 > 1000) m10 = 1000;
    char mot_s[80];
    if (sentry_epoch_s > 0u && sentry_total > 0u) {
        uint32_t day_s = mp_tz_local_day_sec(store, sentry_epoch_s);
        snprintf(mot_s, sizeof(mot_s), "MOT %d.%d%% · %u (%02u:%02u)",
                 m10 / 10, m10 % 10, (unsigned)sentry_total,
                 (unsigned)(day_s / 3600u), (unsigned)((day_s % 3600u) / 60u));
    } else {
        snprintf(mot_s, sizeof(mot_s), "MOT %d.%d%% · %s %u",
                 m10 / 10, m10 % 10, en ? "CAP" : "抓拍", (unsigned)sentry_total);
    }
    mp_font_draw_aligned(fb, MP_FONT_SM, 156, 56, 294, MP_ALIGN_RIGHT,
                         mot_s, st->mot_res.box_count > 0u ? MP_C_ORANGE : MP_C_TEXT_TER, 250);

    /* Slim motion intensity bar just under top HUD */
    int bar_w = mp_clampi((m10 * 140) / 150, 0, 140);
    mp_gfx_fill_rect_a(fb, 28, 86, 140, 3, mp_rgb565(0x282C36u), 190);
    if (bar_w > 0) {
        mp_gfx_fill_rect(fb, 28, 86, bar_w, 3, st->sentry_armed ? CAM_C_RED : MP_C_ORANGE);
    }

    /* Surveillance zone corner brackets */
    uint16_t zone_c = st->sentry_armed ? CAM_C_RED : mp_rgb565(0x888D98u);
    draw_corner_brackets(fb, 34, 94, 446, 296, 18, 2, zone_c, 195);
    if (!live || st->uniform_fallback) {
        draw_camera_status_banner(fb, s, CAM_VF_X, 260, CAM_VF_W, en);
    }

    /* Integrated sensitivity ruler (LOW / MID / HIGH) at lower viewfinder (y=306..354) */
    mp_gfx_fill_rect_a(fb, CAM_VF_X + 2, 306, CAM_VF_W - 4, 48, CAM_C_BG, 232);
    mp_gfx_hline(fb, CAM_VF_X + 2, 306, CAM_VF_W - 4, CAM_C_RULE, 255);
    mp_font_draw(fb, MP_FONT_SM, 32, 319, en ? "SENS" : "灵敏度", MP_C_TEXT_SEC, 255);

    const int rx0 = 148;
    const int rx1 = 428;
    const int ry = 342;
    mp_gfx_hline(fb, rx0, ry, rx1 - rx0, mp_rgb565(0x3D414Bu), 230);
    for (int t = 0; t <= 20; ++t) {
        int tx = rx0 + (t * (rx1 - rx0)) / 20;
        bool major = (t == 0 || t == 10 || t == 20);
        mp_gfx_vline(fb, tx, major ? (ry - 7) : (ry - 4), major ? 8 : 5,
                     major ? MP_C_TEXT_SEC : mp_rgb565(0x4C505Cu), 220);
    }

    static const char *const k_sens_en[3] = {"LOW", "MID", "HIGH"};
    static const char *const k_sens_zh[3] = {"低", "中", "高"};
    static const int k_detent_x[3] = {168, 288, 408};
    for (int i = 0; i < 3; ++i) {
        bool act = ((int)st->sentry_sens == i + 1);
        int dx = k_detent_x[i];
        mp_font_draw_aligned(fb, MP_FONT_SM, dx - 44, 311, 88, MP_ALIGN_CENTER,
                             en ? k_sens_en[i] : k_sens_zh[i],
                             act ? MP_C_ORANGE : CAM_C_MUTED, 255);
        if (act) {
            mp_gfx_fill_circle(fb, (float)dx, (float)ry, 4.5f, MP_C_ORANGE, 255);
        }
    }
}

/* ---------- Tab 2: Color (Draggable Eyedropper + 4x Pixel Loupe + Braun Colorimeter) ---------- */

static void draw_4x_pixel_loupe(mp_canvas_t *fb, int lx, int ly, const uint16_t loupe[121])
{
    const int rad = 22;
    const int r2 = rad * rad;
    const int x0 = mp_clampi(lx - rad, fb->clip.x0, fb->clip.x1);
    const int y0 = mp_clampi(ly - rad, fb->clip.y0, fb->clip.y1);
    const int x1 = mp_clampi(lx + rad + 1, fb->clip.x0, fb->clip.x1);
    const int y1 = mp_clampi(ly + rad + 1, fb->clip.y0, fb->clip.y1);

    mp_gfx_fill_circle(fb, (float)lx, (float)ly, (float)(rad + 3), CAM_C_BG, 210);
    for (int py = y0; py < y1; ++py) {
        int dy = py - ly;
        int gy = mp_clampi((py - (ly - rad)) / 4, 0, (int)MP_VIS_LOUPE_N - 1);
        uint16_t *row = fb->pixels + py * fb->width;
        for (int px = x0; px < x1; ++px) {
            int dx = px - lx;
            if (dx * dx + dy * dy > r2) continue;
            int gx = mp_clampi((px - (lx - rad)) / 4, 0, (int)MP_VIS_LOUPE_N - 1);
            row[px] = loupe[gy * (int)MP_VIS_LOUPE_N + gx];
        }
    }
    mp_canvas_mark_dirty(fb, x0, y0, x1 - x0, y1 - y0);

    /* Center 4x4 sampled pixel target frame + machined chrome loupe ring */
    mp_gfx_stroke_round_rect(fb, lx - 3, ly - 3, 6, 6, 1, 1, MP_C_ORANGE, 255);
    mp_gfx_stroke_circle(fb, (float)lx, (float)ly, (float)rad + 1.0f, 2.0f, MP_C_WHITE, 245);
    mp_gfx_stroke_circle(fb, (float)lx, (float)ly, (float)rad - 0.8f, 1.0f, CAM_C_BG, 190);
}

static void draw_rgb_channel_bar(mp_canvas_t *fb, int y, const char *ch_name,
                                 uint8_t val, uint16_t bar_col)
{
    mp_font_draw(fb, MP_FONT_SM, 140, y - 3, ch_name, bar_col, 255);

    const int tx = 164;
    const int tw = 224;
    const int ty = y + 3;
    mp_gfx_fill_round_rect(fb, tx, ty, tw, 7, 3, mp_rgb565(0x1E2026u));
    int fw = ((int)val * tw + 127) / 255;
    if (fw > 0) {
        if (fw < 6) fw = 6;
        mp_gfx_fill_round_rect(fb, tx, ty, fw, 7, 3, bar_col);
    }

    char vbuf[32];
    snprintf(vbuf, sizeof(vbuf), "%3u", (unsigned)val);
    mp_font_draw_aligned(fb, MP_FONT_SM, 394, y - 3, 54, MP_ALIGN_RIGHT, vbuf, MP_C_TEXT, 255);
}

static void render_tab_color(mp_canvas_t *fb, const cam_state_t *st, const mp_sensors_t *s,
                             const uint16_t *frame, int fw, int fh,
                             bool has_cam, bool en)
{
    bool live = has_cam && (!s || s->camera_streaming);
    /* Interactive top viewfinder (x=18..462, y=50..226) */
    blit_viewfinder(fb, CAM_VF_X, CAM_VF_Y, CAM_VF_W, CAM_COL_VF_H, st, frame, fw, fh, live);

    const int ivx = CAM_VF_X + 2;
    const int ivy = CAM_VF_Y + 2;
    const int ivw = CAM_VF_W - 4;
    const int ivh = CAM_COL_VF_H - 4;

    /* Subtle matching color-region brackets from hello-mosaico chroma/hue detector */
    if (has_cam && !st->uniform_fallback && !st->inspect_pinned) {
        for (unsigned i = 0u; i < st->col_res.match_count && i < 2u; ++i) {
            int bx0, by0, bx1, by1;
            map_box_to_vf(&st->col_res.match_boxes[i], fw, fh,
                          ivx, ivy, ivw, ivh, st->mirror_x, &bx0, &by0, &bx1, &by1);
            draw_corner_brackets(fb, bx0, by0, bx1, by1, 9, 2, MP_C_WHITE, 185);
        }
    }

    mp_gfx_stroke_round_rect(fb, CAM_VF_X, CAM_VF_Y, CAM_VF_W, CAM_COL_VF_H, 12, 1, CAM_C_BEZEL, 240);

    /* Draggable Eyedropper reticle */
    int rx = ivx + (int)(st->pick_nx * (float)ivw + 0.5f);
    int ry = ivy + (int)(st->pick_ny * (float)ivh + 0.5f);
    rx = mp_clampi(rx, ivx + 12, ivx + ivw - 12);
    ry = mp_clampi(ry, ivy + 12, ivy + ivh - 12);

    mp_gfx_stroke_circle(fb, (float)rx, (float)ry, 11.0f, 1.8f, MP_C_WHITE, 245);
    mp_gfx_stroke_circle(fb, (float)rx, (float)ry, 9.2f, 1.0f, CAM_C_BG, 200);
    mp_gfx_line(fb, (float)(rx - 20), (float)ry, (float)(rx - 6), (float)ry, 1.6f, MP_C_ORANGE, 245);
    mp_gfx_line(fb, (float)(rx + 6), (float)ry, (float)(rx + 20), (float)ry, 1.6f, MP_C_ORANGE, 245);
    mp_gfx_line(fb, (float)rx, (float)(ry - 20), (float)rx, (float)(ry - 6), 1.6f, MP_C_ORANGE, 245);
    mp_gfx_line(fb, (float)rx, (float)(ry + 6), (float)rx, (float)(ry + 20), 1.6f, MP_C_ORANGE, 245);

    /* Floating 4x magnified circular pixel loupe (auto-avoids viewport edges) */
    int lx = rx + 54;
    int ly = ry - 24;
    if (lx + 26 > ivx + ivw - 4) lx = rx - 54;
    if (ly - 26 < ivy + 4) ly = ry + 28;
    lx = mp_clampi(lx, ivx + 28, ivx + ivw - 28);
    ly = mp_clampi(ly, ivy + 28, ivy + ivh - 28);

    mp_gfx_line(fb, (float)rx, (float)ry, (float)lx, (float)ly, 1.2f, MP_C_WHITE, 140);
    draw_4x_pixel_loupe(fb, lx, ly, st->col_res.loupe);

    if (!st->picker_moved && !st->inspect_pinned) {
        mp_gfx_fill_round_rect_a(fb, 26, 56, 108, 20, 4, CAM_C_BG, 185);
        mp_font_draw(fb, MP_FONT_SM, 32, 56, en ? "Drag to Pick" : "拖动取色", MP_C_TEXT_TER, 240);
    } else if (st->inspect_pinned) {
        mp_gfx_fill_round_rect_a(fb, 26, 56, 128, 20, 4, CAM_C_BG, 195);
        mp_font_draw(fb, MP_FONT_SM, 32, 56, en ? "Pinned Swatch" : "已锁色卡", MP_C_ORANGE, 250);
    }
    if (!live || st->uniform_fallback) {
        draw_camera_status_banner(fb, s, CAM_VF_X, 188, CAM_VF_W, en);
    }

    /* Bottom Braun / Pantone Colorimeter Card (x=18..462, y=232..356) */
    const int cy0 = 232;
    const int ch = 124;
    mp_gfx_fill_round_rect(fb, CAM_VF_X, cy0, CAM_VF_W, ch, 12, CAM_C_CARD);
    mp_gfx_stroke_round_rect(fb, CAM_VF_X, cy0, CAM_VF_W, ch, 12, 1, CAM_C_BEZEL, 235);

    /* Left Pantone specimen chip (98x104: live color block + ivory paper footer) */
    const int sx = 28;
    const int sy = cy0 + 10;
    const int sw = 98;
    const int sh = 104;
    mp_gfx_fill_round_rect(fb, sx, sy, sw, sh, 8, CAM_C_IVORY);
    mp_gfx_fill_round_rect(fb, sx, sy, sw, 78, 8, mp_rgb565(st->col_res.rgb888));
    mp_gfx_fill_rect(fb, sx, sy + 68, sw, 10, mp_rgb565(st->col_res.rgb888));
    mp_gfx_stroke_round_rect(fb, sx, sy, sw, sh, 8, 1, mp_rgb565(0x464A54u), 210);
    char spec_tag[32];
    snprintf(spec_tag, sizeof(spec_tag), "%uK", (unsigned)st->col_res.kelvin_est);
    mp_font_draw_aligned(fb, MP_FONT_SM, sx + 4, sy + 81, sw - 8, MP_ALIGN_CENTER,
                         spec_tag, CAM_C_INK, 255);

    /* Right readout: #RRGGBB + Perceptual Color Name + HSV/WB + R/G/B bars */
    char hex_s[32];
    snprintf(hex_s, sizeof(hex_s), "#%06X", (unsigned)st->col_res.rgb888);
    mp_font_draw(fb, MP_TYPE_LABEL, 140, cy0 + 6, hex_s, MP_C_TEXT, 255);
    mp_font_draw_aligned(fb, MP_FONT_SM, 290, cy0 + 9, 158, MP_ALIGN_RIGHT,
                         mp_vis_color_name(st->col_res.r, st->col_res.g, st->col_res.b,
                                           st->col_res.h, st->col_res.s, st->col_res.v, en),
                         MP_C_ORANGE, 255);

    char hsv_s[64];
    snprintf(hsv_s, sizeof(hsv_s), "H%03u° S%u%% V%u%% · %s",
             (unsigned)st->col_res.h, (unsigned)st->col_res.s, (unsigned)st->col_res.v,
             mp_vis_tone_name(st->col_res.tone, en));
    mp_font_draw(fb, MP_FONT_SM, 140, cy0 + 35, hsv_s, MP_C_TEXT_SEC, 255);

    draw_rgb_channel_bar(fb, cy0 + 62, "R", st->col_res.r, CAM_C_BAR_R);
    draw_rgb_channel_bar(fb, cy0 + 83, "G", st->col_res.g, CAM_C_BAR_G);
    draw_rgb_channel_bar(fb, cy0 + 104, "B", st->col_res.b, CAM_C_BAR_B);
}

/* ---------- Tab 3: Vision (hello-mosaico Object/Shape/Edge Recognition + AI Report) ---------- */

static const char *vision_scene_label(uint8_t kind, bool en)
{
    switch (kind) {
    case 1u: return en ? "Multi-Object" : "多色静物";
    case 2u: return en ? "High-Contrast" : "高对比图文";
    case 3u: return en ? "Low Light" : "暗景目标";
    case 4u: return en ? "Color Chart" : "多色色块";
    case 0u:
    default: return en ? "Minimal View" : "单目标景";
    }
}

static void draw_metric_mini_bar(mp_canvas_t *fb, int x, int y, const char *lbl,
                                 uint8_t pct, uint16_t col, const char *val_str)
{
    mp_font_draw(fb, MP_FONT_SM, x, y, lbl, MP_C_TEXT_SEC, 255);
    const int bx = x + 54;
    const int bw = 98;
    mp_gfx_fill_round_rect(fb, bx, y + 6, bw, 7, 3, mp_rgb565(0x1E2026u));
    int fw = ((int)pct * bw + 50) / 100;
    if (fw > 0) {
        if (fw < 5) fw = 5;
        mp_gfx_fill_round_rect(fb, bx, y + 6, fw, 7, 3, col);
    }
    mp_font_draw_aligned(fb, MP_FONT_SM, bx + bw + 4, y, 74, MP_ALIGN_RIGHT, val_str, MP_C_TEXT, 255);
}

static void render_tab_vision_frozen(mp_canvas_t *fb, const cam_state_t *st, bool en)
{
    const mp_vis_scene_report_t *rep = &st->vis_frozen;

    /* Left frozen frame thumbnail (x=18..206, y=50..192, 188x142) */
    const int tx = CAM_VF_X;
    const int ty = CAM_VF_Y;
    const int tw = 188;
    const int th = 142;
    mp_gfx_fill_round_rect(fb, tx, ty, tw, th, 10, mp_rgb565(0x0E1014u));
    if (st->frozen_thumb_valid && st->frozen_img) {
        mp_gfx_blit_rgb565_fit(fb, tx + 2, ty + 2, tw - 4, th - 4,
                               st->frozen_img, CAM_FROZEN_W, CAM_FROZEN_H);
        for (unsigned i = 0u; i < rep->obj_count && i < 3u; ++i) {
            mp_vis_box_t tb = {rep->objs[i].x, rep->objs[i].y, rep->objs[i].w, rep->objs[i].h, 0u};
            int bx0, by0, bx1, by1;
            map_box_to_vf(&tb, st->frozen_src_fw > 0 ? st->frozen_src_fw : 160,
                          st->frozen_src_fh > 0 ? st->frozen_src_fh : 120,
                          tx + 2, ty + 2, tw - 4, th - 4, st->frozen_mirror_x, &bx0, &by0, &bx1, &by1);
            draw_corner_brackets(fb, bx0, by0, bx1, by1, 8, 2,
                                 i == 0u ? MP_C_ORANGE : MP_C_OK, 245);
        }
    }
    mp_gfx_stroke_round_rect(fb, tx, ty, tw, th, 10, 1, MP_C_ORANGE, 240);
    mp_gfx_fill_round_rect_a(fb, tx + 6, ty + 6, 86, 20, 4, CAM_C_BG, 210);
    mp_font_draw_aligned(fb, MP_FONT_SM, tx + 8, ty + 6, 82, MP_ALIGN_CENTER,
                         en ? "FROZEN" : "已冻结", MP_C_ORANGE, 255);

    /* Right optical metrics panel (x=214..462, y=50..192, 248x142) */
    const int mx = 214;
    const int my = CAM_VF_Y;
    const int mw = 248;
    const int mh = 142;
    mp_gfx_fill_round_rect(fb, mx, my, mw, mh, 10, CAM_C_CARD);
    mp_gfx_stroke_round_rect(fb, mx, my, mw, mh, 10, 1, CAM_C_BEZEL, 235);
    mp_font_draw(fb, MP_FONT_SM, mx + 12, my + 8,
                 en ? "VISION REPORT" : "AI 视觉结果", MP_C_ORANGE, 255);

    char v1[32], v2[32], v3[32], v4[32];
    snprintf(v1, sizeof(v1), "%u", (unsigned)rep->sharpness_score);
    snprintf(v2, sizeof(v2), "%u", (unsigned)rep->contrast_score);
    snprintf(v3, sizeof(v3), "%u%%", (unsigned)rep->edge_density);
    snprintf(v4, sizeof(v4), "%s", mp_vis_tone_name(rep->tone, en));
    draw_metric_mini_bar(fb, mx + 12, my + 34, en ? "SHRP" : "清度", rep->sharpness_score, MP_C_OK, v1);
    draw_metric_mini_bar(fb, mx + 12, my + 60, en ? "CONT" : "对比", rep->contrast_score, MP_C_ORANGE, v2);
    draw_metric_mini_bar(fb, mx + 12, my + 86, en ? "EDGE" : "边界", rep->edge_density, CAM_C_BAR_B, v3);
    draw_metric_mini_bar(fb, mx + 12, my + 112, en ? "LUMA" : "亮度",
                         (uint8_t)((rep->mean_luma * 100u) / 255u), CAM_C_AMBER, v4);

    /* Bottom detected targets / Real XiaoZhi Cloud Vision card (x=18..462, y=198..356, 444x158) */
    const int cy0 = 198;
    const int ch = 158;
    mp_gfx_fill_round_rect(fb, CAM_VF_X, cy0, CAM_VF_W, ch, 12, CAM_C_CARD);
    mp_gfx_stroke_round_rect(fb, CAM_VF_X, cy0, CAM_VF_W, ch, 12, 1,
                             st->ai_state == MP_VISION_DONE ? MP_C_OK : CAM_C_BEZEL, 235);

    if (st->ai_state == MP_VISION_DONE && st->ai_text[0] != '\0') {
        mp_font_draw(fb, MP_FONT_SM, 32, cy0 + 10,
                     en ? "XIAOZHI VISION RESULT" : "小智识图结果 · AI Vision", MP_C_OK, 255);
        mp_gfx_hline(fb, 30, cy0 + 36, CAM_VF_W - 24, CAM_C_RULE, 255);
        mp_rect_t saved = fb->clip;
        mp_canvas_set_clip(fb, 30, cy0 + 42, CAM_VF_W - 24, 108);
        mp_font_draw_wrapped(fb, MP_FONT_SM, 32, cy0 + 44, CAM_VF_W - 28, 4,
                             st->ai_text, MP_C_TEXT, 255);
        fb->clip = saved;
    } else {
        char hdr[64];
        snprintf(hdr, sizeof(hdr), "%s · %s %u",
                 vision_scene_label(rep->scene_kind, en),
                 en ? "OBJ" : "目标", (unsigned)rep->obj_count);
        mp_font_draw(fb, MP_FONT_SM, 32, cy0 + 10, hdr, MP_C_TEXT, 255);
        mp_gfx_hline(fb, 30, cy0 + 36, CAM_VF_W - 24, CAM_C_RULE, 255);

        if (rep->obj_count == 0u) {
            mp_font_draw_aligned(fb, MP_FONT_BODY, 32, cy0 + 62, CAM_VF_W - 28, MP_ALIGN_CENTER,
                                 en ? "No distinct target detected" : "未检出明显目标",
                                 CAM_C_MUTED, 255);
        } else {
            for (unsigned i = 0u; i < rep->obj_count && i < 3u; ++i) {
                const mp_vis_obj_t *o = &rep->objs[i];
                int ry = cy0 + 44 + (int)i * 28;
                mp_gfx_fill_circle(fb, 40.0f, (float)(ry + 10), 6.0f, mp_rgb565(o->rgb888), 255);
                mp_gfx_stroke_circle(fb, 40.0f, (float)(ry + 10), 6.0f, 1.0f, MP_C_WHITE, 180);

                char line[64];
                snprintf(line, sizeof(line), "%u. %s · %s",
                         i + 1u,
                         mp_vis_color_name(o->r, o->g, o->b, o->hue, o->sat, o->val, en),
                         mp_vis_shape_name(o->shape, en));
                mp_font_draw(fb, MP_FONT_SM, 54, ry, line, i == 0u ? MP_C_TEXT : MP_C_TEXT_TER, 255);

                char conf_s[32];
                snprintf(conf_s, sizeof(conf_s), "%u%% · %u%%",
                         (unsigned)o->area_pct, (unsigned)o->confidence);
                mp_font_draw_aligned(fb, MP_FONT_SM, 310, ry, 138, MP_ALIGN_RIGHT,
                                     conf_s, i == 0u ? MP_C_ORANGE : MP_C_OK, 255);
            }
        }

        mp_font_draw_aligned(fb, MP_FONT_SM, 30, cy0 + 130, CAM_VF_W - 24, MP_ALIGN_CENTER,
                             en ? "Tap Ask AI for XiaoZhi Vision" : "点按右下唤小智深度识图",
                             MP_C_TEXT_SEC, 235);
    }
}

static void render_tab_vision(mp_canvas_t *fb, const cam_state_t *st, const mp_sensors_t *s,
                              const uint16_t *frame, int fw, int fh,
                              bool has_cam, bool en)
{
    if (st->vision_frozen) {
        render_tab_vision_frozen(fb, st, en);
        return;
    }

    bool live = has_cam && (!s || s->camera_streaming);
    /* Live scan viewfinder (x=18..462, y=50..278) */
    blit_viewfinder(fb, CAM_VF_X, CAM_VF_Y, CAM_VF_W, CAM_VIS_VF_H, st, frame, fw, fh, live);

    const int ivx = CAM_VF_X + 2;
    const int ivy = CAM_VF_Y + 2;
    const int ivw = CAM_VF_W - 4;
    const int ivh = CAM_VIS_VF_H - 4;
    const mp_vis_scene_report_t *rep = &st->vis_live;

    /* Live object tracking brackets & non-overlapping recognition tags (strictly below HUD) */
    if (has_cam && !st->uniform_fallback && rep->valid) {
        int tag_x0[MP_VIS_MAX_BOXES], tag_y0[MP_VIS_MAX_BOXES];
        int tag_x1[MP_VIS_MAX_BOXES], tag_y1[MP_VIS_MAX_BOXES];
        int tag_n = 0;
        const int safe_top = ivy + 32;
        const int safe_bot = ivy + ivh - 4;
        for (unsigned i = 0u; i < rep->obj_count && i < MP_VIS_MAX_BOXES; ++i) {
            const mp_vis_obj_t *o = &rep->objs[i];
            mp_vis_box_t tb = {o->x, o->y, o->w, o->h, o->confidence};
            int bx0, by0, bx1, by1;
            map_box_to_vf(&tb, fw, fh, ivx, ivy, ivw, ivh, st->mirror_x, &bx0, &by0, &bx1, &by1);
            if (by0 < safe_top) by0 = safe_top;
            if (by1 > safe_bot) by1 = safe_bot;
            if (by1 < by0 + 18) by1 = mp_clampi(by0 + 18, safe_top + 18, safe_bot);

            uint16_t bcol = (i == 0u) ? MP_C_ORANGE : ((i == 1u) ? MP_C_OK : MP_C_TEXT);
            mp_gfx_stroke_round_rect(fb, bx0 - 1, by0 - 1, bx1 - bx0 + 2, by1 - by0 + 2,
                                     3, 1, CAM_C_BG, 165);
            draw_corner_brackets(fb, bx0, by0, bx1, by1, 11, 2, bcol, 250);

            char tag[64];
            if (i == 0u) {
                snprintf(tag, sizeof(tag), en ? "%s %s %u%%" : "%s%s %u%%",
                         mp_vis_color_name(o->r, o->g, o->b, o->hue, o->sat, o->val, en),
                         mp_vis_shape_name(o->shape, en), (unsigned)o->confidence);
            } else {
                snprintf(tag, sizeof(tag), "%s %u%%",
                         mp_vis_shape_name(o->shape, en), (unsigned)o->confidence);
            }
            int tw = mp_font_measure(MP_FONT_SM, tag) + 12;
            int tx = mp_clampi(bx0, ivx + 4, ivx + ivw - tw - 4);
            int ty = (by0 >= safe_top + 22) ? (by0 - 22) : (by0 + 4);
            /* De-collide stacked tags cleanly */
            for (int pass = 0; pass < 3; ++pass) {
                for (int k = 0; k < tag_n; ++k) {
                    if (tx < tag_x1[k] + 4 && tx + tw + 4 > tag_x0[k] &&
                        ty < tag_y1[k] + 2 && ty + 20 + 2 > tag_y0[k]) {
                        ty = tag_y1[k] + 3;
                    }
                }
            }
            ty = mp_clampi(ty, safe_top + 2, safe_bot - 22);
            if (tag_n < (int)MP_VIS_MAX_BOXES) {
                tag_x0[tag_n] = tx; tag_y0[tag_n] = ty;
                tag_x1[tag_n] = tx + tw; tag_y1[tag_n] = ty + 20;
                tag_n++;
            }
            mp_gfx_fill_round_rect_a(fb, tx, ty, tw, 20, 3, CAM_C_BG, 215);
            mp_font_draw(fb, MP_FONT_SM, tx + 6, ty, tag, bcol, 255);
        }
    }

    mp_gfx_stroke_round_rect(fb, CAM_VF_X, CAM_VF_Y, CAM_VF_W, CAM_VIS_VF_H, 12, 1, CAM_C_BEZEL, 240);
    if (!live || st->uniform_fallback) {
        draw_camera_status_banner(fb, s, CAM_VF_X, 236, CAM_VF_W, en);
    }

    /* Top HUD inside Vision viewfinder */
    mp_gfx_fill_rect_a(fb, ivx, ivy, ivw, 28, CAM_C_BG, 155);
#ifndef ESP_PLATFORM
    {
        char sc_s[32];
        snprintf(sc_s, sizeof(sc_s), "[%s]", cam_sim_scene_name(mp_sim_camera_get_scene(), en));
        mp_font_draw(fb, MP_FONT_SM, 28, 55, sc_s, MP_C_ORANGE, 245);
    }
#else
    {
        char oc_s[32];
        snprintf(oc_s, sizeof(oc_s), "%s %u", en ? "OBJ" : "目标", (unsigned)rep->obj_count);
        mp_font_draw(fb, MP_FONT_SM, 28, 55, oc_s, MP_C_ORANGE, 245);
    }
#endif
    char tele[64];
    snprintf(tele, sizeof(tele), "%s %u · %s %u%%",
             en ? "SHRP" : "清度", (unsigned)rep->sharpness_score,
             en ? "EDGE" : "边界", (unsigned)rep->edge_density);
    mp_font_draw_aligned(fb, MP_FONT_SM, 160, 55, 290, MP_ALIGN_RIGHT, tele, MP_C_TEXT_TER, 245);

    /* Bottom Live Local Vision Instrument Strip (x=18..462, y=284..356) */
    const int cy0 = 284;
    const int ch = 72;
    mp_gfx_fill_round_rect(fb, CAM_VF_X, cy0, CAM_VF_W, ch, 12, CAM_C_CARD);
    mp_gfx_stroke_round_rect(fb, CAM_VF_X, cy0, CAM_VF_W, ch, 12, 1, CAM_C_BEZEL, 235);

    if (st->ai_state == MP_VISION_BUSY) {
        mp_font_draw(fb, MP_FONT_BODY, 32, cy0 + 8,
                     en ? "XiaoZhi is analyzing..." : "小智正在识图...", MP_C_ORANGE, 255);
        mp_font_draw(fb, MP_FONT_SM, 32, cy0 + 44,
                     en ? "Tap Cancel to stop" : "点右下角可取消", MP_C_TEXT_SEC, 255);
    } else if (rep->valid && rep->obj_count > 0u) {
        const mp_vis_obj_t *p = &rep->objs[0];
        mp_gfx_fill_circle(fb, 38.0f, (float)(cy0 + 23), 7.5f, mp_rgb565(p->rgb888), 255);
        mp_gfx_stroke_circle(fb, 38.0f, (float)(cy0 + 23), 7.5f, 1.2f, MP_C_WHITE, 210);

        char top_l[64];
        snprintf(top_l, sizeof(top_l), "%s · %s",
                 mp_vis_color_name(p->r, p->g, p->b, p->hue, p->sat, p->val, en),
                 mp_vis_shape_name(p->shape, en));
        mp_font_draw(fb, MP_FONT_BODY, 54, cy0 + 8, top_l, MP_C_TEXT, 255);

        char conf_r[32];
        snprintf(conf_r, sizeof(conf_r), "%u%%", (unsigned)p->confidence);
        mp_font_draw_aligned(fb, MP_TYPE_LABEL, 348, cy0 + 9, 100, MP_ALIGN_RIGHT,
                             conf_r, MP_C_ORANGE, 255);

        char sub_l[96];
        snprintf(sub_l, sizeof(sub_l), "%s · %s%u · %s · %s",
                 vision_scene_label(rep->scene_kind, en),
                 en ? "CON " : "对比", (unsigned)rep->contrast_score,
                 mp_vis_tone_name(rep->tone, en),
                 en ? "Shutter Report" : "点快门冻结结果");
        mp_font_draw(fb, MP_FONT_SM, 30, cy0 + 44, sub_l, MP_C_TEXT_SEC, 255);
    } else {
        mp_font_draw(fb, MP_FONT_BODY, 32, cy0 + 10,
                     en ? "Scanning Scene..." : "视觉实时扫描中...", MP_C_TEXT, 255);
        mp_font_draw(fb, MP_FONT_SM, 32, cy0 + 44,
                     en ? "Aim at object · Press Shutter" : "对准目标 · 按快门识图",
                     MP_C_TEXT_SEC, 255);
    }
}

/* ---------- Mechanical Shutter & Action Deck ---------- */

static void draw_shutter_deck(mp_canvas_t *fb, const cam_state_t *st, bool en,
                              bool shutter_flashing, int photo_count)
{
    const float cx = (float)CAM_SHUTTER_CX;
    const float cy = (float)CAM_DECK_CY;

    /* Center machined concentric chrome-and-orange mechanical release button */
    mp_gfx_fill_circle(fb, cx, cy, 31.0f, mp_rgb565(0x121418u), 255);
    mp_gfx_fill_circle(fb, cx, cy, 28.0f, CAM_C_CHROME, 255);
    mp_gfx_stroke_circle(fb, cx, cy, 26.8f, 1.4f, CAM_C_CHROME_MID, 255);
    mp_gfx_arc(fb, cx, cy, 27.0f, 1.8f, 205.0f, 120.0f, MP_C_WHITE, 210);
    mp_gfx_fill_circle(fb, cx, cy, 23.0f, CAM_C_BG, 255);

    if (st->tab == 0u) {
        uint16_t cap_c = shutter_flashing ? MP_C_WHITE : MP_C_ORANGE;
        mp_gfx_fill_circle(fb, cx, cy, 21.0f, cap_c, 255);
        mp_gfx_stroke_circle(fb, cx, cy, 14.0f, 1.2f, CAM_C_BG, 65);
        mp_gfx_arc(fb, cx, cy, 18.5f, 1.5f, 210.0f, 95.0f, MP_C_WHITE, 95);
    } else if (st->tab == 1u) {
        if (st->sentry_armed) {
            mp_gfx_fill_circle(fb, cx, cy, 21.0f, CAM_C_RED, 255);
            mp_gfx_stroke_circle(fb, cx, cy, 9.5f, 2.0f, MP_C_WHITE, 235);
        } else {
            mp_gfx_fill_circle(fb, cx, cy, 21.0f, mp_rgb565(0x23262Du), 255);
            mp_gfx_fill_circle(fb, cx, cy, 7.5f, CAM_C_RED, 245);
        }
    } else if (st->tab == 2u) {
        mp_gfx_fill_circle(fb, cx, cy, 21.0f, MP_C_ORANGE, 255);
        mp_gfx_fill_circle(fb, cx, cy, 14.0f, mp_rgb565(st->col_res.rgb888), 255);
        mp_gfx_stroke_circle(fb, cx, cy, 14.0f, 1.5f, MP_C_WHITE, 235);
    } else {
        /* Tab 3 Vision iris / freeze toggle */
        mp_gfx_fill_circle(fb, cx, cy, 21.0f,
                           st->vision_frozen ? MP_C_OK : MP_C_ORANGE, 255);
        mp_gfx_stroke_circle(fb, cx, cy, 11.0f, 1.6f, MP_C_WHITE, 240);
        mp_gfx_fill_circle(fb, cx, cy, 3.5f, MP_C_WHITE, 255);
    }

    /* Minimal flanking controls (zero pill clutter) */
    if (st->tab <= 1u) {
        uint16_t fl_c = st->flash_on ? MP_C_ORANGE : MP_C_TEXT_TER;
        float bx = 50.0f;
        mp_gfx_line(fb, bx + 3.0f, cy - 11.0f, bx - 4.0f, cy + 1.0f, 2.2f, fl_c, 255);
        mp_gfx_line(fb, bx - 4.0f, cy + 1.0f, bx + 4.0f, cy + 1.0f, 2.2f, fl_c, 255);
        mp_gfx_line(fb, bx + 4.0f, cy + 1.0f, bx - 2.0f, cy + 12.0f, 2.2f, fl_c, 255);
        mp_font_draw(fb, MP_FONT_SM, 68, CAM_DECK_CY - 11,
                     st->flash_on ? (en ? "Flash ON" : "补光 开")
                                  : (en ? "Flash" : "补光"),
                     fl_c, 255);

        const int ix = 342;
        const int iy = CAM_DECK_CY - 13;
        mp_gfx_stroke_round_rect(fb, ix, iy, 30, 26, 4, 1,
                                 photo_count > 0 ? MP_C_TEXT : MP_C_GRAY4, 240);
        mp_gfx_fill_rect(fb, ix + 4, iy + 5, 22, 16,
                         photo_count > 0 ? mp_rgb565(0x2B2D34u) : mp_rgb565(0x141519u));
        mp_gfx_fill_rect(fb, ix + 4, iy + 2, 4, 2, MP_C_ORANGE);
        mp_gfx_fill_rect(fb, ix + 13, iy + 2, 4, 2, MP_C_ORANGE);
        mp_gfx_fill_rect(fb, ix + 22, iy + 2, 4, 2, MP_C_ORANGE);
        if (photo_count > 0) {
            mp_gfx_fill_circle(fb, (float)(ix + 25), (float)(iy + 17), 3.0f, MP_C_ORANGE, 255);
        }
        char v_lbl[32];
        bool saving = mp_photo_save_pending();
        if (saving) snprintf(v_lbl, sizeof(v_lbl), "%s", en ? "Saving" : "保存中");
        else snprintf(v_lbl, sizeof(v_lbl), "%s %02d", en ? "Vault" : "相册", photo_count);
        mp_font_draw(fb, MP_FONT_SM, 380, CAM_DECK_CY - 11, v_lbl,
                     saving ? MP_C_ORANGE : photo_count > 0 ? MP_C_TEXT : MP_C_TEXT_SEC, 255);
    } else if (st->tab == 2u) {
        /* 4-slot live pinned palette strip on left */
        for (int i = 0; i < 4; ++i) {
            float sx = (float)(42 + i * 36);
            if (i < (int)st->pinned_count) {
                mp_gfx_fill_circle(fb, sx, cy, 12.0f, mp_rgb565(st->pinned_rgb[i]), 255);
                bool sel = st->inspect_pinned && ((int)st->active_pin_slot == i);
                mp_gfx_stroke_circle(fb, sx, cy, 12.0f, sel ? 2.0f : 1.2f,
                                     sel ? MP_C_ORANGE : mp_rgb565(0x646874u), 240);
            } else {
                mp_gfx_stroke_circle(fb, sx, cy, 11.0f, 1.0f, mp_rgb565(0x32353Eu), 200);
            }
        }
        mp_font_draw_aligned(fb, MP_FONT_SM, 294, CAM_DECK_CY - 22, 158, MP_ALIGN_RIGHT,
                             en ? "4-Slot Palette" : "4槽色板", MP_C_TEXT_SEC, 255);
        mp_font_draw_aligned(fb, MP_FONT_SM, 294, CAM_DECK_CY + 1, 158, MP_ALIGN_RIGHT,
                             en ? "Tap Lock" : "点按锁色", MP_C_ORANGE, 255);
    } else {
        /* Tab 3 Left: Rescan (when frozen) or Scene/Flash (when live) */
        if (st->vision_frozen) {
            mp_font_draw(fb, MP_FONT_SM, 32, CAM_DECK_CY - 11,
                         en ? "< Rescan" : "< 重测", MP_C_TEXT, 255);
        } else {
#ifndef ESP_PLATFORM
            char sc_b[48];
            snprintf(sc_b, sizeof(sc_b), "%s %s", en ? "Scene" : "场景",
                     cam_sim_scene_name(mp_sim_camera_get_scene(), en));
            mp_font_draw(fb, MP_FONT_SM, 28, CAM_DECK_CY - 11, sc_b, MP_C_TEXT_TER, 255);
#else
            mp_font_draw(fb, MP_FONT_SM, 32, CAM_DECK_CY - 11,
                         st->flash_on ? (en ? "Flash ON" : "补光 开")
                                      : (en ? "Flash" : "补光"),
                         st->flash_on ? MP_C_ORANGE : MP_C_TEXT_TER, 255);
#endif
        }

        /* Tab 3 Right: AI XiaoZhi Vision Handoff */
        uint16_t ai_c = (st->ai_state == MP_VISION_BUSY) ? MP_C_TEXT_SEC : MP_C_ORANGE;
        mp_gfx_fill_circle(fb, 348.0f, cy, 4.5f, ai_c, 255);
        mp_font_draw_aligned(fb, MP_FONT_SM, 356, CAM_DECK_CY - 11, 96, MP_ALIGN_RIGHT,
                             st->ai_state == MP_VISION_BUSY
                                 ? (en ? "Cancel" : "取消")
                                 : (en ? "Ask AI" : "唤小智"),
                             ai_c, 255);
    }
}

static void cam_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb)
{
    cam_state_t *st = (cam_state_t *)state;
    bool en = ctx->lang_en;

    const uint16_t *frame = st->last_frame;
    int fw = st->last_fw, fh = st->last_fh;
    uint32_t seq = st->frame_seq;
    bool has_cam = (frame != NULL && fw > 0 && fh > 0);
    if (!has_cam && ctx->camera_grab_frame &&
        ctx->camera_grab_frame(ctx, &frame, &fw, &fh, &seq) && frame) {
        has_cam = true;
    }
    bool shutter_flashing = (ctx->now_ms < st->shutter_end_ms);
    int photo_cnt = mp_hw_photo_count();

#ifndef MP_UI_INSPECT
    bool streaming = (!ctx->sensors || ctx->sensors->camera_streaming);
#ifndef ESP_PLATFORM
    uint8_t sim_scene = mp_sim_camera_get_scene();
#endif
    bool vf_only = false;
    if (st->tab == 0u) {
        bool chrome_same = fb->preserved && st->rend_valid && st->rend_tab == 0u &&
            st->rend_mirror == st->mirror_x && st->rend_flash == st->flash_on &&
            st->rend_en == en && st->rend_photos == photo_cnt &&
            !shutter_flashing && !st->rend_shutter;
        if (chrome_same &&
            st->rend_frame == frame && st->rend_fw == fw && st->rend_fh == fh &&
            st->rend_seq == seq && st->rend_uniform == st->uniform_fallback &&
            st->rend_streaming == streaming && st->rend_focus == st->focus_score &&
            st->rend_ev == st->ev_x10
#ifndef ESP_PLATFORM
            && st->rend_sim_scene == sim_scene
#endif
            ) {
            fb->no_change = true;
            return;
        }
        vf_only = chrome_same && has_cam && streaming && !st->uniform_fallback &&
                  st->rend_streaming && !st->rend_uniform;
        st->rend_valid = true;
        st->rend_tab = 0u;
        st->rend_frame = frame;
        st->rend_fw = fw;
        st->rend_fh = fh;
        st->rend_seq = seq;
        st->rend_mirror = st->mirror_x;
        st->rend_flash = st->flash_on;
        st->rend_uniform = st->uniform_fallback;
        st->rend_streaming = streaming;
        st->rend_shutter = shutter_flashing;
        st->rend_en = en;
        st->rend_photos = photo_cnt;
        st->rend_focus = st->focus_score;
        st->rend_ev = st->ev_x10;
#ifndef ESP_PLATFORM
        st->rend_sim_scene = sim_scene;
#endif
        if (vf_only) {
            /* Clear the 4 rounded-corner squares so the alpha-240 bezel does not double-blend. */
            const int cs = 14;
            mp_gfx_fill_rect(fb, CAM_VF_X, CAM_VF_Y, cs, cs, CAM_C_BG);
            mp_gfx_fill_rect(fb, CAM_VF_X + CAM_VF_W - cs, CAM_VF_Y, cs, cs, CAM_C_BG);
            mp_gfx_fill_rect(fb, CAM_VF_X, CAM_VF_Y + CAM_VF_H - cs, cs, cs, CAM_C_BG);
            mp_gfx_fill_rect(fb, CAM_VF_X + CAM_VF_W - cs, CAM_VF_Y + CAM_VF_H - cs, cs, cs, CAM_C_BG);
            render_tab_photo(fb, st, ctx->sensors, frame, fw, fh, has_cam, ctx->now_ms, en);
            return;
        }
    } else {
        st->rend_valid = false;
    }
#endif

    mp_canvas_clear(fb, CAM_C_BG);

    const char *title = en ? "Camera" : "相机";
    const char *hdr_right = NULL;
    uint16_t hdr_r_col = MP_C_TEXT_SEC;
    if (st->tab == 0u) {
        title = en ? "Camera" : "相机";
        hdr_right = st->mirror_x ? (en ? "MIRROR" : "镜像") : (en ? "NORMAL" : "正像");
        hdr_r_col = st->mirror_x ? MP_C_ORANGE : MP_C_TEXT_SEC;
    } else if (st->tab == 1u) {
        title = en ? "Motion" : "移动识别";
        hdr_right = en ? "Reset" : "校准";
        hdr_r_col = MP_C_TEXT_SEC;
    } else if (st->tab == 2u) {
        title = en ? "Color" : "颜色检测";
        hdr_right = en ? "Center" : "回中";
        hdr_r_col = MP_C_TEXT_SEC;
    } else {
        title = en ? "Vision" : "图片识别";
        hdr_right = en ? "Vault" : "相册";
        hdr_r_col = MP_C_TEXT_SEC;
    }
    mp_compact_header(fb, title, hdr_right, hdr_r_col);

    if (st->tab == 0u) {
        render_tab_photo(fb, st, ctx->sensors, frame, fw, fh, has_cam, ctx->now_ms, en);
    } else if (st->tab == 1u) {
        render_tab_motion(fb, st, ctx->sensors, ctx->store, frame, fw, fh, has_cam,
                          ctx->store->sentry_events_total,
                          ctx->store->sentry_last_epoch_s,
                          ctx->now_ms, en);
    } else if (st->tab == 2u) {
        render_tab_color(fb, st, ctx->sensors, frame, fw, fh, has_cam, en);
    } else {
        render_tab_vision(fb, st, ctx->sensors, frame, fw, fh, has_cam, en);
    }

    draw_shutter_deck(fb, st, en, shutter_flashing, photo_cnt);

    const char *tabs[4] = {
        en ? "Photo" : "拍照",
        en ? "Motion" : "移动",
        en ? "Color" : "测色",
        en ? "Vision" : "识图",
    };
    mp_compact_tabs(fb, tabs, 4, st->tab);
}

static bool cam_mcp_cmd(mp_ctx_t *ctx, void *state, const char *action,
                        int32_t p1, const char *p2, char *reply, size_t cap)
{
    cam_state_t *st = (cam_state_t *)state;
    if (!action) return false;

    if (strcmp(action, "flash") == 0) {
        st->flash_on = (p1 != 0);
        if (ctx->camera_set_flash) ctx->camera_set_flash(ctx, st->flash_on);
        if (reply && cap > 0u) {
            snprintf(reply, cap, "{\"flash\":%s}", st->flash_on ? "true" : "false");
        }
        return true;
    }
    if (strcmp(action, "sentry") == 0) {
        if (st->tab == 3u) cam_unfreeze_vision(st);
        st->tab = 1u;
        st->sentry_armed = (p1 != 0);
        cam_reset_motion(st);
        st->last_vis_seq = 0u;
        if (reply && cap > 0u) {
            snprintf(reply, cap, "{\"sentry_armed\":%s}", st->sentry_armed ? "true" : "false");
        }
        return true;
    }
    if (strcmp(action, "sens") == 0) {
        st->sentry_sens = (uint8_t)mp_clampi((int)p1, 1, 3);
        st->last_vis_seq = 0u;
        return true;
    }
    if (strcmp(action, "mode") == 0 || strcmp(action, "tab") == 0) {
        uint8_t next = (uint8_t)mp_clampi((int)p1, 0, 3);
        if (p2 && p2[0]) {
            if (strcmp(p2, "preview") == 0 || strcmp(p2, "photo") == 0) next = 0u;
            else if (strcmp(p2, "sentry") == 0 || strcmp(p2, "motion") == 0) next = 1u;
            else if (strcmp(p2, "color") == 0) next = 2u;
            else if (strcmp(p2, "vision") == 0 || strcmp(p2, "recognize") == 0) next = 3u;
        }
        if (st->tab == 3u && next != 3u) cam_unfreeze_vision(st);
        st->tab = next;
        st->last_vis_seq = 0u;
        st->last_color_ms = 0u;
        if (next == 1u) cam_reset_motion(st);
        return true;
    }
    if (strcmp(action, "vision") == 0 || strcmp(action, "recognize") == 0) {
        cam_unfreeze_vision(st);
        st->tab = 3u;
        cam_seed_initial_frame(ctx, st);
        if (reply && cap > 0u) {
            const mp_vis_scene_report_t *rep = &st->vis_live;
            if (rep->valid && rep->obj_count > 0u) {
                const mp_vis_obj_t *o = &rep->objs[0];
                snprintf(reply, cap, "{\"objects\":%u,\"top\":\"%s %s\",\"conf\":%u,\"sharp\":%u}",
                         (unsigned)rep->obj_count,
                         mp_vis_color_name(o->r, o->g, o->b, o->hue, o->sat, o->val, true),
                         mp_vis_shape_name(o->shape, true),
                         (unsigned)o->confidence, (unsigned)rep->sharpness_score);
            } else {
                snprintf(reply, cap, "{\"objects\":0,\"sharp\":%u}", (unsigned)rep->sharpness_score);
            }
        }
        return true;
    }
#ifndef ESP_PLATFORM
    if (strcmp(action, "scene") == 0) {
        mp_sim_camera_set_scene((uint8_t)(p1 & 3));
        mp_vis_reset(&st->vis);
        cam_unfreeze_vision(st);
        st->last_vis_seq = 0u;
        st->last_color_ms = 0u;
        return true;
    }
#endif
    return false;
}

static bool cam_back(mp_ctx_t *ctx, void *state)
{
    cam_state_t *st = (cam_state_t *)state;
    if (st && st->tab == 3u && (st->vision_frozen || st->ai_state == MP_VISION_BUSY)) {
        cam_unfreeze_vision(st);
        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        return true;
    }
    return false;
}

const mp_app_desc_t mp_app_camera = {
    .id = MP_APP_CAMERA,
    .slug = "camera",
    .name_zh = "相机",
    .name_en = "Camera",
    .icon = MP_ICO_CAMERA,
    .page = 0,
    .slot = 1,
    .flags = MP_APP_FLAG_NEEDS_CAMERA | MP_APP_FLAG_NEEDS_MAG | MP_APP_FLAG_KEEP_AWAKE,
    .state_size = sizeof(cam_state_t),
    .on_enter = cam_enter,
    .on_exit = cam_exit,
    .on_input = cam_input,
    .on_tick = cam_tick,
    .on_render = cam_render,
    .on_back = cam_back,
    .on_mcp_cmd = cam_mcp_cmd,
};
