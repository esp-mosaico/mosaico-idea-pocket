// SPDX-License-Identifier: Apache-2.0
/**
 * Vibe Mode system settings and Pocket-specific controls.
 *
 * Summoned globally by holding BOOT (GPIO61) as a non-destructive system
 * overlay (preserving any active app in app_arena), and also accessible as
 * MP_APP_SETTINGS in the launcher.
 *
 * Shared Pocket palette, 96px navigation header and R60-safe scroll viewport.
 */
#include "mp_apps_decl.h"
#include "mosaico_product_manifest.h"
#include "mp_assets.h"
#include "mp_audio.h"
#include "mp_font.h"
#include "mp_hw_bridge.h"
#include "mp_storage_nand.h"
#include "mp_icons.h"
#include "mp_vibe_icons.h"
#include "mp_settings_shared.h"
#include "mp_mcp_tools.h"
#include "mp_shell.h"
#include "mp_store.h"
#include "mp_theme.h"
#include "mp_tz.h"
#include "mp_tz_net.h"
#include "mp_ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Semantic palette unified with Mosaico Pocket OLED theme tokens. */
#define VM_C_BG          MP_C_BG
#define VM_C_CARD        MP_C_CARD
#define VM_C_CARD_PRESS  MP_C_HERO
#define VM_C_TILE        MP_C_HERO
#define VM_C_BORDER      MP_C_GRAY5
#define VM_C_TEXT        MP_C_TEXT
#define VM_C_SUB         MP_C_GRAY3
#define VM_C_MUTED       MP_C_GRAY4
#define VM_C_ACCENT      MP_C_ORANGE
#define VM_C_ACCENT_LOW  MP_C_ACCENT_LOW
#define VM_C_OK          MP_C_OK
#define VM_C_DANGER_TEXT MP_C_DANGER_TEXT
#define VM_C_DANGER_FILL MP_C_STOP
#define VM_C_DANGER_BG   mp_rgb565_rgb(0x2A, 0x17, 0x18)
#define VM_C_DANGER_BD   mp_rgb565_rgb(0x7C, 0x35, 0x36)
#define VM_C_WARN_BD     mp_rgb565_rgb(0x7A, 0x56, 0x18)

#define VM_HEADER_H      96
#define VM_VIEW_TOP      96
#define VM_VIEW_BOTTOM   464
#define VM_VIEW_H        (VM_VIEW_BOTTOM - VM_VIEW_TOP)
#define VM_RESET_HOLD_MS 3000u

static const uint8_t k_bri_steps[5]   = {20, 40, 60, 80, 100};
static const uint8_t k_vol_steps[5]   = {0, 25, 50, 75, 100};
static const uint8_t k_sleep_opts[] = {1, MP_SLEEP_2_MIN, 2, 3, 0};

#define SET_XZ_QR_SIZE   132 /* 33 * 4 -> exact 4x4 px/module */
#define SET_XZ_QR_STRIDE ((SET_XZ_QR_SIZE + 7) / 8)
static uint8_t *s_set_xz_qr = NULL;
static char s_set_xz_qr_url[96];

static const uint8_t *settings_ensure_xz_qr(const char *url)
{
    if (!url || !url[0]) return NULL;
    if (s_set_xz_qr && strcmp(s_set_xz_qr_url, url) == 0) return s_set_xz_qr;
    if (!s_set_xz_qr) {
        s_set_xz_qr = (uint8_t *)mp_asset_alloc_psram((size_t)SET_XZ_QR_SIZE * SET_XZ_QR_STRIDE);
        if (!s_set_xz_qr) return NULL;
    }
    if (!mp_hw_qr_render(url, SET_XZ_QR_SIZE, s_set_xz_qr, SET_XZ_QR_STRIDE)) {
        s_set_xz_qr_url[0] = '\0';
        return NULL;
    }
    snprintf(s_set_xz_qr_url, sizeof(s_set_xz_qr_url), "%s", url);
    return s_set_xz_qr;
}

void mp_settings_deinit(void)
{
    mp_asset_free(s_set_xz_qr);
    s_set_xz_qr = NULL;
    s_set_xz_qr_url[0] = '\0';
}

typedef enum {
    SET_XZ_NO_WIFI = 0,
    SET_XZ_CHECKING,
    SET_XZ_BIND_REQUIRED,
    SET_XZ_READY,
    SET_XZ_ERROR,
} set_xz_state_t;

static set_xz_state_t settings_xz_state(const mp_sensors_t *s)
{
    if (!s) return SET_XZ_NO_WIFI;
    uint8_t bind = s->xiaozhi_binding_state;
    if (!s->wifi_online || bind == MP_XZ_BIND_WAITING_WIFI) {
        return SET_XZ_NO_WIFI;
    }
    if (bind == MP_XZ_BIND_REQUIRED || s->xiaozhi_activation_code[0] != '\0') {
        return SET_XZ_BIND_REQUIRED;
    }
    if (s->xiaozhi_ready || bind == MP_XZ_BIND_READY) {
        return SET_XZ_READY;
    }
    if (bind == MP_XZ_BIND_ERROR) {
        return SET_XZ_ERROR;
    }
    return SET_XZ_CHECKING;
}

static void settings_fmt_bind_code(const char *raw, char *out, size_t cap)
{
    if (!out || cap == 0u) return;
    if (!raw || raw[0] == '\0') {
        snprintf(out, cap, "--- ---");
        return;
    }
    char clean[16];
    size_t n = 0u;
    for (size_t i = 0u; raw[i] != '\0' && n + 1u < sizeof(clean); ++i) {
        if (raw[i] != ' ' && raw[i] != '-') clean[n++] = raw[i];
    }
    clean[n] = '\0';
    if (n == 6u) snprintf(out, cap, "%.3s %.3s", clean, clean + 3);
    else if (n > 0u) snprintf(out, cap, "%s", clean);
    else snprintf(out, cap, "--- ---");
}

/* Match Vibe Mode destinations with Time Zone beside Language; keep Pocket extras together. */
static const uint8_t k_root[] = {
    MP_SET_PAGE_WIFI, MP_SET_PAGE_DISPLAY, MP_SET_PAGE_LANGUAGE, MP_SET_PAGE_TIMEZONE,
    MP_SET_PAGE_SHARED, MP_SET_PAGE_IDEAS, MP_SET_PAGE_HELP, MP_SET_PAGE_ABOUT,
    MP_SET_PAGE_RESET, MP_SET_PAGE_XIAOZHI, MP_SET_PAGE_SOUND,
    MP_SET_PAGE_NOTIFICATIONS, MP_SET_PAGE_HARDWARE, MP_SET_PAGE_PREFS,
    MP_SET_PAGE_PRIVACY
};

static int root_y(int i) { return 88 * i + 16 * ((i >= 5) + (i >= 8) + (i >= 9)); }

static int root_at(int x, int cy)
{
    if (x < 16 || x >= 464) return -1;
    for (int i = 0; i < (int)sizeof(k_root); ++i)
        if (cy >= root_y(i) && cy < root_y(i) + 80) return i;
    return -1;
}

#define VM_TZ_LIST_TOP 190
#define VM_TZ_ROW_STEP 76
#define VM_TZ_ROW_H    68

static int tz_row_at(int x, int cy)
{
    if (x < 16 || x >= 464 || cy < VM_TZ_LIST_TOP) return -1;
    int rel = cy - VM_TZ_LIST_TOP;
    if (rel % VM_TZ_ROW_STEP >= VM_TZ_ROW_H) return -1;
    int pos = rel / VM_TZ_ROW_STEP;
    return (pos >= 0 && pos < (int)mp_tz_count()) ? pos : -1;
}

static void tz_trigger_detect(mp_ctx_t *ctx, mp_settings_ui_t *ui)
{
    if (!ctx || !ctx->store || !ctx->sensors || !ui) return;
    bool en = ctx->store->lang_en != 0u;
    if (!ctx->sensors->wifi_online) {
        if (ctx->toast) ctx->toast(ctx, en ? "Connect Wi-Fi first" : "请先连接 Wi-Fi");
        return;
    }
    if (!mp_tz_is_auto(ctx->store)) {
        mp_tz_set_auto(ctx->store, true);
        if (ctx->request_save) ctx->request_save(ctx);
    }
    if (mp_tz_net_request_now()) {
        ui->tz_manual_pending = true;
        ui->tz_last_state = (uint8_t)mp_tz_net_state();
        if (ctx->toast) ctx->toast(ctx, en ? "Detecting time zone..." : "正在按 IP 检测时区...");
    } else {
        ui->tz_manual_pending = false;
        ui->tz_last_state = (uint8_t)mp_tz_net_state();
        if (ctx->toast) ctx->toast(ctx, en ? "Detection failed" : "检测失败，请手动选择");
    }
    if (ctx->owner) ctx->owner->dirty = true;
}

static const char *sleep_short_label(uint8_t opt, bool en)
{
    switch (opt) {
    case MP_SLEEP_2_MIN: return en ? "2m" : "2分";
    case 1:  return en ? "1m" : "1分";
    case 2:  return en ? "5m" : "5分";
    case 3:  return en ? "10m" : "10分";
    case 4:  return en ? "15m" : "15分";
    case 5:  return en ? "30m" : "30分";
    default: return en ? "Never" : "永不";
    }
}

static const char *subboard_short(mp_subboard_kind_t k, bool en)
{
    switch (k) {
    case MP_SUBBOARD_CAMERA:   return en ? "Camera" : "相机";
    case MP_SUBBOARD_INTERACT: return en ? "Interact" : "交互板";
    case MP_SUBBOARD_JOYSTICK: return en ? "Joystick" : "摇杆";
    case MP_SUBBOARD_OTHER:    return en ? "Module" : "模块";
    default:                   return en ? "Empty" : "未接入";
    }
}

#define VM_WIFI_AP_MAX         16
#define VM_WIFI_SAVED_ROW_H    60
#define VM_WIFI_SAVED_ROW_STEP 68
#define VM_WIFI_ROW_H          64
#define VM_WIFI_ROW_STEP       72

typedef struct {
    int  saved_count;
    bool show_saved_section;
    int  saved_section_y;
    int  saved_list_top;
    int  nearby_section_y;
    int  nearby_list_top;
    int  rescan_y;
    int  total_h;
} vm_wifi_layout_t;

typedef struct {
    char             rem[MP_WIFI_REMEMBERED_MAX][33];
    int              rem_n;
    int              vis_idx[MP_WIFI_REMEMBERED_MAX];
    int              vis_n;
    bool             saved_in_range[MP_WIFI_REMEMBERED_MAX];
    int8_t           saved_rssi[MP_WIFI_REMEMBERED_MAX];
    int              cur_rank;
    char             ap_ssids[VM_WIFI_AP_MAX][33];
    int8_t           ap_rssis[VM_WIFI_AP_MAX];
    bool             ap_sec[VM_WIFI_AP_MAX];
    int              ap_n;
    vm_wifi_layout_t ly;
} vm_wifi_view_t;

