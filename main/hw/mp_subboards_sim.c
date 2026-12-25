// SPDX-License-Identifier: Apache-2.0
/**
 * Host PC simulator hardware bridge:
 *  - Synthetic 160x120 live RGB565 camera with color chart & moving safety-orange target
 *  - In-memory Vault photo ring (up to 12 photos)
 *  - Simulated BMI270, Dual BMM150, BQ27220, and Right-slot Interaction board
 */
#include "mp_hw_bridge.h"
#include "mp_audio.h"
#include "mp_font.h"
#include "mp_icons.h"
#include "mosaico_runtime.h"
#include "mp_storage_nand.h"
#include "mp_theme.h"
#include "mp_transfer_ble.h"
#include "mp_transfer_http.h"
#include "mp_espnow.h"
#include "mp_transfer_media.h"
#include "mp_tz.h"
#include "mp_tz_net.h"
#include "mp_weather_net.h"
#include "mp_radar_net.h"
#include "mosaico_qr.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define SIM_CAM_W      240
#define SIM_CAM_H      180
#define SIM_PHOTO_MAX  12
#define SIM_SCENE_CNT  4u

typedef struct {
    mp_photo_meta_t meta;
    uint16_t pixels[SIM_CAM_W * SIM_CAM_H];
} sim_photo_t;

static uint16_t s_cam_buf[SIM_CAM_W * SIM_CAM_H];
static uint32_t s_cam_seq = 0;
static bool s_cam_flash = false;
static uint8_t s_cam_scene = 0u;
static sim_photo_t *s_photos = NULL;
static int s_photo_count = 0;
static uint32_t s_interact_leds[6];
static bool s_cam_mcp_held = false;

void mp_sim_camera_set_scene(uint8_t scene)
{
    s_cam_scene = (uint8_t)(scene % SIM_SCENE_CNT);
}

uint8_t mp_sim_camera_get_scene(void)
{
    return s_cam_scene;
}

#ifdef MP_SIM_SYSTEM_FONT
/* The firmware shares most CJK glyphs, including creator names, with the
 * system font partition (OTF + tiny GFB1 fallback). The renderer keeps
 * pointers into the supplied bytes. */
static void *s_system_font;
static void *s_system_font_fb;

static void *read_font_file(const char *path, size_t *out_size)
{
    if (!path || !path[0]) return NULL;
    FILE *file = fopen(path, "rb");
    if (!file) return NULL;
    void *bytes = NULL;
    long size = fseek(file, 0, SEEK_END) == 0 ? ftell(file) : -1;
    if (size > 0 && size < 64 * 1024 * 1024 && fseek(file, 0, SEEK_SET) == 0) {
        bytes = malloc((size_t)size);
        if (!bytes || fread(bytes, 1, (size_t)size, file) != (size_t)size) {
            free(bytes);
            bytes = NULL;
        } else if (out_size) {
            *out_size = (size_t)size;
        }
    }
    fclose(file);
    return bytes;
}

static bool attach_font_blob(const void *bytes, size_t size)
{
    if (size >= 4u && (!memcmp(bytes, "GSPB", 4) || !memcmp(bytes, "GFB1", 4))) {
        return mp_font_attach_gfb_bundle(bytes, size);
    }
    return mp_font_attach_ttf(bytes, size);
}

static void attach_system_font(void)
{
    if (!s_system_font) {
        const char *path = getenv("MOSAICO_SYSTEM_FONT");
        size_t size = 0u;
        void *bytes = read_font_file(path && path[0] ? path : MP_SIM_SYSTEM_FONT, &size);
        if (bytes && attach_font_blob(bytes, size)) s_system_font = bytes;
        else free(bytes);
    }
#ifdef MP_SIM_SYSTEM_FONT_FALLBACK
    if (!s_system_font_fb) {
        size_t size = 0u;
        void *bytes = read_font_file(MP_SIM_SYSTEM_FONT_FALLBACK, &size);
        if (bytes && mp_font_attach_gfb_bundle(bytes, size)) s_system_font_fb = bytes;
        else free(bytes);
    }
#endif
}
#endif

void mp_hw_init(mp_shell_t *sh)
{
#ifdef MP_SIM_SYSTEM_FONT
    attach_system_font();
#endif
    bool nand_ok = mp_storage_init();
    if (nand_ok && sh && sh->store) {
        mp_storage_echo_sync_store(sh->store);
    }
    if (!nand_ok && !s_photos) {
        s_photos = (sim_photo_t *)calloc(SIM_PHOTO_MAX, sizeof(sim_photo_t));
    }
    s_photo_count = 0;
    s_cam_seq = 0;
    s_cam_scene = 0u;
    mp_tz_net_init();
    mp_weather_net_init();
    mp_radar_net_init();
    if (sh) {
        sh->sensors.slot_left = MP_SUBBOARD_CAMERA;
        sh->sensors.slot_right = MP_SUBBOARD_INTERACT;
        sh->sensors.camera_ready = true;
        sh->sensors.camera_streaming = true;
        sh->sensors.camera_wrong_slot = false;
        sh->sensors.interact_ready = true;
        sh->sensors.interact_lux = 340;
        sh->sensors.interact_pir_present = true;
        sh->sensors.mag_valid = true;
        sh->sensors.mag_heading_deg = 42.0f;
        sh->sensors.mag_field_ut = 48.5f;
        /* Realistic dual BMM150 baseline reflecting 4 onboard chassis magnets */
        sh->sensors.mag0_valid = true;
        sh->sensors.mag1_valid = true;
        sh->sensors.mag_valid_axes = 0x3Fu;
        sh->sensors.mag_overflow_axes = 0x00u;
        sh->sensors.mag0_x_ut = 312.0f;
        sh->sensors.mag0_y_ut = -184.0f;
        sh->sensors.mag0_z_ut = 420.0f;
        sh->sensors.mag1_x_ut = -295.0f;
        sh->sensors.mag1_y_ut = 176.0f;
        sh->sensors.mag1_z_ut = 395.0f;
        sh->sensors.mag_x_ut = sh->sensors.mag0_x_ut;
        sh->sensors.mag_y_ut = sh->sensors.mag0_y_ut;
        sh->sensors.mag_z_ut = sh->sensors.mag0_z_ut;
        sh->sensors.imu_valid = true;
        sh->sensors.raw_ax_g = 0.0f;
        sh->sensors.raw_ay_g = 0.0f;
        sh->sensors.raw_az_g = 1.0f;
        sh->sensors.ax_g = 0.0f;
        sh->sensors.ay_g = 0.0f;
        sh->sensors.az_g = 1.0f;
        sh->sensors.wifi_online = true;
        sh->sensors.wifi_state = 2;
        snprintf(sh->sensors.wifi_ssid, sizeof(sh->sensors.wifi_ssid), "Host-Network");
        snprintf(sh->sensors.wifi_ipv4, sizeof(sh->sensors.wifi_ipv4), "192.0.2.42");
        sh->sensors.wifi_rssi = -46;
        sh->sensors.xiaozhi_ready = true;
        sh->sensors.xiaozhi_binding_state = (uint8_t)MP_XZ_BIND_READY;
        sh->sensors.voice_status = 3;
    }
}

