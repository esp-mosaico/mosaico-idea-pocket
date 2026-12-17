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

void mp_transfer_ble_set_echo_delete_cb(mp_transfer_ble_echo_del_cb_t cb);
bool mp_transfer_ble_start(void);
void mp_transfer_ble_stop(void);
void mp_transfer_ble_get_status(mp_transfer_ble_status_t *out);

/* Pure protocol parser shared by ESP32-S31 GATT handler and Host ASan/UBSan tests */
bool mp_ble_proto_parse_cmd(const char *raw, size_t len, mp_ble_cmd_t *out);

#ifdef __cplusplus
}
#endif