static int wifi_ascii_casecmp(const char *a, const char *b)
{
    while (*a && *b) {
        unsigned char ca = (unsigned char)*a++;
        unsigned char cb = (unsigned char)*b++;
        if (ca >= 'A' && ca <= 'Z') ca = (unsigned char)(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = (unsigned char)(cb - 'A' + 'a');
        if (ca != cb) return (int)ca - (int)cb;
    }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

static const char *wifi_signal_label(int8_t rssi, bool en)
{
    if (rssi >= -55) return en ? "Strong" : "信号强";
    if (rssi >= -70) return en ? "Good"   : "信号良好";
    return en ? "Weak" : "信号弱";
}

static int wifi_saved_rank(const char saved[][33], int saved_n, const char *ssid)
{
    if (!ssid || !ssid[0]) return -1;
    for (int i = 0; i < saved_n; ++i) {
        if (strcmp(saved[i], ssid) == 0) return i;
    }
    return -1;
}

static void wifi_secure_clear(void *buf, size_t len)
{
    volatile uint8_t *p = (volatile uint8_t *)buf;
    while (len-- > 0u) *p++ = 0u;
}

static bool wifi_password_valid(const char *pwd)
{
    if (!pwd) return false;
    size_t len = strlen(pwd);
    if (len >= 8u && len <= 63u) {
        for (size_t i = 0u; i < len; ++i) {
            unsigned char c = (unsigned char)pwd[i];
            if (c < 0x20u || c > 0x7eu) return false;
        }
        return true;
    }
    if (len == 64u) {
        for (size_t i = 0u; i < 64u; ++i) {
            char c = pwd[i];
            if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) {
                return false;
            }
        }
        return true;
    }
    return false;
}

static uint32_t wifi_remembered_signature(void)
{
    char rem[MP_WIFI_REMEMBERED_MAX][33];
    size_t n = mp_hw_wifi_remembered_copy(rem, MP_WIFI_REMEMBERED_MAX);
    uint32_t h = 2166136261u ^ (uint32_t)n;
    for (size_t i = 0u; i < n; ++i) {
        for (size_t j = 0u; j < 32u && rem[i][j] != '\0'; ++j) {
            h = (h ^ (uint8_t)rem[i][j]) * 16777619u;
        }
        h = (h ^ 0xffu) * 16777619u;
    }
    return h;
}

static void wifi_start_scan(mp_ctx_t *ctx, mp_settings_ui_t *ui)
{
    if (!ui) return;
    ui->wifi_scanning = true;
    ui->wifi_scan_ms = 0u;
    ui->wifi_scan_gen = mp_hw_wifi_scan_generation();
    if (ctx && ctx->wifi_scan_start) ctx->wifi_scan_start(ctx);
}

static bool wifi_begin_connect(mp_ctx_t *ctx, mp_settings_ui_t *ui,
                               const char *ssid, const char *password)
{
    if (!ctx || !ui || !ssid || !ssid[0]) return false;
    bool en = ctx->store && ctx->store->lang_en != 0u;
    uint32_t seq = 0u;
    (void)mp_hw_wifi_change_snapshot(&seq, NULL);
    int rc = mp_hw_wifi_connect(ssid, password ? password : "");
    if (rc == 0) {
        ui->wifi_joining = true;
        ui->wifi_failed = false;
        ui->wifi_join_seq = seq;
        snprintf(ui->wifi_target_ssid, sizeof(ui->wifi_target_ssid), "%s", ssid);
        if (ctx->owner) ctx->owner->dirty = true;
        return true;
    }
    if (ctx->toast) {
        ctx->toast(ctx, rc == -1
            ? (en ? "Password: 8-63 chars or 64 hex" : "密码需 8-63 位字符或 64 位十六进制")
            : (en ? "Wi-Fi busy, try again" : "网络忙，请稍后重试"));
    }
    return false;
}

static void wifi_gather_view(mp_ctx_t *ctx, uint8_t sort_mode, vm_wifi_view_t *vw)
{
    memset(vw, 0, sizeof(*vw));
    vw->cur_rank = -1;
    const mp_sensors_t *s = ctx ? ctx->sensors : NULL;
    const bool online = (s && s->wifi_online && s->wifi_ssid[0] != '\0');
    const bool skip_cur = (s && (s->wifi_online || s->wifi_state == 1) && s->wifi_ssid[0] != '\0');

    vw->rem_n = (int)mp_hw_wifi_remembered_copy(vw->rem, MP_WIFI_REMEMBERED_MAX);
    if (online) vw->cur_rank = wifi_saved_rank(vw->rem, vw->rem_n, s->wifi_ssid);
    for (int i = 0; i < vw->rem_n && i < (int)MP_WIFI_REMEMBERED_MAX; ++i) {
        if (online && strcmp(vw->rem[i], s->wifi_ssid) == 0) continue;
        vw->vis_idx[vw->vis_n++] = i;
    }

    /* Single scan-cache snapshot powers both Saved-row RSSI status and Nearby AP list. */
    char raw_ssids[VM_WIFI_AP_MAX][33];
    int8_t raw_rssis[VM_WIFI_AP_MAX];
    bool raw_sec[VM_WIFI_AP_MAX];
    size_t raw_n = (ctx && ctx->wifi_scan_copy)
        ? ctx->wifi_scan_copy(ctx, raw_ssids, raw_rssis, raw_sec, VM_WIFI_AP_MAX)
        : 0u;

    for (size_t i = 0u; i < raw_n && i < VM_WIFI_AP_MAX; ++i) {
        raw_ssids[i][32] = '\0';
        int rk = wifi_saved_rank(vw->rem, vw->rem_n, raw_ssids[i]);
        if (rk >= 0) {
            vw->saved_in_range[rk] = true;
            vw->saved_rssi[rk] = raw_rssis[i];
            continue; /* Never duplicate saved networks in Nearby list */
        }
        if (skip_cur && strcmp(raw_ssids[i], s->wifi_ssid) == 0) continue;
        int n = vw->ap_n++;
        memcpy(vw->ap_ssids[n], raw_ssids[i], 33u);
        vw->ap_rssis[n] = raw_rssis[i];
        vw->ap_sec[n] = raw_sec[i];
    }

    /* Sort nearby unsaved APs: mode 0 = case-insensitive A-Z (Vibe default), mode 1 = RSSI desc. */
    for (int i = 1; i < vw->ap_n; ++i) {
        char ks[33];
        memcpy(ks, vw->ap_ssids[i], 33u);
        int8_t kr = vw->ap_rssis[i];
        bool ksec = vw->ap_sec[i];
        int j = i - 1;
        while (j >= 0) {
            bool before = (sort_mode == 1u)
                ? ((kr != vw->ap_rssis[j]) ? (kr > vw->ap_rssis[j])
                                           : (wifi_ascii_casecmp(ks, vw->ap_ssids[j]) < 0))
                : (wifi_ascii_casecmp(ks, vw->ap_ssids[j]) < 0);
            if (!before) break;
            memcpy(vw->ap_ssids[j + 1], vw->ap_ssids[j], 33u);
            vw->ap_rssis[j + 1] = vw->ap_rssis[j];
            vw->ap_sec[j + 1] = vw->ap_sec[j];
            --j;
        }
        memcpy(vw->ap_ssids[j + 1], ks, 33u);
        vw->ap_rssis[j + 1] = kr;
        vw->ap_sec[j + 1] = ksec;
    }

    vm_wifi_layout_t *ly = &vw->ly;
    ly->saved_count = vw->vis_n;
    ly->show_saved_section = (vw->vis_n > 0);
    if (ly->show_saved_section) {
        ly->saved_section_y = 104;
        ly->saved_list_top = 134;
        ly->nearby_section_y = ly->saved_list_top + vw->vis_n * VM_WIFI_SAVED_ROW_STEP + 10;
    } else {
        ly->nearby_section_y = 104;
    }
    ly->nearby_list_top = ly->nearby_section_y + 30;
    ly->rescan_y = (vw->ap_n > 0) ? (ly->nearby_list_top + vw->ap_n * VM_WIFI_ROW_STEP + 8)
                                  : (ly->nearby_list_top + 68);
    ly->total_h = ly->rescan_y + 72;
}

static int wifi_content_height_now(mp_ctx_t *ctx)
{
    vm_wifi_view_t vw;
    wifi_gather_view(ctx, 0u, &vw);
    return vw.ly.total_h;
}

static void draw_vm_promote_btn(mp_canvas_t *fb, int x, int y, int w, int h)
{
    mp_gfx_fill_round_rect(fb, x, y, w, h, 11, VM_C_TILE);
    mp_gfx_stroke_round_rect(fb, x, y, w, h, 11, 1, VM_C_BORDER, 220);
    float cx = (float)(x + w / 2);
    float top = (float)(y + h / 2 - 9);
    mp_gfx_line(fb, cx, top, cx - 8.0f, top + 9.0f, 2.2f, VM_C_TEXT, 255);
    mp_gfx_line(fb, cx, top, cx + 8.0f, top + 9.0f, 2.2f, VM_C_TEXT, 255);
    mp_gfx_line(fb, cx, top + 1.0f, cx, top + 18.0f, 2.2f, VM_C_TEXT, 255);
}

/* 0 = Cancel/outside, 1 = Confirm Forget, -1 = inside dialog body (no-op) */
static int wifi_forget_modal_hit(int x, int y)
{
    if (y >= 286 && y < 346 && x >= 248 && x < 428) return 1;
    if (y >= 286 && y < 346 && x >= 52 && x < 232) return 0;
    if (x < 32 || x >= 448 || y < 118 || y >= 362) return 0;
    return -1;
}

static int content_height_for_page(mp_ctx_t *ctx, uint8_t page)
{
    switch (page) {
    case MP_SET_PAGE_ROOT:     return root_y((int)sizeof(k_root) - 1) + 96;
    case MP_SET_PAGE_SHARED:   return mp_shared_height(ctx);
    case MP_SET_PAGE_HELP:     return 786;
    case MP_SET_PAGE_LICENSES: return 10 * 92 + 12;
    case MP_SET_PAGE_NOTIFICATIONS: return (mp_layout_count(ctx->store, true) + mp_layout_count(ctx->store, false)) * 96 + 12;
    case MP_SET_PAGE_WIFI:     return wifi_content_height_now(ctx);
    case MP_SET_PAGE_WIFI_PWD: return VM_VIEW_H;
    case MP_SET_PAGE_XIAOZHI:  return 364;
    case MP_SET_PAGE_DISPLAY:  return 1172;
    case MP_SET_PAGE_SOUND:    return 364;
    case MP_SET_PAGE_LANGUAGE: return 340;
    case MP_SET_PAGE_TIMEZONE: return VM_TZ_LIST_TOP + (int)mp_tz_count() * VM_TZ_ROW_STEP + 16;
    case MP_SET_PAGE_HARDWARE: return 486;
    case MP_SET_PAGE_ABOUT:    return 674;
    case MP_SET_PAGE_RESET:    return 364;
    default:                   return 368;
    }
}

static int max_scroll_for_page(mp_ctx_t *ctx, uint8_t page)
{
    int ch = content_height_for_page(ctx, page);
    return (ch > VM_VIEW_H) ? (ch - VM_VIEW_H) : 0;
}

static int nearest_bri_idx(uint8_t pct)
{
    int best = 0, best_d = 999;
    for (int i = 0; i < 5; i++) {
        int d = abs((int)pct - (int)k_bri_steps[i]);
        if (d < best_d) { best_d = d; best = i; }
    }
    return best;
}

static int nearest_vol_idx(const mp_store_t *cfg)
{
    if (cfg->muted || cfg->volume_pct == 0) return 0;
    int best = 1, best_d = 999;
    for (int i = 1; i < 5; i++) {
        int d = abs((int)cfg->volume_pct - (int)k_vol_steps[i]);
        if (d < best_d) { best_d = d; best = i; }
    }
    return best;
}

/* --- Crisp monochrome vector icons for Vibe Mode 52x52 icon tiles --- */

static void draw_rotate_icon(mp_canvas_t *fb, int cx, int cy, uint16_t col)
{
    mp_gfx_arc(fb, (float)cx, (float)cy, 13.0f, 2.3f, 200.0f, 285.0f, col, 255);
    float ax = (float)cx + 8.5f;
    float ay = (float)cy + 8.5f;
    mp_gfx_line(fb, ax - 6.0f, ay, ax, ay, 2.3f, col, 255);
    mp_gfx_line(fb, ax, ay - 6.0f, ax, ay, 2.3f, col, 255);
    mp_gfx_stroke_round_rect(fb, cx - 5, cy - 5, 11, 11, 2, 1, col, 220);
}

static void draw_swap_icon(mp_canvas_t *fb, int cx, int cy, uint16_t col)
{
    /* Top arrow -> right */
    mp_gfx_line(fb, (float)(cx - 11), (float)(cy - 5), (float)(cx + 10), (float)(cy - 5), 2.3f, col, 255);
    mp_gfx_line(fb, (float)(cx + 5),  (float)(cy - 10), (float)(cx + 11), (float)(cy - 5), 2.3f, col, 255);
    mp_gfx_line(fb, (float)(cx + 5),  (float)(cy),      (float)(cx + 11), (float)(cy - 5), 2.3f, col, 255);
    /* Bottom arrow -> left */
    mp_gfx_line(fb, (float)(cx - 10), (float)(cy + 6), (float)(cx + 11), (float)(cy + 6), 2.3f, col, 255);
    mp_gfx_line(fb, (float)(cx - 5),  (float)(cy + 1), (float)(cx - 11), (float)(cy + 6), 2.3f, col, 255);
    mp_gfx_line(fb, (float)(cx - 5),  (float)(cy + 11), (float)(cx - 11), (float)(cy + 6), 2.3f, col, 255);
}

static void draw_tz_icon(mp_canvas_t *fb, int cx, int cy, uint16_t col)
{
    mp_gfx_stroke_circle(fb, (float)cx, (float)cy, 12.5f, 2.2f, col, 255);
    mp_gfx_line(fb, (float)cx, (float)cy, (float)cx, (float)(cy - 6.5f), 2.2f, col, 255);
    mp_gfx_line(fb, (float)cx, (float)cy, (float)(cx + 5.5f), (float)(cy + 2.5f), 2.2f, col, 255);
    mp_gfx_fill_circle(fb, (float)cx, (float)cy, 1.8f, col, 255);
}

/* --- Vibe Mode 0.3 Shared Primitives --- */

static void draw_vm_toggle(mp_canvas_t *fb, int x, int y, bool on)
{
    /* Exact Vibe Mode 52x32 r=16 compact switch */
    mp_gfx_fill_round_rect(fb, x, y, 52, 32, 16, on ? VM_C_ACCENT : VM_C_BORDER);
    float kx = on ? (float)(x + 36) : (float)(x + 16);
    mp_gfx_fill_circle(fb, kx, (float)(y + 16), 12.5f, VM_C_TEXT, 255);
}

static void draw_vm_header(mp_canvas_t *fb, const char *title, bool show_refresh, bool scanning)
{
    mp_gfx_fill_rect(fb, 0, 0, MP_LCD_W, VM_HEADER_H, VM_C_BG);
    /* 56px circular back button at (16, 20) -> center (44, 48) */
    mp_gfx_fill_circle(fb, 44.0f, 48.0f, 28.0f, VM_C_TILE, 255);
    if (!mp_vibe_icon(fb, MP_VI_BACK, 44, 48)) mp_icon_chevron_left(fb, 42, 48, 20, VM_C_TEXT);
    mp_font_draw_ellipsized(fb, MP_FONT_LG, 88, 31, show_refresh ? 300 : 368, MP_ALIGN_LEFT,
                            title, VM_C_TEXT);
    if (show_refresh) {
        mp_gfx_fill_circle(fb, 436.0f, 48.0f, 28.0f, scanning ? VM_C_ACCENT_LOW : VM_C_TILE, 255);
        mp_vibe_icon(fb, MP_VI_REFRESH, 436, 48);
    }
}

static void draw_vm_scrollbar(mp_canvas_t *fb, mp_ctx_t *ctx, uint8_t page, int scroll_y)
{
    int max_s = max_scroll_for_page(ctx, page);
    if (max_s <= 0) return;
    int ch = content_height_for_page(ctx, page);
    int track_y = 100;
    int track_h = 344;
    mp_gfx_fill_round_rect(fb, 468, track_y, 4, track_h, 2, VM_C_TILE);
    int thumb_h = (track_h * VM_VIEW_H) / ch;
    if (thumb_h < 40) thumb_h = 40;
    int thumb_y = track_y + ((track_h - thumb_h) * scroll_y) / max_s;
    mp_gfx_fill_round_rect(fb, 468, thumb_y, 4, thumb_h, 2, VM_C_SUB);
}

static void draw_vm_section(mp_canvas_t *fb, int y, const char *left, const char *right)
{
    if (y + 24 < VM_VIEW_TOP || y > VM_VIEW_BOTTOM) return;
    mp_font_draw(fb, MP_FONT_SM, 24, y, left, VM_C_SUB, 255);
    if (right && right[0]) {
        mp_font_draw_aligned(fb, MP_FONT_SM, 24, y, 432, MP_ALIGN_RIGHT, right, VM_C_TEXT, 255);
    }
}

static void draw_vm_row_h(mp_canvas_t *fb, int y, int h, bool pressed, int icon_kind, bool accent_tile,
                          const char *title, const char *sub, uint16_t sub_col,
                          bool chevron, int toggle_state /* -1=none, 0=off, 1=on */)
{
    if (y + h < VM_VIEW_TOP || y > VM_VIEW_BOTTOM) return;
    mp_gfx_fill_round_rect(fb, 16, y, 448, h, 18, pressed ? VM_C_CARD_PRESS : VM_C_CARD);
    mp_gfx_stroke_round_rect(fb, 16, y, 448, h, 18, 1, VM_C_BORDER,
                             pressed ? MP_BORDER_FLOAT_A : MP_BORDER_CARD_A);

    /* Left 52x52 r=16 icon tile */
    uint16_t tile_bg = accent_tile ? VM_C_ACCENT_LOW : VM_C_TILE;
    uint16_t ico_fg  = accent_tile ? VM_C_ACCENT : VM_C_TEXT;
    int tile_y = y + (h - 52) / 2;
    mp_gfx_fill_round_rect(fb, 30, tile_y, 52, 52, 16, tile_bg);
    int icx = 56, icy = tile_y + 26;
    switch (icon_kind) {
    case 0: mp_vibe_icon(fb, MP_VI_WIFI, icx, icy); break;
    case 1:  mp_icon_draw_glyph(fb, MP_ICO_XIAOZHI, icx, icy, 38, VM_C_TEXT, VM_C_ACCENT); break;
    case 2: mp_vibe_icon(fb, MP_VI_DISPLAY, icx, icy); break;
    case 3:  mp_icon_volume(fb, icx, icy, 28, ico_fg); break;
    case 4: mp_vibe_icon(fb, MP_VI_LANGUAGE, icx, icy); break;
    case 5: mp_vibe_icon(fb, MP_VI_CHIP, icx, icy); break;
    case 6: mp_vibe_icon(fb, MP_VI_ABOUT, icx, icy); break;
    case 20: mp_ui_bell(fb, icx, icy, 0); break;
    case 7: mp_vibe_icon(fb, MP_VI_RESET, icx, icy); break;
    case 8:  mp_icon_aod(fb, icx, icy, 28, ico_fg); break;
    case 9:  mp_icon_sun(fb, icx, icy, 28, ico_fg); break;
    case 10: mp_vibe_icon(fb, MP_VI_HAPTIC, icx, icy); break;
    case 11: mp_icon_flip(fb, icx, icy, 28, ico_fg); break;
    case 12: mp_icon_moon(fb, icx, icy, 28, ico_fg); break;
    case 13: draw_rotate_icon(fb, icx, icy, ico_fg); break;
    case 14: draw_swap_icon(fb, icx, icy, ico_fg); break;
    case 15: mp_vibe_icon(fb, MP_VI_SHARED, icx, icy); break;
    case 16: mp_vibe_icon(fb, MP_VI_IDEAS, icx, icy); break;
    case 17: mp_vibe_icon(fb, MP_VI_HELP, icx, icy); break;
    case 18: mp_vibe_icon(fb, MP_VI_GUIDE, icx, icy); break;
    case 19: mp_vibe_icon(fb, MP_VI_FAQ, icx, icy); break;
    case 21: mp_vibe_icon(fb, MP_VI_LICENSE, icx, icy); break;
    case 22: mp_vibe_icon(fb, MP_VI_UPGRADE, icx, icy); break;
    case 23: mp_vibe_icon(fb, MP_VI_STORAGE, icx, icy); break;
    case 24: draw_tz_icon(fb, icx, icy, ico_fg); break;
    default: mp_vibe_icon(fb, MP_VI_ABOUT, icx, icy); break;
    }

    int text_y = y + (h - 54) / 2;
    int width = toggle_state >= 0 ? 284 : 312;
    mp_font_draw_aligned(fb, MP_FONT_BODY, 100, text_y, width, MP_ALIGN_LEFT, title, VM_C_TEXT, 255);
    if (sub && sub[0]) {
        mp_font_draw_aligned(fb, MP_FONT_SM, 100, text_y + 33, width, MP_ALIGN_LEFT, sub, sub_col, 255);
    }
    if (toggle_state >= 0) {
        draw_vm_toggle(fb, 396, y + (h - 32) / 2, toggle_state != 0);
    } else if (chevron) {
        mp_vibe_icon(fb, MP_VI_NEXT, 434, y + h / 2);
    }
}

static void draw_vm_row(mp_canvas_t *fb, int y, bool pressed, int icon_kind, bool accent_tile,
                        const char *title, const char *sub, uint16_t sub_col,
                        bool chevron, int toggle_state /* -1=none, 0=off, 1=on */)
{
    draw_vm_row_h(fb, y, 80, pressed, icon_kind, accent_tile,
                  title, sub, sub_col, chevron, toggle_state);
}

static void draw_vm_tile(mp_canvas_t *fb, int x, int y, int w, int h,
                         const char *label, bool active)
{
    if (y + h < VM_VIEW_TOP || y > VM_VIEW_BOTTOM) return;
    mp_gfx_fill_round_rect(fb, x, y, w, h, 22, active ? VM_C_TEXT : VM_C_TILE);
    int lh = mp_font_line_height(MP_FONT_BODY);
    mp_font_draw_aligned(fb, MP_FONT_BODY, x, y + (h - lh) / 2, w, MP_ALIGN_CENTER,
                         label, active ? VM_C_BG : VM_C_TEXT, 255);
}

static void draw_vm_btn(mp_canvas_t *fb, int y, int h, const char *label, bool primary)
{
    if (y + h < VM_VIEW_TOP || y > VM_VIEW_BOTTOM) return;
    mp_gfx_fill_round_rect(fb, 24, y, 432, h, 16, primary ? VM_C_TEXT : VM_C_TILE);
    if (!primary) {
        mp_gfx_stroke_round_rect(fb, 24, y, 432, h, 16, 1, VM_C_BORDER, 145);
    }
    int lh = mp_font_line_height(MP_FONT_BODY);
    mp_font_draw_aligned(fb, MP_FONT_BODY, 24, y + (h - lh) / 2, 432, MP_ALIGN_CENTER,
                         label, primary ? VM_C_BG : VM_C_TEXT, 255);
}

static void draw_vm_accent_btn(mp_canvas_t *fb, int y, int h, const char *label)
{
    if (y + h < VM_VIEW_TOP || y > VM_VIEW_BOTTOM) return;
    mp_gfx_fill_round_rect(fb, 24, y, 432, h, 16, MP_C_ORANGE);
    int lh = mp_font_line_height(MP_FONT_BODY);
    mp_font_draw_aligned(fb, MP_FONT_BODY, 24, y + (h - lh) / 2, 432, MP_ALIGN_CENTER,
                         label, MP_C_WHITE, 255);
}

typedef struct {
    const char *key;
    const char *val;
    uint16_t val_col;
} vm_kv_t;

static void draw_vm_kv_card_h(mp_canvas_t *fb, int y, const vm_kv_t *rows, int count, int row_h)
{
    int h = count * row_h;
    if (y + h < VM_VIEW_TOP || y > VM_VIEW_BOTTOM) return;
    mp_gfx_fill_round_rect(fb, 16, y, 448, h, 18, VM_C_CARD);
    mp_gfx_stroke_round_rect(fb, 16, y, 448, h, 18, 1, VM_C_BORDER, 145);
    int sm_lh = mp_font_line_height(MP_FONT_SM);
    int ty_off = (row_h - sm_lh) / 2;
    for (int i = 0; i < count; i++) {
        int ry = y + i * row_h;
        if (i > 0) {
            mp_gfx_hline(fb, 36, ry, 408, VM_C_BORDER, 110);
        }
        mp_font_draw(fb, MP_FONT_SM, 36, ry + ty_off, rows[i].key, VM_C_SUB, 255);
        int kw = mp_font_measure(MP_FONT_SM, rows[i].key);
        int vx = 36 + kw + 12;
        if (vx < 120) vx = 120;
        int vw = 444 - vx;
        if (vw > 24) {
            mp_font_draw_aligned(fb, MP_FONT_SM, vx, ry + ty_off, vw, MP_ALIGN_RIGHT,
                                 rows[i].val, rows[i].val_col, 255);
        }
    }
}

static void draw_vm_kv_card(mp_canvas_t *fb, int y, const vm_kv_t *rows, int count)
{
    draw_vm_kv_card_h(fb, y, rows, count, 56);
}

/* --- Lifecycle & Tick --- */

static bool reset_prompt_open(const mp_settings_ui_t *ui)
{
    return ui && ui->page == MP_SET_PAGE_RESET && ui->reset_prompt && !ui->reset_armed;
}

static bool reset_prompt_inside(int x, int y)
{
    return x >= 28 && x < 452 && y >= 36 && y < 444;
}

static int reset_prompt_opt_y(int idx)
{
    return 118 + idx * 82; /* 3 tiles: h=72, gap=10 -> 118..190, 200..272, 282..354 */
}

static int reset_prompt_hit(int x, int y)
{
    if (x < 44 || x >= 436) return -1;
    for (int i = 0; i < 3; ++i) {
        int oy = reset_prompt_opt_y(i);
        if (y >= oy && y < oy + 72) return i;
    }
    if (y >= 368 && y < 426) return 3; /* Cancel */
    return -1;
}

static const char *reset_mode_label(uint8_t mode, bool en)
{
    switch ((mp_vibe_reset_mode_t)mode) {
    case MP_RESET_WITH_PHOTOS: return en ? "Also erase photos" : "重置并清理图片";
    case MP_RESET_ALL:         return en ? "Erase all data" : "清理所有信息";
    default:                   return en ? "Reset settings only" : "仅重置系统设置";
    }
}

static void reset_media_counts(unsigned *out_photos, unsigned *out_echos, bool *out_mounting)
{
    mp_transfer_status_t ts;
    mp_hw_transfer_get_status(&ts);
    bool mounting = mp_storage_is_mounting();
    if (out_mounting) *out_mounting = mounting;
    if (mounting) {
        if (out_photos) *out_photos = 0u;
        if (out_echos) *out_echos = 0u;
        return;
    }
    int pc = ts.nand_mounted ? (int)ts.photo_count : mp_hw_photo_count();
    if (out_photos) *out_photos = pc > 0 ? (unsigned)pc : 0u;
    if (out_echos) *out_echos = ts.nand_mounted ? (unsigned)ts.echo_count : 0u;
}

void mp_settings_init_ui(mp_settings_ui_t *ui, uint8_t initial_page)
{
    if (!ui) return;
    memset(ui, 0, sizeof(*ui));
    ui->page = (initial_page < MP_SET_PAGE_COUNT) ? initial_page : MP_SET_PAGE_ROOT;
    ui->pressed_idx = -1;
    ui->tz_last_state = (uint8_t)mp_tz_net_state();
    if (ui->page == MP_SET_PAGE_RESET) {
        ui->reset_mode = (uint8_t)MP_RESET_SYSTEM_ONLY;
        ui->reset_prompt = true;
        ui->reset_prompt_from_root = true;
    }
}

bool mp_settings_back(mp_ctx_t *ctx, mp_settings_ui_t *ui)
{
    if (!ui) return false;
    if (ui->reset_armed) return true;
    ui->pressed_idx = -1;
    ui->pointer_down = false;
    ui->drag_slider = 0;
    ui->reset_holding = false;
    ui->reset_hold_ms = 0;
    ui->reset_armed = 0;
    ui->motion = (mp_scroll_t){0};
    if (reset_prompt_open(ui)) {
        bool from_root = ui->reset_prompt_from_root;
        ui->reset_prompt = false;
        ui->reset_prompt_from_root = false;
        if (!from_root) {
            if (ctx) mp_shell_feedback(ctx);
            return true;
        }
    }
    if (ui->wifi_forget_prompt) {
        ui->wifi_forget_prompt = false;
        ui->wifi_forget_ssid[0] = '\0';
        if (ctx) mp_shell_feedback(ctx);
        return true;
    }
    if (ui->page == MP_SET_PAGE_WIFI_PWD) {
        wifi_secure_clear(ui->draft, sizeof(ui->draft));
        mp_vibe_kbd_clear_press(ui);
        ui->keyboard = 0;
        ui->reveal = false;
        ui->page = MP_SET_PAGE_WIFI;
        ui->scroll_y = 0;
        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        return true;
    }
    if (ctx && mp_shared_back(ctx, ui)) {
        mp_shell_feedback(ctx);
        return true;
    }
    if (ui->page != MP_SET_PAGE_ROOT) {
        if (ui->page == MP_SET_PAGE_PRIVACY && ui->pin_step != 0u) {
            ui->pin_step = 0u;
            ui->pin_len = 0u;
            if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            return true;
        }
        if (ui->page == MP_SET_PAGE_RESET) {
            ui->reset_mode = (uint8_t)MP_RESET_SYSTEM_ONLY;
            ui->reset_prompt = false;
            ui->reset_prompt_from_root = false;
        }
        ui->page = MP_SET_PAGE_ROOT;
        ui->scroll_y = ui->root_scroll;
        ui->return_page = 0;
        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        return true;
    }
    return false;
}

static bool hold_page(const mp_settings_ui_t *ui)
{
    return ui->page == MP_SET_PAGE_RESET || ui->page == MP_SET_PAGE_PREFS;
}

static bool inside_hold(int x, int y)
{
    return x >= 24 && x < 456 && y >= 348 && y < 444;
}

static void submit_reset(mp_ctx_t *ctx, mp_settings_ui_t *ui)
{
    ui->reset_holding = ui->pointer_down = false;
    ui->reset_hold_ms = 0;
    bool en = ctx->store->lang_en != 0;
    if (ui->page == MP_SET_PAGE_PREFS) {
        /* Local preferences only. Keep system preferences owned by Vibe. */
        mp_store_t *cfg = ctx->store;
        uint8_t bri = cfg->brightness_pct, lang = cfg->lang_en;
        uint8_t haptic = cfg->haptics_on, sleep = cfg->idle_sleep_opt;
        mp_store_defaults(cfg);
        cfg->brightness_pct = bri;
        cfg->haptics_on = haptic;
        cfg->idle_sleep_opt = sleep;
        cfg->lang_en = lang;
        (void)mp_tz_apply(cfg);
        if (ctx->owner) mp_tz_sync_sensors(&ctx->owner->sensors);
        mp_tz_net_reset_auto();
        if (ctx->set_brightness) ctx->set_brightness(ctx, bri);
        if (ctx->set_volume) ctx->set_volume(ctx, cfg->volume_pct);
        if (ctx->set_muted) ctx->set_muted(ctx, cfg->muted);
        if (ctx->set_ui_sounds) ctx->set_ui_sounds(ctx, cfg->ui_sounds_on);
        if (ctx->request_save) ctx->request_save(ctx);
        if (ctx->toast) ctx->toast(ctx, en ? "Pocket reset" : "Pocket 已重置");
        mp_settings_back(ctx, ui);
        return;
    }
    mp_transfer_status_t status;
    mp_hw_transfer_get_status(&status);
    bool wipe_media = ui->reset_mode != (uint8_t)MP_RESET_SYSTEM_ONLY;
    bool mounting = wipe_media && mp_storage_is_mounting();
    bool unmounted = wipe_media && !mounting && !mp_storage_is_mounted();
    if (!ctx->factory_reset || mp_vibe_busy() || status.ble_busy || status.http_running || mounting || unmounted) {
        if (ctx->toast) ctx->toast(ctx, !ctx->factory_reset ?
            (en ? "Reset unavailable" : "当前无法重置") :
            mounting ? (en ? "Storage starting, wait" : "存储挂载中，请稍候") :
            unmounted ? (en ? "Storage unavailable" : "存储未就绪，无法清理") :
            (en ? "Finish transfers first" : "请先结束传输与保存"));
        return;
    }
    mp_vibe_set_reset_mode((mp_vibe_reset_mode_t)ui->reset_mode);
    ui->reset_armed = true;
    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_HEAVY);
    ctx->factory_reset(ctx);
}