void mp_hw_deinit(void)
{
    mp_icons_deinit();
#ifdef MP_SIM_SYSTEM_FONT
    if (s_system_font || s_system_font_fb) {
        mp_font_deinit();
        free(s_system_font);
        free(s_system_font_fb);
        s_system_font = NULL;
        s_system_font_fb = NULL;
    }
#endif
    mp_tz_net_wait_idle(200u);
    mp_weather_net_stop();
    mp_radar_net_stop();
    mp_transfer_http_stop();
    mp_espnow_stop_all();
    mp_ble_scan_stop();
    mp_transfer_ble_stop();
    mp_storage_deinit();
    free(s_photos);
    s_photos = NULL;
    s_photo_count = 0;
}

void mp_hw_poll_sensors(mp_shell_t *sh, uint32_t now_ms)
{
    if (!sh) return;
    if (mp_tz_net_tick(sh, now_ms)) {
        sh->dirty = true;
        if (sh->ctx.request_save) sh->ctx.request_save(&sh->ctx);
    }
    /* Update real wall-clock time on host unless overridden */
    time_t t = time(NULL);
    struct tm lt;
#ifdef _WIN32
    localtime_s(&lt, &t);
#else
    localtime_r(&t, &lt);
#endif
    sh->sensors.year = (uint16_t)(lt.tm_year + 1900);
    sh->sensors.month = (uint8_t)(lt.tm_mon + 1);
    sh->sensors.day = (uint8_t)lt.tm_mday;
    sh->sensors.weekday = (uint8_t)lt.tm_wday;
    sh->sensors.hour = (uint8_t)lt.tm_hour;
    sh->sensors.minute = (uint8_t)lt.tm_min;
    sh->sensors.second = (uint8_t)lt.tm_sec;
    sh->sensors.epoch_s = (uint32_t)t;
    sh->sensors.time_synced = true;

    uint8_t imp_mask = mp_media_take_echo_import_mask();
    if (imp_mask != 0u) {
        for (int i = 0; i < MP_ECHO_SLOTS; ++i) {
            if (imp_mask & (uint8_t)(1u << i)) {
                mp_audio_echo_delete(&sh->audio, i);
                if (sh->store) {
                    sh->store->echo_slots[i].hour = sh->sensors.hour % 24u;
                    sh->store->echo_slots[i].minute = sh->sensors.minute % 60u;
                    sh->store->echo_slots[i].pitch_mode = 0u;
                    sh->store->echo_slots[i].repeat_daily = 0u;
                }
            }
        }
        if (sh->store) {
            mp_storage_echo_sync_store(sh->store);
            if (sh->ctx.request_save) sh->ctx.request_save(&sh->ctx);
        }
    }

    /* Seed raw accel/keys/joystick into logical fields (mp_shell_tick applies screen_rot) */
    if (sh->sensors.raw_ax_g == 0.0f && sh->sensors.raw_ay_g == 0.0f && sh->sensors.raw_az_g == 0.0f &&
        (sh->sensors.ax_g != 0.0f || sh->sensors.ay_g != 0.0f || sh->sensors.az_g != 0.0f)) {
        sh->sensors.raw_ax_g = sh->sensors.ax_g;
        sh->sensors.raw_ay_g = sh->sensors.ay_g;
        sh->sensors.raw_az_g = sh->sensors.az_g;
    }
    sh->sensors.ax_g = sh->sensors.raw_ax_g;
    sh->sensors.ay_g = sh->sensors.raw_ay_g;
    sh->sensors.az_g = sh->sensors.raw_az_g;
    sh->sensors.interact_key_l = sh->sensors.raw_interact_key_l;
    sh->sensors.interact_key_r = sh->sensors.raw_interact_key_r;
    sh->sensors.joy_x = sh->sensors.raw_joy_x;
    sh->sensors.joy_y = sh->sensors.raw_joy_y;

    /* Compute pitch/roll from current accel vector (+X=right/Roll, +Y=up/Pitch, +Z=out) */
    float ax = sh->sensors.ax_g, ay = sh->sensors.ay_g, az = sh->sensors.az_g;
    sh->sensors.pitch_deg = mp_atan2f(ay, mp_sqrtf(ax * ax + az * az)) * (180.0f / 3.14159265f);
    sh->sensors.roll_deg  = mp_atan2f(ax, mp_sqrtf(ay * ay + az * az)) * (180.0f / 3.14159265f);
    sh->sensors.camera_streaming = sh->sensors.camera_ready;
    (void)now_ms;
}

void mp_hw_set_camera_wanted(bool want)
{
    (void)want;
}

uint32_t mp_hw_current_epoch_s(void)
{
    time_t t = time(NULL);
    return (t > 0) ? (uint32_t)t : 0u;
}

