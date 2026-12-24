// SPDX-License-Identifier: Apache-2.0
/**
 * Shared library bridge for the interactive PC Web Simulator (ctypes).
 */
#include "mp_hw_bridge.h"
#include "mp_camera_vision.h"
#include "mp_mcp_tools.h"
#include "mp_shell.h"
#include "mp_theme.h"
#include "mosaico_touch.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static mp_store_t s_store;
static mp_shell_t *s_shell = NULL;
static uint16_t *s_fb565 = NULL;
static uint8_t *s_rgb24 = NULL;
static mp_canvas_t s_canvas;
static uint32_t s_now_ms = 0;
static uint32_t s_mic_phase = 0;
static uint32_t s_audio_ms;
static mosaico_key_detector_t s_keys[2];

static void web_cb_brightness(mp_ctx_t *ctx, uint8_t pct) { (void)ctx; s_store.brightness_pct = pct; }
static void web_cb_volume(mp_ctx_t *ctx, uint8_t pct) { (void)ctx; s_store.volume_pct = pct; }
static void web_cb_muted(mp_ctx_t *ctx, bool m) { (void)ctx; s_store.muted = m ? 1u : 0u; }
static void web_cb_haptics(mp_ctx_t *ctx, bool on) { (void)ctx; s_store.haptics_on = on ? 1u : 0u; }
static void web_cb_ui_sounds(mp_ctx_t *ctx, bool on) { (void)ctx; s_store.ui_sounds_on = on ? 1u : 0u; }
static void web_cb_idle_sleep(mp_ctx_t *ctx, uint8_t opt) { (void)ctx; s_store.idle_sleep_opt = opt; }
static void web_cb_wifi(mp_ctx_t *ctx) { if (ctx && ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Wi-Fi AP Setup (Sim)" : "已启动配网引导 (模拟器)"); }
static void web_cb_sys_panel(mp_ctx_t *ctx) { if (ctx && ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Native Bind Card (Device Only)" : "已跳转真机配对 / 系统面板"); }
static bool web_cb_xiaozhi(mp_ctx_t *ctx, const char *prompt)
{
    mp_shell_finish_recording(s_shell);
    if (prompt && s_shell->active_app == MP_APP_CAMERA) {
        bool blocked;
        mp_vision_frame_t *frame = mp_vision_claim(0, s_now_ms, &blocked);
        return mp_vision_finish(frame, MP_VISION_DONE, ctx->lang_en ? "Simulator test scene." : "模拟器测试场景。");
    }
    if (prompt && s_shell->active_app == MP_APP_STREAK) {
        mp_mcp_cmd_t cmd = {.tool=MP_MCP_TOOL_QUERY_STOCK};
        mp_mcp_reply_t reply;
        mp_mcp_execute_on_owner(ctx, &cmd, &reply);
        mp_shell_on_voice_event(s_shell, 7, prompt, s_now_ms);
        mp_shell_on_voice_event(s_shell, 8, reply.json, s_now_ms);
        mp_shell_on_voice_event(s_shell, 3, "", s_now_ms);
        return true;
    }
    mp_shell_on_voice_event(s_shell, 4, prompt ? prompt : "", s_now_ms);
    return true;
}
static void web_cb_save(mp_ctx_t *ctx) { (void)ctx; }

void mp_web_init(void)
{
    if (!s_shell) s_shell = (mp_shell_t *)calloc(1, sizeof(mp_shell_t));
    if (!s_fb565) s_fb565 = (uint16_t *)calloc(480u * 480u, sizeof(uint16_t));
    if (!s_rgb24) s_rgb24 = (uint8_t *)calloc(480u * 480u * 3u, 1);
    mp_store_defaults(&s_store);
    mp_canvas_init(&s_canvas, s_fb565, MP_LCD_W, MP_LCD_H);
    mp_shell_init(s_shell, &s_store, NULL);
    mp_hw_init(s_shell);
    mp_shell_set_platform_hooks(
        s_shell, mp_hw_haptic, mp_hw_haptic_pwm,
        web_cb_brightness, web_cb_volume, web_cb_muted,
        mp_hw_set_interact_leds, mp_hw_send_ir_nec,
        web_cb_wifi, web_cb_xiaozhi, web_cb_save);
    mp_shell_set_camera_hooks(s_shell, mp_hw_camera_grab, mp_hw_camera_save, mp_hw_camera_set_flash);
    mp_shell_set_system_hooks(
        s_shell, web_cb_haptics, web_cb_ui_sounds, web_cb_idle_sleep,
        web_cb_sys_panel, mp_hw_wifi_scan_start, mp_hw_wifi_scan_copy);
    s_now_ms = 1000u;
    s_audio_ms = 0;
    for (int i = 0; i < 2; ++i) mosaico_key_detector_init(&s_keys[i], 0, 0);
    mp_hw_poll_sensors(s_shell, s_now_ms);
}

static inline void sim_phys_to_logical(uint8_t rot, int px, int py, int *lx, int *ly)
{
    int x = mp_clampi(px, 0, MP_LCD_W - 1);
    int y = mp_clampi(py, 0, MP_LCD_H - 1);
    switch (rot & 3u) {
    case 1u: *lx = y;                   *ly = (MP_LCD_W - 1) - x; break;
    case 2u: *lx = (MP_LCD_W - 1) - x;  *ly = (MP_LCD_H - 1) - y; break;
    case 3u: *lx = (MP_LCD_H - 1) - y;  *ly = x;                  break;
    default: *lx = x;                   *ly = y;                  break;
    }
}

void mp_web_pointer(int down, int x, int y)
{
    if (!s_shell) return;
    if (down < 0) {
        mp_shell_cancel_touch(s_shell);
        s_shell->ignore_contact = false;
        return;
    }
    int lx = x, ly = y;
    sim_phys_to_logical(s_shell->sensors.screen_rot, x, y, &lx, &ly);
    mp_shell_pointer(s_shell, down != 0, (int16_t)lx, (int16_t)ly, s_now_ms);
}

int mp_web_app_count(void)
{
    return mp_layout_count(&s_store, false);
}

void mp_web_pinch(int phase, uint32_t scale_q16)
{
    static const mp_input_type_t events[] = {
        MP_INP_PINCH_BEGIN, MP_INP_PINCH_UPDATE, MP_INP_PINCH_END, MP_INP_CANCEL
    };
    if (!s_shell || (unsigned)phase >= sizeof(events) / sizeof(events[0])) return;
    if (!mp_shell_pinch(s_shell, events[phase], scale_q16, s_now_ms) && phase == 0) {
        /* The browser retires both pointers together, even on single-touch pages. */
        mp_web_pointer(-1, 0, 0);
    }
}

static void handle_key(int idx, mosaico_key_action_t action)
{
    if (action == MOSAICO_KEY_CLICK) {
        if (idx) mp_shell_on_boot_click(s_shell, s_now_ms);
        else mp_shell_on_ai_click(s_shell, s_now_ms);
    } else if (action == MOSAICO_KEY_DOUBLE_CLICK) {
        if (idx) mp_shell_on_boot_double_click(s_shell, s_now_ms);
        else mp_shell_on_ai_double_click(s_shell, s_now_ms);
    } else if (action == MOSAICO_KEY_HOLD) {
        if (idx) mp_shell_on_boot_hold(s_shell, s_now_ms);
        else if (s_shell->view == MP_SHELL_AOD) mp_shell_on_ai_click(s_shell, s_now_ms);
        else if (s_shell->voice_overlay_open) mp_voice_end(s_shell);
        else web_cb_xiaozhi(&s_shell->ctx, NULL);
    }
}

/* key: 0=AI click, 1=AI double, 2=AI hold (XiaoZhi), 3=BOOT click, 4=BOOT double, 5=BOOT down, 6=BOOT up, 7=Shake, 8=BOOT hold (Settings), 9=Toggle CC */
void mp_web_key(int action)
{
    if (!s_shell) return;
    /* 10..13: AI/BOOT press and release. 14/16: cancelled pointer capture. */
    if (action >= 10 && action <= 16) {
        int idx = ((action - 10) & 2) != 0;
        bool down = action == 10 || action == 12;
        mosaico_key_detector_t *d = &s_keys[idx];
        d->double_ms = mp_shell_double_window(s_shell);
        if (down && s_shell->touch.down) mp_shell_cancel_touch(s_shell);
        if (idx) mp_shell_on_boot_edge(s_shell, down, s_now_ms);
        if (action >= 14) mosaico_key_detector_cancel(d);
        else handle_key(idx, mosaico_key_detector_edge(d, down, s_now_ms));
        return;
    }
    switch (action) {
    case 0: mp_shell_on_ai_click(s_shell, s_now_ms); break;
    case 1: mp_shell_on_ai_double_click(s_shell, s_now_ms); break;
    case 2: handle_key(0, MOSAICO_KEY_HOLD); break;
    case 3: mp_shell_on_boot_click(s_shell, s_now_ms); break;
    case 4: mp_shell_on_boot_double_click(s_shell, s_now_ms); break;
    case 5: mp_shell_on_boot_edge(s_shell, true, s_now_ms); break;
    case 6: mp_shell_on_boot_edge(s_shell, false, s_now_ms); break;
    case 7: {
        float prev_raw = s_shell->sensors.raw_ax_g;
        float prev = s_shell->sensors.ax_g;
        s_shell->sensors.raw_ax_g = 2.8f;
        s_shell->sensors.ax_g = 2.8f;
        mp_shell_tick(s_shell, s_now_ms, 16u);
        s_shell->sensors.raw_ax_g = prev_raw;
        s_shell->sensors.ax_g = prev;
        break;
    }
    case 8: mp_shell_on_boot_hold(s_shell, s_now_ms); break;
    case 9: mp_shell_set_cc(s_shell, !s_shell->cc_open); break;
    default: break;
    }
}

void mp_sim_set_accel(float ax, float ay, float az)
{
    if (!s_shell) return;
    s_shell->sensors.imu_valid = true;
    s_shell->sensors.raw_ax_g = ax;
    s_shell->sensors.raw_ay_g = ay;
    s_shell->sensors.raw_az_g = az;
    s_shell->sensors.ax_g = ax;
    s_shell->sensors.ay_g = ay;
    s_shell->sensors.az_g = az;
}

int mp_sim_get_rot(void)
{
    return s_shell ? (int)(s_shell->sensors.screen_rot & 3u) : 0;
}

void mp_web_set_sensors(float ax, float ay, float az, float heading_deg, float field_ut, int lux)
{
    if (!s_shell) return;
    mp_sim_set_accel(ax, ay, az);
    s_shell->sensors.mag_heading_deg = heading_deg;
    s_shell->sensors.mag_field_ut = field_ut;
    /* Synthesize realistic external delta on top of chassis magnet baseline */
    float ext = (field_ut > 48.5f) ? (field_ut - 48.5f) : 0.0f;
    float rad = heading_deg * (3.14159265f / 180.0f);
    float sx = mp_sinf(rad);
    float cy = mp_cosf(rad);
    /* Left sensor (m0) stronger when heading points West (sx < 0); Right (m1) when East (sx > 0) */
    float g0 = mp_clampf(1.0f - sx * 0.45f, 0.35f, 1.45f);
    float g1 = mp_clampf(1.0f + sx * 0.45f, 0.35f, 1.45f);
    float dz = (cy >= 0.0f) ? (ext * 0.65f) : (-ext * 0.65f);
    s_shell->sensors.mag_valid = true;
    s_shell->sensors.mag0_valid = true;
    s_shell->sensors.mag1_valid = true;
    s_shell->sensors.mag_valid_axes = 0x3Fu;
    s_shell->sensors.mag_overflow_axes = (ext > 1200.0f) ? 0x07u : 0x00u;
    s_shell->sensors.mag0_x_ut = 312.0f + sx * ext * g0;
    s_shell->sensors.mag0_y_ut = -184.0f + cy * ext * g0;
    s_shell->sensors.mag0_z_ut = 420.0f + dz * g0;
    s_shell->sensors.mag1_x_ut = -295.0f + sx * ext * g1;
    s_shell->sensors.mag1_y_ut = 176.0f + cy * ext * g1;
    s_shell->sensors.mag1_z_ut = 395.0f + dz * g1;
    s_shell->sensors.mag_x_ut = s_shell->sensors.mag0_x_ut;
    s_shell->sensors.mag_y_ut = s_shell->sensors.mag0_y_ut;
    s_shell->sensors.mag_z_ut = s_shell->sensors.mag0_z_ut;
    s_shell->sensors.interact_lux = (uint16_t)mp_clampi(lux, 0, 2000);
}

void mp_web_voice_query(const char *query, char *out_reply, int cap)
{
    if (!s_shell || !query) return;
    mp_shell_on_voice_event(s_shell, 4, "", s_now_ms);
    mp_shell_on_voice_event(s_shell, 7, query, s_now_ms);
    mp_shell_on_voice_event(s_shell, 5, "", s_now_ms);
    mp_mcp_cmd_t cmd;
    mp_mcp_reply_t rep;
    memset(&cmd, 0, sizeof(cmd));

    /* Simulated intents use the same public commands as the firmware. */
    const char *price = strstr(query, "股价");
    const char *intent = price ? price : strstr(query, "涨跌");
    if (!intent) intent = strstr(query, "多少点");
    if (!intent) intent = strstr(query, "多少钱");
    if (!strncmp(query, "query_stock ", 12) || !strcmp(query, "query_stock") ||
        (!strstr(query, "打开") && (intent || !strncmp(query, "查当前", 9)))) {
        cmd.tool = MP_MCP_TOOL_QUERY_STOCK;
        if (!strncmp(query, "query_stock ", 12)) {
            snprintf(cmd.arg_str, sizeof(cmd.arg_str), "%s", query + 12);
        } else if (intent && intent != query && !strstr(query, "当前") && !strstr(query, "这只")) {
            size_t n = (size_t)(intent - query);
            if (n >= 3 && !memcmp(query + n - 3, "的", 3)) n -= 3;
            if (n < sizeof(cmd.arg_str)) memcpy(cmd.arg_str, query, n);
        }
    } else if (strstr(query, "状态") || strstr(query, "电量") || strstr(query, "status")) {
        cmd.tool = MP_MCP_TOOL_GET_STATUS;
    } else if (strstr(query, "列表") || strstr(query, "list")) {
        cmd.tool = MP_MCP_TOOL_LIST_APPS;
    } else if (strstr(query, "回主") || strstr(query, "home")) {
        cmd.tool = MP_MCP_TOOL_GO_HOME;
    } else if (strstr(query, "开始") && strstr(query, "番茄")) {
        cmd.tool = MP_MCP_TOOL_APP_ACTION;
        strcpy(cmd.app, "focus");
        snprintf(cmd.action, sizeof(cmd.action), "start_pomodoro");
        cmd.arg_int = 25;
        const char *p = query;
        while (*p && (*p < '0' || *p > '9')) p++;
        if (*p) cmd.arg_int = atoi(p);
    } else if (strstr(query, "白噪音") || strstr(query, "雨声")) {
        cmd.tool = MP_MCP_TOOL_APP_ACTION;
        strcpy(cmd.app, "noise");
        snprintf(cmd.action, sizeof(cmd.action), strstr(query, "停") ? "stop_noise" : "play_noise");
        snprintf(cmd.arg_str, sizeof(cmd.arg_str), "rain");
        cmd.arg_int = 30;
    } else if (strstr(query, "补光") || strstr(query, "手电") || strstr(query, "开灯") || strstr(query, "关灯")) {
        cmd.tool = MP_MCP_TOOL_APP_ACTION;
        strcpy(cmd.app, "light");
        strcpy(cmd.action, strstr(query, "关") ? "light_off" : "light_on");
        cmd.arg_bool = (strstr(query, "关") == NULL);
        snprintf(cmd.arg_str, sizeof(cmd.arg_str), strstr(query, "红") ? "red" : (strstr(query, "SOS") ? "sos" : "warm"));
        cmd.arg_int = 90;
    } else if (strstr(query, "骰子") || strstr(query, "硬币") || strstr(query, "抽")) {
        cmd.tool = MP_MCP_TOOL_APP_ACTION;
        strcpy(cmd.app, "lucky");
        snprintf(cmd.action, sizeof(cmd.action), strstr(query, "硬币") ? "coin" : "dice");
        cmd.arg_int = 2;
        cmd.arg_int2 = 6;
    } else if (strstr(query, "拍照") || strstr(query, "取色")) {
        cmd.tool = MP_MCP_TOOL_APP_ACTION;
        strcpy(cmd.app, "camera");
        snprintf(cmd.action, sizeof(cmd.action), strstr(query, "取色") ? "pick_color" : "capture");
    } else if (strstr(query, "空调") || strstr(query, "电视")) {
        cmd.tool = MP_MCP_TOOL_APP_ACTION;
        strcpy(cmd.app, "ir");
        snprintf(cmd.arg_str, sizeof(cmd.arg_str), strstr(query, "电视") ? "tv" : "ac");
        strcpy(cmd.action, "power");
    } else if (strstr(query, "节拍") && (strstr(query, "开") || strstr(query, "停"))) {
        cmd.tool = MP_MCP_TOOL_APP_ACTION;
        strcpy(cmd.app, "beat");
        snprintf(cmd.action, sizeof(cmd.action), strstr(query, "停") ? "beat_stop" : "beat_start");
        cmd.arg_int = 120;
    } else {
        cmd.tool = MP_MCP_TOOL_OPEN_APP;
        snprintf(cmd.arg_str, sizeof(cmd.arg_str), "%s", query);
    }

    mp_mcp_execute_on_owner(&s_shell->ctx, &cmd, &rep);
    mp_stock_finish(rep.stock, cmd.arg_str, mp_market_voice_fetch, rep.json, sizeof(rep.json));
    mp_shell_on_voice_event(s_shell, 8, rep.ok ? rep.json : "未找到匹配应用，试试说：调音器/番茄钟/指南针", s_now_ms);
    /* Transition to idle(3) after recording reply so overlay auto-dismisses cleanly */
    mp_shell_on_voice_event(s_shell, 3, "", s_now_ms);
    if (out_reply && cap > 0) snprintf(out_reply, (size_t)cap, "%s", rep.json);
}

const uint8_t *mp_web_step_rgb24(int dt_ms)
{
    if (!s_shell || !s_fb565 || !s_rgb24) return NULL;
    uint32_t step = (uint32_t)(dt_ms > 0 ? dt_ms : 33);
    s_now_ms += step;
    for (int i = 0; i < 2; ++i) handle_key(i, mosaico_key_detector_tick(&s_keys[i], s_now_ms));

    /* Advance audio mixer frames (20ms/frame) so Echo playback & synth envelopes run live */
    int16_t pcm[MP_AUDIO_FRAME_SAMPLES];
    s_audio_ms += step;
    int audio_frames = (int)(s_audio_ms / 20u);
    s_audio_ms %= 20u;
    if (audio_frames > 4) audio_frames = 4;
    for (int f = 0; f < audio_frames; ++f) {
        (void)mp_audio_render_frame(&s_shell->audio, pcm, 1.0f);
        if (mp_shell_needs_mic(s_shell)) {
            /* Synthesize realistic 440Hz + harmonic test mic feed for Tuner/Scope/dB/Echo */
            for (unsigned i = 0; i < MP_AUDIO_FRAME_SAMPLES; ++i) {
                float t = (float)(s_mic_phase++) * (6.28318531f / 16000.0f);
                float v = 0.25f * mp_sinf(440.0f * t) + 0.08f * mp_sinf(880.0f * t);
                pcm[i] = (int16_t)(v * 24000.0f);
            }
            mp_dsp_feed(&s_shell->dsp, pcm, MP_AUDIO_FRAME_SAMPLES);
            mp_audio_echo_feed_mic(&s_shell->audio, pcm, MP_AUDIO_FRAME_SAMPLES);
        }
    }

    mp_hw_poll_sensors(s_shell, s_now_ms);
    mp_shell_tick(s_shell, s_now_ms, step);
    mp_shell_render(s_shell, &s_canvas);
    uint8_t rot = s_shell->sensors.screen_rot & 3u;
    if (rot == 0u) {
        for (int i = 0; i < 480 * 480; i++) {
            uint32_t c = mp_rgb888_from_565(s_fb565[i]);
            s_rgb24[i * 3 + 0] = (uint8_t)((c >> 16) & 0xFFu);
            s_rgb24[i * 3 + 1] = (uint8_t)((c >> 8) & 0xFFu);
            s_rgb24[i * 3 + 2] = (uint8_t)(c & 0xFFu);
        }
    } else {
        for (int py = 0; py < 480; py++) {
            uint8_t *dst_row = &s_rgb24[py * 480 * 3];
            for (int px = 0; px < 480; px++) {
                int lx = 0, ly = 0;
                sim_phys_to_logical(rot, px, py, &lx, &ly);
                uint32_t c = mp_rgb888_from_565(s_fb565[ly * 480 + lx]);
                dst_row[px * 3 + 0] = (uint8_t)((c >> 16) & 0xFFu);
                dst_row[px * 3 + 1] = (uint8_t)((c >> 8) & 0xFFu);
                dst_row[px * 3 + 2] = (uint8_t)(c & 0xFFu);
            }
        }
    }
    return s_rgb24;
}