void mp_settings_tick(mp_ctx_t *ctx, mp_settings_ui_t *ui, uint32_t dt_ms)
{
    if (!ctx || !ui) return;
    mp_shared_tick(ctx, ui);
    mp_vibe_kbd_tick(ctx, ui, dt_ms);
    if (!ui->pointer_down && ui->motion.speed &&
        mp_ui_scroll_coast(&ui->motion, &ui->scroll_y, max_scroll_for_page(ctx, ui->page), ctx->now_ms) &&
        ctx->owner) ctx->owner->dirty = true;
    if (ui->wifi_scanning) {
        ui->wifi_scan_ms += dt_ms;
        uint32_t cur_gen = mp_hw_wifi_scan_generation();
        if ((ui->wifi_scan_ms >= 300u && cur_gen != ui->wifi_scan_gen) ||
            ui->wifi_scan_ms >= 6000u) {
            ui->wifi_scanning = false;
            ui->wifi_scan_ms = 0u;
            ui->wifi_scan_gen = cur_gen;
            if (ui->page == MP_SET_PAGE_WIFI && ctx->owner) ctx->owner->dirty = true;
        }
    }
    if (ui->page == MP_SET_PAGE_WIFI) {
        uint32_t rsig = wifi_remembered_signature();
        if (rsig != ui->wifi_rem_sig) {
            ui->wifi_rem_sig = rsig;
            if (!ui->pointer_down) {
                int mx = max_scroll_for_page(ctx, ui->page);
                if (ui->scroll_y > mx) ui->scroll_y = (int16_t)mx;
            }
            if (ctx->owner) ctx->owner->dirty = true;
        }
    }
    if (ui->wifi_joining) {
        uint32_t seq = 0u;
        uint8_t st = 0u;
        if (mp_hw_wifi_change_snapshot(&seq, &st) && seq != ui->wifi_join_seq) {
            ui->wifi_joining = false;
            ui->wifi_join_seq = seq;
            bool en = ctx->store && ctx->store->lang_en != 0u;
            if (st == 1u) {
                ui->wifi_failed = false;
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
                if (ctx->toast) {
                    char msg[64];
                    snprintf(msg, sizeof(msg), en ? "Connected: %.40s" : "已连接 %.40s",
                             ui->wifi_target_ssid);
                    ctx->toast(ctx, msg);
                }
            } else if (st == 2u) {
                ui->wifi_failed = false;
                if (ctx->toast) ctx->toast(ctx, en ? "Connected (not saved)" : "已连接但未能保存");
            } else {
                ui->wifi_failed = true;
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
                if (ctx->toast) {
                    ctx->toast(ctx, st == 4u
                        ? (en ? "Wi-Fi busy, try again" : "网络忙，请稍后重试")
                        : (en ? "Connection failed · check password" : "连接失败，请检查密码"));
                }
            }
            if ((ui->page == MP_SET_PAGE_WIFI || ui->page == MP_SET_PAGE_ROOT) && ctx->owner) {
                ctx->owner->dirty = true;
            }
        }
    }
    uint8_t tz_st = (uint8_t)mp_tz_net_state();
    if (tz_st != ui->tz_last_state) {
        ui->tz_last_state = tz_st;
        if (ui->tz_manual_pending && tz_st != (uint8_t)MP_TZ_NET_BUSY) {
            ui->tz_manual_pending = false;
            if (ctx->store && ctx->toast) {
                bool en = ctx->store->lang_en != 0u;
                if (tz_st == (uint8_t)MP_TZ_NET_OK) {
                    char lbl[64];
                    uint32_t ep = ctx->sensors ? ctx->sensors->epoch_s : 0u;
                    mp_tz_short_label(ctx->store, ep, en, lbl, sizeof(lbl));
                    ctx->toast(ctx, lbl);
                } else {
                    ctx->toast(ctx, en ? "Detection failed" : "定位失败，请手动选择");
                }
            }
        }
        if ((ui->page == MP_SET_PAGE_TIMEZONE || ui->page == MP_SET_PAGE_ROOT) && ctx->owner) {
            ctx->owner->dirty = true;
        }
    }
    if (hold_page(ui) && !reset_prompt_open(ui) && ui->pointer_down && ui->reset_holding && !ui->reset_armed) {
        uint32_t prev = ui->reset_hold_ms;
        ui->reset_hold_ms += dt_ms;
        if (ui->reset_hold_ms >= VM_RESET_HOLD_MS) submit_reset(ctx, ui);
        else if (prev / 1000 != ui->reset_hold_ms / 1000) mp_shell_feedback(ctx);
        if (ctx->owner) ctx->owner->dirty = true;
    }
}

/* --- Render --- */

/* Reuse only rows with immutable text, before painting any new content.
 * Move toward the leading edge first so a write never erases a later source.
 * The last 28 rows already contain a fade and cannot be used as a source. */
static unsigned move_root_rows(mp_canvas_t *fb, int sy, int delta)
{
    unsigned moved = 0;
    for (int j = 0; j < (int)sizeof(k_root); ++j) {
        int i = delta > 0 ? (int)sizeof(k_root) - j - 1 : j;
        switch (k_root[i]) {
        case MP_SET_PAGE_LANGUAGE: case MP_SET_PAGE_SHARED: case MP_SET_PAGE_IDEAS:
        case MP_SET_PAGE_HELP: case MP_SET_PAGE_ABOUT: case MP_SET_PAGE_RESET:
        case MP_SET_PAGE_NOTIFICATIONS: case MP_SET_PAGE_PREFS: break;
        default: continue;
        }
        if (mp_ui_scroll_row(fb, sy + root_y(i), 80, delta, 28)) moved |= 1u << i;
    }
    return moved;
}

/* Opaque card interiors overwrite their entire span. Only the two rounded
 * ends and the gaps between cards need a background pass. */
static void clear_card_ends(mp_canvas_t *fb, int y, int h, int edge)
{
    mp_gfx_fill_rect(fb, 0, y, edge, h, VM_C_BG);
    mp_gfx_fill_rect(fb, MP_LCD_W - edge, y, edge, h, VM_C_BG);
}