bool mosaico_rt_setup_open(mosaico_setup_page_t page) { (void)page; return true; }
bool mosaico_rt_voice_start_handsfree(void) { return true; }
bool mosaico_rt_voice_overlay_active(void) { return false; }
bool mosaico_rt_voice_cancel(void) { return true; }
void mosaico_rt_set_language(bool lang_en) { (void)lang_en; }
void mosaico_rt_factory_reset(void) {}
bool mosaico_rt_set_idle_sleep_minutes(uint8_t minutes) { (void)minutes; return true; }
bool mosaico_rt_external_power(bool *external) { if (external) *external = false; return false; }
void mosaico_rt_scheduler_set_delivery_cb(mosaico_scheduler_delivery_fn cb, void *ctx) { (void)cb; (void)ctx; }

void mp_hw_haptic(mp_ctx_t *ctx, mp_haptic_t pat) { (void)ctx; (void)pat; }
void mp_hw_haptic_pwm(mp_ctx_t *ctx, uint8_t strength_pct) { (void)ctx; (void)strength_pct; }

void mp_hw_set_interact_leds(mp_ctx_t *ctx, const uint32_t rgb6[6])
{
    (void)ctx;
    if (rgb6) memcpy(s_interact_leds, rgb6, sizeof(s_interact_leds));
}

void mp_hw_send_ir_nec(mp_ctx_t *ctx, uint16_t addr, uint16_t cmd)
{
    (void)ctx;
    (void)addr;
    (void)cmd;
}

static inline void sim_put_px(int x, int y, uint16_t col)
{
    if (x >= 0 && x < SIM_CAM_W && y >= 0 && y < SIM_CAM_H) {
        s_cam_buf[y * SIM_CAM_W + x] = col;
    }
}

static inline uint16_t sim_rgb_boost(uint8_t r, uint8_t g, uint8_t b, int boost)
{
    int rr = mp_clampi((int)r + boost, 0, 255);
    int gg = mp_clampi((int)g + boost, 0, 255);
    int bb = mp_clampi((int)b + boost, 0, 255);
    return mp_rgb565_rgb((uint8_t)rr, (uint8_t)gg, (uint8_t)bb);
}

static void sim_fill_rect(int x0, int y0, int w, int h, uint16_t col)
{
    int x1 = mp_clampi(x0 + w, 0, SIM_CAM_W);
    int y1 = mp_clampi(y0 + h, 0, SIM_CAM_H);
    x0 = mp_clampi(x0, 0, SIM_CAM_W);
    y0 = mp_clampi(y0, 0, SIM_CAM_H);
    for (int y = y0; y < y1; y++) {
        uint16_t *row = &s_cam_buf[y * SIM_CAM_W];
        for (int x = x0; x < x1; x++) row[x] = col;
    }
}

static void sim_draw_sphere(int cx, int cy, int rad, uint8_t r0, uint8_t g0, uint8_t b0, int boost)
{
    int r2 = rad * rad;
    int lx = cx - rad / 3;
    int ly = cy - rad / 3;
    for (int y = cy - rad; y <= cy + rad; y++) {
        if (y < 0 || y >= SIM_CAM_H) continue;
        int dy = y - cy;
        for (int x = cx - rad; x <= cx + rad; x++) {
            if (x < 0 || x >= SIM_CAM_W) continue;
            int dx = x - cx;
            int d2 = dx * dx + dy * dy;
            if (d2 > r2) continue;
            /* Lambertian + specular rim shading in pure integer/float */
            int ld2 = (x - lx) * (x - lx) + (y - ly) * (y - ly);
            int shade = 100 - (ld2 * 52) / (r2 * 2 + 1);
            if (shade < 54) shade = 54;
            int spec = (ld2 * 6 < r2) ? (42 - (ld2 * 252) / (r2 + 1)) : 0;
            int rr = mp_clampi(((int)r0 * shade) / 100 + spec + boost / 2, 0, 255);
            int gg = mp_clampi(((int)g0 * shade) / 100 + spec + boost / 2, 0, 255);
            int bb = mp_clampi(((int)b0 * shade) / 100 + spec + boost / 2, 0, 255);
            s_cam_buf[y * SIM_CAM_W + x] = mp_rgb565_rgb((uint8_t)rr, (uint8_t)gg, (uint8_t)bb);
        }
    }
}

static void sim_draw_qr_finder(int x0, int y0, int cell, uint16_t dark, uint16_t light)
{
    sim_fill_rect(x0, y0, cell * 7, cell * 7, dark);
    sim_fill_rect(x0 + cell, y0 + cell, cell * 5, cell * 5, light);
    sim_fill_rect(x0 + cell * 2, y0 + cell * 2, cell * 3, cell * 3, dark);
}

static void sim_draw_studio_backdrop(int horizon_y, int boost, bool warm_key)
{
    for (int y = 0; y < SIM_CAM_H; y++) {
        uint8_t r, g, b;
        if (y < horizon_y) {
            int t = (y * 100) / (horizon_y > 0 ? horizon_y : 1);
            r = (uint8_t)(24 + (t * 20) / 100 + (warm_key ? 6 : 0));
            g = (uint8_t)(27 + (t * 21) / 100 + (warm_key ? 3 : 0));
            b = (uint8_t)(34 + (t * 24) / 100);
        } else {
            int dy = y - horizon_y;
            int span = SIM_CAM_H - horizon_y;
            int t = (dy * 100) / (span > 0 ? span : 1);
            r = (uint8_t)(36 - (t * 16) / 100);
            g = (uint8_t)(38 - (t * 17) / 100);
            b = (uint8_t)(44 - (t * 19) / 100);
        }
        uint16_t row_c = sim_rgb_boost(r, g, b, boost);
        uint16_t *row = &s_cam_buf[y * SIM_CAM_W];
        for (int x = 0; x < SIM_CAM_W; x++) {
            /* Subtle overhead softbox radial falloff on upper wall */
            if (y < horizon_y) {
                int dx = x - 86;
                int dy = y - 34;
                int d2 = dx * dx + dy * dy;
                if (d2 < 6400) {
                    int add = (18 * (6400 - d2)) / 6400;
                    row[x] = sim_rgb_boost((uint8_t)mp_clampi((int)r + add, 0, 255),
                                           (uint8_t)mp_clampi((int)g + add, 0, 255),
                                           (uint8_t)mp_clampi((int)b + (add * 4) / 5, 0, 255), boost);
                    continue;
                }
            }
            row[x] = row_c;
        }
    }
    sim_fill_rect(0, horizon_y, SIM_CAM_W, 1, sim_rgb_boost(68, 74, 86, boost));
    sim_fill_rect(0, horizon_y + 1, SIM_CAM_W, 1, sim_rgb_boost(16, 18, 22, boost));
}

