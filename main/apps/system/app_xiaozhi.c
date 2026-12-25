// SPDX-License-Identifier: Apache-2.0
/**
 * Page 1 Slot 1: AI XiaoZhi Hub (小智).
 * Complete 4-state closed-loop XiaoZhi experience (plus Error recovery):
 *  - State A: Waiting Wi-Fi -> 1-tap Connect Wi-Fi (only when offline)
 *  - State B: Checking / Connecting -> animated pulse ring + console URL hint
 *  - State C: Binding Required -> inline scannable QR + full console URL +
 *             6-digit code + 1-tap full-screen zoomed QR modal
 *  - State D: Online & Ready -> pulsing orange mic + latest dialogue + 4 MCP chips
 *  - State E: Error -> diagnostic hint + console URL + Retry & Scan QR CTA
 */
#include "mp_apps_decl.h"
#include "mp_components.h"
#include "mp_font.h"
#include "mp_hw_bridge.h"
#include "mp_icons.h"
#include "mp_mcp_tools.h"
#include "mp_theme.h"
#include "mp_ui.h"

#include <stdio.h>
#include <string.h>

/* Exact integer multiples of 33 modules (v3 29x29 + 4 quiet-zone modules). */
#define XZ_QR_INLINE_SIZE 165
#define XZ_QR_ZOOM_SIZE   264
#define XZ_QR_STRIDE      ((XZ_QR_ZOOM_SIZE + 7) / 8)

/* Pocket industrial dark surface tokens */
#define XZ_C_CARD       MP_C_CARD
#define XZ_C_CARD_DEEP  MP_C_PAGE
#define XZ_C_BORDER     MP_C_GRAY5
#define XZ_C_ACCENT     MP_C_ORANGE /* #FF4C01 */
#define XZ_C_ACC_LOW    MP_C_ACCENT_LOW
#define XZ_C_OK_LOW     MP_C_OK_LOW
#define XZ_C_ERR_LOW    mp_rgb565_rgb(0x32, 0x16, 0x16)
#define XZ_C_ERR_TXT    MP_C_DANGER_TEXT

typedef enum {
    XZ_UI_NO_WIFI = 0,
    XZ_UI_CHECKING,
    XZ_UI_BIND_REQUIRED,
    XZ_UI_READY,
    XZ_UI_ERROR,
} xz_ui_state_t;

typedef struct {
    uint8_t tab;      /* 0=Voice & Binding, 1=MCP Tools, 2=Rules */
    bool qr_zoom;     /* Full-screen enlarged binding QR view */
    uint32_t anim_ms; /* Pulse ring & mic breathing timer */
    int qr_size;
    char qr_url[96];
    uint8_t qr_bits[XZ_QR_ZOOM_SIZE * XZ_QR_STRIDE];
} xiaozhi_state_t;

_Static_assert(sizeof(xiaozhi_state_t) <= MP_APP_STATE_ARENA_BYTES,
               "xiaozhi_state_t exceeds MP_APP_STATE_ARENA_BYTES");

/* Stored outside shared app_arena so MCP chips that open another app never corrupt
 * the newly entered app's state arena! */
static char s_last_mcp_reply[120];

typedef struct {
    const char *label_zh;
    const char *label_en;
    const char *prompt;
    mp_mcp_tool_id_t local_tool;
    mp_app_id_t local_app;
    const char *local_action;
    int32_t local_arg;
} quick_chip_t;

static const quick_chip_t k_chips[4] = {
    {"开始番茄钟", "Focus 25m",     "开始25分钟番茄钟", MP_MCP_TOOL_FOCUS_CONTROL, MP_APP_FOCUS,  "start_pomodoro", 25},
    {"打开相机",   "Open Camera",   "打开相机",         MP_MCP_TOOL_OPEN_APP,      MP_APP_CAMERA, "camera",         0},
    {"帮我做决定", "Decide For Me", "帮我做个决定",     MP_MCP_TOOL_LUCKY_DRAW,    MP_APP_LUCKY,  "yesno",          1},
    {"放首音乐",   "Play Music",    "播放毛不易的消愁",  MP_MCP_TOOL_APP_ACTION,    MP_ID_NETEASE, "play",           0},
};

static xz_ui_state_t xz_resolve_state(const mp_sensors_t *s)
{
    if (!s) return XZ_UI_NO_WIFI;
    uint8_t bind = s->xiaozhi_binding_state;
    if (!s->wifi_online || bind == MP_XZ_BIND_WAITING_WIFI) {
        return XZ_UI_NO_WIFI;
    }
    if (bind == MP_XZ_BIND_REQUIRED || s->xiaozhi_activation_code[0] != '\0') {
        return XZ_UI_BIND_REQUIRED;
    }
    if (s->xiaozhi_ready || bind == MP_XZ_BIND_READY) {
        return XZ_UI_READY;
    }
    if (bind == MP_XZ_BIND_ERROR) {
        return XZ_UI_ERROR;
    }
    return XZ_UI_CHECKING;
}

