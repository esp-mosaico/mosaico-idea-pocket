// SPDX-License-Identifier: Apache-2.0
/**
 * Asynchronous HTTPS IP-to-timezone lookup worker.
 *
 * Uses a PSRAM-allocated buffer and PSRAM task stack on ESP32-S31 so persistent
 * internal SRAM overhead stays near zero. Does not touch NVS or flash; the UI
 * loop polls mp_tz_net_tick() to apply and persist the resolved timezone.
 */
#pragma once

#include "mp_shell.h"
#include "mp_tz.h"

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    MP_TZ_NET_IDLE = 0,
    MP_TZ_NET_BUSY,
    MP_TZ_NET_OK,
    MP_TZ_NET_ERR,
} mp_tz_net_state_t;

void mp_tz_net_init(void);
void mp_tz_net_stop(void);
void mp_tz_net_wait_idle(uint32_t timeout_ms);
/* Reset boot-level auto-detection latch (e.g. after Reset Pocket). */
void mp_tz_net_reset_auto(void);
/* Trigger an immediate lookup (called from Settings -> Time Zone). */
bool mp_tz_net_request_now(void);
/* Trigger an IP geolocation lookup (does not overwrite a manual timezone). */
bool mp_tz_net_request_geo(void);
/* Read the latest IP-resolved coarse coordinates/city (thread-safe). */
bool mp_tz_net_get_geo(mp_geo_t *out);
mp_tz_net_state_t mp_tz_net_state(void);

/* Poll from main UI / sensor loop. Returns true when a new timezone was applied. */
bool mp_tz_net_tick(mp_shell_t *sh, uint32_t now_ms);

#ifdef __cplusplus
}
#endif