static void render_sim_scene_studio(uint32_t seq, int boost)
{
    /* Scene 0: Sunlit Leica studio desk with moving orange orb, cobalt cube,
     * emerald bar, high-contrast QR/optical card, and 6-patch ColorChecker. */
    sim_draw_studio_backdrop(122, boost, true);

    /* Cobalt Blue machined block (left bench) + contact shadow */
    sim_fill_rect(22, 124, 44, 6, sim_rgb_boost(12, 14, 18, boost / 3));
    sim_fill_rect(22, 82, 42, 42, sim_rgb_boost(59, 130, 246, boost / 2));
    sim_fill_rect(22, 82, 42, 5, sim_rgb_boost(110, 168, 254, boost / 2));
    sim_fill_rect(58, 82, 6, 42, sim_rgb_boost(37, 99, 235, boost / 2));

    /* Crisp ivory optical / QR alignment card (center-right bench) */
    sim_fill_rect(104, 124, 52, 5, sim_rgb_boost(12, 14, 18, boost / 3));
    uint16_t card_bg = sim_rgb_boost(242, 240, 234, boost / 3);
    uint16_t card_ink = mp_rgb565_rgb(18, 20, 24);
    sim_fill_rect(104, 74, 50, 50, card_bg);
    sim_draw_qr_finder(108, 78, 2, card_ink, card_bg);
    sim_draw_qr_finder(136, 78, 2, card_ink, card_bg);
    sim_draw_qr_finder(108, 106, 2, card_ink, card_bg);
    for (int k = 0; k < 5; k++) {
        sim_fill_rect(126 + k * 4, 96, 2, 12, card_ink);
        sim_fill_rect(126, 110 + (k % 3) * 4, 22, 2, card_ink);
    }

    /* Emerald Green tall prism bar (right bench) */
    sim_fill_rect(182, 124, 28, 6, sim_rgb_boost(12, 14, 18, boost / 3));
    sim_fill_rect(182, 58, 24, 66, sim_rgb_boost(99, 194, 112, boost / 2));
    sim_fill_rect(182, 58, 5, 66, sim_rgb_boost(138, 224, 150, boost / 2));
    sim_fill_rect(202, 58, 4, 66, sim_rgb_boost(64, 148, 78, boost / 2));

    /* 6-patch ColorChecker strip along lower desk foreground */
    static const uint32_t k_swatches[6] = {
        0xFF4C01u, 0x63C270u, 0x3B82F6u, 0xFDA711u, 0xE8362Du, 0xF2F0EAu
    };
    sim_fill_rect(14, 138, 212, 32, mp_rgb565_rgb(14, 15, 18));
    for (int i = 0; i < 6; i++) {
        uint32_t rgb = k_swatches[i];
        uint16_t sc = sim_rgb_boost((uint8_t)((rgb >> 16u) & 0xFFu),
                                    (uint8_t)((rgb >> 8u) & 0xFFu),
                                    (uint8_t)(rgb & 0xFFu), boost / 3);
        sim_fill_rect(18 + i * 35, 142, 30, 24, sc);
    }

    /* Smoothly moving Safety-Orange sphere (triggers GMM motion & Vision orb) */
    float a = (float)(seq % 720u) * 0.085f;
    int bx = 106 + (int)(mp_cosf(a) * 52.0f);
    int by = 40 + (int)(mp_sinf(a * 1.35f) * 12.0f);
    sim_fill_rect(bx - 16, 124, 32, 4, sim_rgb_boost(10, 12, 16, boost / 4));
    sim_draw_sphere(bx, by, 18, 255, 76, 1, boost);
}

static void render_sim_scene_colorlab(uint32_t seq, int boost)
{
    /* Scene 1: Pantone / Design Color Lab matrix + neutral grayscale step wedge */
    sim_fill_rect(0, 0, SIM_CAM_W, SIM_CAM_H, sim_rgb_boost(20, 22, 26, boost / 2));
    static const uint32_t k_lab[8] = {
        0xFF4C01u, 0x63C270u, 0x3B82F6u, 0xFDA711u,
        0xE8362Du, 0x8B5CF6u, 0x06B6D4u, 0xF2F0EAu
    };
    for (int i = 0; i < 8; i++) {
        int col = i % 4;
        int row = i / 4;
        int px = 14 + col * 55;
        int py = 14 + row * 64;
        uint32_t rgb = k_lab[i];
        uint16_t sc = sim_rgb_boost((uint8_t)((rgb >> 16u) & 0xFFu),
                                    (uint8_t)((rgb >> 8u) & 0xFFu),
                                    (uint8_t)(rgb & 0xFFu), boost / 3);
        sim_fill_rect(px - 2, py - 2, 51, 58, mp_rgb565_rgb(12, 13, 16));
        sim_fill_rect(px, py, 47, 54, sc);
    }
    /* Bottom 8-step grayscale wedge */
    for (int g = 0; g < 8; g++) {
        uint8_t v = (uint8_t)(20 + g * 32);
        sim_fill_rect(14 + g * 27, 146, 25, 22, sim_rgb_boost(v, v, v, boost / 3));
    }
    /* Gentle moving warm highlight bead so sequence remains visibly live */
    float a = (float)(seq % 360u) * 0.06f;
    int hx = 120 + (int)(mp_cosf(a) * 84.0f);
    sim_draw_sphere(hx, 136, 4, 255, 220, 180, 0);
}

