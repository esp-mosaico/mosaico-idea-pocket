// SPDX-License-Identifier: Apache-2.0
/**
 * Platform hardware/subboard abstraction shared by ESP32-S31 firmware and
 * Host PC simulator.
 */
#pragma once

#include "mp_app.h"
#include "mp_shell.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    char name[32];
    bool is_sentry;
    uint32_t epoch_s;
    uint16_t width;
    uint16_t height;
} mp_photo_meta_t;

void mp_hw_init(mp_shell_t *sh);
void mp_hw_deinit(void);
void mp_hw_poll_sensors(mp_shell_t *sh, uint32_t now_ms);
uint32_t mp_hw_current_epoch_s(void);

/* Vault photo listing & loading (SPI NAND flash on ESP32-S31, local dir/ring on PC sim) */
int mp_hw_photo_count(void);
bool mp_hw_photo_meta(int index, mp_photo_meta_t *out);
bool mp_hw_photo_read_rgb565(int index, uint16_t *dst, int dst_w, int dst_h);
bool mp_hw_photo_delete(int index);

/* Echo WAV persistence on SPI NAND Flash (16 kHz 16-bit mono .wav) */
bool mp_hw_echo_save(mp_audio_t *a, int slot);
bool mp_hw_echo_ensure_loaded(mp_audio_t *a, int slot);
bool mp_hw_echo_delete(mp_audio_t *a, int slot);
void mp_hw_storage_wipe_pocket(mp_audio_t *a);

/* Wireless Phone Transfer (Wi-Fi HTTP Server + Session AP + NimBLE BLE GATT) */
typedef struct {
    bool nand_mounted;
    uint32_t nand_total_kb;
    uint32_t nand_used_kb;
    uint16_t photo_count;
    uint16_t echo_count;

    bool http_running;
    bool ap_active;
    bool ap_connected;
    uint16_t http_port;
    uint32_t http_downloads;
    uint32_t http_uploads;
    char qr_url[80]; /* Display-only Wi-Fi credentials or URL. Never expose over MCP. */
    char wifi_url[64];
    char mdns_url[64];
    char ap_ssid[36];
    char ap_pass[20];
    char last_file[36];

    bool ble_supported;
    bool ble_advertising;
    bool ble_connected;
    bool ble_busy;
    uint16_t ble_mtu;
    uint8_t ble_progress_pct;
    uint32_t ble_transfers;
    char ble_name[28];
} mp_transfer_status_t;

bool mp_hw_transfer_wifi_start(bool prefer_hotspot);
void mp_hw_transfer_wifi_stop(void);
bool mp_hw_transfer_ble_start(void);
void mp_hw_transfer_ble_stop(void);
void mp_hw_transfer_get_status(mp_transfer_status_t *out);
bool mp_hw_qr_render(const char *text, int size, uint8_t *bits, int stride);
bool mp_hw_xiaozhi_retry_binding(void);

/* Hardware action primitives */
void mp_hw_haptic(mp_ctx_t *ctx, mp_haptic_t pat);
void mp_hw_haptic_pwm(mp_ctx_t *ctx, uint8_t strength_pct);
void mp_hw_set_interact_leds(mp_ctx_t *ctx, const uint32_t rgb6[6]);
void mp_hw_send_ir_nec(mp_ctx_t *ctx, uint16_t addr, uint16_t cmd);
bool mp_hw_camera_grab(mp_ctx_t *ctx, const uint16_t **out_rgb565, int *out_w, int *out_h, uint32_t *out_seq);
bool mp_hw_camera_copy_latest(mp_ctx_t *ctx, uint16_t *dst_rgb565, size_t cap_pixels,
                              int *out_w, int *out_h, uint32_t *out_seq);
bool mp_hw_camera_save(mp_ctx_t *ctx, const uint16_t *rgb565, int w, int h, bool is_sentry, char *out_name, size_t cap);
bool mp_hw_camera_save_ex(mp_ctx_t *ctx, const uint16_t *rgb565, int w, int h,
                          bool mirror_x, bool is_sentry, char *out_name, size_t cap);
bool mp_hw_camera_is_uniform(const uint16_t *rgb565, int w, int h);
void mp_hw_camera_set_flash(mp_ctx_t *ctx, bool on);
void mp_hw_set_camera_wanted(bool want);
void mp_hw_camera_mcp_hold(bool hold);
bool mp_hw_camera_mcp_is_held(void);
bool mp_hw_camera_wait_frame_copy(uint16_t *dst_rgb565, int *out_w, int *out_h,
                                  bool *out_front_facing, uint32_t timeout_ms);
typedef struct {
    char ssid[33];
    uint8_t bssid[6];
    int8_t rssi;
    uint8_t channel;
    bool secured;
    bool has_bssid;
} mp_wifi_ap_rich_t;

void mp_hw_wifi_scan_start(mp_ctx_t *ctx);
uint32_t mp_hw_wifi_scan_generation(void);
size_t mp_hw_wifi_scan_copy(mp_ctx_t *ctx, char ssids[][33], int8_t rssis[], bool secured[], size_t cap);
size_t mp_hw_wifi_scan_copy_rich(mp_ctx_t *ctx, mp_wifi_ap_rich_t *out, size_t cap, uint32_t *out_seq);
bool mp_hw_wifi_is_remembered(const char *ssid);
#define MP_WIFI_REMEMBERED_MAX 4u

/* 0 = accepted, -1 = invalid ssid/password, -2 = busy/unavailable */
int mp_hw_wifi_connect(const char *ssid, const char *password);
bool mp_hw_wifi_forget(void);
bool mp_hw_wifi_forget_ssid(const char *ssid);
bool mp_hw_wifi_promote_ssid(const char *ssid);
size_t mp_hw_wifi_remembered_copy(char out_ssids[][33], size_t cap);
/* status: 0=none, 1=connected, 2=connected_unsaved, 3=failed, 4=busy */
bool mp_hw_wifi_change_snapshot(uint32_t *out_seq, uint8_t *out_status);
#ifndef ESP_PLATFORM
void mp_sim_wifi_reset(void);
void mp_sim_wifi_set_scan(const char ssids[][33], const int8_t rssis[],
                          const bool secured[], size_t count);
void mp_sim_wifi_set_remembered(const char *ssid);
void mp_sim_wifi_add_remembered(const char *ssid);
void mp_sim_wifi_complete_connect(uint8_t status);
void mp_sim_wifi_last_connect(char ssid_out[33], char pass_out[65], unsigned *count_out);
unsigned mp_sim_wifi_forget_count(void);
#endif

#ifdef __cplusplus
}
#endif