static void xz_format_bind_code(const char *raw, char *out, size_t cap)
{
    if (!out || cap == 0u) return;
    if (!raw || raw[0] == '\0') {
        snprintf(out, cap, "--- ---");
        return;
    }
    char clean[16];
    size_t n = 0u;
    for (size_t i = 0u; raw[i] != '\0' && n + 1u < sizeof(clean); ++i) {
        if (raw[i] != ' ' && raw[i] != '-') {
            clean[n++] = raw[i];
        }
    }
    clean[n] = '\0';
    if (n == 6u) {
        snprintf(out, cap, "%.3s %.3s", clean, clean + 3);
    } else if (n > 0u) {
        snprintf(out, cap, "%s", clean);
    } else {
        snprintf(out, cap, "--- ---");
    }
}

static void xz_ensure_qr(xiaozhi_state_t *st, const char *url, int size)
{
    if (!st || !url || !url[0] || size <= 0 || size > XZ_QR_ZOOM_SIZE) return;
    if (st->qr_size == size && strcmp(st->qr_url, url) == 0) return;
    st->qr_size = 0;
    st->qr_url[0] = '\0';
    if (mp_hw_qr_render(url, size, st->qr_bits, XZ_QR_STRIDE)) {
        snprintf(st->qr_url, sizeof(st->qr_url), "%s", url);
        st->qr_size = size;
    }
}

static void xz_enter(mp_ctx_t *ctx, void *state, uint8_t tab)
{
    (void)ctx;
    xiaozhi_state_t *st = (xiaozhi_state_t *)state;
    st->tab = (tab <= 2u) ? tab : 0u;
    st->qr_zoom = (tab == MP_XZ_TAB_BIND_QR);
    st->anim_ms = 0u;
    st->qr_size = 0;
    st->qr_url[0] = '\0';
}

static void xz_tick(mp_ctx_t *ctx, void *state, uint32_t dt_ms)
{
    xiaozhi_state_t *st = (xiaozhi_state_t *)state;
    st->anim_ms += dt_ms;
    /* Auto-dismiss enlarged QR as soon as device binding completes. */
    if (st->qr_zoom && ctx && xz_resolve_state(ctx->sensors) == XZ_UI_READY) {
        st->qr_zoom = false;
    }
}

static void xz_open_wifi(mp_ctx_t *ctx)
{
    if (!ctx) return;
    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
    if (ctx->open_wifi_setup) {
        ctx->open_wifi_setup(ctx);
    } else if (ctx->toast) {
        ctx->toast(ctx, ctx->lang_en ? "Open Wi-Fi Setup" : "请先连接无线网络");
    }
}

static void xz_open_qr_zoom(mp_ctx_t *ctx, xiaozhi_state_t *st, bool retry_first)
{
    if (retry_first) (void)mp_hw_xiaozhi_retry_binding();
    if (st) st->qr_zoom = true;
    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
}

static void xz_start_voice(mp_ctx_t *ctx)
{
    if (!ctx) return;
    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
    if (ctx->trigger_xiaozhi) {
        ctx->trigger_xiaozhi(ctx, NULL);
    } else if (ctx->toast) {
        ctx->toast(ctx, ctx->lang_en ? "Hold AI key for XiaoZhi" : "长按 AI 键随时唤醒");
    }
}

static void xz_run_primary_cta(mp_ctx_t *ctx, xiaozhi_state_t *st)
{
    if (!ctx) return;
    xz_ui_state_t ui_st = xz_resolve_state(ctx->sensors);
    switch (ui_st) {
    case XZ_UI_NO_WIFI:
        xz_open_wifi(ctx);
        break;
    case XZ_UI_CHECKING:
        (void)mp_hw_xiaozhi_retry_binding();
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        break;
    case XZ_UI_BIND_REQUIRED:
        xz_open_qr_zoom(ctx, st, false);
        break;
    case XZ_UI_ERROR:
        xz_open_qr_zoom(ctx, st, true);
        break;
    case XZ_UI_READY:
        xz_start_voice(ctx);
        break;
    }
}