static void render_sim_scene_motion(uint32_t seq, int boost)
{
    /* Scene 2: Darkroom calibrated motion arena with textured static grid & dual moving orbs */
    sim_draw_studio_backdrop(142, boost, false);
    uint16_t grid_c = sim_rgb_boost(46, 50, 60, boost / 2);
    for (int x = 24; x < SIM_CAM_W; x += 24) sim_fill_rect(x, 8, 1, 130, grid_c);
    for (int y = 24; y < 142; y += 24) sim_fill_rect(8, y, SIM_CAM_W - 16, 1, grid_c);

    /* Primary kinetic pendulum bob (Safety Orange) */
    float a = (float)(seq % 720u) * 0.11f;
    float ang = mp_sinf(a) * 0.95f;
    int px = 120 + (int)(mp_sinf(ang) * 78.0f);
    int py = 26 + (int)(mp_cosf(ang) * 74.0f);
    /* Crisp pendulum arm from top pivot */
    for (int s = 0; s <= 40; s++) {
        int lx = 120 + ((px - 120) * s) / 40;
        int ly = 14 + ((py - 14) * s) / 40;
        sim_put_px(lx, ly, sim_rgb_boost(160, 166, 178, boost / 2));
        sim_put_px(lx + 1, ly, sim_rgb_boost(120, 126, 138, boost / 2));
    }
    sim_draw_sphere(px, py, 20, 255, 76, 1, boost);

    /* Secondary counter-orbiting Emerald target (multi-box tracking showcase) */
    int qx = 120 - (int)(mp_cosf(a * 0.8f) * 68.0f);
    int qy = 112 + (int)(mp_sinf(a * 1.6f) * 16.0f);
    sim_draw_sphere(qx, qy, 13, 99, 194, 112, boost);
}

static void render_sim_scene_target(uint32_t seq, int boost)
{
    /* Scene 3: High-contrast geometric shape & optical sharpness calibration chart */
    sim_fill_rect(0, 0, SIM_CAM_W, SIM_CAM_H, sim_rgb_boost(24, 26, 32, boost / 2));
    uint16_t ivory = sim_rgb_boost(232, 230, 224, boost / 3);
    uint16_t ink = mp_rgb565_rgb(16, 18, 22);
    sim_fill_rect(14, 12, 212, 156, ivory);
    sim_fill_rect(14, 12, 212, 2, ink);
    sim_fill_rect(14, 166, 212, 2, ink);

    /* 1. Flame Red sphere (top-left) */
    sim_draw_sphere(62, 54, 22, 232, 54, 45, boost / 2);

    /* 2. Cobalt Blue crisp square (bottom-left) */
    sim_fill_rect(40, 102, 44, 44, sim_rgb_boost(59, 130, 246, boost / 2));

    /* 3. Emerald Green elongated bar (top-right) */
    sim_fill_rect(122, 36, 82, 22, sim_rgb_boost(99, 194, 112, boost / 2));

    /* 4. High-contrast QR finder + resolution grating (bottom-right) */
    sim_draw_qr_finder(126, 84, 3, ink, ivory);
    sim_draw_qr_finder(176, 84, 3, ink, ivory);
    sim_draw_qr_finder(126, 130, 3, ink, ivory);
    for (int k = 0; k < 6; k++) {
        sim_fill_rect(164 + k * 6, 114, 3, 38, ink);
    }
    /* Tiny live scan pulse tick so frames stay alive */
    int tx = 20 + (int)((seq * 3u) % 196u);
    sim_fill_rect(tx, 160, 8, 3, mp_rgb565(0xFF4C01u));
}

static void render_sim_camera(uint32_t seq, bool flash)
{
    int boost = flash ? 28 : 0;
    switch (s_cam_scene) {
    case 1u: render_sim_scene_colorlab(seq, boost); break;
    case 2u: render_sim_scene_motion(seq, boost);   break;
    case 3u: render_sim_scene_target(seq, boost);   break;
    case 0u:
    default: render_sim_scene_studio(seq, boost);   break;
    }
}

bool mp_hw_camera_grab(mp_ctx_t *ctx, const uint16_t **out_rgb565, int *out_w, int *out_h, uint32_t *out_seq)
{
    if (!ctx || !ctx->sensors || !ctx->sensors->camera_ready) return false;
    s_cam_seq++;
    render_sim_camera(s_cam_seq, s_cam_flash);
    if (out_rgb565) *out_rgb565 = s_cam_buf;
    if (out_w) *out_w = SIM_CAM_W;
    if (out_h) *out_h = SIM_CAM_H;
    if (out_seq) *out_seq = s_cam_seq;
    return true;
}

bool mp_hw_camera_copy_latest(mp_ctx_t *ctx, uint16_t *dst_rgb565, size_t cap_pixels,
                              int *out_w, int *out_h, uint32_t *out_seq)
{
    if (!ctx || !dst_rgb565 || cap_pixels == 0u) return false;
    const uint16_t *frame = NULL;
    int w = 0, h = 0;
    uint32_t seq = 0u;
    bool ok = ctx->camera_grab_frame
        ? ctx->camera_grab_frame(ctx, &frame, &w, &h, &seq)
        : mp_hw_camera_grab(ctx, &frame, &w, &h, &seq);
    if (!ok || !frame || w <= 0 || h <= 0 || (size_t)w * (size_t)h > cap_pixels) return false;
    memcpy(dst_rgb565, frame, (size_t)w * (size_t)h * sizeof(uint16_t));
    if (out_w) *out_w = w;
    if (out_h) *out_h = h;
    if (out_seq) *out_seq = seq;
    return true;
}

bool mp_hw_camera_is_uniform(const uint16_t *rgb565, int w, int h)
{
    if (!rgb565 || w <= 2 || h <= 2) return true;
    uint16_t p0 = rgb565[(h / 2) * w + (w / 2)];
    int r0 = (int)((p0 >> 11) & 31u);
    int g0 = (int)((p0 >> 5) & 63u);
    int b0 = (int)(p0 & 31u);
    int max_diff = 0;
    static const int k_num[3] = {1, 2, 3};
    for (int iy = 0; iy < 3; ++iy) {
        int sy = (h * k_num[iy]) / 4;
        for (int ix = 0; ix < 3; ++ix) {
            int sx = (w * k_num[ix]) / 4;
            uint16_t p = rgb565[sy * w + sx];
            int dr = (int)((p >> 11) & 31u) - r0;
            int dg = (int)((p >> 5) & 63u) - g0;
            int db = (int)(p & 31u) - b0;
            if (dr < 0) dr = -dr;
            if (dg < 0) dg = -dg;
            if (db < 0) db = -db;
            int d = dr + (dg >> 1) + db;
            if (d > max_diff) max_diff = d;
        }
    }
    return max_diff <= 2;
}