void mp_settings_render(mp_ctx_t *ctx, const mp_settings_ui_t *ui, mp_canvas_t *fb)
{
    if (!ctx || !ctx->store || !ctx->sensors || !ui || !fb) return;
    mp_store_t *cfg = ctx->store;
    const mp_sensors_t *s = ctx->sensors;
    bool en = cfg->lang_en != 0;
    int sy = VM_VIEW_TOP - (int)ui->scroll_y;

    mp_rect_t clip = fb->clip;
    bool list = ui->page == MP_SET_PAGE_ROOT || ui->page == MP_SET_PAGE_NOTIFICATIONS;
    bool reuse = fb->preserved && list && ctx->owner;
    int dy = reuse ? ctx->owner->list_scroll - ui->scroll_y : 0;
    int gap = VM_VIEW_TOP;
    if (list) {
        mp_canvas_set_clip(fb, 0, VM_VIEW_TOP, MP_LCD_W, VM_VIEW_H);
    } else {
        mp_gfx_fill_rect(fb, 0, VM_VIEW_TOP, MP_LCD_W, VM_VIEW_H, VM_C_BG);
    }

    if (ui->page == MP_SET_PAGE_ROOT) {
        unsigned moved = reuse ? move_root_rows(fb, sy, dy) : 0;
        for (int i = 0; i < (int)sizeof(k_root); ++i) {
            int y = sy + root_y(i);
            if (y + 80 <= VM_VIEW_TOP || y >= VM_VIEW_BOTTOM) continue;
            mp_gfx_fill_rect(fb, 0, gap, MP_LCD_W, y - gap, VM_C_BG);
            gap = y + 80;
            if (moved & (1u << i)) continue;
            clear_card_ends(fb, y, 80, 16 + 18);
            char value[80];
            const char *title = "", *sub = "";
            uint16_t col = VM_C_SUB;
            int icon = 0;
            switch (k_root[i]) {
            case MP_SET_PAGE_WIFI:
                title = en ? "Wi-Fi" : "无线网络";
                if (s->wifi_online && s->wifi_ssid[0]) sub = s->wifi_ssid;
                else if (s->wifi_state == 1) sub = en ? "Connecting..." : "正在连接...";
                else sub = en ? "Not connected" : "未连接 · 点击配网";
                if (s->wifi_online) col = VM_C_OK;
                break;
            case MP_SET_PAGE_DISPLAY:
                title = en ? "Display & Haptics" : "显示与触感"; icon = 2;
                snprintf(value, sizeof(value), en ? "%s %u%% · Sleep %s" : "%s %u%% · 息屏 %s",
                         mp_eco_on(cfg) ? (en ? "Eco" : "省电") : (en ? "Brightness" : "亮度"),
                         (unsigned)mp_display_output(cfg, cfg->brightness_pct), sleep_short_label(cfg->idle_sleep_opt, en));
                sub = value;
                break;
            case MP_SET_PAGE_LANGUAGE:
                title = en ? "Language" : "语言"; sub = en ? "English" : "简体中文"; icon = 4; break;
            case MP_SET_PAGE_TIMEZONE: {
                title = en ? "Time Zone" : "时区"; icon = 24;
                if (mp_tz_net_state() == MP_TZ_NET_BUSY) {
                    sub = en ? "Detecting via IP..." : "正在按 IP 定位...";
                    col = VM_C_ACCENT;
                } else {
                    char lbl[60];
                    mp_tz_short_label(cfg, s->epoch_s, en, lbl, sizeof(lbl));
                    if (mp_tz_is_auto(cfg)) {
                        snprintf(value, sizeof(value), en ? "Auto · %s" : "自动 · %s", lbl);
                    } else {
                        snprintf(value, sizeof(value), "%s", lbl);
                    }
                    sub = value;
                }
                break;
            }
            case MP_SET_PAGE_SHARED:
                title = en ? "Shared Info" : "共享信息"; sub = en ? "System & custom keys" : "系统信息与自定义字段"; icon = 15; break;
            case MP_SET_PAGE_IDEAS:
                title = "IDEAs"; sub = en ? "Storage & updates" : "存储与更新"; icon = 16; break;
            case MP_SET_PAGE_HELP:
                title = en ? "Help" : "帮助"; sub = en ? "Gestures & Vibe Mode" : "手势与切换 IDEA"; icon = 17; break;
            case MP_SET_PAGE_ABOUT:
                title = en ? "About" : "关于本机"; sub = mosaico_product_manifest_contract.product_version; icon = 6; break;
            case MP_SET_PAGE_RESET:
                title = en ? "Factory Reset" : "恢复出厂设置"; sub = en ? "System or all local data" : "可选是否清理图片与数据"; icon = 7; break;
            case MP_SET_PAGE_XIAOZHI:
                title = en ? "AI XiaoZhi" : "AI 小智"; icon = 1;
                switch (settings_xz_state(s)) {
                case SET_XZ_NO_WIFI: sub = en ? "Connect Wi-Fi first" : "需先连网"; break;
                case SET_XZ_BIND_REQUIRED:
                    col = VM_C_ACCENT;
                    if (s->xiaozhi_activation_code[0]) {
                        snprintf(value, sizeof(value), en ? "Link · %s" : "待绑定 · %s", s->xiaozhi_activation_code);
                        sub = value;
                    } else sub = en ? "Link required" : "待绑定";
                    break;
                case SET_XZ_READY:
                    snprintf(value, sizeof(value), en ? "Ready · %d MCP" : "在线就绪 · %d MCP", MP_MCP_TOOL_COUNT);
                    sub = value; col = VM_C_OK;
                    break;
                case SET_XZ_ERROR: sub = en ? "Connection error" : "连接异常"; col = VM_C_DANGER_TEXT; break;
                default: sub = en ? "Connecting..." : "连接中..."; break;
                }
                break;
            case MP_SET_PAGE_SOUND:
                title = en ? "Sound & DND" : "声音与勿扰"; icon = 3;
                if (cfg->muted || !cfg->volume_pct) sub = en ? "Muted" : "已静音";
                else {
                    snprintf(value, sizeof(value), en ? "Vol %u%% · %s" : "音量 %u%% · %s",
                             (unsigned)cfg->volume_pct, cfg->dnd_enabled ? (en ? "DND On" : "勿扰开")
                             : (cfg->ui_sounds_on ? (en ? "Cues On" : "提示音开") : (en ? "Cues Off" : "提示音关")));
                    sub = value;
                }
                break;
            case MP_SET_PAGE_NOTIFICATIONS:
                title = en ? "Notifications" : "通知与提醒"; sub = en ? "Delivery by app" : "设置各应用的通知方式"; icon = 20; break;
            case MP_SET_PAGE_HARDWARE:
                title = en ? "Hardware & Slots" : "硬件与扩展槽"; icon = 5;
                snprintf(value, sizeof(value), en ? "Left %s · Right %s" : "左侧 %s · 右侧 %s",
                         subboard_short(s->slot_left, en), subboard_short(s->slot_right, en));
                sub = value;
                break;
            case MP_SET_PAGE_PREFS:
                title = en ? "Reset Pocket" : "重置 Pocket"; sub = en ? "Local preferences & records" : "应用偏好与本机记录"; icon = 7; break;
            case MP_SET_PAGE_PRIVACY:
                title = en ? "Privacy & Lock" : "隐私安全"; icon = 5;
                snprintf(value, sizeof(value), "%s · %s",
                         mp_privacy_pin_on(cfg) ? (en ? "PIN On" : "密码开") : (en ? "PIN Off" : "密码关"),
                         mp_privacy_hide_location(cfg) ? (en ? "Loc Hidden" : "隐藏位置") : (en ? "Loc On" : "位置开"));
                sub = value;
                break;
            }
            draw_vm_row(fb, y, ui->pressed_idx == i, icon, icon == 1, title, sub, col, true, -1);
        }
    } else if (ui->page == MP_SET_PAGE_NOTIFICATIONS) {
        static const char *const modes[][2] = {
            {"正常", "Normal"}, {"仅通知中心", "Center only"}, {"关闭", "Off"}
        };
        /* Notification rows follow registry order, including hidden apps. */
        int count = mp_layout_count(cfg, true) + mp_layout_count(cfg, false);
        int row = dy > 0 ? count - 1 : 0;
        for (int j = 0; j < MP_APP_LIMIT; ++j) {
            int i = dy > 0 ? MP_APP_LIMIT - 1 - j : j;
            const mp_app_desc_t *app = mp_app_get(i);
            if (!app) continue;
            int index = row;
            row += dy > 0 ? -1 : 1;
            int y = sy + index * 96;
            if (y + 96 <= VM_VIEW_TOP || y >= VM_VIEW_BOTTOM) continue;
            int mode = cfg->notify_mode[i] % 3;
            if (ctx->owner) {
                _Static_assert(MP_APP_LIMIT <= 64, "Row key needs six app ID bits");
                uint8_t key = i | (mode << 6);
                uint8_t *last = &ctx->owner->list_keys[index % sizeof(ctx->owner->list_keys)];
                if (*last == key && mp_ui_scroll_row(fb, y, 96, dy, 28)) continue;
                *last = key;
            }
            clear_card_ends(fb, y, 88, 20 + MP_RADIUS_CARD_S);
            mp_gfx_fill_rect(fb, 0, y + 88, MP_LCD_W, 8, VM_C_BG);
            mp_ui_row(fb, (mp_box_t){20,y,440,88}, en ? app->name_en : app->name_zh, modes[mode][en], mode != 0);
        }
        gap = sy + count * 96;
    } else if (ui->page == MP_SET_PAGE_WIFI) {
        vm_wifi_view_t vw;
        wifi_gather_view(ctx, ui->wifi_sort_mode, &vw);
        const vm_wifi_layout_t *ly = &vw.ly;

        /* Current Wi-Fi status card (inline red Trash, plus inline ↑ if connected isn't #1;
         * hidden while actively joining a new network so controls always match shown_ssid) */
        const bool connecting = ui->wifi_joining || (!s->wifi_online && s->wifi_state == 1);
        const bool show_forget_btn = !ui->wifi_joining && s->wifi_online && s->wifi_ssid[0] != '\0';
        const bool show_cur_promote = show_forget_btn && vw.cur_rank > 0;
        const char *shown_ssid = ui->wifi_joining
            ? ui->wifi_target_ssid
            : (((s->wifi_online || connecting) && s->wifi_ssid[0])
                   ? s->wifi_ssid
                   : (en ? "Not Connected" : "未连接 Wi-Fi"));
        int cy = sy + 6;
        if (cy + 84 >= VM_VIEW_TOP && cy <= VM_VIEW_BOTTOM) {
            mp_gfx_fill_round_rect(fb, 16, cy, 448, 84, 18, VM_C_CARD);
            mp_gfx_stroke_round_rect(fb, 16, cy, 448, 84, 18, 1, VM_C_BORDER, 255);
            mp_gfx_fill_round_rect(fb, 30, cy + 16, 52, 52, 12,
                                   (s->wifi_online || connecting) ? VM_C_ACCENT_LOW : VM_C_TILE);
            mp_vibe_icon(fb, (s->wifi_online || connecting) ? MP_VI_WIFI : MP_VI_OFFLINE, 56, cy + 42);
            int txt_w = show_cur_promote ? 240 : (show_forget_btn ? 294 : 348);
            mp_font_draw_ellipsized(fb, MP_FONT_BODY, 100, cy + 15, txt_w, MP_ALIGN_LEFT,
                                    shown_ssid, VM_C_TEXT);
            char stxt[64];
            uint16_t scol = VM_C_SUB;
            if (ui->wifi_joining) {
                snprintf(stxt, sizeof(stxt), "%s", en ? "Connecting..." : "正在连接...");
                scol = VM_C_ACCENT;
            } else if (s->wifi_online) {
                snprintf(stxt, sizeof(stxt), en ? "Connected · %s · %d dBm" : "已连接 · %s · %d dBm",
                         s->wifi_ipv4[0] ? s->wifi_ipv4 : "Online", (int)s->wifi_rssi);
                scol = VM_C_OK;
            } else if (connecting) {
                snprintf(stxt, sizeof(stxt), "%s", en ? "Connecting..." : "正在连接...");
                scol = VM_C_ACCENT;
            } else if (ui->wifi_failed) {
                snprintf(stxt, sizeof(stxt), "%s",
                         en ? "Connection failed · check password" : "连接失败 · 请检查密码后重试");
                scol = VM_C_DANGER_TEXT;
            } else {
                snprintf(stxt, sizeof(stxt), "%s",
                         en ? "Choose a network below" : "请选择下方网络");
            }
            mp_font_draw_ellipsized(fb, MP_FONT_SM, 100, cy + 48, txt_w, MP_ALIGN_LEFT, stxt, scol);
            if (show_cur_promote) draw_vm_promote_btn(fb, 348, cy + 20, 44, 44);
            if (show_forget_btn) {
                mp_gfx_fill_round_rect(fb, 404, cy + 20, 44, 44, 11, VM_C_DANGER_BG);
                mp_gfx_stroke_round_rect(fb, 404, cy + 20, 44, 44, 11, 1, VM_C_DANGER_BD, 255);
                mp_vibe_icon(fb, MP_VI_TRASH, 426, cy + 42);
            }
        }

        /* Multi-Wi-Fi Saved Networks section (excludes currently connected SSID to avoid duplication) */
        if (ly->show_saved_section) {
            char rcnt[24];
            snprintf(rcnt, sizeof(rcnt), "%u/%u", (unsigned)vw.rem_n, (unsigned)MP_WIFI_REMEMBERED_MAX);
            draw_vm_section(fb, sy + ly->saved_section_y,
                            s->wifi_online ? (en ? "Other Saved" : "其他已保存网络")
                                           : (en ? "Saved Networks" : "已保存网络"),
                            rcnt);
            for (int r = 0; r < vw.vis_n && r < (int)MP_WIFI_REMEMBERED_MAX; ++r) {
                int i = vw.vis_idx[r];
                int ry = sy + ly->saved_list_top + r * VM_WIFI_SAVED_ROW_STEP;
                if (ry + VM_WIFI_SAVED_ROW_H < VM_VIEW_TOP || ry > VM_VIEW_BOTTOM) continue;
                mp_gfx_fill_round_rect(fb, 16, ry, 448, VM_WIFI_SAVED_ROW_H, 16, VM_C_CARD);
                mp_gfx_stroke_round_rect(fb, 16, ry, 448, VM_WIFI_SAVED_ROW_H, 16, 1,
                                         i == 0 ? VM_C_ACCENT : VM_C_BORDER, i == 0 ? 120 : 180);
                mp_gfx_fill_round_rect(fb, 28, ry + 15, 34, 30, 8, i == 0 ? VM_C_ACCENT_LOW : VM_C_TILE);
                char rk_s[16];
                snprintf(rk_s, sizeof(rk_s), "#%u", (unsigned)(i + 1));
                mp_font_draw_aligned(fb, MP_FONT_SM, 28, ry + 20, 34, MP_ALIGN_CENTER,
                                     rk_s, i == 0 ? VM_C_ACCENT : VM_C_SUB, 255);
                int name_w = (i > 0) ? 268 : 322;
                mp_font_draw_ellipsized(fb, MP_FONT_BODY, 72, ry + 5, name_w, MP_ALIGN_LEFT,
                                        vw.rem[i], VM_C_TEXT);
                char sub[56];
                uint16_t sub_c = VM_C_SUB;
                if (vw.saved_in_range[i]) {
                    snprintf(sub, sizeof(sub), en ? "In range · %d dBm · Tap to join" : "在附近 · %d dBm · 点按切换",
                             (int)vw.saved_rssi[i]);
                    sub_c = VM_C_ACCENT;
                } else {
                    snprintf(sub, sizeof(sub), "%s",
                             i == 0 ? (en ? "Priority #1 · Not in range" : "最高优先 · 未在附近")
                                    : (en ? "Saved · Not in range" : "已保存 · 未在附近"));
                }
                mp_font_draw_ellipsized(fb, MP_FONT_SM, 72, ry + 34, name_w, MP_ALIGN_LEFT, sub, sub_c);
                if (i > 0) draw_vm_promote_btn(fb, 348, ry + 8, 46, 44);
                mp_gfx_fill_round_rect(fb, 404, ry + 8, 46, 44, 11, VM_C_DANGER_BG);
                mp_gfx_stroke_round_rect(fb, 404, ry + 8, 46, 44, 11, 1, VM_C_DANGER_BD, 255);
                mp_vibe_icon(fb, MP_VI_TRASH, 427, ry + 30);
            }
        }

        /* Nearby unsaved APs header + 1-tap Sort pill (A-Z vs Signal RSSI) */
        int nsy = sy + ly->nearby_section_y;
        if (nsy + 28 >= VM_VIEW_TOP && nsy <= VM_VIEW_BOTTOM) {
            char nhdr[40];
            if (ui->wifi_scanning) {
                snprintf(nhdr, sizeof(nhdr), "%s", en ? "Scanning..." : "正在扫描...");
            } else {
                snprintf(nhdr, sizeof(nhdr), en ? "Nearby (%d)" : "附近网络 (%d)", vw.ap_n);
            }
            mp_font_draw(fb, MP_FONT_SM, 24, nsy, nhdr, VM_C_SUB, 255);
            mp_gfx_fill_round_rect(fb, 316, nsy - 4, 148, 28, 14, VM_C_TILE);
            mp_gfx_stroke_round_rect(fb, 316, nsy - 4, 148, 28, 14, 1, VM_C_BORDER, 255);
            const char *slbl = ui->wifi_sort_mode == 1u
                ? (en ? "Sort: Signal" : "排序: 信号")
                : (en ? "Sort: A-Z" : "排序: A-Z");
            mp_font_draw_aligned(fb, MP_FONT_SM, 316, nsy, 148, MP_ALIGN_CENTER,
                                 slbl, VM_C_ACCENT, 255);
        }

        int y_cur = sy + ly->nearby_list_top;
        if (vw.ap_n == 0) {
            if (y_cur + 56 >= VM_VIEW_TOP && y_cur <= VM_VIEW_BOTTOM) {
                mp_gfx_fill_round_rect(fb, 16, y_cur, 448, 56, 16, VM_C_CARD);
                mp_font_draw_aligned(fb, MP_FONT_SM, 16, y_cur + 18, 448, MP_ALIGN_CENTER,
                                     ui->wifi_scanning
                                         ? (en ? "Scanning nearby networks..." : "正在搜索附近热点...")
                                         : (en ? "No networks found · Tap Rescan" : "未找到网络 · 点击重新扫描"),
                                     VM_C_SUB, 255);
            }
        } else {
            for (int i = 0; i < vw.ap_n; i++) {
                if (y_cur + VM_WIFI_ROW_H >= VM_VIEW_TOP && y_cur <= VM_VIEW_BOTTOM) {
                    mp_gfx_fill_round_rect(fb, 16, y_cur, 448, VM_WIFI_ROW_H, 16, VM_C_CARD);
                    mp_vibe_icon(fb, vw.ap_rssis[i] < -70 ? MP_VI_AP_LOW : vw.ap_rssis[i] < -55 ? MP_VI_AP_MED : MP_VI_AP_HIGH,
                                 46, y_cur + 32);
                    mp_font_draw_ellipsized(fb, MP_FONT_BODY, 74, y_cur + 7, 314, MP_ALIGN_LEFT,
                                            vw.ap_ssids[i], VM_C_TEXT);
                    const char *sig_s = wifi_signal_label(vw.ap_rssis[i], en);
                    const char *sec_s = vw.ap_sec[i] ? (en ? "Secured" : "已加密") : (en ? "Open" : "开放");
                    char rtxt[64];
                    snprintf(rtxt, sizeof(rtxt), "%s · %s · %d dBm", sec_s, sig_s, (int)vw.ap_rssis[i]);
                    mp_font_draw_ellipsized(fb, MP_FONT_SM, 74, y_cur + 38, 314, MP_ALIGN_LEFT, rtxt, VM_C_SUB);
                    if (vw.ap_sec[i]) mp_vibe_icon(fb, MP_VI_LOCK, 403, y_cur + 32);
                    mp_vibe_icon(fb, MP_VI_NEXT, 434, y_cur + 32);
                }
                y_cur += VM_WIFI_ROW_STEP;
            }
        }

        draw_vm_btn(fb, sy + ly->rescan_y, 56, en ? "Rescan" : "重新扫描", false);

    } else if (ui->page == MP_SET_PAGE_WIFI_PWD) {
        size_t plen = strlen(ui->draft);
        bool valid = wifi_password_valid(ui->draft);
        char len_lbl[24];
        snprintf(len_lbl, sizeof(len_lbl), "%u/63", (unsigned)plen);
        mp_vibe_kbd_render(fb, ui,
                           en ? "Enter password" : "输入密码",
                           en ? "Password: 8-63 chars" : "密码: 8-63 位字符",
                           len_lbl, valid ? VM_C_OK : VM_C_SUB,
                           "GO", valid,
                           true, false);

    } else if (ui->page == MP_SET_PAGE_XIAOZHI) {
        set_xz_state_t xz_st = settings_xz_state(s);
        const char *net_val = s->wifi_online
            ? (s->wifi_ssid[0] ? s->wifi_ssid : (en ? "Connected" : "已连接"))
            : (en ? "Not connected" : "未连接");
        uint16_t net_col = s->wifi_online ? VM_C_OK : VM_C_SUB;
        char mcp_val[32];
        snprintf(mcp_val, sizeof(mcp_val), en ? "%d native tools" : "%d 项原生工具", MP_MCP_TOOL_COUNT);

        if (xz_st == SET_XZ_NO_WIFI) {
            const vm_kv_t rows[3] = {
                { en ? "Network"    : "网络状态", net_val, net_col },
                { en ? "Binding"    : "绑定状态", en ? "Connect Wi-Fi first" : "需先连网", VM_C_SUB },
                { en ? "MCP Skills" : "MCP 技能", mcp_val, VM_C_TEXT },
            };
            draw_vm_kv_card_h(fb, sy + 6, rows, 3, 52);

            int ny = sy + 178;
            if (ny + 46 >= VM_VIEW_TOP && ny <= VM_VIEW_BOTTOM) {
                mp_gfx_fill_round_rect(fb, 24, ny + 2, 4, 42, 2, VM_C_ACCENT);
                mp_font_draw_wrapped(fb, MP_FONT_SM, 40, ny, 416, 2,
                                     en ? "Connect Wi-Fi to fetch your 6-digit XiaoZhi bind code automatically."
                                        : "先连接无线网络，连网后将自动获取小智 6 位绑定码与语音服务。",
                                     VM_C_SUB, 255);
            }
            draw_vm_accent_btn(fb, sy + 246, 62, en ? "Connect Wi-Fi" : "去连接 Wi-Fi");
        } else if (xz_st == SET_XZ_BIND_REQUIRED) {
            char code_fmt[24], url[96];
            settings_fmt_bind_code(s->xiaozhi_activation_code, code_fmt, sizeof(code_fmt));
            mp_ui_xiaozhi_bind_url(s->xiaozhi_status_msg, url, sizeof(url));
            const uint8_t *qr = settings_ensure_xz_qr(url);

            /* Inline QR + 6-digit code + full console URL card (y=sy+4..sy+278) */
            mp_gfx_fill_round_rect(fb, 16, sy + 4, 448, 274, 18, VM_C_CARD);
            mp_gfx_stroke_round_rect(fb, 16, sy + 4, 448, 274, 18, 1, VM_C_ACCENT, 155);
            mp_ui_qr_card(fb, 32, sy + 20, 144, 12, qr, qr ? SET_XZ_QR_SIZE : 0,
                          SET_XZ_QR_STRIDE, VM_C_ACCENT);

            mp_ui_label(fb, (mp_box_t){192, sy + 22, 256, 24}, MP_FONT_SM, MP_ALIGN_LEFT,
                        en ? "LINK REQUIRED" : "待绑定设备", MP_C_WARN);
            mp_ui_label(fb, (mp_box_t){192, sy + 52, 256, 22}, MP_FONT_SM, MP_ALIGN_LEFT,
                        en ? "6-DIGIT CODE" : "6 位验证码", VM_C_SUB);
            mp_ui_label(fb, (mp_box_t){192, sy + 76, 256, 44}, MP_FONT_LG, MP_ALIGN_LEFT,
                        code_fmt, VM_C_TEXT);
            mp_ui_label(fb, (mp_box_t){192, sy + 124, 256, 22}, MP_FONT_SM, MP_ALIGN_LEFT,
                        en ? "Scan & add device" : "扫码打开控制台输入", VM_C_SUB);
            mp_ui_label(fb, (mp_box_t){192, sy + 148, 256, 22}, MP_FONT_SM, MP_ALIGN_LEFT,
                        en ? "Tap QR to enlarge" : "点击二维码放大", VM_C_ACCENT);

            mp_gfx_fill_round_rect(fb, 32, sy + 180, 416, 44, 12, MP_C_PAGE);
            mp_gfx_stroke_round_rect(fb, 32, sy + 180, 416, 44, 12, 1, VM_C_BORDER, MP_BORDER_CARD_A);
            mp_ui_label(fb, (mp_box_t){40, sy + 180, 400, 44}, MP_FONT_SM, MP_ALIGN_CENTER, url, VM_C_TEXT);
            mp_ui_label(fb, (mp_box_t){28, sy + 234, 424, 30}, MP_FONT_SM, MP_ALIGN_CENTER,
                        en ? "Open link → Add device → Enter code"
                           : "打开链接登录 → 添加设备 → 输入验证码", VM_C_SUB);

            draw_vm_accent_btn(fb, sy + 290, 60, en ? "Enlarge QR Code" : "放大二维码扫码绑定");
        } else if (xz_st == SET_XZ_READY) {
            const vm_kv_t rows[3] = {
                { en ? "Network"    : "网络状态", net_val, net_col },
                { en ? "Binding"    : "绑定状态", en ? "Online & Ready" : "在线就绪", VM_C_OK },
                { en ? "MCP Skills" : "MCP 技能", mcp_val, VM_C_TEXT },
            };
            draw_vm_kv_card_h(fb, sy + 6, rows, 3, 52);

            draw_vm_accent_btn(fb, sy + 182, 62, en ? "Start XiaoZhi Voice" : "立即开始小智语音");

            int ny = sy + 266;
            if (ny + 54 >= VM_VIEW_TOP && ny <= VM_VIEW_BOTTOM) {
                mp_gfx_fill_round_rect(fb, 24, ny + 2, 4, 46, 2, VM_C_ACCENT);
                mp_font_draw_wrapped(fb, MP_FONT_SM, 40, ny, 416, 2,
                                     en ? "To rebind, unbind at xiaozhi.me or choose Erase all data in Reset."
                                        : "换绑请前往 xiaozhi.me 解绑，或在「恢复出厂设置」选「清理所有信息」",
                                     VM_C_SUB, 255);
            }
        } else {
            bool is_err = (xz_st == SET_XZ_ERROR);
            const char *hint = s->xiaozhi_status_msg[0]
                ? s->xiaozhi_status_msg
                : (is_err ? (en ? "Check network" : "请检查网络")
                          : (en ? "Checking binding..." : "正在校验绑定..."));
            const vm_kv_t rows[4] = {
                { en ? "Network"    : "网络状态", net_val, net_col },
                { en ? "Binding"    : "绑定状态", is_err ? (en ? "Error" : "连接异常") : (en ? "Connecting..." : "连接中..."),
                  is_err ? VM_C_DANGER_TEXT : VM_C_SUB },
                { en ? "Status"     : "状态提示", hint, is_err ? VM_C_DANGER_TEXT : VM_C_SUB },
                { en ? "Console"    : "控制台",   "xiaozhi.me/console/agents", VM_C_TEXT },
            };
            draw_vm_kv_card_h(fb, sy + 6, rows, 4, 48);

            draw_vm_accent_btn(fb, sy + 220, 62, en ? "Retry & Scan QR" : "重试并扫码绑定");
        }

    } else if (ui->page == MP_SET_PAGE_DISPLAY) {
        char bval[16];
        snprintf(bval, sizeof(bval), mp_eco_on(cfg) ? "ECO %u%%" : "%u%%", (unsigned)mp_display_output(cfg, cfg->brightness_pct));
        draw_vm_section(fb, sy + 6, en ? "Brightness" : "屏幕亮度", bval);
        int bi = mp_eco_on(cfg) ? -1 : nearest_bri_idx(cfg->brightness_pct);
        static const char *const k_blbl[5] = {"20%", "40%", "60%", "80%", "100%"};
        for (int i = 0; i < 5; i++) {
            draw_vm_tile(fb, 24 + i * 88, sy + 34, 80, 72, k_blbl[i], i == bi);
        }

        uint8_t cur_sleep = cfg->idle_sleep_opt;
        draw_vm_section(fb, sy + 116, en ? "Screen off after" : "自动熄屏", sleep_short_label(cur_sleep, en));
        for (int i = 0; i < 5; i++)
            draw_vm_tile(fb, 24 + i * 88, sy + 148, 80, 72,
                         sleep_short_label(k_sleep_opts[i], en), cur_sleep == k_sleep_opts[i]);
        draw_vm_row(fb, sy + 236, false, 10, false,
                    en ? "Haptic Feedback" : "触感反馈",
                    cfg->haptics_on ? (en ? "Taps, scrolling & sliders" : "点按、滑动与调节反馈") : (en ? "Off" : "已关闭"),
                    VM_C_SUB, false, cfg->haptics_on ? 1 : 0);
        draw_vm_section(fb, sy + 332, en ? "Watch Face" : "首页表盘", en ? "Random at boot" : "开机随机");
        bool regulator = ctx->owner && ctx->owner->home_regulator;
        draw_vm_tile(fb, 24, sy + 360, 210, 64, "Tapisserie", !regulator);
        draw_vm_tile(fb, 246, sy + 360, 210, 64, "Regulator", regulator);

        draw_vm_section(fb, sy + 436, en ? "App Launcher" : "应用桌面", "");
        draw_vm_tile(fb, 24,  sy + 464, 210, 64, en ? "3x2 Grid" : "3×2 网格", cfg->desktop_list_mode == 0);
        draw_vm_tile(fb, 246, sy + 464, 210, 64, en ? "Compact List" : "紧凑列表", cfg->desktop_list_mode != 0);

        draw_vm_row(fb, sy + 540, false, 8, false,
                    en ? "Always-On Display" : "息屏常显 AOD",
                    en ? "Low-power pixel-shift clock" : "防烧屏低功耗数字表盘", VM_C_SUB,
                    false, cfg->aod_enabled ? 1 : 0);
        draw_vm_row(fb, sy + 628, false, 9, false,
                    en ? "Eco Mode" : "省电模式", en ? "Limit brightness to 30%" : "亮度最高 30%，保留原设置",
                    VM_C_SUB, false, mp_eco_on(cfg));
        draw_vm_row(fb, sy + 1072, false, 9, false,
                    en ? "Auto Lux Brightness" : "环境光自动亮度",
                    s->interact_ready ? (en ? "Interaction board active" : "交互板光感联动中")
                                      : (en ? "Requires Interaction board" : "接入右侧交互板后生效"),
                    VM_C_SUB, false, cfg->auto_lux_bri ? 1 : 0);
        draw_vm_tile(fb, 24, sy + 716, 210, 58, en ? "Sleep 15m" : "15分钟熄屏", cur_sleep == 4);
        draw_vm_tile(fb, 246, sy + 716, 210, 58, en ? "Sleep 30m" : "30分钟熄屏", cur_sleep == 5);
        draw_vm_row(fb, sy + 782, false, 13, false,
                    en ? "Auto Rotate" : "屏幕自动旋转",
                    en ? "4-way IMU · Handheld games" : "随 IMU 四向翻转 · 立握游戏适配", VM_C_SUB,
                    false, cfg->auto_rotate_on ? 1 : 0);

        char rot_hdr[32];
        snprintf(rot_hdr, sizeof(rot_hdr),
                 cfg->auto_rotate_on ? (en ? "Auto · %u°" : "自动 · %u°")
                                     : (en ? "Lock · %u°" : "锁定 · %u°"),
                 (unsigned)((s->screen_rot & 3u) * 90u));
        draw_vm_section(fb, sy + 878, en ? "Orientation Lock" : "屏幕方向锁定", rot_hdr);
        static const char *const k_rlbl[4] = {"0°", "90°", "180°", "270°"};
        for (int i = 0; i < 4; i++) {
            int tx = 24 + i * 111;
            int ty = sy + 906;
            bool locked_here = (!cfg->auto_rotate_on && (cfg->screen_rot_lock & 3u) == (uint8_t)i);
            draw_vm_tile(fb, tx, ty, 99, 60, k_rlbl[i], locked_here);
            if (cfg->auto_rotate_on && (s->screen_rot & 3u) == (uint8_t)i &&
                ty + 60 >= VM_VIEW_TOP && ty <= VM_VIEW_BOTTOM) {
                mp_gfx_stroke_round_rect(fb, tx, ty, 99, 60, 12, 2, VM_C_ACCENT, 220);
            }
        }

        draw_vm_row(fb, sy + 984, false, 14, false,
                    en ? "Swap Interact L/R" : "交互板 L↔R 键位对调",
                    cfg->interact_swap_lr
                        ? (en ? "Swapped manually" : "已手动反转左右键")
                        : (en ? "Auto-matched to rotation" : "已随屏幕朝向自动对齐"),
                    VM_C_SUB, false, cfg->interact_swap_lr ? 1 : 0);

    } else if (ui->page == MP_SET_PAGE_SOUND) {
        char vval[16];
        if (cfg->muted || cfg->volume_pct == 0) snprintf(vval, sizeof(vval), "%s", en ? "Muted" : "静音");
        else snprintf(vval, sizeof(vval), "%u%%", (unsigned)cfg->volume_pct);
        draw_vm_section(fb, sy + 6, en ? "System Volume" : "系统音量", vval);
        int vi = nearest_vol_idx(cfg);
        const char *vl[5] = { en ? "Mute" : "静音", "25%", "50%", "75%", "100%" };
        for (int i = 0; i < 5; i++) {
            draw_vm_tile(fb, 24 + i * 88, sy + 30, 80, 68, vl[i], i == vi);
        }

        draw_vm_row_h(fb, sy + 114, 74, false, 3, false,
                      en ? "System UI Sounds" : "系统提示音",
                      en ? "Key clicks & navigation cues" : "按键确认与交互反馈音效", VM_C_SUB,
                      false, cfg->ui_sounds_on ? 1 : 0);
        draw_vm_row_h(fb, sy + 196, 74, false, 11, false,
                      en ? "Flip Facedown to Mute" : "翻转扣屏静音",
                      en ? "Silence alarms when flipped" : "扣放桌面即时静音提醒", VM_C_SUB,
                      false, cfg->flip_mute_on ? 1 : 0);
        draw_vm_row_h(fb, sy + 278, 74, false, 12, false,
                      en ? "Night Do Not Disturb" : "夜间勿扰 (23–08)",
                      en ? "Mute chimes while sleeping" : "夜间静默非紧急提醒", VM_C_SUB,
                      false, cfg->dnd_enabled ? 1 : 0);

    } else if (ui->page == MP_SET_PAGE_LANGUAGE) {
        /* Exact Vibe Mode language.png: two 432x84 r=18 buttons + divider + orange accent note */
        int y0 = sy + 12;
        int y1 = sy + 112;
        mp_gfx_fill_round_rect(fb, 24, y0, 432, 84, 18, en ? VM_C_TEXT : VM_C_TILE);
        mp_font_draw_aligned(fb, MP_FONT_LG, 24, y0 + 26, 432, MP_ALIGN_CENTER,
                             "English", en ? VM_C_BG : VM_C_TEXT, 255);
        mp_gfx_fill_round_rect(fb, 24, y1, 432, 84, 18, !en ? VM_C_TEXT : VM_C_TILE);
        mp_font_draw_aligned(fb, MP_FONT_LG, 24, y1 + 26, 432, MP_ALIGN_CENTER,
                             "简体中文", !en ? VM_C_BG : VM_C_TEXT, 255);

        mp_gfx_fill_rect(fb, 28, sy + 224, 424, 1, VM_C_BORDER);
        mp_gfx_fill_round_rect(fb, 28, sy + 250, 4, 52, 2, VM_C_ACCENT);
        mp_font_draw_wrapped(fb, MP_FONT_SM, 48, sy + 248, 404, 2,
                             en ? "Changes apply immediately to system menus and supported apps."
                                : "语言切换后立即生效，适用于系统菜单和支持的应用。",
                             VM_C_SUB, 255);

    } else if (ui->page == MP_SET_PAGE_TIMEZONE) {
        bool is_auto = mp_tz_is_auto(cfg);
        mp_tz_net_state_t tz_st = mp_tz_net_state();
        bool busy = (tz_st == MP_TZ_NET_BUSY);
        char auto_sub[64];
        uint16_t auto_col = VM_C_SUB;
        if (busy) {
            snprintf(auto_sub, sizeof(auto_sub), "%s", en ? "Detecting via IP..." : "正在通过 IP 定位...");
            auto_col = VM_C_ACCENT;
        } else if (is_auto && tz_st == MP_TZ_NET_ERR) {
            snprintf(auto_sub, sizeof(auto_sub), "%s", en ? "Lookup failed · Tap to retry" : "定位失败 · 点击下方重试");
            auto_col = VM_C_DANGER_TEXT;
        } else if (is_auto) {
            mp_tz_short_label(cfg, s->epoch_s, en, auto_sub, sizeof(auto_sub));
            if (mp_tz_is_detected(cfg)) auto_col = VM_C_OK;
        } else {
            snprintf(auto_sub, sizeof(auto_sub), "%s", en ? "Off · Manual selection" : "已关闭 · 当前为手动时区");
        }
        draw_vm_row_h(fb, sy + 4, 80, false, 24, false,
                      en ? "Auto (via IP)" : "自动定位时区",
                      auto_sub, auto_col, false, is_auto ? 1 : 0);

        const char *btn_lbl = busy ? (en ? "Detecting..." : "正在检测...")
                            : !s->wifi_online ? (en ? "Connect Wi-Fi to detect" : "联网后可按 IP 检测")
                            : (en ? "Detect via IP now" : "立即按 IP 检测时区");
        draw_vm_btn(fb, sy + 94, 54, btn_lbl, false);

        char off_now[16], cur_right[36];
        mp_tz_format_offset(mp_tz_current_offset_min(cfg, s->epoch_s), off_now, sizeof(off_now));
        snprintf(cur_right, sizeof(cur_right), "%02u:%02u · %s",
                 (unsigned)(s->hour % 24u), (unsigned)(s->minute % 60u), off_now);
        draw_vm_section(fb, sy + 162, en ? "Select time zone" : "选择时区", cur_right);

        uint8_t cur_idx = mp_tz_get_index(cfg);
        unsigned count = mp_tz_count();
        for (unsigned pos = 0u; pos < count; ++pos) {
            int ry = sy + VM_TZ_LIST_TOP + (int)pos * VM_TZ_ROW_STEP;
            if (ry + VM_TZ_ROW_H < VM_VIEW_TOP || ry > VM_VIEW_BOTTOM) continue;
            uint8_t zi = mp_tz_display_index(pos);
            const mp_tz_entry_t *e = mp_tz_get(zi);
            if (!e) continue;
            bool sel = (zi == cur_idx);
            bool pressed = (ui->pressed_idx == (int16_t)pos);
            uint16_t bg = sel ? VM_C_ACCENT_LOW : (pressed ? VM_C_CARD_PRESS : VM_C_CARD);
            mp_gfx_fill_round_rect(fb, 16, ry, 448, VM_TZ_ROW_H, 16, bg);
            if (sel) {
                mp_gfx_stroke_round_rect(fb, 16, ry, 448, VM_TZ_ROW_H, 16, 1, VM_C_ACCENT, 255);
            } else {
                mp_gfx_stroke_round_rect(fb, 16, ry, 448, VM_TZ_ROW_H, 16, 1, VM_C_BORDER, MP_BORDER_CARD_A);
            }
            mp_font_draw_aligned(fb, MP_FONT_BODY, 34, ry + 10, 244, MP_ALIGN_LEFT,
                                 en ? e->en : e->zh, VM_C_TEXT, 255);
            char zsub[56];
            if (e->has_dst) {
                snprintf(zsub, sizeof(zsub), "%s · %s", e->iana, en ? "DST" : "夏令时");
            } else {
                snprintf(zsub, sizeof(zsub), "%s", e->iana);
            }
            mp_font_draw_aligned(fb, MP_FONT_SM, 34, ry + 39, 244, MP_ALIGN_LEFT,
                                 zsub, sel ? VM_C_TEXT : VM_C_SUB, 255);
            char zoff[16];
            mp_tz_format_offset(sel ? mp_tz_current_offset_min(cfg, s->epoch_s) : (int)e->std_off_min,
                                zoff, sizeof(zoff));
            mp_font_draw_aligned(fb, MP_FONT_BODY, 280, ry + 21, 146, MP_ALIGN_RIGHT,
                                 zoff, sel ? VM_C_ACCENT : VM_C_SUB, 255);
            if (sel) {
                mp_gfx_fill_circle(fb, 442.0f, (float)(ry + VM_TZ_ROW_H / 2), 6.0f, VM_C_ACCENT, 255);
            }
        }

    } else if (ui->page == MP_SET_PAGE_HARDWARE) {
        char bat_v[40], imu_v[40], mag_v[40], left_v[36], right_v[36];
        const char *link = s->usb_connected ? (en ? "USB data" : "USB 已连接") :
            s->usb_suspended && s->charging ? (en ? "USB suspended" : "USB 已挂起") :
            ctx->owner && ctx->owner->usb_power_only ? (en ? "Power only" : "仅供电") :
            !s->battery_valid ? "--" : s->charging ? (en ? "External power" : "外接电源") :
            (en ? "On battery" : "电池供电");
        if (s->battery_valid) snprintf(bat_v, sizeof(bat_v), "%u%% · %s", (unsigned)s->battery_pct, link);
        else snprintf(bat_v, sizeof(bat_v), "%s", link);
        int p10 = (int)(s->pitch_deg * 10.0f);
        int r10 = (int)(s->roll_deg * 10.0f);
        int f10 = (int)(s->mag_field_ut * 10.0f);
        if (f10 < 0) f10 = -f10;
        if (s->imu_valid) {
            snprintf(imu_v, sizeof(imu_v), "P %c%d.%d° · R %c%d.%d°",
                     p10 < 0 ? '-' : '+', abs(p10) / 10, abs(p10) % 10,
                     r10 < 0 ? '-' : '+', abs(r10) / 10, abs(r10) % 10);
        } else {
            snprintf(imu_v, sizeof(imu_v), "--");
        }
        if (s->mag_valid) {
            snprintf(mag_v, sizeof(mag_v), "%d° · %d.%d uT",
                     (int)s->mag_heading_deg, f10 / 10, f10 % 10);
        } else {
            snprintf(mag_v, sizeof(mag_v), "--");
        }
        if (s->camera_ready) {
            snprintf(left_v, sizeof(left_v), "%s · %s", subboard_short(s->slot_left, en),
                     s->camera_front_facing ? (en ? "Selfie" : "自拍") : (en ? "Rear" : "后置"));
        } else {
            snprintf(left_v, sizeof(left_v), "%s", subboard_short(s->slot_left, en));
        }
        if (s->camera_wrong_slot) {
            snprintf(right_v, sizeof(right_v), "%s", en ? "Camera (use LEFT)" : "相机(请插左侧)");
        } else if (s->interact_ready) {
            snprintf(right_v, sizeof(right_v), "%s · %u lux", subboard_short(s->slot_right, en), (unsigned)s->interact_lux);
        } else {
            snprintf(right_v, sizeof(right_v), "%s", subboard_short(s->slot_right, en));
        }

        mp_transfer_status_t ts;
        mp_hw_transfer_get_status(&ts);
        char nand_v[44];
        if (ts.nand_mounted && ts.nand_total_kb > 0u) {
            uint32_t used_mb10 = (ts.nand_used_kb * 10u) / 1024u;
            uint32_t tot_mb = (ts.nand_total_kb + 512u) / 1024u;
            snprintf(nand_v, sizeof(nand_v),
                     en ? "%u.%u/%uMB · %uP %uE" : "%u.%u/%uMB · 图%u 录%u",
                     (unsigned)(used_mb10 / 10u), (unsigned)(used_mb10 % 10u),
                     (unsigned)tot_mb, (unsigned)ts.photo_count, (unsigned)ts.echo_count);
        } else {
            snprintf(nand_v, sizeof(nand_v), "%s", en ? "Not mounted" : "未挂载");
        }

        char rot_v[32];
        snprintf(rot_v, sizeof(rot_v), "%u° · %s",
                 (unsigned)((s->screen_rot & 3u) * 90u),
                 cfg->auto_rotate_on ? (en ? "Auto" : "自动随动") : (en ? "Locked" : "手动锁定"));

        const vm_kv_t rows[7] = {
            { en ? "Battery"    : "电池 BQ27220", bat_v,   s->charging ? VM_C_OK : VM_C_TEXT },
            { en ? "IMU"        : "姿态 BMI270",  imu_v,   VM_C_TEXT },
            { en ? "Rotation"   : "屏幕方向",     rot_v,   VM_C_TEXT },
            { en ? "Magnetom."  : "磁力 BMM150",  mag_v,   s->mag_valid ? VM_C_TEXT : VM_C_SUB },
            { en ? "Left Slot"  : "左侧扩展槽",   left_v,  s->camera_ready ? VM_C_OK : VM_C_SUB },
            { en ? "Right Slot" : "右侧扩展槽",   right_v, s->camera_wrong_slot ? MP_C_ORANGE : (s->interact_ready ? VM_C_OK : VM_C_SUB) },
            { en ? "NAND Flash" : "存储 NAND",    nand_v,  ts.nand_mounted ? VM_C_OK : VM_C_SUB },
        };
        draw_vm_kv_card(fb, sy + 6, rows, 7);
        char test[56];
        snprintf(test, sizeof(test), en ? "Test haptics · %u ticks" : "测试震动 · 已请求 %u 次短振",
                 (unsigned)(ctx->owner ? ctx->owner->feedback_count : 0));
        draw_vm_btn(fb, sy + 410, 56, test, false);

    } else if (ui->page == MP_SET_PAGE_HELP) {
        draw_vm_row(fb, sy, false, 18, false, en ? "User guide" : "用户指南",
                    en ? "Setup & first steps" : "上手与使用方法", VM_C_SUB, true, -1);
        draw_vm_row(fb, sy + 88, false, 19, false, en ? "FAQ" : "常见问题",
                    en ? "Troubleshooting" : "常见问题与故障排查", VM_C_SUB, true, -1);
        draw_vm_row(fb, sy + 176, false, 15, false, en ? "Contact us" : "联系我们",
                    en ? "Discord community" : "加入用户社区", VM_C_SUB, true, -1);
        draw_vm_btn(fb, sy + 272, 76, en ? "Switch IDEA" : "切换 IDEA", true);
        const vm_kv_t rows[] = {
            {en ? "Swipe left" : "向左滑动", en ? "Apps" : "应用列表", VM_C_TEXT},
            {en ? "Swipe down" : "顶部下拉", en ? "Control Center" : "控制中心", VM_C_TEXT},
            {en ? "Swipe up" : "底部上滑", en ? "Exit · hold for apps" : "回原页，停留看后台", VM_C_TEXT},
            {en ? "AI key" : "AI 键", en ? "Back · hold for voice" : "返回，长按唤醒小智", VM_C_TEXT},
            {en ? "BOOT key" : "BOOT 键", en ? "Hold for settings" : "长按打开设置", VM_C_TEXT},
            {en ? "Watch" : "首页表盘", en ? "Hold to change dial" : "长按切换表盘", VM_C_TEXT}
        };
        draw_vm_kv_card(fb, sy + 362, rows, 6);
        draw_vm_btn(fb, sy + 710, 62, en ? "Wi-Fi" : "无线网络", false);
    } else if (ui->page == MP_SET_PAGE_GUIDE) {
        mp_font_draw_aligned(fb, MP_FONT_SM, 20, 104, 440, MP_ALIGN_CENTER,
            en ? "Scan with your phone" : "使用手机扫码查看", VM_C_SUB, 255);
        int qr = ui->topic == 0 ? MP_VI_QR_GUIDE_EN : ui->topic == 1 ? MP_VI_QR_FAQ_EN : MP_VI_QR_CONTACT_EN;
        mp_gfx_fill_round_rect(fb, 96, 142, 288, 288, 16, MP_C_WHITE);
        if (!mp_vibe_icon(fb, (mp_vibe_icon_t)(qr + !en), 240, 286))
            mp_font_draw_aligned(fb, MP_FONT_SM, 96, 272, 288, MP_ALIGN_CENTER, "mosaico.ai", VM_C_BG, 255);
    } else if (ui->page == MP_SET_PAGE_ABOUT) {
        char sha[13], mac[18], storage[40], apps[16];
        mp_vibe_identity(sha, mac);
        mp_transfer_status_t ts;
        mp_hw_transfer_get_status(&ts);
        if (ts.nand_mounted && ts.nand_total_kb)
            snprintf(storage, sizeof(storage), "%u / %u MB", (unsigned)(ts.nand_used_kb / 1024),
                     (unsigned)(ts.nand_total_kb / 1024));
        else snprintf(storage, sizeof(storage), "%s", en ? "Not mounted" : "未挂载");
        unsigned count = 0;
        for (int i = 0; i < MP_APP_LIMIT; ++i) if (mp_app_get(i)) count++;
        snprintf(apps, sizeof(apps), "%u", count);
        const vm_kv_t rows[] = {
            {en ? "Firmware" : "固件版本", mosaico_product_manifest_contract.product_version, VM_C_TEXT},
            {"ELF SHA", sha, VM_C_TEXT},
            {en ? "Device" : "设备", "Mosaico Pocket", VM_C_TEXT},
            {"MAC", mac, VM_C_TEXT},
            {en ? "Storage" : "存储", storage, VM_C_TEXT},
        };
        draw_vm_kv_card_h(fb, sy, rows, 5, 44);
        draw_vm_row(fb, sy + 232, false, 22, false, en ? "Update Vibe Mode" : "更新 Vibe Mode",
                    en ? "Check in Vibe Mode" : "进入 Vibe Mode 检查更新", VM_C_SUB, true, -1);
        draw_vm_row(fb, sy + 320, false, 21, false, en ? "Open-source licenses" : "开源许可",
                    en ? "Components & fonts" : "软件组件与字体", VM_C_SUB, true, -1);
        draw_vm_row(fb, sy + 408, false, 23, false, en ? "Format storage" : "格式化存储",
                    en ? "Requires Vibe Mode" : "需在 Vibe Mode 中另行确认", VM_C_DANGER_TEXT, true, -1);
        const vm_kv_t details[] = {
            {en ? "Chip" : "主控芯片", "ESP32-S31", VM_C_TEXT},
            {en ? "Display" : "显示屏幕", "480×480 AMOLED", VM_C_TEXT},
            {en ? "Built-in apps" : "内置应用", apps, VM_C_TEXT},
        };
        draw_vm_kv_card_h(fb, sy + 504, details, 3, 50);
    } else if (ui->page == MP_SET_PAGE_LICENSES) {
        static const char *const credits[][2] = {
            {"Mosaico Pocket", "Apache License 2.0"},
            {"ESP-IDF · ESP-Iris", "Apache License 2.0"},
            {"ESP-GSP · esp_video", "Espressif Modified MIT"},
            {"esp-sr · esp_audio_codec", "Espressif MIT"},
            {"ESP-Mosaico BSP", "Apache License 2.0"},
            {"FreeType", "FreeType License (FTL) / GPLv2"},
            {"LittleFS · Dhara", "MIT / BSD-3-Clause / ISC"},
            {"Inter · Archivo · Noto", "SIL Open Font License 1.1"},
            {"Zodiac · Source Han SC", "SIL Open Font License 1.1"},
            {"DejaVu Sans · NASA", "Bitstream Vera · Public Domain"},
        };
        for (int i = 0; i < (int)(sizeof(credits) / sizeof(credits[0])); ++i)
            draw_vm_row(fb, sy + i * 92, false, 21, false, credits[i][0], credits[i][1], VM_C_SUB, false, -1);
    } else if (ui->page == MP_SET_PAGE_IDEAS) {
        mp_transfer_status_t ts;
        mp_hw_transfer_get_status(&ts);
        char storage[48];
        if (ts.nand_mounted && ts.nand_total_kb)
            snprintf(storage, sizeof(storage), "%u / %u MB", (unsigned)(ts.nand_used_kb / 1024),
                     (unsigned)(ts.nand_total_kb / 1024));
        else snprintf(storage, sizeof(storage), "%s", en ? "Not mounted" : "未挂载");
        const vm_kv_t rows[] = {
            {en ? "NAND used" : "已用存储", storage, VM_C_TEXT},
            {en ? "Manager" : "管理方式", "Vibe Mode", VM_C_TEXT},
        };
        draw_vm_kv_card(fb, sy, rows, 2);
        draw_vm_row(fb, sy + 128, false, 16, false, en ? "Confirm launch" : "启动前确认",
                    !ui->info_loaded ? (ui->waiting ? "..." : en ? "Retry" : "点击重试") :
                    (en ? "IDEAs in Vibe Mode" : "在 Vibe Mode 中启动 IDEA"),
                    VM_C_SUB, false, ui->info_loaded ? ui->info.prompt : -1);
        draw_vm_accent_btn(fb, sy + 232, 74, en ? "Manage IDEAs" : "管理 IDEA");
        mp_font_draw_aligned(fb, MP_FONT_SM, 24, sy + 320, 432, MP_ALIGN_CENTER,
                             en ? "Install, update or remove in Vibe Mode" : "在 Vibe Mode 中安装、更新或删除", VM_C_SUB, 255);
    } else if (ui->page == MP_SET_PAGE_VIBE) {
        mp_vibe_icon(fb, MP_VI_IDEAS, 240, 134);
        mp_font_draw_wrapped(fb, MP_FONT_BODY, 32, 186, 416, 4,
            ui->topic == 3 ?
                (en ? "Restart into Vibe Mode only. Formatting there erases all IDEAs and files and requires separate confirmation."
                    : "此处仅重启进入 Vibe Mode。格式化将清除全部 IDEA 和文件，需要在关于本机中另行确认。") :
                (en ? "Save your work before restarting. Open Settings in Vibe Mode to manage IDEAs or check for updates."
                    : "请先保存当前进度。重启进入 Vibe Mode 后，可在设置中管理 IDEA 或检查更新。"), VM_C_TEXT, 255);
        draw_vm_tile(fb, 24, 354, 196, 84, en ? "Cancel" : "取消", false);
        draw_vm_tile(fb, 232, 354, 224, 84, ui->waiting ? "..." : en ? "Restart" : "确认重启", true);
    } else if (ui->page == MP_SET_PAGE_PRIVACY) {
        if (ui->pin_step == 0u) {
            bool pin_on = mp_privacy_pin_on(cfg);
            bool hide_loc = mp_privacy_hide_location(cfg);
            bool lob = mp_privacy_lock_on_boot(cfg);
            int y0 = VM_VIEW_TOP + 8;
            draw_vm_row(fb, y0, false, 5, false, en ? "Hide Location" : "位置隐私（隐藏城市）",
                        hide_loc ? (en ? "Badge & Radio hidden" : "工牌与电台隐藏城市")
                                 : (en ? "Share coarse city" : "允许显示粗略城市"),
                        hide_loc ? MP_C_ORANGE : MP_C_TEXT_SEC, false, hide_loc ? 1 : 0);
            draw_vm_row(fb, y0 + 92, false, 5, false, en ? "Screen PIN Lock" : "4 位锁屏密码",
                        pin_on ? (en ? "Tap to disable PIN" : "已开启，点按关闭")
                               : (en ? "Protect wake from AOD" : "息屏唤醒需输入密码"),
                        pin_on ? MP_C_ORANGE : MP_C_TEXT_SEC, true, pin_on ? 1 : 0);
            if (pin_on) {
                draw_vm_row(fb, y0 + 184, false, 5, false, en ? "Lock on Boot" : "开机自动锁定",
                            lob ? (en ? "Enabled" : "已开启") : (en ? "Disabled" : "已关闭"),
                            lob ? MP_C_ORANGE : MP_C_TEXT_SEC, false, lob ? 1 : 0);
            }
            mp_font_draw_wrapped(fb, MP_FONT_SM, 24, y0 + (pin_on ? 278 : 196), 432, 2,
                                 en ? "USB debug & Vibe Mode reset always remain available."
                                    : "提示：忘记密码可通过 Vibe Mode 重置设置恢复。",
                                 MP_C_TEXT_SEC, 255);
        } else {
            const char *pt = ui->pin_step == 2u ? (en ? "Enter new 4-digit PIN" : "输入新 4 位密码")
                           : ui->pin_step == 3u ? (en ? "Confirm new PIN" : "再次输入确认")
                           : (en ? "Enter current PIN" : "输入当前密码");
            mp_font_draw_aligned(fb, MP_FONT_BODY, 24, VM_VIEW_TOP + 6, 432, MP_ALIGN_CENTER, pt, VM_C_TEXT, 255);
            for (int i = 0; i < 4; ++i) {
                int dx = 186 + i * 36;
                if (i < (int)ui->pin_len) mp_gfx_fill_circle(fb, (float)dx, (float)(VM_VIEW_TOP + 54), 9.0f, MP_C_ORANGE, 255);
                else mp_gfx_stroke_circle(fb, (float)dx, (float)(VM_VIEW_TOP + 54), 9.0f, 2.0f, MP_C_GRAY4, 255);
            }
            for (int r = 0; r < 4; ++r) {
                for (int c = 0; c < 3; ++c) {
                    int kx = 72 + c * 116, ky = VM_VIEW_TOP + 82 + r * 66;
                    int k = (r < 3) ? (r * 3 + c + 1) : (c == 0 ? -2 : (c == 1 ? 0 : -3));
                    mp_gfx_fill_round_rect(fb, kx, ky, 104, 56, 14, VM_C_TILE);
                    char lbl[4];
                    if (k >= 0) snprintf(lbl, sizeof(lbl), "%d", k);
                    else if (k == -2) snprintf(lbl, sizeof(lbl), "C");
                    else snprintf(lbl, sizeof(lbl), "<");
                    int lh = mp_font_line_height(MP_FONT_LG);
                    mp_font_draw_aligned(fb, MP_FONT_LG, kx, ky + (56 - lh) / 2, 104, MP_ALIGN_CENTER, lbl, VM_C_TEXT, 255);
                }
            }
        }
    } else if (ui->page == MP_SET_PAGE_SHARED || ui->page == MP_SET_PAGE_DETAIL ||
               ui->page == MP_SET_PAGE_DELETE || ui->page == MP_SET_PAGE_EDIT) {
        mp_shared_render(ctx, ui, fb);
    } else if (hold_page(ui)) {
        bool factory = ui->page == MP_SET_PAGE_RESET;
        uint8_t mode = factory ? ui->reset_mode : (uint8_t)MP_RESET_SYSTEM_ONLY;
        if (factory) {
            unsigned photos = 0u, echos = 0u;
            bool mounting = false;
            reset_media_counts(&photos, &echos, &mounting);
            uint16_t mode_col = mode == MP_RESET_ALL ? VM_C_DANGER_TEXT :
                                mode == MP_RESET_WITH_PHOTOS ? MP_C_WARN : VM_C_TEXT;
            uint16_t pill_bg  = mode == MP_RESET_ALL ? VM_C_DANGER_BG : VM_C_TILE;
            uint16_t pill_bd  = mode == MP_RESET_ALL ? VM_C_DANGER_BD :
                                mode == MP_RESET_WITH_PHOTOS ? VM_C_WARN_BD : VM_C_BORDER;
            mp_gfx_fill_round_rect(fb, 16, 102, 448, 48, 16, pill_bg);
            mp_gfx_stroke_round_rect(fb, 16, 102, 448, 48, 16, 1, pill_bd, 255);
            int sm_lh = mp_font_line_height(MP_FONT_SM);
            int body_lh = mp_font_line_height(MP_FONT_BODY);
            mp_font_draw_ellipsized(fb, MP_FONT_BODY, 34, 102 + (48 - body_lh) / 2, 300,
                                    MP_ALIGN_LEFT, reset_mode_label(mode, en), mode_col);
            mp_font_draw_aligned(fb, MP_FONT_SM, 336, 102 + (48 - sm_lh) / 2, 84,
                                 MP_ALIGN_RIGHT, en ? "Change" : "更换", VM_C_SUB, 255);
            mp_vibe_icon(fb, MP_VI_NEXT, 438, 126);

            char media_val[64];
            uint16_t media_col = VM_C_OK;
            if (mounting) {
                snprintf(media_val, sizeof(media_val), "%s",
                         mode == MP_RESET_SYSTEM_ONLY ? (en ? "Keep (loading)" : "保留（读取中）") :
                         mode == MP_RESET_WITH_PHOTOS ? (en ? "Erase photos, keep audio" : "删图片 · 留音频") :
                                                        (en ? "Erase all media" : "全部删除"));
                if (mode == MP_RESET_WITH_PHOTOS) media_col = MP_C_WARN;
                else if (mode == MP_RESET_ALL) media_col = VM_C_DANGER_TEXT;
            } else if (mode == MP_RESET_ALL) {
                snprintf(media_val, sizeof(media_val),
                         en ? "Erase all (%uP · %uA)" : "全删（%u 图 · %u 录）", photos, echos);
                media_col = VM_C_DANGER_TEXT;
            } else if (mode == MP_RESET_WITH_PHOTOS) {
                snprintf(media_val, sizeof(media_val),
                         en ? "Erase %uP · keep %uA" : "删 %u 图 · 留 %u 录", photos, echos);
                media_col = MP_C_WARN;
            } else {
                snprintf(media_val, sizeof(media_val),
                         en ? "Keep (%uP · %uA)" : "保留（%u 图 · %u 录）", photos, echos);
            }
            const vm_kv_t rows[] = {
                {en ? "IDEAs & ID" : "IDEA 与身份", en ? "Kept on device" : "保留在本机", VM_C_OK},
                {en ? "Photos & audio" : "图片与音频", media_val, media_col},
                {en ? "Wi-Fi & shared" : "网络与共享", en ? "Forget & clear keys" : "清除网络与共享字段", VM_C_DANGER_TEXT},
                {en ? "Local data" : "本地数据",
                 mode == MP_RESET_ALL ? (en ? "All IDEA configs & data" : "清空全部应用配置与记录") :
                                        (en ? "Keep alarms & data" : "保留闹钟与记录"),
                 mode == MP_RESET_ALL ? VM_C_DANGER_TEXT : VM_C_OK},
            };
            draw_vm_kv_card_h(fb, 160, rows, 4, 38);
            mp_font_draw_aligned(fb, MP_FONT_SM, 24, 320, 432, MP_ALIGN_CENTER,
                en ? "Restarts to Vibe Mode · release to cancel" : "完成后重启进入 Vibe Mode · 松手取消",
                VM_C_SUB, 255);
        } else {
            mp_font_draw(fb, MP_FONT_SM, 24, 95,
                en ? "Resets local Pocket data" : "清除 Pocket 的本机数据", VM_C_TEXT, 255);
            const vm_kv_t rows[] = {
                {en ? "IDEAs & files" : "应用与文件", en ? "Kept on device" : "保留，含照片和录音", VM_C_OK},
                {"Wi-Fi", en ? "Keep" : "保留", VM_C_OK},
                {en ? "Shared Info" : "共享信息", en ? "Keep" : "保留", VM_C_OK},
                {en ? "Clear" : "清除", en ? "Alarms, records, layout" : "闹钟、应用记录、桌面布局", VM_C_DANGER_TEXT},
            };
            draw_vm_kv_card_h(fb, 124, rows, 4, 43);
            mp_font_draw_aligned(fb, MP_FONT_SM, 24, 308, 432, MP_ALIGN_CENTER,
                en ? "Release early to cancel" : "提前松手或移出按钮即可取消", VM_C_SUB, 255);
        }
        mp_gfx_fill_round_rect(fb, 24, 348, 432, 96, 24, VM_C_TILE);
        if (ui->reset_holding) {
            int fill = (int)(432u * ui->reset_hold_ms / VM_RESET_HOLD_MS);
            if (fill >= 4) mp_gfx_fill_round_rect(fb, 24, 348, fill, 96, fill < 48 ? fill / 2 : 24, VM_C_DANGER_FILL);
        }
        mp_gfx_stroke_round_rect(fb, 24, 348, 432, 96, 24, 2, VM_C_DANGER_TEXT, 255);
        char label[64];
        if (ui->reset_holding)
            snprintf(label, sizeof(label), en ? "Keep holding · %us" : "继续按住 · %u 秒",
                     (unsigned)(3u - ui->reset_hold_ms / 1000u));
        else if (ui->reset_armed)
            snprintf(label, sizeof(label), "%s",
                     (factory && mode != MP_RESET_SYSTEM_ONLY) ?
                         (en ? "Erasing & resetting..." : "正在清理并重置...") :
                         (en ? "Resetting..." : "正在重置..."));
        else if (factory && mode == MP_RESET_ALL)
            snprintf(label, sizeof(label), "%s", en ? "Hold 3s to erase all" : "按住 3 秒清理全部信息");
        else if (factory && mode == MP_RESET_WITH_PHOTOS)
            snprintf(label, sizeof(label), "%s", en ? "Hold 3s · erase photos" : "按住 3 秒清理图片并重置");
        else
            snprintf(label, sizeof(label), "%s", en ? "Hold 3s to reset" : "按住 3 秒重置");
        mp_font_draw_aligned(fb, MP_FONT_BODY, 24, 380, 432, MP_ALIGN_CENTER, label,
                             ui->reset_holding ? VM_C_TEXT : VM_C_DANGER_TEXT, 255);
    }

    if (list) {
        mp_gfx_fill_rect(fb, 0, gap, MP_LCD_W, VM_VIEW_BOTTOM - gap, VM_C_BG);
        if (reuse) mp_gfx_fill_rect(fb, 468, VM_VIEW_TOP, 4, VM_VIEW_H, VM_C_BG);
        fb->clip = clip;
        mp_canvas_mark_dirty(fb, 0, VM_VIEW_TOP, MP_LCD_W, VM_VIEW_H);
    }
    /* Smooth 28px bottom OLED fade gradient when more content scrolls below */
    if ((int)ui->scroll_y < max_scroll_for_page(ctx, ui->page)) {
        for (int fy = 0; fy < 28; fy++) {
            mp_gfx_hline(fb, 0, VM_VIEW_BOTTOM - 28 + fy, MP_LCD_W, VM_C_BG,
                         (uint8_t)((fy * 255) / 27));
        }
    }

    /* Crisp bottom mask inside R60 + solid top header + slim Vibe scrollbar */
    if (!reuse) mp_gfx_fill_rect(fb, 0, VM_VIEW_BOTTOM, MP_LCD_W, MP_LCD_H - VM_VIEW_BOTTOM, VM_C_BG);

    const char *hdr = en ? "Settings" : "系统设置";
    switch (ui->page) {
    case MP_SET_PAGE_NOTIFICATIONS: hdr = en ? "Notifications" : "通知与提醒"; break;
    case MP_SET_PAGE_WIFI:     hdr = en ? "Wi-Fi" : "无线网络"; break;
    case MP_SET_PAGE_WIFI_PWD: hdr = ui->wifi_target_ssid[0] ? ui->wifi_target_ssid : (en ? "Enter password" : "输入密码"); break;
    case MP_SET_PAGE_XIAOZHI:  hdr = en ? "AI XiaoZhi" : "AI 小智"; break;
    case MP_SET_PAGE_DISPLAY:  hdr = en ? "Display & Haptics" : "显示与触感"; break;
    case MP_SET_PAGE_SOUND:    hdr = en ? "Sound & DND" : "声音与勿扰"; break;
    case MP_SET_PAGE_LANGUAGE: hdr = en ? "Language" : "语言"; break;
    case MP_SET_PAGE_TIMEZONE: hdr = en ? "Time Zone" : "时区"; break;
    case MP_SET_PAGE_HARDWARE: hdr = en ? "Hardware" : "硬件与扩展槽"; break;
    case MP_SET_PAGE_ABOUT:    hdr = en ? "About" : "关于本机"; break;
    case MP_SET_PAGE_RESET: hdr = en ? "Factory Reset" : "恢复出厂设置"; break;
    case MP_SET_PAGE_PREFS: hdr = en ? "Reset Pocket" : "重置 Pocket"; break;
    case MP_SET_PAGE_PRIVACY: hdr = en ? "Privacy & Lock" : "隐私安全"; break;
    case MP_SET_PAGE_SHARED: case MP_SET_PAGE_DETAIL: hdr = en ? "Shared Info" : "共享信息"; break;
    case MP_SET_PAGE_EDIT: hdr = en ? "Edit shared key" : "编辑共享信息"; break;
    case MP_SET_PAGE_DELETE: hdr = en ? "Delete key" : "删除字段"; break;
    case MP_SET_PAGE_IDEAS: hdr = "IDEAs"; break;
    case MP_SET_PAGE_HELP: hdr = en ? "Help" : "帮助"; break;
    case MP_SET_PAGE_LICENSES: hdr = en ? "Licenses" : "开源许可"; break;
    case MP_SET_PAGE_GUIDE: hdr = ui->topic == 0 ? (en ? "User guide" : "用户指南") :
        ui->topic == 1 ? (en ? "FAQ" : "常见问题") : (en ? "Contact us" : "联系我们"); break;
    case MP_SET_PAGE_VIBE: hdr = "Vibe Mode"; break;
    default: break;
    }
    if (!reuse) draw_vm_header(fb, hdr,
                               ui->page == MP_SET_PAGE_WIFI || ui->page == MP_SET_PAGE_TIMEZONE,
                               ui->page == MP_SET_PAGE_WIFI ? ui->wifi_scanning
                                                            : (mp_tz_net_state() == MP_TZ_NET_BUSY));
    draw_vm_scrollbar(fb, ctx, ui->page, ui->scroll_y);

    if (reset_prompt_open(ui)) {
        unsigned photos = 0u, echos = 0u;
        bool mounting = false;
        reset_media_counts(&photos, &echos, &mounting);
        mp_gfx_dim_rect(fb, 0, 0, MP_LCD_W, MP_LCD_H, 200u);
        mp_gfx_fill_round_rect(fb, 28, 36, 424, 408, 28, VM_C_CARD);
        mp_gfx_stroke_round_rect(fb, 28, 36, 424, 408, 28, 1, VM_C_BORDER, MP_BORDER_FLOAT_A);
        mp_font_draw_aligned(fb, MP_FONT_BODY, 44, 54, 392, MP_ALIGN_CENTER,
                             en ? "Erase photos too?" : "是否同时清理图片？", VM_C_TEXT, 255);
        mp_font_draw_aligned(fb, MP_FONT_SM, 44, 86, 392, MP_ALIGN_CENTER,
                             en ? "You will still hold 3s to confirm" : "选择后仍需长按 3 秒确认",
                             VM_C_SUB, 255);
        char subs[3][72];
        if (mounting) {
            snprintf(subs[0], sizeof(subs[0]), "%s",
                     en ? "Keep photos, audio & local data" : "保留图片、音频与本地数据");
            snprintf(subs[1], sizeof(subs[1]), "%s",
                     en ? "Delete all photos, keep audio" : "删除全部图片，保留录音");
            snprintf(subs[2], sizeof(subs[2]), "%s",
                     en ? "Delete photos, audio & all data" : "清除图片、音频及全部本地数据");
        } else {
            snprintf(subs[0], sizeof(subs[0]),
                     en ? "Keep %u photos, %u audio & data" : "保留 %u 图 · %u 录音与数据",
                     photos, echos);
            snprintf(subs[1], sizeof(subs[1]),
                     en ? "Delete %u photos, keep %u audio" : "删除 %u 张图片，留 %u 条录音",
                     photos, echos);
            if (photos > 0u || echos > 0u) {
                snprintf(subs[2], sizeof(subs[2]),
                         en ? "Delete %uP, %uA & all local data" : "删 %u 图 · %u 录音及全部本地数据",
                         photos, echos);
            } else {
                snprintf(subs[2], sizeof(subs[2]), "%s",
                         en ? "Delete photos, audio & all data" : "清除图片、音频及全部本地数据");
            }
        }
        int body_lh = mp_font_line_height(MP_FONT_BODY);
        for (int i = 0; i < 3; ++i) {
            int oy = reset_prompt_opt_y(i);
            bool pressed = ui->pressed_idx == i;
            bool selected = !ui->reset_prompt_from_root && ui->reset_mode == (uint8_t)i;
            uint16_t bg = (i == 2) ? VM_C_DANGER_BG : VM_C_TILE;
            if (pressed) bg = (i == 2) ? mp_rgb565_rgb(0x3B, 0x1F, 0x20) : VM_C_BORDER;
            uint16_t bd = (i == 2) ? (selected ? VM_C_DANGER_TEXT : VM_C_DANGER_BD) :
                          (i == 1) ? (selected ? MP_C_WARN : VM_C_WARN_BD) :
                                     (selected ? VM_C_TEXT : VM_C_BORDER);
            uint16_t fg = (i == 2) ? VM_C_DANGER_TEXT : (i == 1) ? MP_C_WARN : VM_C_TEXT;
            mp_gfx_fill_round_rect(fb, 44, oy, 392, 72, 18, bg);
            mp_gfx_stroke_round_rect(fb, 44, oy, 392, 72, 18, selected ? 2 : 1, bd, 255);
            mp_font_draw_ellipsized(fb, MP_FONT_BODY, 62, oy + 12, 330, MP_ALIGN_LEFT,
                                    reset_mode_label((uint8_t)i, en), fg);
            mp_font_draw_ellipsized(fb, MP_FONT_SM, 62, oy + 42, 330, MP_ALIGN_LEFT,
                                    subs[i], VM_C_SUB);
            mp_vibe_icon(fb, MP_VI_NEXT, 412, oy + 36);
        }
        bool cancel_p = ui->pressed_idx == 3;
        mp_gfx_fill_round_rect(fb, 44, 368, 392, 58, 18, cancel_p ? VM_C_BORDER : VM_C_TILE);
        mp_gfx_stroke_round_rect(fb, 44, 368, 392, 58, 18, 1, VM_C_BORDER, 255);
        mp_font_draw_aligned(fb, MP_FONT_BODY, 44, 368 + (58 - body_lh) / 2, 392, MP_ALIGN_CENTER,
                             en ? "Cancel" : "取消", VM_C_TEXT, 255);
    }

    /* Vibe Mode Forget Wi-Fi Confirmation Dialog */
    if (ui->page == MP_SET_PAGE_WIFI && ui->wifi_forget_prompt) {
        mp_gfx_fill_rect_a(fb, 0, 0, MP_LCD_W, MP_LCD_H, MP_C_BG, 210);
        mp_gfx_fill_round_rect(fb, 32, 118, 416, 244, 24, VM_C_CARD);
        mp_gfx_stroke_round_rect(fb, 32, 118, 416, 244, 24, 1, VM_C_BORDER, 255);
        mp_font_draw_aligned(fb, MP_FONT_BODY, 52, 138, 376, MP_ALIGN_CENTER,
                             en ? "Forget this network?" : "忽略此 Wi-Fi 网络", VM_C_TEXT, 255);
        mp_font_draw_ellipsized(fb, MP_FONT_BODY, 52, 174, 376, MP_ALIGN_CENTER,
                                ui->wifi_forget_ssid, VM_C_ACCENT);
        bool is_active = s->wifi_online && s->wifi_ssid[0] &&
                         strcmp(s->wifi_ssid, ui->wifi_forget_ssid) == 0;
        char rem[MP_WIFI_REMEMBERED_MAX][33];
        int rem_n = (int)mp_hw_wifi_remembered_copy(rem, MP_WIFI_REMEMBERED_MAX);
        const char *note1;
        const char *note2;
        if (is_active && rem_n > 1) {
            note1 = en ? "Disconnects and clears this password" : "将断开连接并清除此网络密码";
            note2 = en ? "Other saved networks stay saved" : "其余已保存网络将自动保留";
        } else if (is_active) {
            note1 = en ? "Disconnects and clears saved password" : "将断开连接并清除已保存密码";
            note2 = en ? "Re-enter password next time" : "下次连接需重新输入";
        } else {
            note1 = en ? "Removes password from saved list" : "将从已保存列表清除此网络密码";
            note2 = en ? "Current Wi-Fi stays connected" : "不影响当前无线连接";
        }
        mp_font_draw_aligned(fb, MP_FONT_SM, 48, 214, 384, MP_ALIGN_CENTER, note1, VM_C_SUB, 255);
        mp_font_draw_aligned(fb, MP_FONT_SM, 48, 240, 384, MP_ALIGN_CENTER, note2, VM_C_SUB, 255);
        int blh = mp_font_line_height(MP_FONT_BODY);
        mp_gfx_fill_round_rect(fb, 52, 286, 180, 56, 16, VM_C_TILE);
        mp_gfx_stroke_round_rect(fb, 52, 286, 180, 56, 16, 1, VM_C_BORDER, 255);
        mp_font_draw_aligned(fb, MP_FONT_BODY, 52, 286 + (56 - blh) / 2, 180, MP_ALIGN_CENTER,
                             en ? "Cancel" : "取消", VM_C_TEXT, 255);
        mp_gfx_fill_round_rect(fb, 248, 286, 180, 56, 16, VM_C_DANGER_BG);
        mp_gfx_stroke_round_rect(fb, 248, 286, 180, 56, 16, 1, VM_C_DANGER_BD, 255);
        mp_font_draw_aligned(fb, MP_FONT_BODY, 248, 286 + (56 - blh) / 2, 180, MP_ALIGN_CENTER,
                             en ? "Forget" : "忽略", VM_C_DANGER_TEXT, 255);
    }
}