static void xz_run_chip(mp_ctx_t *ctx, int idx)
{
    if (!ctx || idx < 0 || idx >= 4) return;
    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
    if (ctx->sensors && ctx->sensors->wifi_online &&
        (ctx->sensors->xiaozhi_ready || ctx->sensors->xiaozhi_binding_state == MP_XZ_BIND_READY) &&
        ctx->trigger_xiaozhi) {
        if (ctx->trigger_xiaozhi(ctx, k_chips[idx].prompt)) {
            if (ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Sent to XiaoZhi" : "已发送给小智");
        }
        return;
    }
    /* Offline fallback: execute the exact same MCP tool locally so user can test anytime */
    mp_mcp_cmd_t cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.tool = k_chips[idx].local_tool;
    cmd.target_app = k_chips[idx].local_app;
    if (cmd.tool == MP_MCP_TOOL_OPEN_APP) {
        snprintf(cmd.arg_str, sizeof(cmd.arg_str), "%s", k_chips[idx].local_action);
    } else {
        cmd.tool = MP_MCP_TOOL_APP_ACTION;
        snprintf(cmd.app, sizeof(cmd.app), "%s", mp_app_get(cmd.target_app)->slug);
        snprintf(cmd.action, sizeof(cmd.action), "%s", k_chips[idx].local_action);
    }
    cmd.arg_int = k_chips[idx].local_arg;
    mp_mcp_reply_t rep;
    mp_mcp_execute_on_owner(ctx, &cmd, &rep);
    snprintf(s_last_mcp_reply, sizeof(s_last_mcp_reply), "%.119s", rep.json);
    if (ctx->toast) ctx->toast(ctx, ctx->lang_en ? "MCP Executed" : "本地 MCP 已执行");
}

static const char *xz_tool_tip(int i, bool en)
{
    static const char *const tips[][2] = {
        [MP_MCP_TOOL_LIST_APPS] = {"有哪些应用？", "List my apps"},
        [MP_MCP_TOOL_OPEN_APP] = {"打开电子鱼缸", "Open Aquarium"},
        [MP_MCP_TOOL_GO_HOME] = {"回到主屏", "Go home"},
        [MP_MCP_TOOL_GET_STATUS] = {"还剩多少电？", "Battery level?"},
        [MP_MCP_TOOL_APP_ACTION] = {"开始专注 25 分钟", "Focus for 25 min"},
        [MP_MCP_TOOL_QUERY_STOCK] = {"乐鑫股价多少？", "Espressif price?"},
        [MP_MCP_TOOL_CAMERA_VISION] = {"看看镜头前是什么", "What do you see?"},
        [MP_MCP_TOOL_PLAY_MUSIC] = {"播放毛不易的消愁", "Play a song"},
    };
    _Static_assert(sizeof(tips) / sizeof(tips[0]) == MP_MCP_TOOL_COUNT, "Add the tool example");
    return tips[i][en ? 1 : 0];
}

/* Keep all tap targets above the shell's expanded bottom navigation hit area. */
static const mp_box_t k_connect  = {20, 304, 440, 76};
static const mp_box_t k_qr_hit   = {24, 72, 200, 198};
static const mp_box_t k_url_hit  = {28, 266, 424, 68};
static const mp_box_t k_retry_qr = {20, 316, 440, 64};
static const mp_box_t k_voice    = {20, 104, 440, 88};
static const mp_box_t k_rules    = {32, 318, 416, 62};

static mp_box_t xz_tool_box(int index)
{
    bool single = index == MP_MCP_TOOL_COUNT - 1 && !(index % 2);
    return (mp_box_t){20 + index % 2 * 226, 100 + index / 2 * 74, single ? 440 : 214, 66};
}

static mp_box_t xz_chip_box(int index)
{
    return (mp_box_t){20 + index % 2 * 226, 280 + index / 2 * 56, 214, 48};
}

static void xz_input(mp_ctx_t *ctx, void *state, const mp_input_evt_t *ev)
{
    if (!ctx || !state || !ev) return;
    xiaozhi_state_t *st = (xiaozhi_state_t *)state;

    if (st->qr_zoom) {
        if (ev->type == MP_INP_TAP || ev->type == MP_INP_BOOT_CLICK ||
            ev->type == MP_INP_SWIPE_LEFT || ev->type == MP_INP_SWIPE_RIGHT) {
            st->qr_zoom = false;
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        }
        return;
    }

    if (ev->type == MP_INP_BOOT_CLICK) {
        xz_run_primary_cta(ctx, st);
        return;
    }
    if (ev->type == MP_INP_SWIPE_LEFT || ev->type == MP_INP_SWIPE_RIGHT) {
        uint8_t next = mp_clampi((int)st->tab + (ev->type == MP_INP_SWIPE_LEFT ? 1 : -1), 0, 2);
        if (st->tab != next && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        st->tab = next;
        return;
    }
    if (ev->type != MP_INP_TAP) return;

    if (mp_ui_hit_back(ev->x, ev->y)) {
        if (ctx->go_home) ctx->go_home(ctx);
        return;
    }

    int hit_tab = mp_ui_hit_bottom_tabs(ev->x, ev->y, 3);
    if (hit_tab >= 0) {
        st->tab = (uint8_t)hit_tab;
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        return;
    }

    if (st->tab == 2u) {
        if (mp_box_hit(k_rules, ev->x, ev->y) && ctx->trigger_xiaozhi)
            ctx->trigger_xiaozhi(ctx, "查联动规则");
        return;
    }
    if (st->tab != 0u) {
        /* Tap any registered MCP tool card to inspect its purpose */
        for (int i = 0; i < MP_MCP_TOOL_COUNT; i++) {
            if (mp_box_hit(xz_tool_box(i), ev->x, ev->y)) {
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                if (ctx->toast) ctx->toast(ctx, xz_tool_tip(i, ctx->lang_en));
                return;
            }
        }
        return;
    }

    xz_ui_state_t ui_st = xz_resolve_state(ctx->sensors);
    if (ui_st == XZ_UI_NO_WIFI) {
        /* Big orange Connect Wi-Fi CTA (only shown when offline) */
        if (mp_box_hit(k_connect, ev->x, ev->y)) {
            xz_open_wifi(ctx);
        }
    } else if (ui_st == XZ_UI_CHECKING) {
        /* No Wi-Fi switch button; tapping the checking card triggers a gentle retry. */
        if (ev->y >= 72 && ev->y < 380) {
            (void)mp_hw_xiaozhi_retry_binding();
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        }
    } else if (ui_st == XZ_UI_BIND_REQUIRED) {
        /* Tap QR plate or URL box to enlarge QR full-screen */
        if (mp_box_hit(k_qr_hit, ev->x, ev->y) || mp_box_hit(k_url_hit, ev->x, ev->y)) {
            xz_open_qr_zoom(ctx, st, false);
            return;
        }
    } else if (ui_st == XZ_UI_READY) {
        /* Big central pulsing orange Voice Mic button */
        if (mp_box_hit(k_voice, ev->x, ev->y)) {
            xz_start_voice(ctx);
            return;
        }
        /* 2x2 quick MCP demo chips */
        for (int i = 0; i < 4; i++) {
            if (mp_box_hit(xz_chip_box(i), ev->x, ev->y)) {
                xz_run_chip(ctx, i);
                return;
            }
        }
    } else {
        /* XZ_UI_ERROR: Retry binding & inspect QR/URL directly */
        if (mp_box_hit(k_retry_qr, ev->x, ev->y)) {
            xz_open_qr_zoom(ctx, st, true);
            return;
        }
    }
}

static void xz_render_no_wifi(mp_canvas_t *fb, bool en)
{
    mp_gfx_fill_round_rect(fb, 20, 74, 440, 218, 24, XZ_C_CARD);
    mp_gfx_stroke_round_rect(fb, 20, 74, 440, 218, 24, 1, XZ_C_BORDER, MP_BORDER_CARD_A);

    mp_gfx_fill_circle(fb, 240.0f, 134.0f, 36.0f, XZ_C_ACC_LOW, 255);
    mp_gfx_stroke_circle(fb, 240.0f, 134.0f, 36.0f, 1.5f, XZ_C_ACCENT, 160);
    mp_icon_wifi(fb, 240, 134, 34, XZ_C_ACCENT, false);

    mp_font_draw_aligned(fb, MP_FONT_LG, 32, 182, 416, MP_ALIGN_CENTER,
                         en ? "Connect Wi-Fi First" : "先连接无线网络", MP_C_WHITE, 255);
    if (en) {
        mp_font_draw_wrapped(fb, MP_FONT_SM, 44, 226, 392, 2,
                             "Connect to Wi-Fi to fetch your XiaoZhi bind code & MCP voice.",
                             MP_C_TEXT_SEC, 255);
    } else {
        mp_font_draw_aligned(fb, MP_FONT_SM, 32, 234, 416, MP_ALIGN_CENTER,
                             "连网后自动获取小智绑定码与扫码入口", MP_C_TEXT_SEC, 255);
    }

    mp_ui_action(fb, k_connect, en ? "Connect Wi-Fi" : "连接 Wi-Fi", MP_ACTION_PRIMARY, false);
}

static void xz_render_checking(mp_canvas_t *fb, const mp_sensors_t *s, uint32_t anim_ms, bool en)
{
    mp_gfx_fill_round_rect(fb, 20, 68, 440, 314, 24, XZ_C_CARD);
    mp_gfx_stroke_round_rect(fb, 20, 68, 440, 314, 24, 1, XZ_C_BORDER, MP_BORDER_CARD_A);

    /* Dual staggered pulse rings */
    float p1 = (float)(anim_ms % 1400u) / 1400.0f;
    float p2 = (float)((anim_ms + 700u) % 1400u) / 1400.0f;
    mp_gfx_stroke_circle(fb, 240.0f, 150.0f, 28.0f + p1 * 28.0f, 2.2f,
                         XZ_C_ACCENT, (uint8_t)((1.0f - p1) * 200.0f));
    mp_gfx_stroke_circle(fb, 240.0f, 150.0f, 28.0f + p2 * 28.0f, 1.8f,
                         XZ_C_ACCENT, (uint8_t)((1.0f - p2) * 160.0f));
    mp_gfx_fill_circle(fb, 240.0f, 150.0f, 28.0f, XZ_C_ACC_LOW, 255);
    mp_gfx_stroke_circle(fb, 240.0f, 150.0f, 28.0f, 2.0f, XZ_C_ACCENT, 235);
    mp_icon_draw_glyph(fb, MP_ICO_XIAOZHI, 240, 150, 34, MP_C_WHITE, XZ_C_ACCENT);

    mp_font_draw_aligned(fb, MP_FONT_LG, 32, 208, 416, MP_ALIGN_CENTER,
                         en ? "Connecting XiaoZhi..." : "正在连接小智...", MP_C_WHITE, 255);

    const char *hint = (s && s->xiaozhi_status_msg[0] != '\0')
        ? s->xiaozhi_status_msg
        : (en ? "Checking device activation status..." : "正在验证设备绑定状态...");
    mp_ui_label(fb, (mp_box_t){36, 256, 408, 28}, MP_FONT_SM, MP_ALIGN_CENTER, hint, MP_C_TEXT_SEC);

    char url[96];
    mp_ui_xiaozhi_bind_url(s ? s->xiaozhi_status_msg : NULL, url, sizeof(url));
    mp_gfx_fill_round_rect(fb, 36, 304, 408, 56, 14, XZ_C_CARD_DEEP);
    mp_gfx_stroke_round_rect(fb, 36, 304, 408, 56, 14, 1, XZ_C_BORDER, MP_BORDER_CARD_A);
    mp_ui_label(fb, (mp_box_t){44, 308, 392, 22}, MP_FONT_SM, MP_ALIGN_CENTER,
                en ? "XiaoZhi Console" : "小智控制台链接", MP_C_TEXT_SEC);
    mp_ui_label(fb, (mp_box_t){44, 332, 392, 24}, MP_FONT_SM, MP_ALIGN_CENTER, url, MP_C_TEXT_TER);
}

static void xz_render_bind_required(mp_canvas_t *fb, xiaozhi_state_t *st, const mp_sensors_t *s, bool en)
{
    char url[96], code_fmt[24];
    mp_ui_xiaozhi_bind_url(s ? s->xiaozhi_status_msg : NULL, url, sizeof(url));
    xz_format_bind_code(s ? s->xiaozhi_activation_code : NULL, code_fmt, sizeof(code_fmt));
    xz_ensure_qr(st, url, XZ_QR_INLINE_SIZE);

    /* Unified OLED binding card spanning cleanly between header and bottom tabs */
    mp_gfx_fill_round_rect(fb, 20, 66, 440, 318, 24, XZ_C_CARD);
    mp_gfx_stroke_round_rect(fb, 20, 66, 440, 318, 24, 1, XZ_C_ACCENT, 155);

    /* Left: instant-scan crisp 165x165 QR inside 177x177 pure white plate */
    mp_ui_qr_card(fb, 36, 82, 177, 14,
                  st->qr_size == XZ_QR_INLINE_SIZE ? st->qr_bits : NULL,
                  st->qr_size == XZ_QR_INLINE_SIZE ? st->qr_size : 0,
                  XZ_QR_STRIDE, XZ_C_ACCENT);

    /* Right column: status badge + crisp 6-digit code + scan/zoom guidance */
    int rx = 228, rw = 216;
    int bw = en ? 180 : 146;
    mp_gfx_fill_round_rect(fb, rx, 82, bw, 28, 14, XZ_C_ACC_LOW);
    mp_gfx_stroke_round_rect(fb, rx, 82, bw, 28, 14, 1, MP_C_WARN, 210);
    mp_gfx_fill_circle(fb, (float)(rx + 15), 96.0f, 4.0f, MP_C_WARN, 255);
    mp_ui_label(fb, (mp_box_t){rx + 26, 82, bw - 34, 28}, MP_FONT_SM, MP_ALIGN_LEFT,
                en ? "LINK REQUIRED" : "待绑定设备", MP_C_WARN);

    mp_ui_label(fb, (mp_box_t){rx, 120, rw, 22}, MP_FONT_SM, MP_ALIGN_LEFT,
                en ? "6-DIGIT CODE" : "6 位验证码", MP_C_TEXT_SEC);

    mp_font_id_t code_font = (mp_font_measure(MP_FONT_DISP_48, code_fmt) <= rw)
                           ? MP_FONT_DISP_48 : MP_FONT_LG;
    mp_ui_label(fb, (mp_box_t){rx, 146, rw, 44}, code_font, MP_ALIGN_LEFT, code_fmt, MP_C_WHITE);

    mp_ui_label(fb, (mp_box_t){rx, 200, rw, 24}, MP_FONT_SM, MP_ALIGN_LEFT,
                en ? "Scan & add device" : "扫码打开控制台输入", MP_C_TEXT_TER);
    mp_ui_label(fb, (mp_box_t){rx, 228, rw, 24}, MP_FONT_SM, MP_ALIGN_LEFT,
                en ? "Tap QR to enlarge" : "点击二维码放大", XZ_C_ACCENT);

    /* Full-width direct console URL pill (100% untruncated, readable at a glance) */
    mp_gfx_fill_round_rect(fb, 34, 272, 412, 58, 14, XZ_C_CARD_DEEP);
    mp_gfx_stroke_round_rect(fb, 34, 272, 412, 58, 14, 1, XZ_C_BORDER, MP_BORDER_CARD_A);
    mp_ui_label(fb, (mp_box_t){44, 276, 392, 22}, MP_FONT_SM, MP_ALIGN_CENTER,
                en ? "Console URL" : "控制台链接", MP_C_TEXT_SEC);
    mp_ui_label(fb, (mp_box_t){42, 300, 396, 26}, MP_FONT_SM, MP_ALIGN_CENTER, url, MP_C_TEXT);

    /* Concise 3-step binding reminder */
    mp_ui_label(fb, (mp_box_t){28, 342, 424, 30}, MP_FONT_SM, MP_ALIGN_CENTER,
                en ? "Open link → Add device → Enter code"
                   : "打开链接登录 → 添加设备 → 输入验证码",
                MP_C_TEXT_SEC);
}

static void xz_render_qr_zoom(mp_canvas_t *fb, xiaozhi_state_t *st, const mp_sensors_t *s, bool en)
{
    char url[96], code_fmt[24], code_line[40];
    mp_ui_xiaozhi_bind_url(s ? s->xiaozhi_status_msg : NULL, url, sizeof(url));
    xz_format_bind_code(s ? s->xiaozhi_activation_code : NULL, code_fmt, sizeof(code_fmt));
    xz_ensure_qr(st, url, XZ_QR_ZOOM_SIZE);

    mp_canvas_clear(fb, MP_C_BG);
    mp_ui_header(fb, en ? "Scan to Bind" : "扫码绑定小智", true, NULL);

    mp_ui_qr_card(fb, 104, 62, 272, 18,
                  st->qr_size == XZ_QR_ZOOM_SIZE ? st->qr_bits : NULL,
                  st->qr_size == XZ_QR_ZOOM_SIZE ? st->qr_size : 0,
                  XZ_QR_STRIDE, XZ_C_ACCENT);

    mp_ui_label(fb, (mp_box_t){24, 354, 432, 26}, MP_FONT_SM, MP_ALIGN_CENTER, url, XZ_C_ACCENT);
    snprintf(code_line, sizeof(code_line), en ? "CODE  %s" : "验证码  %s", code_fmt);
    mp_ui_label(fb, (mp_box_t){24, 384, 432, 42}, MP_FONT_LG, MP_ALIGN_CENTER, code_line, MP_C_WHITE);
    mp_ui_label(fb, (mp_box_t){24, 434, 432, 26}, MP_FONT_SM, MP_ALIGN_CENTER,
                en ? "Tap anywhere to return" : "点击任意处返回", MP_C_TEXT_SEC);
}

static void xz_render_ready(mp_canvas_t *fb, const mp_sensors_t *s, uint32_t anim_ms, bool en)
{
    /* Status pill: availability, tool count and live SSID. */
    mp_gfx_fill_round_rect(fb, 20, 68, 440, 30, 15, XZ_C_OK_LOW);
    mp_gfx_stroke_round_rect(fb, 20, 68, 440, 30, 15, 1, MP_C_OK, 110);
    mp_gfx_fill_circle(fb, 38.0f, 83.0f, 4.5f, MP_C_OK, 255);
    int sm_lh = mp_font_line_height(MP_FONT_SM);
    int sm_y = 68 + (30 - sm_lh) / 2;
    char ready[48];
    snprintf(ready, sizeof(ready), en ? "Ready · %d app tools" : "在线就绪 · %d 项应用工具", MP_MCP_TOOL_COUNT);
    mp_font_draw(fb, MP_FONT_SM, 50, sm_y, ready, MP_C_OK, 255);
    const char *ssid = (s && s->wifi_ssid[0] != '\0') ? s->wifi_ssid : "Wi-Fi";
    mp_ui_label(fb, (mp_box_t){252, 68, 194, 30}, MP_FONT_SM, MP_ALIGN_RIGHT, ssid, MP_C_TEXT_TER);

    /* Big central pulsing orange Voice Mic button */
    mp_gfx_fill_round_rect(fb, k_voice.x, k_voice.y, k_voice.w, k_voice.h, MP_RADIUS_CARD_L, XZ_C_CARD);
    mp_gfx_stroke_round_rect(fb, k_voice.x, k_voice.y, k_voice.w, k_voice.h,
                             MP_RADIUS_CARD_L, 1, XZ_C_BORDER, MP_BORDER_FLOAT_A);

    float pulse = 0.5f + 0.5f * mp_sinf((float)(anim_ms % 2200u) * (6.2831853f / 2200.0f));
    mp_gfx_fill_circle(fb, 68.0f, 148.0f, 27.0f + pulse * 6.5f,
                       XZ_C_ACCENT, (uint8_t)(42.0f + pulse * 58.0f));
    mp_gfx_fill_circle(fb, 68.0f, 148.0f, 27.0f, XZ_C_ACCENT, 255);
    mp_icon_mic(fb, 68, 148, 26, MP_C_WHITE);

    mp_font_draw(fb, MP_FONT_LG, 112, 116,
                 en ? "Tap to Talk" : "点按说话", MP_C_WHITE, 255);
    mp_font_draw(fb, MP_FONT_SM, 112, 154,
                 en ? "Or hold AI key anytime" : "长按 AI 键随时唤醒", MP_C_TEXT_SEC, 255);

    /* Idle breathing bars are part of the entire voice action, not a second button. */
    for (int i = -2; i <= 2; ++i) {
        int h = 10 + (4 - i * i) * (int)(2.0f + pulse * 5.0f);
        mp_gfx_fill_round_rect(fb, 406 + i * 10, 148 - h / 2, 5, h, 2, XZ_C_ACCENT);
    }

    /* Latest conversation preview card (cleanly clipped) */
    mp_gfx_fill_round_rect(fb, 20, 198, 440, 76, 18, XZ_C_CARD_DEEP);
    mp_gfx_stroke_round_rect(fb, 20, 198, 440, 76, 18, 1, XZ_C_BORDER, MP_BORDER_CARD_A);

    mp_rect_t saved = fb->clip;
    mp_canvas_set_clip(fb, 30, 202, 420, 68);
    if (s && (s->last_user_text[0] != '\0' || s->last_ai_text[0] != '\0')) {
        if (s->last_user_text[0] != '\0') {
            char uline[112];
            snprintf(uline, sizeof(uline), "%s%s", en ? "You: " : "你：", s->last_user_text);
            mp_font_draw_aligned(fb, MP_FONT_SM, 34, 206, 412, MP_ALIGN_LEFT, uline, MP_C_TEXT_SEC, 255);
            const char *reply = (s->last_ai_text[0] != '\0') ? s->last_ai_text : s_last_mcp_reply;
            if (reply[0] != '\0') {
                mp_font_draw_aligned(fb, MP_FONT_SM, 34, 236, 412, MP_ALIGN_LEFT, reply, MP_C_TEXT, 255);
            }
        } else {
            mp_font_draw_wrapped(fb, MP_FONT_SM, 34, 208, 412, 2, s->last_ai_text, MP_C_TEXT, 255);
        }
    } else if (s_last_mcp_reply[0] != '\0') {
        mp_font_draw_wrapped(fb, MP_FONT_SM, 34, 208, 412, 2, s_last_mcp_reply, MP_C_TEXT, 255);
    } else {
        mp_font_draw_wrapped(fb, MP_FONT_SM, 34, 208, 412, 2,
                             en ? "Try saying: Start Pomodoro, Open Camera, Decide for me, or Play Music."
                                : "试试说：开始番茄钟、打开相机、帮我做决定或放首音乐。",
                             MP_C_TEXT_SEC, 255);
    }
    fb->clip = saved;

    /* 2x2 quick MCP demo chips */
    for (int i = 0; i < 4; i++) {
        mp_ui_action(fb, xz_chip_box(i), en ? k_chips[i].label_en : k_chips[i].label_zh,
                     MP_ACTION_SECONDARY, false);
    }
}

static void xz_render_error(mp_canvas_t *fb, const mp_sensors_t *s, bool en)
{
    mp_gfx_fill_round_rect(fb, 20, 72, 440, 232, 24, XZ_C_CARD);
    mp_gfx_stroke_round_rect(fb, 20, 72, 440, 232, 24, 1, XZ_C_ERR_TXT, 165);

    int bw = en ? 154 : 136;
    int bx = (MP_LCD_W - bw) / 2;
    mp_gfx_fill_round_rect(fb, bx, 88, bw, 30, 15, XZ_C_ERR_LOW);
    mp_gfx_stroke_round_rect(fb, bx, 88, bw, 30, 15, 1, XZ_C_ERR_TXT, 200);
    mp_ui_label(fb, (mp_box_t){bx, 88, bw, 30}, MP_FONT_SM, MP_ALIGN_CENTER,
                en ? "LINK ERROR" : "连接异常", XZ_C_ERR_TXT);

    mp_font_draw_aligned(fb, MP_FONT_LG, 32, 132, 416, MP_ALIGN_CENTER,
                         en ? "XiaoZhi Unavailable" : "小智服务连接异常", MP_C_WHITE, 255);

    const char *msg = (s && s->xiaozhi_status_msg[0] != '\0')
        ? s->xiaozhi_status_msg
        : (en ? "Unable to reach XiaoZhi service." : "暂无法连接小智服务，请稍后重试");
    mp_font_draw_wrapped(fb, MP_FONT_SM, 36, 178, 408, 2, msg, MP_C_TEXT_SEC, 255);

    char url[96];
    mp_ui_xiaozhi_bind_url(s ? s->xiaozhi_status_msg : NULL, url, sizeof(url));
    mp_gfx_fill_round_rect(fb, 36, 238, 408, 50, 14, XZ_C_CARD_DEEP);
    mp_gfx_stroke_round_rect(fb, 36, 238, 408, 50, 14, 1, XZ_C_BORDER, MP_BORDER_CARD_A);
    mp_ui_label(fb, (mp_box_t){44, 238, 392, 50}, MP_FONT_SM, MP_ALIGN_CENTER, url, MP_C_TEXT_TER);

    mp_ui_action(fb, k_retry_qr, en ? "Retry & Scan QR" : "重试并扫码绑定", MP_ACTION_PRIMARY, false);
}

static void xz_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb)
{
    if (!ctx || !state || !fb) return;
    xiaozhi_state_t *st = (xiaozhi_state_t *)state;
    const mp_sensors_t *s = ctx->sensors;
    bool en = ctx->lang_en;

    if (st->qr_zoom) {
        xz_render_qr_zoom(fb, st, s, en);
        return;
    }

    mp_canvas_clear(fb, MP_C_BG);
    mp_ui_header(fb, en ? "XiaoZhi" : "小智", true, NULL);

    if (st->tab == 0u) {
        xz_ui_state_t ui_st = xz_resolve_state(s);
        switch (ui_st) {
        case XZ_UI_NO_WIFI:
            xz_render_no_wifi(fb, en);
            break;
        case XZ_UI_CHECKING:
            xz_render_checking(fb, s, st->anim_ms, en);
            break;
        case XZ_UI_BIND_REQUIRED:
            xz_render_bind_required(fb, st, s, en);
            break;
        case XZ_UI_READY:
            xz_render_ready(fb, s, st->anim_ms, en);
            break;
        case XZ_UI_ERROR:
            xz_render_error(fb, s, en);
            break;
        }
    } else if (st->tab == 2u) {
        static const char *const tips[][2] = {
            {"每轮专注结束，给鱼喂三粒", "Feed 3 after each focus round"},
            {"添新鱼苗时，给花浇一次水", "Water the plant when fry arrive"},
            {"开花时，屏幕提示花开了", "Show a message on bloom"},
        };
        mp_font_draw(fb,MP_FONT_SM,32,72,en ? "Try saying" : "试着对小智说",XZ_C_ACCENT,255);
        for (int i=0; i<3; ++i) {
            int y = 106+i*60;
            mp_gfx_fill_round_rect(fb,32,y,416,52,18,XZ_C_CARD);
            mp_gfx_stroke_round_rect(fb,32,y,416,52,18,1,XZ_C_BORDER,MP_BORDER_CARD_A);
            mp_font_draw(fb,MP_FONT_SM,50,y+15,tips[i][en ? 1 : 0],MP_C_TEXT,255);
        }
        mp_font_draw_aligned(fb,MP_FONT_SM,20,289,440,MP_ALIGN_CENTER,
            en ? "Care waits until you open the app" : "投喂和浇水在对应应用打开后执行",MP_C_TEXT_TER,255);
        mp_ui_action(fb, k_rules, en ? "Ask about my rules" : "问小智有哪些联动", MP_ACTION_PRIMARY, false);
    } else {
        /* Tab 1: Registered MCP catalog */
        mp_font_draw(fb, MP_FONT_SM, 24, 72, en ? "Try saying" : "试着对小智说", XZ_C_ACCENT, 255);

        for (int i = 0; i < MP_MCP_TOOL_COUNT; i++) {
            mp_box_t box = xz_tool_box(i);
            mp_gfx_fill_round_rect(fb, box.x, box.y, box.w, box.h, MP_RADIUS_CARD_S, XZ_C_CARD);
            mp_gfx_stroke_round_rect(fb, box.x, box.y, box.w, box.h, MP_RADIUS_CARD_S, 1,
                                     XZ_C_BORDER, MP_BORDER_CARD_A);
            mp_box_t line = {box.x + 12, box.y + 4, box.w - 24, 28};
            mp_ui_label(fb, line, MP_FONT_SM, MP_ALIGN_LEFT, xz_tool_tip(i, en), MP_C_TEXT);
            line.y += 28;
            mp_ui_label(fb, line, MP_FONT_SM, MP_ALIGN_LEFT, mp_mcp_tool_name((mp_mcp_tool_id_t)i),
                        MP_C_TEXT_TER);
        }
    }

    const char *tabs[] = {en ? "Voice" : "语音对话", en ? "App tools" : "应用工具",en ? "Rules" : "联动"};
    mp_ui_bottom_tabs(fb, tabs, 3, st->tab);
}

static bool xz_back(mp_ctx_t *ctx, void *state)
{
    xiaozhi_state_t *st = (xiaozhi_state_t *)state;
    if (!st) return false;
    if (st->qr_zoom) {
        st->qr_zoom = false;
        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        return true;
    }
    return false;
}

const mp_app_desc_t mp_app_xiaozhi = {
    .id = MP_APP_XIAOZHI,
    .slug = "xiaozhi",
    .name_zh = "小智",
    .name_en = "XiaoZhi",
    .icon = MP_ICO_XIAOZHI,
    .page = 0,
    .slot = 0,
    .flags = MP_APP_FLAG_NONE,
    .state_size = sizeof(xiaozhi_state_t),
    .on_enter = xz_enter,
    .on_tick = xz_tick,
    .on_input = xz_input,
    .on_render = xz_render,
    .on_back = xz_back,
};