bool mp_hw_camera_save_ex(mp_ctx_t *ctx, const uint16_t *rgb565, int w, int h,
                          bool mirror_x, bool is_sentry, char *out_name, size_t cap)
{
    if (!rgb565 || w <= 0 || h <= 0) return false;
    uint32_t epoch_s = (ctx && ctx->sensors) ? ctx->sensors->epoch_s : 0u;
    if (mp_storage_is_mounted()) {
        return mp_storage_photo_save(rgb565, w, h, mirror_x, is_sentry, epoch_s, out_name, cap);
    }
    if (!s_photos) return false;
    int slot;
    if (s_photo_count < SIM_PHOTO_MAX) {
        slot = s_photo_count++;
    } else {
        memmove(&s_photos[0], &s_photos[1], sizeof(sim_photo_t) * (SIM_PHOTO_MAX - 1));
        slot = SIM_PHOTO_MAX - 1;
    }
    sim_photo_t *p = &s_photos[slot];
    p->meta.is_sentry = is_sentry;
    p->meta.epoch_s = epoch_s;
    p->meta.width = SIM_CAM_W;
    p->meta.height = SIM_CAM_H;
    snprintf(p->meta.name, sizeof(p->meta.name), "%s_%03u.rgb",
             is_sentry ? "SENTRY" : "IMG", (unsigned)(s_cam_seq % 1000u));
    if (w == SIM_CAM_W && h == SIM_CAM_H && !mirror_x) {
        memcpy(p->pixels, rgb565, sizeof(p->pixels));
    } else {
        for (int y = 0; y < SIM_CAM_H; y++) {
            int sy = (y * h) / SIM_CAM_H;
            for (int x = 0; x < SIM_CAM_W; x++) {
                int sx = (x * w) / SIM_CAM_W;
                if (mirror_x) sx = (w - 1) - sx;
                p->pixels[y * SIM_CAM_W + x] = rgb565[sy * w + sx];
            }
        }
    }
    if (out_name && cap > 0) snprintf(out_name, cap, "%s", p->meta.name);
    return true;
}

bool mp_hw_camera_save(mp_ctx_t *ctx, const uint16_t *rgb565, int w, int h, bool is_sentry, char *out_name, size_t cap)
{
    return mp_hw_camera_save_ex(ctx, rgb565, w, h, false, is_sentry, out_name, cap);
}

void mp_hw_camera_mcp_hold(bool hold) { s_cam_mcp_held = hold; }
bool mp_hw_camera_mcp_is_held(void) { return s_cam_mcp_held; }

bool mp_hw_camera_wait_frame_copy(uint16_t *dst_rgb565, int *out_w, int *out_h,
                                  bool *out_front_facing, uint32_t timeout_ms)
{
    (void)timeout_ms;
    if (!dst_rgb565) return false;
    s_cam_seq++;
    render_sim_camera(s_cam_seq, s_cam_flash);
    memcpy(dst_rgb565, s_cam_buf, sizeof(s_cam_buf));
    if (out_w) *out_w = SIM_CAM_W;
    if (out_h) *out_h = SIM_CAM_H;
    if (out_front_facing) *out_front_facing = false;
    return true;
}

void mp_hw_camera_set_flash(mp_ctx_t *ctx, bool on)
{
    s_cam_flash = on;
    if (ctx && ctx->sensors) ctx->sensors->camera_flash_on = on;
}

int mp_hw_photo_count(void)
{
    if (mp_storage_is_mounted()) return mp_storage_photo_count();
    return s_photo_count;
}

bool mp_hw_photo_meta(int index, mp_photo_meta_t *out)
{
    if (!out) return false;
    if (mp_storage_is_mounted()) {
        mp_storage_photo_info_t pi;
        if (!mp_storage_photo_info(index, &pi)) return false;
        memset(out, 0, sizeof(*out));
        snprintf(out->name, sizeof(out->name), "%s", pi.name);
        out->is_sentry = pi.is_sentry;
        out->epoch_s = pi.epoch_s;
        out->width = pi.width;
        out->height = pi.height;
        return true;
    }
    if (!s_photos || index < 0 || index >= s_photo_count) return false;
    *out = s_photos[index].meta;
    return true;
}

bool mp_hw_photo_read_rgb565(int index, uint16_t *dst, int dst_w, int dst_h)
{
    if (!dst || dst_w <= 0 || dst_h <= 0) return false;
    if (mp_storage_is_mounted()) {
        return mp_storage_photo_read_rgb565(index, dst, dst_w, dst_h);
    }
    if (!s_photos || index < 0 || index >= s_photo_count) return false;
    const uint16_t *src = s_photos[index].pixels;
    for (int y = 0; y < dst_h; y++) {
        int sy = (y * SIM_CAM_H) / dst_h;
        for (int x = 0; x < dst_w; x++) {
            int sx = (x * SIM_CAM_W) / dst_w;
            dst[y * dst_w + x] = src[sy * SIM_CAM_W + sx];
        }
    }
    return true;
}

bool mp_hw_photo_delete(int index)
{
    if (mp_storage_is_mounted()) {
        return mp_storage_photo_delete(index);
    }
    if (!s_photos || index < 0 || index >= s_photo_count) return false;
    if (index + 1 < s_photo_count) {
        memmove(&s_photos[index], &s_photos[index + 1],
                sizeof(sim_photo_t) * (size_t)(s_photo_count - index - 1));
    }
    s_photo_count--;
    return true;
}

bool mp_hw_echo_save(mp_audio_t *a, int slot)
{
    if (!a || slot < 0 || slot >= MP_ECHO_SLOTS) return false;
    if (!mp_storage_is_mounted()) return false;
    uint32_t max_n = (a->rec_cap_samples > 0u) ? a->rec_cap_samples : (MP_AUDIO_RATE * 10u);
    int16_t *tmp = (int16_t *)calloc(max_n, sizeof(int16_t));
    if (!tmp) return false;
    uint32_t n = mp_audio_echo_copy_pcm(a, slot, tmp, max_n);
    bool ok = (n > 0u) && mp_storage_echo_save(slot, tmp, n);
    free(tmp);
    return ok;
}

