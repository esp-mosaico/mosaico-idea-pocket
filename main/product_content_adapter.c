// SPDX-License-Identifier: Apache-2.0
/**
 * Mosaico Pocket ABI v3 product adapter for mosaico-idea-sdk v0.9.2.
 *
 * All large buffers (480x480 RGB565 surface, 64 KiB active-app arena, and
 * mp_shell_t) are allocated from PSRAM so static internal SRAM stays minimal.
 */
/* Enable only the product's two diagnostic tags in warning-level builds. */
#if defined(ESP_PLATFORM) && !defined(LOG_LOCAL_LEVEL)
#define LOG_LOCAL_LEVEL ESP_LOG_INFO
#endif
#include "product_content_adapter.h"

#include <stdlib.h>
#include <string.h>

#include "mosaico_board_product.h"
#include "mosaico_product_manifest.h"
#include "mosaico_runtime.h"
#include "mosaico_touch.h"
#include "mp_hw_bridge.h"
#include "mp_mcp_tools.h"
#include "mp_camera_vision.h"
#include "mp_shell.h"
#include "mp_theme.h"
#include "mp_tz.h"
#include "mp_care_rules.h"

#ifdef ESP_PLATFORM
#include <stdatomic.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_mcp_engine.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
extern esp_err_t mp_vibe_prepare_reset(void);
#endif

#ifdef MOSAICO_PRODUCT_SCENE
#include "esp_gsp.h"
#include "mosaico_product_scene.h"
#include "mosaico_system_product.h"
#endif

/* Persisted settings blob referenced by product_state_descriptor_get() */
static mp_store_t s_store;

#ifdef ESP_PLATFORM
/* The UI owner applies this cap to startup, wake, live changes and fades.
 * Matches private mosaico_core/private/board/mosaico_runtime_hw.h:40. */
void __real_mosaico_hw_set_backlight(uint8_t pct);
void __wrap_mosaico_hw_set_backlight(uint8_t pct);
void __wrap_mosaico_hw_set_backlight(uint8_t pct)
{
    __real_mosaico_hw_set_backlight(mp_display_output(&s_store, pct));
}
#endif
static bool s_store_inited = false;

typedef struct {
    bool started;
    bool canvas_bound;
    bool mic_tap_active;
    bool audio_stream_open;
    uint32_t now_ms;
    uint32_t last_sensor_ms;
    uint32_t silent_frames;
    mp_shell_t *shell;
    uint16_t *fb_pixels;
    uint8_t *app_arena;
    mp_canvas_t canvas;
    mosaico_key_detector_t ai_key;
    mosaico_key_detector_t boot_key;
    bool touch_active;
    bool pinch_captured;
    bool ai_end_on_release;
    bool defer_modal_sync;
    bool was_sys_overlay;
    bool was_panel_blocking;
    bool has_stepped;
    uint32_t last_step_ms;
    int16_t last_px;
    int16_t last_py;
    uint32_t last_activity_up_ms;
    bool has_activity_up;
    uint8_t last_rendered_rot;
#ifdef MOSAICO_PRODUCT_SCENE
    void *gsp_timer;
    bool pinch_bound;
#endif
#ifdef ESP_PLATFORM
    uint32_t perf_win_start_ms;
    uint32_t perf_frames;
    uint64_t perf_render_sum_us;
    uint32_t perf_render_max_us;
    uint32_t perf_interval_max_ms;
    int perf_last_view;
    int perf_last_app;
    mosaico_board_product_audio_stream_t audio_stream;
    TaskHandle_t audio_task;
    _Atomic bool audio_task_stop;
    _Atomic bool audio_task_done;
    _Atomic bool muted_atomic;
#endif
} pocket_adapter_t;

static pocket_adapter_t s_prod;

#ifdef ESP_PLATFORM
/* Invoked from the board runtime tick, serialized with product events. */
static void cb_scheduler_delivered(uint32_t id, const char *text, void *ctx)
{
    (void)ctx;
    if (s_prod.started && s_prod.shell) mp_notify_delivered(&s_prod.shell->ctx, id, text);
}

/* Called by the MCP encoder. Never log tool arguments or replies. */
static void cb_report_mcp_page(unsigned bytes, int count, bool next)
{
    ESP_LOGI("mp_mcp", "tools/list bytes=%u tools=%d next=%d vision_session=%d",
             bytes, count, next ? 1 : 0, mp_vision_session() != 0);
}

static esp_err_t cb_vibe_prepare_reset(void *ctx)
{
    (void)ctx;
    return mp_vibe_prepare_reset();
}
#endif
static mosaico_mode_t s_modes[MOSAICO_SPEC_MAX_MODES];
static mosaico_guide_line_t s_guide[1];
static mosaico_theme_t s_themes[1] = {
    {
        .key = "mosaico-pocket",
        .zh = NULL,
        .en = NULL,
        .acc = { .red = 0xFF, .green = 0x4C, .blue = 0x01 },
        .tag_zh = NULL,
        .tag_en = NULL,
    },
};

mp_store_t *product_persistent_store(void)
{
    if (!s_store_inited) {
        mp_store_defaults(&s_store);
        s_store_inited = true;
    }
    return &s_store;
}