/* --- Pointer & Tap Routing --- */

/* Horizontal drags use the same five steps as taps. A vertical gesture
 * starting on a level row stays a scroll and leaves the value unchanged. */
static void apply_level(mp_ctx_t *ctx, bool brightness, int x)
{
    mp_store_t *cfg = ctx->store;
    int i = mp_clampi((x - 20) / 88, 0, 4);
    if (brightness) {
        if (mp_eco_on(cfg)) return;
        if (cfg->brightness_pct == k_bri_steps[i]) return;
        cfg->brightness_pct = k_bri_steps[i];
        if (ctx->set_brightness) ctx->set_brightness(ctx, cfg->brightness_pct);
    } else {
        if (cfg->volume_pct == k_vol_steps[i] && !!cfg->muted == (i == 0)) return;
        cfg->volume_pct = k_vol_steps[i];
        cfg->muted = i == 0;
        if (ctx->set_muted) ctx->set_muted(ctx, cfg->muted != 0);
        if (ctx->set_volume) ctx->set_volume(ctx, cfg->volume_pct);
    }
    mp_shell_feedback(ctx);
}

static void wifi_pwd_handle_action(mp_ctx_t *ctx, mp_settings_ui_t *ui, int action)
{
    bool en = ctx->store && ctx->store->lang_en != 0u;
    if (action == -1) {
        if (ctx->toast) ctx->toast(ctx, en ? "Password: 8-63 chars" : "密码至少 8 位");
        return;
    }
    if (action == 1) {
        char ssid_copy[33];
        snprintf(ssid_copy, sizeof(ssid_copy), "%s", ui->wifi_target_ssid);
        bool started = wifi_begin_connect(ctx, ui, ssid_copy, ui->draft);
        wifi_secure_clear(ui->draft, sizeof(ui->draft));
        mp_vibe_kbd_clear_press(ui);
        ui->keyboard = 0;
        ui->reveal = false;
        if (started) {
            ui->scroll_y = 0;
            ui->motion = (mp_scroll_t){0};
            ui->page = MP_SET_PAGE_WIFI;
        }
    }
}