bool mp_hw_echo_ensure_loaded(mp_audio_t *a, int slot)
{
    if (!a || slot < 0 || slot >= MP_ECHO_SLOTS) return false;
    if (mp_audio_echo_samples(a, slot) > 0u) return true;
    if (!mp_storage_is_mounted()) return false;
    uint32_t max_n = (a->rec_cap_samples > 0u) ? a->rec_cap_samples : (MP_AUDIO_RATE * 10u);
    int16_t *tmp = (int16_t *)calloc(max_n, sizeof(int16_t));
    if (!tmp) return false;
    uint32_t n = 0u;
    bool ok = mp_storage_echo_load(slot, tmp, max_n, &n) && (n > 0u) &&
              mp_audio_echo_load_pcm(a, slot, tmp, n);
    free(tmp);
    return ok;
}

bool mp_hw_echo_delete(mp_audio_t *a, int slot)
{
    if (slot < 0 || slot >= MP_ECHO_SLOTS) return false;
    if (a) mp_audio_echo_delete(a, slot);
    if (mp_storage_is_mounted()) (void)mp_storage_echo_delete(slot);
    return true;
}

void mp_hw_storage_wipe_pocket(mp_audio_t *a)
{
    mp_transfer_http_stop();
    mp_transfer_ble_stop();
    if (a) {
        for (int i = 0; i < MP_ECHO_SLOTS; ++i) {
            mp_audio_echo_delete(a, i);
        }
    }
    mp_storage_wipe_pocket();
    s_photo_count = 0;
}

bool mp_hw_transfer_wifi_start(bool prefer_hotspot)
{
    return mp_transfer_http_start(prefer_hotspot);
}

void mp_hw_transfer_wifi_stop(void)
{
    mp_transfer_http_stop();
}

bool mp_hw_transfer_ble_start(void)
{
    return mp_transfer_ble_start();
}

void mp_hw_transfer_ble_stop(void)
{
    mp_transfer_ble_stop();
}

void mp_hw_transfer_get_status(mp_transfer_status_t *out)
{
    if (!out) return;
    memset(out, 0, sizeof(*out));

    mp_storage_info_t si;
    mp_storage_get_info(&si);
    out->nand_mounted = si.mounted;
    out->nand_total_kb = si.total_kb;
    out->nand_used_kb = si.used_kb;
    out->photo_count = si.mounted ? si.photo_count : (uint16_t)s_photo_count;
    out->echo_count = si.echo_count;

    mp_transfer_http_status_t hs;
    mp_transfer_http_get_status(&hs);
    out->http_running = hs.running;
    out->ap_active = hs.ap_active;
    out->ap_connected = hs.ap_connected;
    out->http_port = hs.port;
    out->http_downloads = hs.downloads;
    out->http_uploads = hs.uploads;
    memcpy(out->qr_url, hs.qr_url, sizeof(out->qr_url));
    snprintf(out->wifi_url, sizeof(out->wifi_url), "%s", hs.wifi_url);
    snprintf(out->mdns_url, sizeof(out->mdns_url), "%s", hs.mdns_url);
    snprintf(out->ap_ssid, sizeof(out->ap_ssid), "%s", hs.ap_ssid);
    snprintf(out->ap_pass, sizeof(out->ap_pass), "%s", hs.ap_pass);
    snprintf(out->last_file, sizeof(out->last_file), "%s", hs.last_file);

    mp_transfer_ble_status_t bs;
    mp_transfer_ble_get_status(&bs);
    out->ble_supported = bs.supported;
    out->ble_advertising = bs.advertising;
    out->ble_connected = bs.connected;
    out->ble_busy = bs.busy;
    out->ble_mtu = bs.mtu;
    out->ble_progress_pct = bs.progress_pct;
    out->ble_transfers = bs.transfers;
    snprintf(out->ble_name, sizeof(out->ble_name), "%s", bs.name);
    if (!out->last_file[0] && bs.last_file[0]) {
        snprintf(out->last_file, sizeof(out->last_file), "%s", bs.last_file);
    }
}

bool mp_hw_qr_render(const char *text, int size, uint8_t *bits, int stride)
{
    if (!text || !text[0] || size <= 0 || !bits || stride < MOSAICO_QR_MIN_STRIDE(size)) {
        return false;
    }
    return mosaico_qr_render(text, (uint32_t)strlen(text), (int32_t)size, true, bits, (int32_t)stride);
}

bool mp_hw_xiaozhi_retry_binding(void)
{
    return false;
}

static struct {
    char ssids[16][33];
    int8_t rssis[16];
    bool secured[16];
    size_t count;
    uint32_t scan_gen;
    char remembered[MP_WIFI_REMEMBERED_MAX][33];
    size_t remembered_count;
    char last_ssid[33];
    char last_pass[65];
    unsigned connect_count;
    unsigned forget_count;
    uint32_t change_seq;
    uint8_t change_status;
} s_sim_wifi;

static int sim_wifi_find_remembered(const char *ssid)
{
    if (!ssid || !ssid[0]) return -1;
    for (size_t i = 0u; i < s_sim_wifi.remembered_count && i < MP_WIFI_REMEMBERED_MAX; ++i) {
        if (strcmp(s_sim_wifi.remembered[i], ssid) == 0) return (int)i;
    }
    return -1;
}

static void sim_wifi_promote_internal(const char *ssid)
{
    if (!ssid || !ssid[0]) return;
    char copy[33];
    snprintf(copy, sizeof(copy), "%s", ssid);
    int idx = sim_wifi_find_remembered(copy);
    size_t last = idx >= 0 ? (size_t)idx
                : (s_sim_wifi.remembered_count < MP_WIFI_REMEMBERED_MAX
                       ? s_sim_wifi.remembered_count
                       : MP_WIFI_REMEMBERED_MAX - 1u);
    for (size_t i = last; i > 0u; --i) {
        memcpy(s_sim_wifi.remembered[i], s_sim_wifi.remembered[i - 1u], 33u);
    }
    memcpy(s_sim_wifi.remembered[0], copy, 33u);
    if (idx < 0 && s_sim_wifi.remembered_count < MP_WIFI_REMEMBERED_MAX) {
        s_sim_wifi.remembered_count++;
    }
}

