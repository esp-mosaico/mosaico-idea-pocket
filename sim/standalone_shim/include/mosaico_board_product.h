// SPDX-License-Identifier: Apache-2.0
/* Standalone host shim: board product-service contract types (ABI v1/v3). */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#include "esp_err.h"
#include "mosaico_board_subboard.h"
#include "mosaico_product.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MOSAICO_BOARD_CONFIG_ABI_VERSION                       1u
#define MOSAICO_BOARD_PRODUCT_STATE_MAX_BYTES                  4096u
#define MOSAICO_BOARD_PRODUCT_PCM_SAMPLE_RATE_HZ               16000u
#define MOSAICO_BOARD_PRODUCT_PCM_MAX_SAMPLES                  960u
#define MOSAICO_BOARD_PRODUCT_AUDIO_STREAM_PERIOD_SAMPLES      320u
#define MOSAICO_BOARD_PRODUCT_AUDIO_STREAM_QUEUE_PERIODS       8u
#define MOSAICO_BOARD_PRODUCT_AUDIO_STREAM_PRIME_PERIODS       3u
#define MOSAICO_BOARD_NETWORK_REALTIME_LEASE_MAX               8u
#define MOSAICO_BOARD_NETWORK_SESSION_AP_SSID_MAX_BYTES        32u
#define MOSAICO_BOARD_NETWORK_SESSION_AP_PASSPHRASE_BYTES      16u
#define MOSAICO_BOARD_NETWORK_SESSION_AP_IPV4_BYTES            16u

typedef uint32_t mosaico_board_network_realtime_lease_t;
#define MOSAICO_BOARD_NETWORK_REALTIME_LEASE_INVALID \
    ((mosaico_board_network_realtime_lease_t)0u)

typedef uint32_t mosaico_board_network_session_ap_t;
#define MOSAICO_BOARD_NETWORK_SESSION_AP_INVALID \
    ((mosaico_board_network_session_ap_t)0u)

typedef uint32_t mosaico_board_product_audio_stream_t;
#define MOSAICO_BOARD_PRODUCT_AUDIO_STREAM_INVALID \
    ((mosaico_board_product_audio_stream_t)0u)

struct esp_mcp_s;

typedef struct {
    const char *timezone;
    const char *server;
} mosaico_board_clock_config_t;

typedef struct {
    bool synchronized;
    time_t unix_time;
    struct tm local_time;
} mosaico_board_clock_snapshot_t;

typedef enum {
    MOSAICO_BOARD_NETWORK_OFFLINE = 0,
    MOSAICO_BOARD_NETWORK_CONNECTING,
    MOSAICO_BOARD_NETWORK_ONLINE,
    MOSAICO_BOARD_NETWORK_PROVISIONING,
    MOSAICO_BOARD_NETWORK_FAILED,
} mosaico_board_network_state_t;

typedef struct {
    mosaico_board_network_state_t state;
    char ssid[33];
    char ipv4[16];
    int8_t rssi;
    bool time_synchronized;
} mosaico_board_network_snapshot_t;

typedef struct {
    bool valid;
    uint32_t timestamp_ms;
    float acceleration_x_g;
    float acceleration_y_g;
    float acceleration_z_g;
} mosaico_board_motion_snapshot_t;

typedef bool (*mosaico_board_state_migrate_fn)(uint32_t stored_schema,
                                               const void *stored_data,
                                               size_t stored_size,
                                               void *current_data,
                                               size_t current_size,
                                               void *user_context);

typedef bool (*mosaico_board_state_validate_fn)(const void *data,
                                                size_t size,
                                                void *user_context);

typedef struct {
    uint32_t schema_version;
    void *data;
    size_t size;
    const void *defaults;
    mosaico_board_state_migrate_fn migrate;
    mosaico_board_state_validate_fn validate;
    void *user_context;
} mosaico_board_product_state_t;

typedef struct {
    const char *ap_ssid_prefix;
    const uint8_t *html;
    size_t html_size;
    const char *content_encoding;
    size_t request_body_limit;
    size_t response_limit;
    void *handle_request;
    void *user_context;
    const char *station_home;
} mosaico_board_portal_config_t;

typedef esp_err_t (*mosaico_board_mcp_register_tools_fn)(struct esp_mcp_s *engine,
                                                         void *user_context);

typedef struct {
    mosaico_board_mcp_register_tools_fn register_tools;
    void *user_context;
} mosaico_board_mcp_config_t;

typedef enum {
    MOSAICO_BOARD_AI_PROVIDER_XIAOZHI = 0,
    MOSAICO_BOARD_AI_PROVIDER_CLAW = 1,
} mosaico_board_ai_provider_t;

typedef struct {
    uint32_t abi_version;
    uint32_t struct_size;
    const mosaico_product_descriptor_t *product;
    const mosaico_board_clock_config_t *clock;
    const mosaico_board_product_state_t *product_state;
    const mosaico_board_portal_config_t *portal;
    const mosaico_board_mcp_config_t *mcp;
    const mosaico_board_subboard_config_t *subboards;
    mosaico_board_ai_provider_t ai_provider;
} mosaico_board_config_t;

#define MOSAICO_BOARD_CONFIG_INIT(product_descriptor) \
    { \
        .abi_version = MOSAICO_BOARD_CONFIG_ABI_VERSION, \
        .struct_size = sizeof(mosaico_board_config_t), \
        .product = (product_descriptor), \
        .ai_provider = MOSAICO_BOARD_AI_PROVIDER_XIAOZHI, \
    }

bool mosaico_board_start_ex(const mosaico_board_config_t *config);
bool mosaico_board_post_product_event(const mosaico_product_event_t *event);
bool mosaico_board_product_invalidate(uint32_t reason);
bool mosaico_board_product_state_save(void);

typedef struct {
    char ssid[33];
    int8_t rssi;
    bool secured;
} mosaico_board_wifi_ap_t;

size_t mosaico_board_network_scan_copy(mosaico_board_wifi_ap_t *out, size_t capacity);
esp_err_t mosaico_board_network_scan_request(void);

typedef esp_err_t (*mosaico_board_factory_reset_prepare_fn)(void *user_context);
void mosaico_board_set_factory_reset_prepare_cb(mosaico_board_factory_reset_prepare_fn cb,
                                                void *user_context);

typedef struct {
    void (*on_begin)(uint16_t count, void *user_context);
    void (*on_item)(const uint8_t *ssid, size_t ssid_len,
                    const uint8_t bssid[6], int8_t rssi,
                    uint8_t channel, bool secured, void *user_context);
    void (*on_end)(void *user_context);
} mosaico_board_wifi_scan_tap_t;

void mosaico_board_wifi_scan_tap_set(const mosaico_board_wifi_scan_tap_t *tap,
                                     void *user_context);

#ifdef __cplusplus
}
#endif
