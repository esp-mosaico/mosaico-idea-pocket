// SPDX-License-Identifier: Apache-2.0
/**
 * On-demand Wi-Fi HTTP media transfer server for Mosaico Pocket.
 *
 * Send or receive photos and recordings from a phone browser with the current
 * QR session key over either:
 *  - Same-LAN Wi-Fi STA (http://<ip>:8088 and http://<mdns>.local:8088), or
 *  - Private Session AP (Wi-Fi join QR followed by http://192.168.4.1/).
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MP_TRANSFER_HTTP_PORT 8088u
#define MP_TRANSFER_PORTAL_PORT 80u

typedef void (*mp_transfer_echo_deleted_cb_t)(int slot);

typedef struct {
    bool running;
    bool ap_active;
    bool ap_connected;
    uint16_t port;
    uint32_t downloads;
    uint32_t uploads;
    char qr_url[80]; /* Display-only Wi-Fi credentials or URL. Never expose over MCP. */
    char wifi_url[64];
    char mdns_url[64];
    char ap_ssid[36];
    char ap_pass[20];
    char last_file[36];
} mp_transfer_http_status_t;

void mp_transfer_http_set_echo_delete_cb(mp_transfer_echo_deleted_cb_t cb);
bool mp_transfer_http_start(bool prefer_hotspot);
/* Read-only hotspot for the one file selected on Pocket. */
bool mp_transfer_http_send(const char *file);
void mp_transfer_http_stop(void);
void mp_transfer_http_poll(void);
void mp_transfer_http_get_status(mp_transfer_http_status_t *out);
#ifndef ESP_PLATFORM
void mp_transfer_http_sim_peer(bool connected);
#endif

/* Custom on-demand portal app sharing the single httpd/Session-AP instance.
 * Starting one portal stops any active Vault or custom portal cleanly. */
typedef struct {
    const char *tag;
    uint8_t max_routes;
    bool multi_client; /* Increase socket budget for party rooms (up to 8 phones) */
    bool (*register_routes)(void *httpd_handle, void *user_ctx);
    void (*on_stop)(void *user_ctx);
    void *user_ctx;
} mp_portal_app_t;

bool mp_transfer_http_start_custom(bool prefer_hotspot, const mp_portal_app_t *app);
void mp_transfer_http_stop_tag(const char *tag);
const char *mp_transfer_http_active_tag(void);
bool mp_transfer_http_check_auth(void *httpd_req);
int mp_transfer_http_send_gzip_html(void *httpd_req, const char *gz, size_t len);
bool mp_transfer_http_read_body(void *httpd_req, void *dst, size_t max_len, size_t *out_len);

/* Shared allocation bound for HTTP /api/list and BLE LIST. */
size_t mp_transfer_list_capacity(void);
/* Returns zero instead of publishing a truncated list. */
size_t mp_transfer_build_list_json(char *buf, size_t cap);

/* Pure HTTP Range & Cookie parsers shared by ESP32-S31 and Host ASan/UBSan tests. */
typedef enum {
    MP_HTTP_RANGE_NONE = 0,
    MP_HTTP_RANGE_OK,
    MP_HTTP_RANGE_UNSATISFIABLE,
} mp_http_range_status_t;

mp_http_range_status_t mp_http_parse_range(const char *hdr, uint32_t total_size,
                                           uint32_t *out_start, uint32_t *out_end);
bool mp_http_extract_cookie(const char *cookie_hdr, const char *name,
                            char *out_val, size_t cap);

#ifdef __cplusplus
}
#endif