void mp_sim_wifi_reset(void)
{
    memset(&s_sim_wifi, 0, sizeof(s_sim_wifi));
}

void mp_sim_wifi_set_scan(const char ssids[][33], const int8_t rssis[],
                          const bool secured[], size_t count)
{
    if (count > 16u) count = 16u;
    s_sim_wifi.count = count;
    for (size_t i = 0u; i < count; ++i) {
        memcpy(s_sim_wifi.ssids[i], ssids[i], 33u);
        s_sim_wifi.ssids[i][32] = '\0';
        s_sim_wifi.rssis[i] = rssis[i];
        s_sim_wifi.secured[i] = secured[i];
    }
    s_sim_wifi.scan_gen++;
}

void mp_sim_wifi_set_remembered(const char *ssid)
{
    memset(s_sim_wifi.remembered, 0, sizeof(s_sim_wifi.remembered));
    s_sim_wifi.remembered_count = 0u;
    if (ssid && ssid[0]) sim_wifi_promote_internal(ssid);
}

void mp_sim_wifi_add_remembered(const char *ssid)
{
    if (!ssid || !ssid[0]) return;
    if (sim_wifi_find_remembered(ssid) >= 0) return;
    if (s_sim_wifi.remembered_count >= MP_WIFI_REMEMBERED_MAX) return;
    snprintf(s_sim_wifi.remembered[s_sim_wifi.remembered_count++], 33u, "%s", ssid);
}

void mp_sim_wifi_complete_connect(uint8_t status)
{
    if (status == 1u && s_sim_wifi.last_ssid[0]) {
        sim_wifi_promote_internal(s_sim_wifi.last_ssid);
    }
    s_sim_wifi.change_status = status;
    s_sim_wifi.change_seq++;
}

void mp_sim_wifi_last_connect(char ssid_out[33], char pass_out[65], unsigned *count_out)
{
    if (ssid_out) memcpy(ssid_out, s_sim_wifi.last_ssid, 33u);
    if (pass_out) memcpy(pass_out, s_sim_wifi.last_pass, 65u);
    if (count_out) *count_out = s_sim_wifi.connect_count;
}

unsigned mp_sim_wifi_forget_count(void)
{
    return s_sim_wifi.forget_count;
}

void mp_hw_wifi_scan_start(mp_ctx_t *ctx)
{
    (void)ctx;
    s_sim_wifi.scan_gen++;
}

uint32_t mp_hw_wifi_scan_generation(void)
{
    return s_sim_wifi.scan_gen;
}

size_t mp_hw_wifi_scan_copy(mp_ctx_t *ctx, char ssids[][33], int8_t rssis[], bool secured[], size_t cap)
{
    (void)ctx;
    if (!ssids || !rssis || !secured || cap == 0u) return 0u;
    size_t n = s_sim_wifi.count < cap ? s_sim_wifi.count : cap;
    for (size_t i = 0u; i < n; ++i) {
        memcpy(ssids[i], s_sim_wifi.ssids[i], 33u);
        rssis[i] = s_sim_wifi.rssis[i];
        secured[i] = s_sim_wifi.secured[i];
    }
    return n;
}

bool mp_hw_wifi_is_remembered(const char *ssid)
{
    return sim_wifi_find_remembered(ssid) >= 0;
}

size_t mp_hw_wifi_remembered_copy(char out_ssids[][33], size_t cap)
{
    if (!out_ssids || cap == 0u) return 0u;
    size_t n = s_sim_wifi.remembered_count < cap ? s_sim_wifi.remembered_count : cap;
    for (size_t i = 0u; i < n; ++i) {
        memcpy(out_ssids[i], s_sim_wifi.remembered[i], 33u);
    }
    return n;
}

int mp_hw_wifi_connect(const char *ssid, const char *password)
{
    if (!ssid || !ssid[0] || !password) return -1;
    size_t plen = strlen(password);
    if (plen != 0u && (plen < 8u || plen > 64u)) return -1;
    snprintf(s_sim_wifi.last_ssid, sizeof(s_sim_wifi.last_ssid), "%s", ssid);
    snprintf(s_sim_wifi.last_pass, sizeof(s_sim_wifi.last_pass), "%s", password);
    s_sim_wifi.connect_count++;
    return 0;
}

bool mp_hw_wifi_forget_ssid(const char *ssid)
{
    if (!ssid || !ssid[0]) {
        if (s_sim_wifi.remembered_count > 0u) {
            return mp_hw_wifi_forget_ssid(s_sim_wifi.remembered[0]);
        }
        s_sim_wifi.forget_count++;
        return true;
    }
    int idx = sim_wifi_find_remembered(ssid);
    if (idx >= 0) {
        for (size_t i = (size_t)idx; i + 1u < s_sim_wifi.remembered_count; ++i) {
            memcpy(s_sim_wifi.remembered[i], s_sim_wifi.remembered[i + 1u], 33u);
        }
        memset(s_sim_wifi.remembered[--s_sim_wifi.remembered_count], 0, 33u);
    }
    s_sim_wifi.forget_count++;
    return true;
}

bool mp_hw_wifi_forget(void)
{
    return mp_hw_wifi_forget_ssid(NULL);
}

bool mp_hw_wifi_promote_ssid(const char *ssid)
{
    if (sim_wifi_find_remembered(ssid) < 0) return false;
    sim_wifi_promote_internal(ssid);
    return true;
}

bool mp_hw_wifi_change_snapshot(uint32_t *out_seq, uint8_t *out_status)
{
    if (out_seq) *out_seq = s_sim_wifi.change_seq;
    if (out_status) *out_status = s_sim_wifi.change_status;
    return true;
}

size_t mp_hw_wifi_scan_copy_rich(mp_ctx_t *ctx, mp_wifi_ap_rich_t *out, size_t cap, uint32_t *out_seq)
{
    (void)ctx;
    (void)out;
    (void)cap;
    if (out_seq) *out_seq = 0u;
    return 0u;
}