static void handle_settings_tap(mp_ctx_t *ctx, mp_settings_ui_t *ui, int x, int y,
                                bool *out_close, bool *out_open_cc)
{
    (void)out_open_cc;
    mp_store_t *cfg = ctx->store;
    bool en = cfg->lang_en != 0;

    /* Reset-scope modal owns all touches while open (before header back circle). */
    if (reset_prompt_open(ui)) {
        int hit = reset_prompt_hit(x, y);
        int start_hit = reset_prompt_hit(ui->start_x, ui->start_y);
        if (hit >= 0 && hit <= 2 && hit == start_hit) {
            ui->reset_mode = (uint8_t)hit;
            ui->reset_prompt = false;
            ui->reset_prompt_from_root = false;
            ui->reset_holding = false;
            ui->reset_hold_ms = 0;
            mp_shell_feedback(ctx);
        } else if ((hit == 3 && start_hit == 3) ||
                   (!reset_prompt_inside(x, y) && !reset_prompt_inside(ui->start_x, ui->start_y))) {
            (void)mp_settings_back(ctx, ui);
        }
        return;
    }

    /* Vibe Mode Forget Wi-Fi confirmation modal owns all touches while open. */
    if (ui->page == MP_SET_PAGE_WIFI && ui->wifi_forget_prompt) {
        int hit = wifi_forget_modal_hit(x, y);
        int start_hit = wifi_forget_modal_hit(ui->start_x, ui->start_y);
        if (hit == 1 && start_hit == 1) {
            char target[33];
            snprintf(target, sizeof(target), "%s", ui->wifi_forget_ssid);
            bool is_active = ctx->sensors && ctx->sensors->wifi_online &&
                             ctx->sensors->wifi_ssid[0] &&
                             strcmp(ctx->sensors->wifi_ssid, target) == 0;
            ui->wifi_forget_prompt = false;
            ui->wifi_forget_ssid[0] = '\0';
            mp_shell_feedback(ctx);
            if (is_active) {
                ui->wifi_joining = false;
                ui->wifi_failed = false;
                ui->wifi_target_ssid[0] = '\0';
            }
            if (mp_hw_wifi_forget_ssid(target)) {
                int mx = max_scroll_for_page(ctx, ui->page);
                if (ui->scroll_y > mx) ui->scroll_y = (int16_t)mx;
                if (ctx->toast) {
                    char msg[64];
                    snprintf(msg, sizeof(msg), en ? "Forgot %.40s" : "已忽略 %.40s", target);
                    ctx->toast(ctx, msg);
                }
                if (is_active) wifi_start_scan(ctx, ui);
            } else if (ctx->toast) {
                ctx->toast(ctx, en ? "Forget failed" : "操作失败，请重试");
            }
        } else if (hit == 0 && start_hit == 0) {
            ui->wifi_forget_prompt = false;
            ui->wifi_forget_ssid[0] = '\0';
            mp_shell_feedback(ctx);
        }
        return;
    }

    /* Header back circle (0..88, 0..96) */
    if (y < VM_HEADER_H && x < 88) {
        if (!mp_settings_back(ctx, ui)) {
            mp_shell_feedback(ctx);
            if (out_close) *out_close = true;
        }
        return;
    }
    /* Header right refresh circle on Wi-Fi page */
    if (ui->page == MP_SET_PAGE_WIFI && y < VM_HEADER_H && x >= 396) {
        wifi_start_scan(ctx, ui);
        mp_shell_feedback(ctx);
        if (ctx->toast) ctx->toast(ctx, en ? "Scanning Wi-Fi..." : "正在扫描附近 Wi-Fi");
        return;
    }
    if (ui->page == MP_SET_PAGE_TIMEZONE && y < VM_HEADER_H && x >= 396) {
        mp_shell_feedback(ctx);
        tz_trigger_detect(ctx, ui);
        return;
    }
    if (y < VM_HEADER_H && x >= 88 && x < 396 && ui->scroll_y > 0) {
        ui->scroll_y = 0;
        mp_shell_feedback(ctx);
        return;
    }
    if (y < VM_VIEW_TOP || y >= VM_VIEW_BOTTOM) return;

    int cy = y - VM_VIEW_TOP + (int)ui->scroll_y;

    if (ui->waiting || ui->reset_armed) return;
    if (ui->page == MP_SET_PAGE_ROOT) {
        int i = root_at(x, cy);
        if (i < 0 || root_at(ui->start_x, ui->start_y - VM_VIEW_TOP + ui->scroll_y) != i) return;
        ui->root_scroll = ui->scroll_y;
        ui->scroll_y = 0;
        ui->page = k_root[i];
        if (ui->page == MP_SET_PAGE_RESET) {
            ui->reset_mode = (uint8_t)MP_RESET_SYSTEM_ONLY;
            ui->reset_prompt = true;
            ui->reset_prompt_from_root = true;
        }
        if (ui->page == MP_SET_PAGE_WIFI) wifi_start_scan(ctx, ui);
        if (ui->page == MP_SET_PAGE_TIMEZONE) {
            ui->tz_last_state = (uint8_t)mp_tz_net_state();
            ui->tz_manual_pending = false;
        }
        if (ui->page == MP_SET_PAGE_SHARED || ui->page == MP_SET_PAGE_IDEAS)
            mp_shared_open(ctx, ui, ui->page);
        if (ui->page == MP_SET_PAGE_PRIVACY) { ui->pin_step = 0u; ui->pin_len = 0u; }
        mp_shell_feedback(ctx);
        return;
    } else if (ui->page == MP_SET_PAGE_PRIVACY) {
        bool is_en = cfg->lang_en != 0u;
        if (ui->pin_step == 0u) {
            int y0 = VM_VIEW_TOP + 8;
            if (y >= y0 && y < y0 + 80) {
                mp_privacy_set_hide_location(cfg, !mp_privacy_hide_location(cfg));
                if (ctx->request_save) ctx->request_save(ctx);
                mp_shell_feedback(ctx);
            } else if (y >= y0 + 92 && y < y0 + 172) {
                ui->pin_len = 0u;
                ui->pin_step = mp_privacy_pin_on(cfg) ? 4u : 2u;
                mp_shell_feedback(ctx);
            } else if (mp_privacy_pin_on(cfg) && y >= y0 + 184 && y < y0 + 264) {
                mp_privacy_set_lock_on_boot(cfg, !mp_privacy_lock_on_boot(cfg));
                if (ctx->request_save) ctx->request_save(ctx);
                mp_shell_feedback(ctx);
            }
        } else {
            int k = -1;
            for (int r = 0; r < 4; ++r) {
                int ky = VM_VIEW_TOP + 82 + r * 66;
                if (y < ky || y >= ky + 56) continue;
                for (int c = 0; c < 3; ++c) {
                    int kx = 72 + c * 116;
                    if (x >= kx && x < kx + 104) k = (r < 3) ? (r * 3 + c + 1) : (c == 0 ? -2 : (c == 1 ? 0 : -3));
                }
            }
            if (k == -2) ui->pin_len = 0u;
            else if (k == -3 && ui->pin_len > 0u) ui->pin_len--;
            else if (k >= 0 && ui->pin_len < 4u) {
                ui->pin_buf[ui->pin_len++] = (char)('0' + k);
                mp_shell_feedback(ctx);
                if (ui->pin_len == 4u) {
                    if (ui->pin_step == 2u) {
                        memcpy(ui->pin_first, ui->pin_buf, 4u);
                        ui->pin_step = 3u;
                        ui->pin_len = 0u;
                    } else if (ui->pin_step == 3u) {
                        if (memcmp(ui->pin_first, ui->pin_buf, 4u) == 0) {
                            uint32_t salt = ctx->now_ms ^ 0x5A1793E1u;
                            mp_privacy_set_pin(cfg, ui->pin_buf, salt);
                            if (ctx->request_save) ctx->request_save(ctx);
                            if (ctx->toast) ctx->toast(ctx, is_en ? "PIN enabled" : "锁屏密码已开启");
                            ui->pin_step = 0u;
                        } else {
                            if (ctx->toast) ctx->toast(ctx, is_en ? "PIN mismatch" : "两次输入不一致");
                            ui->pin_step = 2u;
                        }
                        ui->pin_len = 0u;
                    } else if (ui->pin_step == 4u) {
                        if (mp_privacy_verify_pin(cfg, ui->pin_buf)) {
                            mp_privacy_clear_pin(cfg);
                            if (ctx->request_save) ctx->request_save(ctx);
                            if (ctx->toast) ctx->toast(ctx, is_en ? "PIN disabled" : "锁屏密码已关闭");
                            ui->pin_step = 0u;
                        } else if (ctx->toast) {
                            ctx->toast(ctx, is_en ? "Wrong PIN" : "密码错误");
                        }
                        ui->pin_len = 0u;
                    }
                    memset(ui->pin_buf, 0, sizeof(ui->pin_buf));
                }
            }
        }
        return;
    } else if (ui->page == MP_SET_PAGE_SHARED || ui->page == MP_SET_PAGE_DETAIL ||
               ui->page == MP_SET_PAGE_DELETE || ui->page == MP_SET_PAGE_EDIT) {
        mp_shared_tap(ctx, ui, x, y);
        return;
    } else if (ui->page == MP_SET_PAGE_NOTIFICATIONS) {
        if (x < 20 || x >= 460 || cy % 96 >= 88) return;
        int row = cy / 96;
        for (int i = 0; i < MP_APP_LIMIT; ++i) {
            if (!mp_app_get(i) || row--) continue;
            mp_notify_set_mode(ctx, i, (mp_notify_mode_t)((ctx->store->notify_mode[i] + 1) % 3));
            mp_shell_feedback(ctx);
            break;
        }
    } else if (ui->page == MP_SET_PAGE_WIFI) {
        const mp_sensors_t *s = ctx->sensors;
        vm_wifi_view_t vw;
        wifi_gather_view(ctx, ui->wifi_sort_mode, &vw);
        const vm_wifi_layout_t *ly = &vw.ly;

        /* 1. Inline buttons on connected top status card: Trash (forget) + ↑ (promote if rank > 0) */
        if (!ui->wifi_joining && s && s->wifi_online && s->wifi_ssid[0] != '\0' && cy >= 16 && cy < 80) {
            if (x >= 396 && x < 460) {
                snprintf(ui->wifi_forget_ssid, sizeof(ui->wifi_forget_ssid), "%s", s->wifi_ssid);
                ui->wifi_forget_prompt = true;
                mp_shell_feedback(ctx);
                return;
            }
            if (vw.cur_rank > 0 && x >= 342 && x < 396) {
                mp_shell_feedback(ctx);
                if (mp_hw_wifi_promote_ssid(s->wifi_ssid) && ctx->toast) {
                    char msg[64];
                    snprintf(msg, sizeof(msg), en ? "Priority #1: %.36s" : "已设为首选 %.36s", s->wifi_ssid);
                    ctx->toast(ctx, msg);
                }
                return;
            }
        }

        /* 2. Multi-Wi-Fi Saved Networks rows (non-connected saved networks only):
         * tap body to join, ↑ to promote #1, Trash to forget */
        if (ly->show_saved_section && vw.vis_n > 0 && x >= 16 && x < 464 &&
            cy >= ly->saved_list_top && cy < ly->saved_list_top + vw.vis_n * VM_WIFI_SAVED_ROW_STEP) {
            int rel = cy - ly->saved_list_top;
            if (rel % VM_WIFI_SAVED_ROW_STEP < VM_WIFI_SAVED_ROW_H) {
                int row = rel / VM_WIFI_SAVED_ROW_STEP;
                int idx = vw.vis_idx[row];
                mp_shell_feedback(ctx);
                if (x >= 400 && x < 458) {
                    snprintf(ui->wifi_forget_ssid, sizeof(ui->wifi_forget_ssid), "%s", vw.rem[idx]);
                    ui->wifi_forget_prompt = true;
                    return;
                }
                if (idx > 0 && x >= 342 && x < 398) {
                    if (mp_hw_wifi_promote_ssid(vw.rem[idx]) && ctx->toast) {
                        char msg[64];
                        snprintf(msg, sizeof(msg), en ? "Priority #1: %.36s" : "已设为首选 %.36s", vw.rem[idx]);
                        ctx->toast(ctx, msg);
                    }
                    return;
                }
                if (ui->wifi_joining) {
                    if (ctx->toast) ctx->toast(ctx, en ? "Connecting, please wait" : "正在连接，请稍候");
                } else {
                    (void)wifi_begin_connect(ctx, ui, vw.rem[idx], "");
                }
                return;
            }
        }

        /* 3. Nearby Networks 1-tap Sort pill (A-Z <-> Signal) */
        if (x >= 304 && x < 468 && cy >= ly->nearby_section_y - 10 && cy < ly->nearby_section_y + 28) {
            ui->wifi_sort_mode ^= 1u;
            mp_shell_feedback(ctx);
            if (ctx->toast) {
                ctx->toast(ctx, ui->wifi_sort_mode == 1u
                    ? (en ? "Sorted by signal strength" : "已按信号强度排序")
                    : (en ? "Sorted: A-Z" : "已按名称排序 (A-Z)"));
            }
            return;
        }

        /* 4. Direct Vibe Mode AP tap: open AP joins immediately; secured opens inline password keyboard. */
        if (vw.ap_n > 0 && x >= 16 && x < 464 &&
            cy >= ly->nearby_list_top && cy < ly->nearby_list_top + vw.ap_n * VM_WIFI_ROW_STEP) {
            int rel = cy - ly->nearby_list_top;
            if (rel % VM_WIFI_ROW_STEP < VM_WIFI_ROW_H) {
                int idx = rel / VM_WIFI_ROW_STEP;
                mp_shell_feedback(ctx);
                if (ui->wifi_joining) {
                    if (ctx->toast) ctx->toast(ctx, en ? "Connecting, please wait" : "正在连接，请稍候");
                    return;
                }
                if (!vw.ap_sec[idx]) {
                    (void)wifi_begin_connect(ctx, ui, vw.ap_ssids[idx], "");
                } else {
                    snprintf(ui->wifi_target_ssid, sizeof(ui->wifi_target_ssid), "%s", vw.ap_ssids[idx]);
                    wifi_secure_clear(ui->draft, sizeof(ui->draft));
                    mp_vibe_kbd_clear_press(ui);
                    ui->keyboard = 0;
                    ui->reveal = false;
                    ui->scroll_y = 0;
                    ui->motion = (mp_scroll_t){0};
                    ui->page = MP_SET_PAGE_WIFI_PWD;
                }
                return;
            }
        }

        /* 5. Bottom Rescan button */
        if (cy >= ly->rescan_y && cy < ly->rescan_y + 60 && x >= 16 && x < 464) {
            wifi_start_scan(ctx, ui);
            mp_shell_feedback(ctx);
            if (ctx->toast) ctx->toast(ctx, en ? "Scanning Wi-Fi..." : "正在扫描附近 Wi-Fi");
            return;
        }
    } else if (ui->page == MP_SET_PAGE_WIFI_PWD) {
        bool valid = wifi_password_valid(ui->draft);
        int action = mp_vibe_kbd_tap(ctx, ui, x, y, 64u, true, false, valid);
        wifi_pwd_handle_action(ctx, ui, action);
        return;
    } else if (ui->page == MP_SET_PAGE_XIAOZHI) {
        set_xz_state_t xz_st = settings_xz_state(ctx->sensors);
        if (xz_st == SET_XZ_NO_WIFI) {
            if (cy >= 244 && cy < 312) {
                mp_shell_feedback(ctx);
                ui->return_page = MP_SET_PAGE_XIAOZHI;
                ui->return_scroll = ui->scroll_y;
                ui->scroll_y = 0;
                ui->page = MP_SET_PAGE_WIFI;
                wifi_start_scan(ctx, ui);
                return;
            }
        } else if (xz_st == SET_XZ_READY) {
            if (cy >= 180 && cy < 248) {
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
                if (out_close) *out_close = true;
                if (ctx->trigger_xiaozhi) ctx->trigger_xiaozhi(ctx, NULL);
                else if (ctx->toast) ctx->toast(ctx, en ? "Hold AI key for XiaoZhi" : "长按 AI 键随时唤醒");
                return;
            }
        } else if (xz_st == SET_XZ_BIND_REQUIRED) {
            if ((cy >= 4 && cy < 278) || (cy >= 286 && cy < 354)) {
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
                if (ctx->owner && ctx->owner->settings_open) mp_shell_close_settings(ctx->owner);
                if (ctx->open_app) ctx->open_app(ctx, MP_APP_XIAOZHI, MP_XZ_TAB_BIND_QR);
                return;
            }
        } else {
            /* SET_XZ_CHECKING / SET_XZ_ERROR */
            if (cy >= 216 && cy < 286) {
                (void)mp_hw_xiaozhi_retry_binding();
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
                if (ctx->owner && ctx->owner->settings_open) mp_shell_close_settings(ctx->owner);
                if (ctx->open_app) ctx->open_app(ctx, MP_APP_XIAOZHI, MP_XZ_TAB_BIND_QR);
                return;
            }
        }
    } else if (ui->page == MP_SET_PAGE_DISPLAY) {
        if (cy >= 34 && cy < 106 && x >= 24 && x < 456) {
            if (mp_eco_on(cfg)) {
                if (ctx->toast) ctx->toast(ctx, en ? "Turn off Eco first" : "先关闭省电模式");
                return;
            }
            apply_level(ctx, true, x);
            if (ctx->request_save) ctx->request_save(ctx);
            return;
        }
        if ((cy >= 148 && cy < 220 && x >= 24 && x < 456) ||
            (cy >= 716 && cy < 774 && x >= 24 && x < 456 && (x < 234 || x >= 246))) {
            cfg->idle_sleep_opt = cy < 220 ? k_sleep_opts[(x - 20) / 88] : (x < 234 ? 4u : 5u);
            if (ctx->set_idle_sleep) ctx->set_idle_sleep(ctx, cfg->idle_sleep_opt);
            mp_shell_feedback(ctx);
            if (ctx->request_save) ctx->request_save(ctx);
            return;
        }
        if (cy >= 236 && cy < 316 && x >= 16 && x < 464) {
            cfg->haptics_on = !cfg->haptics_on;
            if (ctx->set_haptics) ctx->set_haptics(ctx, cfg->haptics_on != 0u);
            if (cfg->haptics_on && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
            if (ctx->request_save) ctx->request_save(ctx);
            return;
        }
        if (cy >= 360 && cy < 424 && ctx->owner) {
            if (x >= 24 && x < 234) ctx->owner->home_regulator = false;
            else if (x >= 246 && x < 456) ctx->owner->home_regulator = true;
            else return;
            ctx->owner->dirty = true;
            mp_shell_feedback(ctx);
            return;
        }
        if (cy >= 464 && cy < 528) {
            cfg->desktop_list_mode = (x < 240) ? 0u : 1u;
            mp_shell_feedback(ctx);
            if (ctx->request_save) ctx->request_save(ctx);
            return;
        }
        if (cy >= 540 && cy < 620) {
            cfg->aod_enabled = cfg->aod_enabled ? 0u : 1u;
            mp_shell_feedback(ctx);
            if (ctx->request_save) ctx->request_save(ctx);
            return;
        }
        if (cy >= 628 && cy < 708) {
            cfg->app_data[MP_APP_SETTINGS][0] = !mp_eco_on(cfg);
            if (ctx->set_brightness) ctx->set_brightness(ctx, cfg->brightness_pct);
            mp_shell_feedback(ctx);
            if (ctx->request_save) ctx->request_save(ctx);
            return;
        }
        if (cy >= 1072 && cy < 1152) {
            cfg->auto_lux_bri = cfg->auto_lux_bri ? 0u : 1u;
            mp_shell_feedback(ctx);
            if (ctx->request_save) ctx->request_save(ctx);
            return;
        }
        if (cy >= 782 && cy < 862) {
            cfg->auto_rotate_on = cfg->auto_rotate_on ? 0u : 1u;
            if (!cfg->auto_rotate_on && ctx->sensors) {
                cfg->screen_rot_lock = ctx->sensors->screen_rot & 3u;
            }
            mp_shell_feedback(ctx);
            if (ctx->request_save) ctx->request_save(ctx);
            return;
        }
        if (cy >= 904 && cy < 970) {
            for (int i = 0; i < 4; i++) {
                if (x >= 20 + i * 111 && x < 127 + i * 111) {
                    cfg->auto_rotate_on = 0u;
                    cfg->screen_rot_lock = (uint8_t)i;
                    mp_shell_feedback(ctx);
                    if (ctx->request_save) ctx->request_save(ctx);
                    return;
                }
            }
        }
        if (cy >= 984 && cy < 1064) {
            cfg->interact_swap_lr = cfg->interact_swap_lr ? 0u : 1u;
            mp_shell_feedback(ctx);
            if (ctx->request_save) ctx->request_save(ctx);
            return;
        }
    } else if (ui->page == MP_SET_PAGE_SOUND) {
        if (cy >= 30 && cy < 98 && x >= 24 && x < 456) {
            apply_level(ctx, false, x);
            if (ctx->request_save) ctx->request_save(ctx);
            return;
        }
        if (cy >= 110 && cy < 192) {
            cfg->ui_sounds_on = cfg->ui_sounds_on ? 0u : 1u;
            if (ctx->set_ui_sounds) ctx->set_ui_sounds(ctx, cfg->ui_sounds_on != 0u);
            mp_shell_feedback(ctx);
            if (ctx->request_save) ctx->request_save(ctx);
            return;
        }
        if (cy >= 192 && cy < 274) {
            cfg->flip_mute_on = cfg->flip_mute_on ? 0u : 1u;
            mp_shell_feedback(ctx);
            if (ctx->request_save) ctx->request_save(ctx);
            return;
        }
        if (cy >= 274 && cy < 360) {
            cfg->dnd_enabled = cfg->dnd_enabled ? 0u : 1u;
            mp_shell_feedback(ctx);
            if (ctx->request_save) ctx->request_save(ctx);
            return;
        }
    } else if (ui->page == MP_SET_PAGE_LANGUAGE) {
        if (cy >= 12 && cy < 98) {
            cfg->lang_en = 1u;
            ctx->lang_en = true;
            if (ctx->set_language) ctx->set_language(ctx, true);
            mp_shell_feedback(ctx);
            if (ctx->request_save) ctx->request_save(ctx);
            return;
        }
        if (cy >= 112 && cy < 198) {
            cfg->lang_en = 0u;
            ctx->lang_en = false;
            if (ctx->set_language) ctx->set_language(ctx, false);
            mp_shell_feedback(ctx);
            if (ctx->request_save) ctx->request_save(ctx);
            return;
        }
    } else if (ui->page == MP_SET_PAGE_TIMEZONE) {
        if (x >= 16 && x < 464 && cy >= 4 && cy < 84) {
            bool next_auto = !mp_tz_is_auto(cfg);
            mp_tz_set_auto(cfg, next_auto);
            if (next_auto) mp_tz_net_reset_auto();
            mp_shell_feedback(ctx);
            if (ctx->request_save) ctx->request_save(ctx);
            if (next_auto) {
                tz_trigger_detect(ctx, ui);
            } else {
                ui->tz_manual_pending = false;
                mp_tz_net_stop();
                ui->tz_last_state = (uint8_t)mp_tz_net_state();
                if (ctx->owner) ctx->owner->dirty = true;
            }
            return;
        }
        if (x >= 24 && x < 456 && cy >= 94 && cy < 148) {
            mp_shell_feedback(ctx);
            tz_trigger_detect(ctx, ui);
            return;
        }
        int pos = tz_row_at(x, cy);
        if (pos >= 0 && tz_row_at(ui->start_x, ui->start_y - VM_VIEW_TOP + ui->scroll_y) == pos) {
            uint8_t zi = mp_tz_display_index((unsigned)pos);
            ui->tz_manual_pending = false;
            mp_tz_net_stop();
            mp_tz_set_manual(cfg, zi);
            (void)mp_tz_apply(cfg);
            if (ctx->owner) {
                mp_tz_sync_sensors(&ctx->owner->sensors);
                ctx->owner->dirty = true;
            }
            ui->tz_last_state = (uint8_t)mp_tz_net_state();
            mp_shell_feedback(ctx);
            if (ctx->request_save) ctx->request_save(ctx);
            if (ctx->toast) {
                char lbl[64];
                uint32_t ep = ctx->sensors ? ctx->sensors->epoch_s : 0u;
                mp_tz_short_label(cfg, ep, en, lbl, sizeof(lbl));
                ctx->toast(ctx, lbl);
            }
            return;
        }
    } else if (ui->page == MP_SET_PAGE_HARDWARE) {
        if (cy >= 410 && cy < 466 && x >= 24 && x < 456) {
            if (cfg->haptics_on && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
            if (ctx->toast) ctx->toast(ctx, cfg->haptics_on ?
                (en ? "Did you feel two pulses?" : "是否感到两次震动？") :
                (en ? "Haptics are off" : "触感反馈已关闭"));
        }
    } else if (ui->page == MP_SET_PAGE_ABOUT || ui->page == MP_SET_PAGE_HELP ||
               ui->page == MP_SET_PAGE_IDEAS) {
        if (x < 16 || x >= 464) return;
        uint8_t page = MP_SET_PAGE_VIBE;
        ui->topic = 0;
        if (ui->page == MP_SET_PAGE_IDEAS) {
            if (cy >= 128 && cy < 208) {
                if (!ui->info_loaded) mp_shared_open(ctx, ui, ui->page);
                else mp_shared_submit(ctx, ui, MP_VIBE_PROMPT, ui->info.prompt ? "0" : "1");
                mp_shell_feedback(ctx);
                return;
            }
            if (cy < 232 || cy >= 306) return;
        } else if (ui->page == MP_SET_PAGE_HELP) {
            if (cy < 264 && cy % 88 < 80) { ui->topic = cy / 88; page = MP_SET_PAGE_GUIDE; }
            else if (cy >= 710 && cy < 772) page = MP_SET_PAGE_WIFI;
            else if (cy < 272 || cy >= 348) return;
        } else {
            if (cy >= 320 && cy < 400) page = MP_SET_PAGE_LICENSES;
            else if (cy >= 408 && cy < 488) ui->topic = 3;
            else if (cy < 232 || cy >= 312) return;
        }
        ui->return_page = ui->page;
        ui->return_scroll = ui->scroll_y;
        ui->page = page;
        ui->scroll_y = 0;
        if (page == MP_SET_PAGE_WIFI) wifi_start_scan(ctx, ui);
        mp_shell_feedback(ctx);
    } else if (ui->page == MP_SET_PAGE_RESET && y >= 98 && y < 156 && x >= 16 && x < 464 &&
               ui->start_y >= 98 && ui->start_y < 156 && ui->start_x >= 16 && ui->start_x < 464) {
        ui->reset_prompt = true;
        ui->reset_prompt_from_root = false;
        mp_shell_feedback(ctx);
    } else if (ui->page == MP_SET_PAGE_VIBE && y >= 354 && y < 438) {
        if (x >= 24 && x < 220) mp_settings_back(ctx, ui);
        else if (x >= 232 && x < 456 && ui->start_x >= 232 && ui->start_y >= 354) {
            mp_transfer_status_t status;
            mp_hw_transfer_get_status(&status);
            if (status.http_running || status.ble_busy) {
                if (ctx->toast) ctx->toast(ctx, en ? "Finish transfers first" : "请先结束文件传输");
            } else {
                mp_shell_feedback(ctx);
                mp_shared_submit(ctx, ui, MP_VIBE_ENTER, NULL);
            }
        }
    }
}

void mp_settings_pointer(mp_ctx_t *ctx, mp_settings_ui_t *ui, bool down, bool moved,
                         int x, int y, int step_dy, bool *out_close, bool *out_open_cc)
{
    if (!ctx || !ui || ui->reset_armed) return;
    if (ui->page == MP_SET_PAGE_WIFI_PWD) {
        bool valid = wifi_password_valid(ui->draft);
        int act = 0;
        if (mp_vibe_kbd_pointer(ctx, ui, down, moved, x, y, 64u, true, false, valid, &act)) {
            if (!down) {
                ui->pointer_down = false;
                wifi_pwd_handle_action(ctx, ui, act);
            } else {
                ui->pointer_down = true;
            }
            return;
        }
    } else if (ui->page == MP_SET_PAGE_EDIT) {
        if (mp_shared_pointer(ctx, ui, down, moved, x, y)) {
            ui->pointer_down = down;
            return;
        }
    }
    if (down && !moved) {
        ui->pointer_down = true;
        ui->motion = (mp_scroll_t){.sampled_ms = ctx->now_ms};
        ui->scrolled = false;
        ui->start_x = x;
        ui->start_y = y;
        ui->drag_slider = 0;
        ui->pressed_idx = -1;
        bool prompt = reset_prompt_open(ui);
        ui->reset_holding = hold_page(ui) && !prompt && inside_hold(x, y);
        ui->reset_hold_ms = 0;
        if (ctx->owner) ctx->owner->feedback_travel = 0;
        int cy = y - VM_VIEW_TOP + ui->scroll_y;
        if (prompt)
            ui->pressed_idx = (int16_t)reset_prompt_hit(x, y);
        else if (ui->page == MP_SET_PAGE_ROOT && y >= VM_VIEW_TOP && y < VM_VIEW_BOTTOM)
            ui->pressed_idx = (int16_t)root_at(x, cy);
        else if (ui->page == MP_SET_PAGE_TIMEZONE && y >= VM_VIEW_TOP && y < VM_VIEW_BOTTOM)
            ui->pressed_idx = (int16_t)tz_row_at(x, cy);
        if (ui->pressed_idx >= 0 || ui->reset_holding) mp_shell_feedback(ctx);
        return;
    }
    if (!ui->pointer_down) return;
    int dx = x - ui->start_x, dy = y - ui->start_y;
    if (down) {
        if (reset_prompt_open(ui)) {
            if (ui->pressed_idx >= 0 && reset_prompt_hit(x, y) != ui->pressed_idx) ui->pressed_idx = -1;
            return;
        }
        if (ui->page == MP_SET_PAGE_WIFI && ui->wifi_forget_prompt) return;
        if (ui->reset_holding && !inside_hold(x, y)) {
            ui->reset_holding = false;
            ui->reset_hold_ms = 0;
            ui->scrolled = true;
        }
        if (hold_page(ui) || ui->waiting) return;
        if (!ui->drag_slider && !ui->scrolled && abs(dx) >= 12 && abs(dx) > abs(dy) &&
            ui->start_x >= 24 && ui->start_x < 456 && ui->start_y >= VM_VIEW_TOP) {
            int cy = ui->start_y - VM_VIEW_TOP + ui->scroll_y;
            if (ui->page == MP_SET_PAGE_DISPLAY && cy >= 34 && cy < 106) ui->drag_slider = 1;
            if (ui->page == MP_SET_PAGE_SOUND && cy >= 30 && cy < 98) ui->drag_slider = 2;
        }
        if (ui->drag_slider) {
            apply_level(ctx, ui->drag_slider == 1, x);
            return;
        }
        if (!ui->scrolled && abs(dy) < 10) return;
        int max = max_scroll_for_page(ctx, ui->page);
        if (max && ui->start_y >= VM_VIEW_TOP && ui->start_y < VM_VIEW_BOTTOM) {
            int ns = mp_clampi(ui->scroll_y - (ui->scrolled ? step_dy : dy), 0, max);
            ui->scrolled = true;
            ui->pressed_idx = -1;
            if (ns != ui->scroll_y) {
                mp_shell_detent(ctx, ui->scroll_y, ns, 44, 0, max);
                mp_ui_scroll_drag(&ui->motion, ns - ui->scroll_y, ctx->now_ms);
                ui->scroll_y = (int16_t)ns;
            } else ui->motion.speed = 0;
        }
        return;
    }
    ui->pointer_down = false;
    ui->pressed_idx = -1;
    bool allow_tap = !moved && !ui->scrolled && !ui->reset_holding && abs(dx) < 12 && abs(dy) < 12;
    ui->reset_holding = false;
    ui->reset_hold_ms = 0;
    ui->scrolled = false;
    if (ui->drag_slider) {
        apply_level(ctx, ui->drag_slider == 1, x);
        ui->drag_slider = 0;
        if (ctx->request_save) ctx->request_save(ctx);
    } else if (allow_tap) {
        /* handle_settings_tap may switch active_app and repurpose app_arena; do not touch ui afterwards. */
        handle_settings_tap(ctx, ui, x, y, out_close, out_open_cc);
    }
}

/* --- Thin MP_APP_SETTINGS wrapper so Desktop Page 6 & MCP reuse the exact same UI --- */

static void set_enter(mp_ctx_t *ctx, void *state, uint8_t tab)
{
    mp_settings_ui_t *ui = (mp_settings_ui_t *)state;
    uint8_t page = (tab == 1u) ? MP_SET_PAGE_HARDWARE
                 : ((tab == 2u) ? MP_SET_PAGE_ABOUT : MP_SET_PAGE_ROOT);
    mp_settings_init_ui(ui, page);
    if (page == MP_SET_PAGE_WIFI) {
        wifi_start_scan(ctx, ui);
    }
}

static void set_exit(mp_ctx_t *ctx, void *state)
{
    (void)ctx;
    mp_settings_ui_t *ui = (mp_settings_ui_t *)state;
    if (!ui) return;
    if (ui->waiting) mp_vibe_discard();
    memset(ui, 0, sizeof(*ui));
}

static void set_tick(mp_ctx_t *ctx, void *state, uint32_t dt_ms)
{
    mp_settings_tick(ctx, (mp_settings_ui_t *)state, dt_ms);
}

static void set_input(mp_ctx_t *ctx, void *state, const mp_input_evt_t *ev)
{
    mp_settings_ui_t *ui = (mp_settings_ui_t *)state;
    bool close_req = false;
    bool open_cc = false;
    if (ev->type == MP_INP_DOWN) {
        mp_settings_pointer(ctx, ui, true, false, ev->x, ev->y, 0, &close_req, &open_cc);
    } else if (ev->type == MP_INP_MOVE) {
        mp_settings_pointer(ctx, ui, true, true, ev->x, ev->y, ev->dy, &close_req, &open_cc);
    } else if (ev->type == MP_INP_UP) {
        mp_settings_pointer(ctx, ui, false, false, ev->x, ev->y, 0, &close_req, &open_cc);
    }
    if (close_req && ctx->go_home) ctx->go_home(ctx);
}

static bool set_back(mp_ctx_t *ctx, void *state)
{
    return mp_settings_back(ctx, (mp_settings_ui_t *)state);
}

static void set_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb)
{
    mp_settings_render(ctx, (const mp_settings_ui_t *)state, fb);
}

const mp_app_desc_t mp_app_settings = {
    .id = MP_APP_SETTINGS,
    .slug = "settings",
    .name_zh = "系统设置",
    .name_en = "Settings",
    .icon = MP_ICO_SETTINGS,
    .page = 5,
    .slot = 5,
    .flags = 0u,
    .state_size = sizeof(mp_settings_ui_t),
    .on_enter = set_enter,
    .on_exit = set_exit,
    .on_tick = set_tick,
    .on_input = set_input,
    .on_render = set_render,
    .on_back = set_back,
};