static void *psram_alloc(size_t bytes)
{
#ifdef ESP_PLATFORM
    return heap_caps_calloc(1, bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    return calloc(1, bytes);
#endif
}

static bool camera_blocking_overlay(void)
{
    const mosaico_state_t *st = mosaico_rt_state();
    if (st && (st->off || st->panel_open || st->boot_stage)) return true;
    return mosaico_rt_setup_active();
}

static bool system_overlay_active(void)
{
    return camera_blocking_overlay() || mosaico_rt_voice_overlay_active();
}

/* Platform callbacks wired from mp_shell -> mosaico_runtime / hw bridge */
static void cb_set_brightness(mp_ctx_t *ctx, uint8_t pct)
{
    (void)ctx;
    (void)mosaico_rt_set_brightness(pct);
}

static void cb_set_volume(mp_ctx_t *ctx, uint8_t pct)
{
    (void)ctx;
    (void)mosaico_rt_set_volume(pct);
}

static void cb_set_muted(mp_ctx_t *ctx, bool muted)
{
    (void)ctx;
#ifdef ESP_PLATFORM
    atomic_store_explicit(&s_prod.muted_atomic, muted, memory_order_release);
#endif
    (void)mosaico_rt_set_speaker_muted(muted);
}

static void cb_set_haptics(mp_ctx_t *ctx, bool on)
{
    (void)ctx;
    (void)mosaico_rt_set_haptic_feedback(on);
}

static void cb_set_ui_sounds(mp_ctx_t *ctx, bool on)
{
    (void)ctx;
    mosaico_rt_set_ui_sounds(on);
}

static void cb_set_idle_sleep(mp_ctx_t *ctx, uint8_t option)
{
    (void)ctx;
    if (option == MP_SLEEP_2_MIN) {
        (void)mosaico_rt_set_idle_sleep_minutes(2u);
    } else if (option < (uint8_t)MOSAICO_IDLE_SLEEP_OPTION_COUNT) {
        (void)mosaico_rt_set_idle_sleep_option((mosaico_idle_sleep_option_t)option);
    }
}

static void close_shell_overlays_for_system(mp_shell_t *sh)
{
    if (!sh) return;
    if (sh->touch.down || sh->touch.pinching || sh->notices.down) mp_shell_cancel_touch(sh);
    mp_shell_close_settings(sh);
    mp_shell_set_cc(sh, false);
    sh->switcher_open = false;
    sh->voice_expanded = false;
    sh->notices.open = sh->notices.clear = sh->notices.dialog = false;
    sh->dirty = true;
}

#ifdef MOSAICO_PRODUCT_SCENE
static void sync_product_modal_only(pocket_adapter_t *p)
{
    if (!p || !p->shell) return;
    if (p->defer_modal_sync) {
        p->defer_modal_sync = false;
        if (system_overlay_active()) return;
    }
    if (system_overlay_active()) return;
    mosaico_rt_set_product_modal(mp_shell_is_modal(p->shell));
}
#endif

static void cb_open_wifi(mp_ctx_t *ctx)
{
    (void)ctx;
    if (s_prod.shell) {
        mp_shell_open_settings(s_prod.shell, MP_SET_PAGE_WIFI);
    }
}

static void cb_open_system_panel(mp_ctx_t *ctx)
{
    if (s_prod.shell) close_shell_overlays_for_system(s_prod.shell);
    s_prod.defer_modal_sync = true;
    mosaico_rt_set_product_modal(false);
    if (!mosaico_rt_open_control_center()) {
        s_prod.defer_modal_sync = false;
        if (s_prod.shell) {
            if (!system_overlay_active()) {
                mosaico_rt_set_product_modal(mp_shell_is_modal(s_prod.shell));
            }
            bool en = (ctx && ctx->lang_en);
            mp_shell_toast(s_prod.shell, en ? "Control center unavailable" : "暂无法打开系统面板");
        }
    }
}

static void cb_open_voice_activation(mp_ctx_t *ctx)
{
    if (s_prod.shell && !s_prod.shell->sensors.wifi_online) {
        cb_open_wifi(ctx);
        return;
    }
    if (!s_prod.shell) return;
    close_shell_overlays_for_system(s_prod.shell);
    if (s_prod.shell->sensors.xiaozhi_activation_code[0] == '\0') {
        (void)mp_hw_xiaozhi_retry_binding();
    }
    mp_shell_open_app(s_prod.shell, MP_APP_XIAOZHI, 0);
    s_prod.defer_modal_sync = false;
    if (!system_overlay_active()) {
        mosaico_rt_set_product_modal(mp_shell_is_modal(s_prod.shell));
    }
}

static void cb_set_language(mp_ctx_t *ctx, bool lang_en)
{
    (void)ctx;
    mosaico_rt_set_language(lang_en);
}

static void cb_factory_reset(mp_ctx_t *ctx)
{
    (void)ctx;
    mosaico_rt_factory_reset();
}

static bool cb_trigger_xiaozhi(mp_ctx_t *ctx, const char *prompt)
{
    bool en = (ctx && ctx->lang_en);
    if (s_prod.shell && !s_prod.shell->sensors.wifi_online) {
        mp_shell_toast(s_prod.shell, en ? "Connect Wi-Fi first" : "请先连接 Wi-Fi");
        cb_open_wifi(ctx);
        return false;
    }
    if (s_prod.shell &&
        (s_prod.shell->sensors.xiaozhi_binding_state == (uint8_t)MP_XZ_BIND_REQUIRED ||
         s_prod.shell->sensors.xiaozhi_activation_code[0] != '\0')) {
        cb_open_voice_activation(ctx);
        return false;
    }
    if (s_prod.shell) mp_shell_finish_recording(s_prod.shell);
    bool ok = false;
#ifdef ESP_PLATFORM
    if (prompt && prompt[0]) {
        esp_err_t err = mosaico_board_voice_prompt(prompt);
        if (err == ESP_ERR_INVALID_STATE && s_prod.shell && s_prod.shell->sensors.xiaozhi_ready) {
            /* Clear any lingering passive follow-up window and retry once immediately */
            (void)mosaico_rt_voice_cancel();
            err = mosaico_board_voice_prompt(prompt);
        }
        ok = (err == ESP_OK);
    } else {
        if (s_prod.shell) {
            mp_shell_close_settings(s_prod.shell);
            mp_shell_set_cc(s_prod.shell, false);
        }
        ok = mosaico_rt_voice_start_handsfree();
    }
#else
    (void)prompt;
    ok = mosaico_rt_voice_start_handsfree();
#endif
    if (ok && prompt && prompt[0]) mp_shell_prompt_accepted(s_prod.shell);
    if (!ok && s_prod.shell) {
        mosaico_rt_set_product_modal(mp_shell_is_modal(s_prod.shell));
        mp_shell_toast(s_prod.shell, en ? "XiaoZhi busy / connecting" : "小智忙碌或连接中，请稍后重试");
    }
    return ok;
}

static void cb_request_save(mp_ctx_t *ctx)
{
    (void)ctx;
    (void)mosaico_board_product_state_save();
}

#ifdef ESP_PLATFORM
static void mic_tap_cb(const int16_t *mono_pcm, size_t sample_count, void *user_context)
{
    pocket_adapter_t *p = (pocket_adapter_t *)user_context;
    if (!p || !p->started || !p->shell || !mono_pcm || sample_count == 0) return;
    mp_dsp_feed(&p->shell->dsp, mono_pcm, sample_count);
    mp_audio_echo_feed_mic(&p->shell->audio, mono_pcm, sample_count);
}
#endif

static inline void phys_to_logical(uint8_t rot, int16_t px, int16_t py, int16_t *lx, int16_t *ly)
{
    int x = mp_clampi((int)px, 0, MP_LCD_W - 1);
    int y = mp_clampi((int)py, 0, MP_LCD_H - 1);
    switch (rot & 3u) {
    case 1u:
        *lx = (int16_t)y;
        *ly = (int16_t)((MP_LCD_W - 1) - x);
        break;
    case 2u:
        *lx = (int16_t)((MP_LCD_W - 1) - x);
        *ly = (int16_t)((MP_LCD_H - 1) - y);
        break;
    case 3u:
        *lx = (int16_t)((MP_LCD_H - 1) - y);
        *ly = (int16_t)x;
        break;
    default:
        *lx = (int16_t)x;
        *ly = (int16_t)y;
        break;
    }
}

#ifdef MOSAICO_PRODUCT_SCENE
static void pocket_canvas_timer_cb(esp_gsp_handle_t ui, void *ctx);

static bool pocket_pinch_cb(esp_gsp_handle_t ui, const esp_gsp_pinch_event_t *event, void *ctx)
{
    (void)ui;
    pocket_adapter_t *p = ctx;
    if (!p->started || !p->shell || !event) return false;
    mp_input_type_t type;
    switch (event->phase) {
    case ESP_GSP_PINCH_BEGIN:  type = MP_INP_PINCH_BEGIN; break;
    case ESP_GSP_PINCH_UPDATE: type = MP_INP_PINCH_UPDATE; break;
    case ESP_GSP_PINCH_END:    type = MP_INP_PINCH_END; break;
    default:                   type = MP_INP_CANCEL; break;
    }
    uint32_t now = mosaico_rt_now_ms();
    bool accepted = mp_shell_pinch(p->shell, system_overlay_active() ? MP_INP_CANCEL : type,
                                   event->relative_scale_q16, now);
    if (type == MP_INP_PINCH_BEGIN) p->pinch_captured = accepted;
    if (p->pinch_captured) {
        p->touch_active = false;
        p->has_activity_up = true;
        p->last_activity_up_ms = now;
        if (type == MP_INP_PINCH_END || type == MP_INP_CANCEL) p->pinch_captured = false;
    }
    return accepted;
}

static inline void logical_rect_to_phys(uint8_t rot, int lx0, int ly0, int lx1, int ly1,
                                        int *px0, int *py0, int *px1, int *py1)
{
    int x0, y0, x1, y1;
    switch (rot & 3u) {
    case 1u:
        x0 = (MP_LCD_W - 1) - ly1;
        x1 = (MP_LCD_W - 1) - ly0;
        y0 = lx0;
        y1 = lx1;
        break;
    case 2u:
        x0 = (MP_LCD_W - 1) - lx1;
        x1 = (MP_LCD_W - 1) - lx0;
        y0 = (MP_LCD_H - 1) - ly1;
        y1 = (MP_LCD_H - 1) - ly0;
        break;
    case 3u:
        x0 = ly0;
        x1 = ly1;
        y0 = (MP_LCD_H - 1) - lx1;
        y1 = (MP_LCD_H - 1) - lx0;
        break;
    default:
        x0 = lx0; y0 = ly0; x1 = lx1; y1 = ly1;
        break;
    }
    x0 = mp_clampi(x0, 0, MP_LCD_W - 1) & ~1;
    y0 = mp_clampi(y0, 0, MP_LCD_H - 1) & ~1;
    x1 = mp_clampi(x1 | 1, 0, MP_LCD_W - 1);
    y1 = mp_clampi(y1 | 1, 0, MP_LCD_H - 1);
    *px0 = x0; *py0 = y0; *px1 = x1; *py1 = y1;
}

static inline void store_rgb888_from_565(uint8_t *dst, uint16_t v)
{
    dst[0] = (uint8_t)(((v >> 11) << 3) | (v >> 13));
    dst[1] = (uint8_t)((((v >> 5) & 63u) << 2) | ((v >> 9) & 3u));
    dst[2] = (uint8_t)(((v & 31u) << 3) | ((v & 31u) >> 2));
}

static void surface_draw_cb(const esp_gsp_canvas_surface_t *surface, void *ctx)
{
    pocket_adapter_t *p = (pocket_adapter_t *)ctx;
    if (!p || !p->fb_pixels || !surface || !surface->pixels) return;
    if (surface->x >= MP_LCD_W || surface->y >= MP_LCD_H) return;
    unsigned sx = surface->x;
    unsigned sy = surface->y;
    unsigned max_w = MP_LCD_W - sx;
    unsigned copy_w = surface->width < max_w ? surface->width : max_w;
    unsigned max_h = MP_LCD_H - sy;
    unsigned copy_h = surface->height < max_h ? surface->height : max_h;
    uint8_t rot = (p->shell != NULL) ? (p->shell->sensors.screen_rot & 3u) : 0u;
    bool is_565 = (surface->pixel_format == ESP_GSP_CANVAS_PIXEL_RGB565);
    bool is_888 = (surface->pixel_format == ESP_GSP_CANVAS_PIXEL_RGB888);
    if (!is_565 && !is_888) return;

    if (rot == 0u) {
        if (is_565 && sx == 0u && copy_w == MP_LCD_W && surface->stride_bytes == MP_LCD_W * 2u) {
            memcpy(surface->pixels,
                   p->fb_pixels + (size_t)sy * MP_LCD_W,
                   (size_t)copy_h * MP_LCD_W * 2u);
            return;
        }
        for (unsigned y = 0; y < copy_h; ++y) {
            const uint16_t *src = p->fb_pixels + (size_t)(sy + y) * MP_LCD_W + sx;
            uint8_t *dst = (uint8_t *)surface->pixels + (size_t)y * surface->stride_bytes;
            if (is_565) {
                memcpy(dst, src, (size_t)copy_w * 2u);
            } else {
                for (unsigned x = 0; x < copy_w; ++x) {
                    store_rgb888_from_565(dst + x * 3u, src[x]);
                }
            }
        }
        return;
    }

    if (rot == 2u) {
        for (unsigned y = 0; y < copy_h; ++y) {
            unsigned ly = (MP_LCD_H - 1u) - (sy + y);
            const uint16_t *src = p->fb_pixels + (size_t)ly * MP_LCD_W + ((MP_LCD_W - 1u) - sx);
            uint8_t *dst = (uint8_t *)surface->pixels + (size_t)y * surface->stride_bytes;
            if (is_565) {
                uint16_t *dst16 = (uint16_t *)dst;
                for (unsigned x = 0; x < copy_w; ++x) {
                    dst16[x] = src[-(int)x];
                }
            } else {
                for (unsigned x = 0; x < copy_w; ++x) {
                    store_rgb888_from_565(dst + x * 3u, src[-(int)x]);
                }
            }
        }
        return;
    }

    /* rot == 1 (lx=py, ly=479-px) or rot == 3 (lx=479-py, ly=px):
     * 16x16 tiled loops keep PSRAM source reads strictly sequential along logical rows. */
    const unsigned tile = 16u;
    uint8_t *dst_base = (uint8_t *)surface->pixels;
    size_t stride = surface->stride_bytes;
    if (rot == 1u) {
        for (unsigned ty = 0; ty < copy_h; ty += tile) {
            unsigned y_end = (ty + tile < copy_h) ? (ty + tile) : copy_h;
            for (unsigned tx = 0; tx < copy_w; tx += tile) {
                unsigned x_end = (tx + tile < copy_w) ? (tx + tile) : copy_w;
                for (unsigned x = tx; x < x_end; ++x) {
                    unsigned ly = (MP_LCD_W - 1u) - (sx + x);
                    const uint16_t *src_row = p->fb_pixels + (size_t)ly * MP_LCD_W + (sy + ty);
                    if (is_565) {
                        for (unsigned y = ty; y < y_end; ++y) {
                            uint16_t *dst16 = (uint16_t *)(dst_base + (size_t)y * stride);
                            dst16[x] = src_row[y - ty];
                        }
                    } else {
                        for (unsigned y = ty; y < y_end; ++y) {
                            store_rgb888_from_565(dst_base + (size_t)y * stride + x * 3u,
                                                  src_row[y - ty]);
                        }
                    }
                }
            }
        }
    } else {
        /* rot == 3: lx = 479 - (sy + y), ly = sx + x */
        for (unsigned ty = 0; ty < copy_h; ty += tile) {
            unsigned y_end = (ty + tile < copy_h) ? (ty + tile) : copy_h;
            for (unsigned tx = 0; tx < copy_w; tx += tile) {
                unsigned x_end = (tx + tile < copy_w) ? (tx + tile) : copy_w;
                for (unsigned x = tx; x < x_end; ++x) {
                    unsigned ly = sx + x;
                    const uint16_t *src_row = p->fb_pixels + (size_t)ly * MP_LCD_W;
                    if (is_565) {
                        for (unsigned y = ty; y < y_end; ++y) {
                            uint16_t *dst16 = (uint16_t *)(dst_base + (size_t)y * stride);
                            dst16[x] = src_row[(MP_LCD_H - 1u) - (sy + y)];
                        }
                    } else {
                        for (unsigned y = ty; y < y_end; ++y) {
                            store_rgb888_from_565(dst_base + (size_t)y * stride + x * 3u,
                                                  src_row[(MP_LCD_H - 1u) - (sy + y)]);
                        }
                    }
                }
            }
        }
    }
}
#endif

static void sync_canvas_and_modal(pocket_adapter_t *p)
{
    if (!p->shell || !p->fb_pixels) return;
    if (p->defer_modal_sync) {
        p->defer_modal_sync = false;
        if (system_overlay_active()) return;
    }
    if (system_overlay_active()) return;
    mosaico_rt_set_product_modal(mp_shell_is_modal(p->shell));
    if (!p->shell->dirty && p->canvas_bound &&
        (p->shell->sensors.screen_rot & 3u) == p->last_rendered_rot) return;

    mp_canvas_clear_dirty(&p->canvas);
#ifdef ESP_PLATFORM
    int64_t r0_us = esp_timer_get_time();
#endif
    mp_shell_render(p->shell, &p->canvas);
    /* A preserved static frame needs neither a GSP update nor an FPS sample.
     * Binding a new canvas and rotating the display still require a repaint. */
    if (p->canvas_bound && p->canvas.no_change && !p->canvas.dirty_valid &&
        (p->shell->sensors.screen_rot & 3u) == p->last_rendered_rot) return;
#ifdef ESP_PLATFORM
    uint32_t dur_us = (uint32_t)(esp_timer_get_time() - r0_us);
    int cur_view = p->shell->switcher_open ? 10 : p->shell->cc_open ? 11 :
                   p->shell->voice_overlay_open ? 12 : (int)p->shell->view;
    int cur_app = (int)p->shell->active_app;
    uint32_t now_ms = (uint32_t)(r0_us / 1000);
    mp_shell_t *shell = p->shell;
    if (p->perf_win_start_ms == 0u || cur_view != p->perf_last_view || cur_app != p->perf_last_app) {
        p->perf_win_start_ms = now_ms;
        p->perf_frames = 0u;
        p->perf_render_sum_us = 0u;
        p->perf_render_max_us = 0u;
        p->perf_interval_max_ms = 0u;
        p->perf_last_view = cur_view;
        p->perf_last_app = cur_app;
        memset(shell->render_intervals, 0, sizeof(shell->render_intervals));
        shell->last_render_ms = now_ms;
    } else {
        uint32_t gap = now_ms - shell->last_render_ms;
        if (gap > p->perf_interval_max_ms) p->perf_interval_max_ms = gap;
        ++shell->render_intervals[gap < 255u ? gap : 255u];
        shell->last_render_ms = now_ms;
    }
    p->perf_frames++;
    p->perf_render_sum_us += dur_us;
    if (dur_us > p->perf_render_max_us) p->perf_render_max_us = dur_us;
    uint32_t elapsed = (uint32_t)(now_ms - p->perf_win_start_ms);
    if (elapsed >= 2500u && p->perf_frames > 0u) {
        uint32_t fps10 = (uint32_t)(((uint64_t)p->perf_frames * 10000ULL) / elapsed);
        uint32_t avg_us = (uint32_t)(p->perf_render_sum_us / p->perf_frames);
        uint32_t count = 0, p95 = 0;
        for (unsigned i = 0; i < 256; ++i) count += shell->render_intervals[i];
        uint32_t rank = (count * 95u + 99u) / 100u;
        while (p95 < 255u && rank > shell->render_intervals[p95]) {
            rank -= shell->render_intervals[p95++];
        }
        memset(shell->render_intervals, 0, sizeof(shell->render_intervals));
        ESP_LOGI("mp_perf", "view=%d app=%d fps=%u.%u render_avg=%uus max=%uus interval_p95_ms=%u interval_max_ms=%u "
                 "free_int=%u min_int=%u min_psram=%u largest_psram=%u states=%u",
                 cur_view, cur_app,
                 (unsigned)(fps10 / 10u), (unsigned)(fps10 % 10u),
                 (unsigned)avg_us, (unsigned)p->perf_render_max_us,
                 (unsigned)p95, (unsigned)p->perf_interval_max_ms,
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                 (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
                 (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM),
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM),
                 (unsigned)shell->session_bytes);
        p->perf_win_start_ms = now_ms;
        p->perf_frames = 0u;
        p->perf_render_sum_us = 0u;
        p->perf_render_max_us = 0u;
        p->perf_interval_max_ms = 0u;
    }
#endif

#ifdef MOSAICO_PRODUCT_SCENE
    esp_gsp_handle_t ui = mosaico_gsp_product_ui();
    if (ui != NULL) {
        if (!p->pinch_bound)
            p->pinch_bound = esp_gsp_on_pinch(ui, pocket_pinch_cb, p) == ESP_GSP_OK;
        if (!p->gsp_timer) {
            /* 16ms Canvas timer aligns with the 60Hz TE cadence (avoiding 24ms
             * vs 33.44ms beat-aliasing); static screens exit early when clean,
             * and Prio 5 remains strictly below real-time audio/AFE (Prio 6-10). */
            p->gsp_timer = esp_gsp_timer_create(ui, 16u, pocket_canvas_timer_cb, p);
        }
        bool just_bound = false;
        if (!p->canvas_bound) {
            if (esp_gsp_canvas_set_draw_cb(ui, MOSAICO_GSP_PRODUCT_POCKET_BIND_SURFACE,
                                           surface_draw_cb, p) == ESP_GSP_OK) {
                p->canvas_bound = true;
                just_bound = true;
            }
        }
        if (p->canvas_bound) {
            uint8_t cur_rot = p->shell->sensors.screen_rot & 3u;
            bool rot_changed = (cur_rot != p->last_rendered_rot);
            p->last_rendered_rot = cur_rot;
            if (!just_bound && !rot_changed && p->canvas.dirty_valid &&
                p->canvas.dirty.x0 < p->canvas.dirty.x1 &&
                p->canvas.dirty.y0 < p->canvas.dirty.y1 &&
                !(p->canvas.dirty.x0 <= 0 && p->canvas.dirty.y0 <= 0 &&
                  p->canvas.dirty.x1 >= MP_LCD_W && p->canvas.dirty.y1 >= MP_LCD_H)) {
                int px0, py0, px1, py1;
                logical_rect_to_phys(cur_rot,
                                     p->canvas.dirty.x0, p->canvas.dirty.y0,
                                     p->canvas.dirty.x1 - 1, p->canvas.dirty.y1 - 1,
                                     &px0, &py0, &px1, &py1);
                if (px0 <= 0 && py0 <= 0 && px1 >= MP_LCD_W - 1 && py1 >= MP_LCD_H - 1) {
                    (void)esp_gsp_canvas_invalidate(ui, MOSAICO_GSP_PRODUCT_POCKET_BIND_SURFACE);
                } else {
                    gsp_rect_t dr = {
                        .x1 = (int16_t)px0,
                        .y1 = (int16_t)py0,
                        .x2 = (int16_t)(px1 + 1),
                        .y2 = (int16_t)(py1 + 1),
                    };
                    (void)esp_gsp_canvas_invalidate_dirty(ui, MOSAICO_GSP_PRODUCT_POCKET_BIND_SURFACE, dr);
                }
            } else {
                (void)esp_gsp_canvas_invalidate(ui, MOSAICO_GSP_PRODUCT_POCKET_BIND_SURFACE);
            }
        }
    }
#endif
}

#ifdef ESP_PLATFORM
static void audio_pump_task(void *arg)
{
    pocket_adapter_t *p = (pocket_adapter_t *)arg;
    int16_t pcm[MP_AUDIO_FRAME_SAMPLES];
    uint32_t last_underruns = 0u;
    int64_t stat_t0 = esp_timer_get_time();
    uint32_t stat_act = 0u, stat_rebuf = 0u, stat_susp = 0u, stat_wr_us = 0u, stat_werr = 0u;
    while (!atomic_load_explicit(&p->audio_task_stop, memory_order_acquire)) {
        if (!p->shell || atomic_load_explicit(&p->muted_atomic, memory_order_acquire)) {
            if (p->audio_stream_open) {
                p->silent_frames++;
                if (p->silent_frames > 40u) {
                    (void)mosaico_board_product_audio_stream_close(p->audio_stream);
                    p->audio_stream_open = false;
                    p->silent_frames = 0;
                }
            }
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        /* If hardware stream is already open and Xiaozhi holds audio focus (SUSPENDED),
         * pause pumping BEFORE rendering from the PCM ring so the song's intro stays
         * intact and begins smoothly the instant Xiaozhi finishes speaking. */
        mosaico_board_product_audio_stream_snapshot_t snap = {0};
        bool has_snap = false;
        if (p->audio_stream_open) {
            has_snap = mosaico_board_product_audio_stream_snapshot(p->audio_stream, &snap);
            if (!has_snap) {
                (void)mosaico_board_product_audio_stream_close(p->audio_stream);
                p->audio_stream_open = false;
            } else {
                if (snap.underruns != last_underruns) {
                    ESP_LOGW("mp_audio", "stream underruns=%lu (+%lu) queued=%lu state=%u",
                             (unsigned long)snap.underruns,
                             (unsigned long)(snap.underruns - last_underruns),
                             (unsigned long)snap.queued_samples,
                             (unsigned)snap.state);
                    last_underruns = snap.underruns;
                }
                if (snap.state == MOSAICO_BOARD_PRODUCT_AUDIO_STREAM_SUSPENDED) {
                    stat_susp++;
                    vTaskDelay(pdMS_TO_TICKS(20));
                    continue;
                }
            }
        }
        /* Hardware ES8311 owns master volume; render at full 1.0f digital headroom */
        bool active = mp_audio_render_frame(&p->shell->audio, pcm, 1.0f);
        if (!active) {
            if (p->audio_stream_open) {
                bool stream_rebuffering = p->shell->audio.stream_open && !p->shell->audio.stream_paused;
                if (stream_rebuffering) stat_rebuf++;
                /* Keep hardware stream open across transient network rebuffering (up to 3s)
                 * to avoid ES8311 I2C mute/unmute churn & audible PA pops. For normal short
                 * SFX/paused/idle audio, flush 2 zero frames and close promptly (~60 ms). */
                uint32_t close_after = stream_rebuffering ? 150u : 3u;
                if (stream_rebuffering || p->silent_frames < 2u) {
                    memset(pcm, 0, sizeof(pcm));
                    (void)mosaico_board_product_audio_stream_write(
                        p->audio_stream, pcm, MP_AUDIO_FRAME_SAMPLES, 40);
                }
                p->silent_frames++;
                if (p->silent_frames >= close_after) {
                    (void)mosaico_board_product_audio_stream_close(p->audio_stream);
                    p->audio_stream_open = false;
                    p->silent_frames = 0;
                }
            }
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        stat_act++;
        p->silent_frames = 0;
        if (!p->audio_stream_open) {
            if (mosaico_board_product_audio_stream_open(&p->audio_stream) == ESP_OK) {
                p->audio_stream_open = true;
                last_underruns = 0u;
                has_snap = mosaico_board_product_audio_stream_snapshot(p->audio_stream, &snap);
                if (has_snap && snap.state == MOSAICO_BOARD_PRODUCT_AUDIO_STREAM_SUSPENDED) {
                    stat_susp++;
                    vTaskDelay(pdMS_TO_TICKS(20));
                    continue;
                }
            } else {
                vTaskDelay(pdMS_TO_TICKS(20));
                continue;
            }
        }
        int64_t tw0 = esp_timer_get_time();
        esp_err_t werr = mosaico_board_product_audio_stream_write(
            p->audio_stream, pcm, MP_AUDIO_FRAME_SAMPLES, 80);
        /* Never drop a rendered 20 ms frame on transient queue backpressure: retry once. */
        if (werr == ESP_ERR_TIMEOUT &&
            !atomic_load_explicit(&p->audio_task_stop, memory_order_acquire) &&
            !atomic_load_explicit(&p->muted_atomic, memory_order_acquire)) {
            werr = mosaico_board_product_audio_stream_write(
                p->audio_stream, pcm, MP_AUDIO_FRAME_SAMPLES, 80);
        }
        stat_wr_us += (uint32_t)(esp_timer_get_time() - tw0);
        if (werr != ESP_OK) stat_werr++;
        int64_t tnow = esp_timer_get_time();
        if (tnow - stat_t0 >= 2000000LL) {
            if (stat_rebuf > 0u || stat_werr > 0u) {
                ESP_LOGW("mp_audio", "pump2s act=%lu rebuf=%lu susp=%lu werr=%lu wr_ms=%lu und=%lu ring=%lu q=%lu",
                         (unsigned long)stat_act, (unsigned long)stat_rebuf, (unsigned long)stat_susp,
                         (unsigned long)stat_werr, (unsigned long)(stat_wr_us / 1000u),
                         (unsigned long)snap.underruns,
                         (unsigned long)mp_audio_stream_buffered(&p->shell->audio),
                         (unsigned long)snap.queued_samples);
            } else {
                ESP_LOGD("mp_audio", "pump2s act=%lu rebuf=%lu susp=%lu werr=%lu wr_ms=%lu und=%lu ring=%lu q=%lu",
                         (unsigned long)stat_act, (unsigned long)stat_rebuf, (unsigned long)stat_susp,
                         (unsigned long)stat_werr, (unsigned long)(stat_wr_us / 1000u),
                         (unsigned long)snap.underruns,
                         (unsigned long)mp_audio_stream_buffered(&p->shell->audio),
                         (unsigned long)snap.queued_samples);
            }
            stat_t0 = tnow;
            stat_act = stat_rebuf = stat_susp = stat_wr_us = stat_werr = 0u;
        }
        if (werr == ESP_ERR_INVALID_STATE) {
            /* Only close if stream actually vanished; suspended focus recovers automatically */
            if (!mosaico_board_product_audio_stream_snapshot(p->audio_stream, &snap)) {
                (void)mosaico_board_product_audio_stream_close(p->audio_stream);
                p->audio_stream_open = false;
            }
            vTaskDelay(pdMS_TO_TICKS(20));
        } else if (werr != ESP_OK) {
            vTaskDelay(pdMS_TO_TICKS(10));
        }
    }
    if (p->audio_stream_open) {
        (void)mosaico_board_product_audio_stream_close(p->audio_stream);
        p->audio_stream_open = false;
    }
    atomic_store_explicit(&p->audio_task_done, true, memory_order_release);
    vTaskDeleteWithCaps(NULL);
}

static void drain_mcp_queue(pocket_adapter_t *p)
{
    if (!p || !p->started || !p->shell) return;
    mp_mcp_cmd_t mcmd;
    uint32_t ticket = 0;
    while (mp_mcp_poll_pending(&mcmd, &ticket)) {
        mp_mcp_reply_t rep;
        mp_mcp_execute_on_owner(&p->shell->ctx, &mcmd, &rep);
        mp_mcp_complete_pending(ticket, &rep);
        p->shell->dirty = true;
    }
}
#endif

static void pump_mic_tap(pocket_adapter_t *p)
{
    if (!p->shell) return;
#ifdef ESP_PLATFORM
    bool want_mic = mp_shell_needs_mic(p->shell);
    if (want_mic != p->mic_tap_active) {
        mosaico_board_product_mic_tap_set(want_mic ? mic_tap_cb : NULL, p);
        p->mic_tap_active = want_mic;
    }
#else
    (void)p;
#endif
}

static void handle_ai_action(pocket_adapter_t *p, mosaico_key_action_t act, uint32_t now_ms)
{
    if (!p->shell) return;
    if (act == MOSAICO_KEY_CLICK) {
        bool bare_home = (p->shell->view == MP_SHELL_HOME &&
                          !p->shell->editing &&
                          !p->shell->cc_open &&
                          !p->shell->settings_open &&
                          !p->shell->switcher_open &&
                          !p->shell->voice_overlay_open &&
                          !p->shell->notices.dialog && !p->shell->notices.open &&
                          !p->shell->notices.clear &&
                          !p->shell->bg.has_active_alert);
        mp_shell_on_ai_click(p->shell, now_ms);
        if (bare_home && p->shell->view == MP_SHELL_HOME) {
            /* Single-click AI lock key on bare Home sleeps screen (unless AOD took over) */
            mosaico_rt_set_off(true);
        }
    } else if (act == MOSAICO_KEY_DOUBLE_CLICK) {
        mp_shell_on_ai_double_click(p->shell, now_ms);
    } else if (act == MOSAICO_KEY_HOLD) {
        if (p->shell->notices.dialog || p->shell->notices.clear || p->shell->bg.has_active_alert) return;
        if (p->shell->view == MP_SHELL_AOD) mp_shell_on_ai_click(p->shell, now_ms);
        else if (p->shell->voice_overlay_open) {
            if (p->ai_key.down) p->ai_end_on_release = true;
            else mp_voice_end(p->shell);
        }
        else (void)cb_trigger_xiaozhi(&p->shell->ctx, NULL);
    }
}

static void handle_boot_action(pocket_adapter_t *p, mosaico_key_action_t act, uint32_t now_ms)
{
    if (!p->shell) return;
    if (act == MOSAICO_KEY_CLICK) {
        mosaico_rt_ui_cue(MOSAICO_UI_CUE_KEY);
        mp_shell_on_boot_click(p->shell, now_ms);
    } else if (act == MOSAICO_KEY_DOUBLE_CLICK) {
        mosaico_rt_ui_cue(MOSAICO_UI_CUE_KEY);
        mp_shell_on_boot_double_click(p->shell, now_ms);
    } else if (act == MOSAICO_KEY_HOLD) {
        mosaico_rt_ui_cue(MOSAICO_UI_CUE_KEY);
        mp_shell_on_boot_hold(p->shell, now_ms);
    }
}

static void content_update(const mosaico_ctx_t *ctx)
{
    if (!ctx || !s_prod.started || !s_prod.shell) return;
    uint8_t lang_en = ctx->lang_en ? 1u : 0u;
    if (s_prod.canvas_bound && !s_prod.has_stepped &&
        s_store.lang_en == lang_en && !s_prod.shell->dirty) {
        return;
    }
    s_store.lang_en = lang_en;
    s_prod.shell->dirty = true;
    sync_canvas_and_modal(&s_prod);
}

static void product_start(void *context)
{
    pocket_adapter_t *p = (pocket_adapter_t *)context;
    (void)product_persistent_store();
    if (!mp_store_validate(&s_store, sizeof(s_store), NULL)) {
        mp_store_defaults(&s_store);
    }
    mp_store_sanitize(&s_store);
    (void)mp_tz_apply(&s_store);

    if (!p->fb_pixels) {
        size_t fb_bytes = (size_t)MP_LCD_W * MP_LCD_H * sizeof(uint16_t);
#ifdef ESP_PLATFORM
        p->fb_pixels = (uint16_t *)heap_caps_aligned_calloc(64u, 1u, fb_bytes,
                                                            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#endif
        if (!p->fb_pixels) p->fb_pixels = (uint16_t *)psram_alloc(fb_bytes);
    }
    if (!p->app_arena) {
        p->app_arena = (uint8_t *)psram_alloc(MP_APP_STATE_ARENA_BYTES);
    }
    if (!p->shell) {
        p->shell = (mp_shell_t *)psram_alloc(sizeof(mp_shell_t));
    }
    if (!p->fb_pixels || !p->app_arena || !p->shell) {
        free(p->fb_pixels); p->fb_pixels = NULL;
        free(p->app_arena); p->app_arena = NULL;
        free(p->shell);     p->shell = NULL;
        return;
    }

    mosaico_rt_set_product_managed_startup(true);
    mosaico_rt_set_status_bar_visible(false);
    (void)mosaico_rt_set_rounded_glass_layout(true);

    mp_canvas_init(&p->canvas, p->fb_pixels, MP_LCD_W, MP_LCD_H);
#ifdef ESP_PLATFORM
    esp_log_level_set("mp_perf", ESP_LOG_INFO);
    esp_log_level_set("mp_mcp", ESP_LOG_INFO);
    esp_log_level_set("mp_photo", ESP_LOG_INFO);
    esp_log_level_set("mp_ncm", ESP_LOG_INFO);
#endif
    (void)mp_shell_init(p->shell, &s_store, p->app_arena);
    mp_hw_init(p->shell);
    mp_shell_set_platform_hooks(
        p->shell,
        mp_hw_haptic,
        mp_hw_haptic_pwm,
        cb_set_brightness,
        cb_set_volume,
        cb_set_muted,
        mp_hw_set_interact_leds,
        mp_hw_send_ir_nec,
        cb_open_wifi,
        cb_trigger_xiaozhi,
        cb_request_save);
    mp_shell_set_camera_hooks(
        p->shell,
        mp_hw_camera_grab,
        mp_hw_camera_save,
        mp_hw_camera_set_flash);
    mp_shell_set_system_hooks(
        p->shell,
        cb_set_haptics,
        cb_set_ui_sounds,
        cb_set_idle_sleep,
        cb_open_system_panel,
        mp_hw_wifi_scan_start,
        mp_hw_wifi_scan_copy);
    mp_shell_set_extended_hooks(
        p->shell,
        cb_open_voice_activation,
        cb_set_language,
        cb_factory_reset);

    /* Zero double-click wait on both AI and BOOT keys -> instant 0 ms click response */
    mosaico_key_detector_init(&p->ai_key, 0u, 0u);
    mosaico_key_detector_init(&p->boot_key, 0u, 0u);
    p->shell->interrupt_voice = mosaico_rt_voice_cancel;
#ifdef ESP_PLATFORM
    mosaico_rt_scheduler_set_delivery_cb(cb_scheduler_delivered, NULL);
    esp_mcp_set_page_metrics_cb(cb_report_mcp_page);
    mosaico_board_set_factory_reset_prepare_cb(cb_vibe_prepare_reset, NULL);
#endif
    p->ai_end_on_release = false;
    p->now_ms = mosaico_rt_now_ms();
    p->last_sensor_ms = 0u;
    p->has_stepped = false;
    p->last_step_ms = p->now_ms;
    p->was_sys_overlay = false;
    p->was_panel_blocking = false;
    p->canvas_bound = false;
    p->touch_active = false;
    p->pinch_captured = false;
    p->last_px = MP_LCD_W / 2;
    p->last_py = MP_LCD_H / 2;
    p->has_activity_up = false;
    p->last_rendered_rot = p->shell->sensors.screen_rot & 3u;
    p->started = true;

    /* Sync initial display/audio/haptic/sleep/lang preferences with runtime */
    const mosaico_state_t *st0 = mosaico_rt_state();
    if (st0) {
        if (st0->bri >= 10u && st0->bri <= 100u) s_store.brightness_pct = st0->bri;
        if (mp_eco_on(&s_store) && !st0->off) cb_set_brightness(&p->shell->ctx, s_store.brightness_pct);
        if (st0->vol > 0u && st0->vol <= 100u) s_store.volume_pct = st0->vol;
        s_store.muted = st0->speaker_muted ? 1u : 0u;
        s_store.haptics_on = st0->haptic_feedback ? 1u : 0u;
        s_store.ui_sounds_on = st0->sounds ? 1u : 0u;
        s_store.lang_en = st0->lang_en ? 1u : 0u;
        switch (st0->idle_sleep_minutes) {
        case 0:
            /* 0 means "use product default": keep validated s_store default and sync runtime */
            cb_set_idle_sleep(&p->shell->ctx, s_store.idle_sleep_opt);
            break;
        case 1:   s_store.idle_sleep_opt = 1u; break;
        case 2:   s_store.idle_sleep_opt = MP_SLEEP_2_MIN; break;
        case 5:   s_store.idle_sleep_opt = 2u; break;
        case 10:  s_store.idle_sleep_opt = 3u; break;
        case 15:  s_store.idle_sleep_opt = 4u; break;
        case 30:  s_store.idle_sleep_opt = 5u; break;
        case 255: s_store.idle_sleep_opt = 0u; break;
        default:  s_store.idle_sleep_opt = 2u; break;
        }
    }

#ifdef ESP_PLATFORM
    atomic_store_explicit(&p->muted_atomic, s_store.muted != 0u, memory_order_release);
    atomic_store_explicit(&p->audio_task_stop, false, memory_order_release);
    atomic_store_explicit(&p->audio_task_done, true, memory_order_release);
    p->audio_task = NULL;
    /* Priority 7 on Core 1: strictly above GSP render (Prio 5) & AFE fetch (Prio 6),
     * right below mosaico_paudio (Prio 8) & XiaoZhi TTS (Prio 9-10). */
    if (xTaskCreatePinnedToCoreWithCaps(
            audio_pump_task, "mp_audio", 4096u, p, 7, &p->audio_task, 1,
            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS) {
        atomic_store_explicit(&p->audio_task_done, false, memory_order_release);
    }
#endif

    mp_hw_poll_sensors(p->shell, p->now_ms);
    sync_canvas_and_modal(p);
}

static void product_stop(void *context)
{
    pocket_adapter_t *p = (pocket_adapter_t *)context;
    p->started = false;
#ifdef ESP_PLATFORM
    mosaico_rt_scheduler_set_delivery_cb(NULL, NULL);
    esp_mcp_set_page_metrics_cb(NULL);
    mosaico_board_set_factory_reset_prepare_cb(NULL, NULL);
    mosaico_board_wifi_scan_tap_set(NULL, NULL);
#endif
    mp_hw_set_camera_wanted(false);
#ifdef MOSAICO_PRODUCT_SCENE
    if (p->pinch_bound) {
        esp_gsp_handle_t ui = mosaico_gsp_product_ui();
        if (ui) (void)esp_gsp_on_pinch(ui, NULL, NULL);
        p->pinch_bound = false;
    }
    if (p->gsp_timer) {
        esp_gsp_handle_t ui = mosaico_gsp_product_ui();
        if (ui != NULL) (void)esp_gsp_timer_delete(ui, p->gsp_timer);
        p->gsp_timer = NULL;
    }
#endif
    mosaico_key_detector_cancel(&p->ai_key);
    mosaico_key_detector_cancel(&p->boot_key);
    mosaico_rt_set_product_modal(false);
    mosaico_rt_set_status_bar_visible(true);
    bool audio_stopped = true;
#ifdef ESP_PLATFORM
    if (p->mic_tap_active) {
        mosaico_board_product_mic_tap_set(NULL, NULL);
        p->mic_tap_active = false;
    }
    if (p->audio_task) {
        atomic_store_explicit(&p->audio_task_stop, true, memory_order_release);
        audio_stopped = false;
        for (int i = 0; i < 200; ++i) {
            if (atomic_load_explicit(&p->audio_task_done, memory_order_acquire)) {
                audio_stopped = true;
                break;
            }
            vTaskDelay(pdMS_TO_TICKS(10));
        }
        p->audio_task = NULL;
    }
    if (audio_stopped && p->audio_stream_open) {
        (void)mosaico_board_product_audio_stream_close(p->audio_stream);
        p->audio_stream_open = false;
    }
#endif
    if (audio_stopped && p->shell) {
        mp_shell_deinit(p->shell);
    }
    mp_hw_deinit();
    p->canvas_bound = false;
}

static void product_event(void *context, const mosaico_product_event_t *event)
{
    pocket_adapter_t *p = (pocket_adapter_t *)context;
    if (!p->started || !p->shell || !event) return;
    p->now_ms = event->timestamp_ms;

    if (event->type == MOSAICO_PRODUCT_EVENT_ACTIVITY &&
        event->payload_size == sizeof(mosaico_product_activity_payload_t)) {
        mosaico_product_activity_payload_t act;
        memcpy(&act, event->payload, sizeof(act));

        if (act.source == MOSAICO_PRODUCT_ACTIVITY_KEY) {
            if (system_overlay_active()) {
                mosaico_key_detector_cancel(&p->ai_key);
                mosaico_key_detector_cancel(&p->boot_key);
                return;
            }
            /* Only delay single clicks on launcher surfaces. Camera and game
             * action keys retain the original immediate response. */
            mp_shell_t *sh = p->shell;
            p->ai_key.double_ms = mp_shell_double_window(sh);
            p->boot_key.double_ms = p->ai_key.double_ms;
            if (act.pressed && (sh->touch.down || sh->touch.pinching)) mp_shell_cancel_touch(sh);
            if (!act.pressed && act.x == 0 && p->ai_end_on_release) {
                p->ai_end_on_release = false;
                mosaico_key_detector_cancel(&p->ai_key);
                mp_voice_end(sh);
                return;
            }
            if (act.x == 0) {
                /* AI Lock key: only decode when shell is modal (Home click sleeps via runtime) */
                if (mp_shell_is_modal(p->shell)) {
                    mosaico_key_action_t ka = mosaico_key_detector_edge(&p->ai_key, act.pressed != 0u, p->now_ms);
                    handle_ai_action(p, ka, p->now_ms);
                } else {
                    mosaico_key_detector_cancel(&p->ai_key);
                }
            } else if (act.x == 1) {
                mp_shell_on_boot_edge(p->shell, act.pressed != 0u, p->now_ms);
                mosaico_key_action_t ka = mosaico_key_detector_edge(&p->boot_key, act.pressed != 0u, p->now_ms);
                handle_boot_action(p, ka, p->now_ms);
            }
#ifdef MOSAICO_PRODUCT_SCENE
            sync_product_modal_only(p);
#else
            sync_canvas_and_modal(p);
#endif
        } else if (act.source == MOSAICO_PRODUCT_ACTIVITY_TOUCH) {
            if (p->pinch_captured) return;
            uint8_t rot = p->shell->sensors.screen_rot & 3u;
            if (system_overlay_active()) {
                if (p->touch_active) mp_shell_cancel_touch(p->shell);
                p->touch_active = false;
                return;
            }
            p->touch_active = (act.pressed != 0u);
            p->last_px = act.x;
            p->last_py = act.y;
            if (!p->touch_active) {
                p->last_activity_up_ms = p->now_ms;
                p->has_activity_up = true;
            }
            int16_t lx = 0, ly = 0;
            phys_to_logical(rot, act.x, act.y, &lx, &ly);
            mp_shell_pointer(p->shell, p->touch_active, lx, ly, p->now_ms);
#ifdef MOSAICO_PRODUCT_SCENE
            /* Defer full-screen render to the single 33ms GSP timer (avoids 2-3x redundant
             * synchronous full-frame redraws during touch drag). */
            sync_product_modal_only(p);
#else
            sync_canvas_and_modal(p);
#endif
        }
    } else if (event->type == MOSAICO_PRODUCT_EVENT_CUSTOM_BASE + 1u) {
#ifdef ESP_PLATFORM
        drain_mcp_queue(p);
        sync_canvas_and_modal(p);
#endif
    } else if (event->type == MOSAICO_PRODUCT_EVENT_POWER &&
               event->payload_size == sizeof(mosaico_product_power_payload_t)) {
        mosaico_product_power_payload_t pp;
        memcpy(&pp, event->payload, sizeof(pp));
        p->shell->sensors.charging = (pp.external_power != 0u);
        p->shell->dirty = true;
    } else if (event->type == MOSAICO_PRODUCT_EVENT_BRIGHTNESS &&
               event->payload_size == sizeof(mosaico_product_value_payload_t)) {
        mosaico_product_value_payload_t vp;
        memcpy(&vp, event->payload, sizeof(vp));
        s_store.brightness_pct = vp.value < 10u ? 10u : (vp.value > 100u ? 100u : vp.value);
        p->shell->dirty = true;
    } else if (event->type == MOSAICO_PRODUCT_EVENT_VOLUME &&
               event->payload_size == sizeof(mosaico_product_value_payload_t)) {
        mosaico_product_value_payload_t vp;
        memcpy(&vp, event->payload, sizeof(vp));
        if (vp.value == 0u) {
            s_store.muted = 1u;
        } else {
            s_store.muted = 0u;
            s_store.volume_pct = vp.value > 100u ? 100u : vp.value;
        }
#ifdef ESP_PLATFORM
        atomic_store_explicit(&p->muted_atomic, s_store.muted != 0u, memory_order_release);
#endif
        p->shell->dirty = true;
    }
}

static bool product_tap(void *context, const mosaico_ctx_t *ctx, int16_t x, int16_t y)
{
    pocket_adapter_t *p = (pocket_adapter_t *)context;
    (void)ctx;
    if (!p->started || !p->shell) return false;
    if (system_overlay_active()) return false;
    /* Touch DOWN/UP already ran via ACTIVITY_TOUCH on ALL screens; only synthesize
     * when a test harness injects product_tap() standalone without ACTIVITY_TOUCH.
     * Return false when already handled so framework does not double-fire
     * chrome_tap_feedback() on top of Pocket's own haptic/SFX. */
    if (!p->pinch_captured && !p->touch_active && !p->shell->touch.down &&
        (!p->has_activity_up || (p->now_ms - p->last_activity_up_ms > 80u))) {
        int16_t lx = 0, ly = 0;
        phys_to_logical(p->shell->sensors.screen_rot, x, y, &lx, &ly);
        mp_shell_pointer(p->shell, true, lx, ly, p->now_ms);
        mp_shell_pointer(p->shell, false, lx, ly, p->now_ms + 1u);
        sync_canvas_and_modal(p);
        return true;
    }
    return false;
}

static bool product_gesture(void *context, const mosaico_ctx_t *ctx,
                            const mosaico_product_gesture_event_t *gesture)
{
    pocket_adapter_t *p = (pocket_adapter_t *)context;
    (void)ctx;
    if (!p->started || !p->shell || !gesture || p->pinch_captured) return false;
    if (system_overlay_active()) return false;
    if (!gesture->handled_by_system && gesture->direction <= (uint8_t)MOSAICO_PRODUCT_GESTURE_DOWN) {
        /* If ACTIVITY_TOUCH(UP) already handled the swipe, ignore duplicate gesture. */
        if (!p->has_activity_up || (p->now_ms - p->last_activity_up_ms > 80u)) {
            int16_t sx = 240, sy = 240, ex = 240, ey = 240;
            if (gesture->direction == (uint8_t)MOSAICO_PRODUCT_GESTURE_LEFT)       { sx = 340; ex = 140; }
            else if (gesture->direction == (uint8_t)MOSAICO_PRODUCT_GESTURE_RIGHT) { sx = 140; ex = 340; }
            else if (gesture->direction == (uint8_t)MOSAICO_PRODUCT_GESTURE_UP)    { sy = 360; ey = 140; }
            else if (gesture->direction == (uint8_t)MOSAICO_PRODUCT_GESTURE_DOWN)  { sy = 100; ey = 320; }
            uint8_t rot = p->shell->sensors.screen_rot & 3u;
            int16_t lsx = 0, lsy = 0, lex = 0, ley = 0;
            phys_to_logical(rot, sx, sy, &lsx, &lsy);
            phys_to_logical(rot, ex, ey, &lex, &ley);
            mp_shell_pointer(p->shell, true, lsx, lsy, p->now_ms);
            mp_shell_pointer(p->shell, true, lex, ley, p->now_ms + 10u);
            mp_shell_pointer(p->shell, false, lex, ley, p->now_ms + 20u);
            sync_canvas_and_modal(p);
        }
        return true;
    }
    return false;
}

static void pocket_step_frame(pocket_adapter_t *p, uint32_t now_ms, uint32_t elapsed_ms)
{
    if (!p || !p->started || !p->shell) return;
    if (p->has_stepped && (uint32_t)(now_ms - p->last_step_ms) < 14u) {
        return;
    }
    p->has_stepped = true;
    p->last_step_ms = now_ms;
    p->now_ms = now_ms;

    bool panel_blocking = camera_blocking_overlay();
    bool sys_busy = panel_blocking || mosaico_rt_voice_overlay_active();
    if (!p->was_panel_blocking && panel_blocking) {
        /* Only invalidate MCP context when a real blocking system panel/sleep opens,
         * NOT when the XiaoZhi voice card opens to execute foreground app MCP actions! */
        mp_mcp_context_changed();
    }
    if (!p->was_sys_overlay && sys_busy) {
        p->ai_end_on_release = false;
        p->defer_modal_sync = false;
        /* Yield modal gesture ownership so native voice card / Wi-Fi / QR can dismiss cleanly */
        mosaico_rt_set_product_modal(false);
    } else if (p->was_sys_overlay && !sys_busy) {
        p->defer_modal_sync = false;
        p->shell->ignore_contact = false;
        mosaico_rt_set_product_modal(mp_shell_is_modal(p->shell));
        p->shell->last_fb_clean = false;
        p->shell->dirty = true;
    }
    p->was_panel_blocking = panel_blocking;
    p->was_sys_overlay = sys_busy;
    p->shell->system_covered = panel_blocking;

    if (sys_busy) {
        mosaico_key_detector_cancel(&p->ai_key);
        mosaico_key_detector_cancel(&p->boot_key);
        if (p->touch_active || p->shell->touch.pinching) mp_shell_cancel_touch(p->shell);
        p->touch_active = false;
    } else {
        /* Tick physical key detectors */
        handle_ai_action(p, mosaico_key_detector_tick(&p->ai_key, now_ms), now_ms);
        handle_boot_action(p, mosaico_key_detector_tick(&p->boot_key, now_ms), now_ms);

        /* Sample continuous finger position during drag */
        uint8_t rot = p->shell->sensors.screen_rot & 3u;
        int16_t px = p->last_px, py = p->last_py;
        if (!p->pinch_captured && mosaico_rt_pointer_sample(&px, &py)) {
            int16_t lx = 0, ly = 0;
            p->touch_active = true;
            p->last_px = px;
            p->last_py = py;
            phys_to_logical(rot, px, py, &lx, &ly);
            mp_shell_pointer(p->shell, true, lx, ly, now_ms);
        } else if (p->touch_active) {
            int16_t lx = 0, ly = 0;
            p->touch_active = false;
            p->last_activity_up_ms = now_ms;
            p->has_activity_up = true;
            phys_to_logical(rot, p->last_px, p->last_py, &lx, &ly);
            mp_shell_pointer(p->shell, false, lx, ly, now_ms);
        }
    }

    /* Keep DVP camera alive while Camera app is active (even during XiaoZhi voice card)
     * or while an MCP capture/vision request explicitly holds the camera! */
    bool want_cam = !camera_blocking_overlay() &&
                    (mp_hw_camera_mcp_is_held() ||
                     (p->shell->view == MP_SHELL_APP &&
                      p->shell->active_app == MP_APP_CAMERA &&
                      !p->shell->settings_open &&
                      !p->shell->cc_open &&
                      !p->shell->switcher_open &&
                      !p->shell->voice_expanded));
    mp_hw_set_camera_wanted(want_cam);

    /* Poll sensors at ~20 Hz (50ms) */
    if ((uint32_t)(now_ms - p->last_sensor_ms) >= 50u) {
        p->last_sensor_ms = now_ms;
        mp_hw_poll_sensors(p->shell, now_ms);
    }

#ifdef ESP_PLATFORM
    drain_mcp_queue(p);
#endif

#if MP_CARE_RULES
    if (!sys_busy) (void)mp_care_deliver(p->shell);
#endif
    uint32_t before = p->shell->shown_alert;
    mp_shell_tick(p->shell, now_ms, elapsed_ms);
    if (before != p->shell->shown_alert) mosaico_rt_set_off(false);
    pump_mic_tap(p);

    if (!sys_busy) {
        sync_canvas_and_modal(p);
    }
}

#ifdef MOSAICO_PRODUCT_SCENE
static void pocket_canvas_timer_cb(esp_gsp_handle_t ui, void *ctx)
{
    (void)ui;
    pocket_adapter_t *p = (pocket_adapter_t *)ctx;
    if (!p || !p->started || !p->shell) return;
    uint32_t now_ms = mosaico_rt_now_ms();
    uint32_t dt = p->has_stepped ? (uint32_t)(now_ms - p->last_step_ms) : 33u;
    if (dt > 100u) dt = 100u;
    pocket_step_frame(p, now_ms, dt);
}
#endif

static void product_frame(void *context, const mosaico_ctx_t *ctx,
                          uint32_t now_ms, uint32_t elapsed_ms)
{
    (void)ctx;
    pocket_adapter_t *p = (pocket_adapter_t *)context;
#ifdef MOSAICO_PRODUCT_SCENE
    /* Once the product-owned 33ms GSP timer is active, let it serve as the sole
     * frame cadence so dual-timer phase drift never double-renders at 60 Hz. */
    if (p && p->gsp_timer != NULL) return;
#endif
    pocket_step_frame(p, now_ms, elapsed_ms);
}

static void product_voice(void *context, const mosaico_product_voice_event_t *voice)
{
    pocket_adapter_t *p = (pocket_adapter_t *)context;
    if (!p->started || !p->shell || !voice) return;
    uint32_t now_ms = mosaico_rt_now_ms();
    p->now_ms = now_ms;
    mp_shell_on_voice_event(p->shell, voice->status, voice->text, now_ms);
    sync_canvas_and_modal(p);
}

static bool product_voice_allowed(void *context, mosaico_product_voice_source_t source)
{
    pocket_adapter_t *p = (pocket_adapter_t *)context;
    if (!p->started || !p->shell) return true;
    /* Suppress accidental WakeNet word while actively recording Echo or tuning,
     * while always keeping manual long-press AI key voice open! */
    if (source == MOSAICO_PRODUCT_VOICE_SOURCE_WAKE_WORD &&
        mp_audio_is_echo_recording(&p->shell->audio)) {
        return false;
    }
    return true;
}

static const mosaico_product_ops_t PRODUCT_OPS = {
    .on_start = product_start,
    .on_stop = product_stop,
    .on_event = product_event,
    .on_tap = product_tap,
    .on_gesture = product_gesture,
    .on_frame = product_frame,
    .on_voice = product_voice,
    .voice_allowed = product_voice_allowed,
};

const mosaico_content_adapter_t *product_content_adapter_get(void)
{
    static mosaico_content_adapter_t adapter;
    if (!adapter.id) {
        for (uint8_t i = 0; i < mosaico_product_manifest_contract.mode_count; ++i) {
            s_modes[i].zh = mosaico_product_manifest_contract.modes[i].zh;
            s_modes[i].en = mosaico_product_manifest_contract.modes[i].en;
            s_modes[i].styles = mosaico_product_manifest_contract.modes[i].style_count;
        }
        adapter.id = mosaico_product_manifest_contract.product_id;
        adapter.version = mosaico_product_manifest_contract.product_version;
        s_themes[0].zh = mosaico_product_manifest_contract.product_name_zh;
        s_themes[0].en = mosaico_product_manifest_contract.product_name_en;
        adapter.themes = s_themes;
        adapter.theme_count = 1;
        adapter.default_theme = 0;
        adapter.modes = s_modes;
        adapter.mode_count = mosaico_product_manifest_contract.mode_count;
        adapter.content_update = content_update;
        s_guide[0].zh = mosaico_product_contract_text(&mosaico_product_manifest_contract, "home.action", false);
        s_guide[0].en = mosaico_product_contract_text(&mosaico_product_manifest_contract, "home.action", true);
        adapter.guide_lines = s_guide;
        adapter.guide_line_count = 1;
    }
    return &adapter;
}

const mosaico_product_descriptor_t *product_descriptor_get(void)
{
    static mosaico_product_descriptor_t desc;
    if (!desc.abi_version) {
        mosaico_product_descriptor_from_legacy(&desc, product_content_adapter_get());
        desc.ops = &PRODUCT_OPS;
        desc.context = &s_prod;
        desc.capabilities = mosaico_product_manifest_contract.capabilities;
        desc.policy.frame_interval_ms = 33u; /* 30 FPS smooth animations & touch drag */
        desc.policy.owns_voice_ui = 1u;      /* Runtime retains activation and provisioning. */
        desc.policy.nav_toast_policy = MOSAICO_PRODUCT_NAV_TOAST_HIDDEN;
        desc.power.idle_sleep_policy = MOSAICO_PRODUCT_IDLE_SLEEP_DEFAULT;
    }
    return &desc;
}
