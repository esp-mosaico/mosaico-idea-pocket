// SPDX-License-Identifier: Apache-2.0
/**
 * On-demand NimBLE BLE Peripheral GATT File Transfer Server for Mosaico Pocket.
 *
 * Service UUID : 4D500001-504F-434B-4554-5452414E5346
 * Control Char : 4D500002-504F-434B-4554-5452414E5346 (READ|WRITE|NOTIFY)
 * Data Char    : 4D500003-504F-434B-4554-5452414E5346 (NOTIFY)
 *
 * Uses exactly 2 CCCDs, MTU=256, PSRAM NimBLE pools on Core 0 to satisfy the
 * framework's PRODUCT_NIMBLE_REQUIRED contract cleanly.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    MP_BLE_CMD_INVALID = 0,
    MP_BLE_CMD_LIST,
    MP_BLE_CMD_STATUS,
    MP_BLE_CMD_GET_PHOTO,
    MP_BLE_CMD_GET_ECHO,
    MP_BLE_CMD_DEL_PHOTO,
    MP_BLE_CMD_DEL_ECHO,
    MP_BLE_CMD_STOP,
} mp_ble_cmd_kind_t;

typedef struct {
    mp_ble_cmd_kind_t kind;
    char filename[36];
} mp_ble_cmd_t;

typedef struct {
    bool supported;
    bool advertising;
    bool connected;
    bool busy;
    uint16_t mtu;
    uint8_t progress_pct;
    uint32_t transfers;
    char name[28];
    char last_file[36];
} mp_transfer_ble_status_t;

typedef void (*mp_transfer_ble_echo_del_cb_t)(int slot);

typedef struct {
    char name[33];
    uint8_t addr[6];   /* big-endian display order */
    int8_t rssi;
    uint8_t addr_type; /* 0 = public, 1 = random */
    bool connectable;
    uint32_t last_seen_ms;
} mp_ble_peer_t;

void mp_transfer_ble_set_echo_delete_cb(mp_transfer_ble_echo_del_cb_t cb);
bool mp_transfer_ble_start(void);
void mp_transfer_ble_stop(void);
void mp_transfer_ble_get_status(mp_transfer_ble_status_t *out);

/* On-demand bounded BLE Observer scan sharing the NimBLE host on Core 0. */
bool mp_ble_scan_supported(void);
bool mp_ble_scan_start(void);
void mp_ble_scan_stop(void);
size_t mp_ble_scan_copy(mp_ble_peer_t *out, size_t cap, uint32_t *out_seq, bool *out_active);

/* Pure protocol & AD parsers shared by ESP32-S31 and Host ASan/UBSan tests */
bool mp_ble_proto_parse_cmd(const char *raw, size_t len, mp_ble_cmd_t *out);
void mp_ble_parse_ad_name(const uint8_t *ad, size_t len, char *out, size_t cap);

#ifdef __cplusplus
}
#endif
