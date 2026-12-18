// SPDX-License-Identifier: Apache-2.0
/**
 * Thin Pocket shell adapter over SDK `mosaico_tz_net`.
 */
#pragma once

#include "mosaico_tz_net.h"
#include "mp_shell.h"
#include "mp_tz.h"

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    MP_TZ_NET_IDLE = MOSAICO_TZ_NET_IDLE,
    MP_TZ_NET_BUSY = MOSAICO_TZ_NET_BUSY,
    MP_TZ_NET_OK   = MOSAICO_TZ_NET_OK,
    MP_TZ_NET_ERR  = MOSAICO_TZ_NET_ERR,
} mp_tz_net_state_t;

void mp_tz_net_init(void);
void mp_tz_net_stop(void);
void mp_tz_net_wait_idle(uint32_t timeout_ms);
void mp_tz_net_reset_auto(void);
bool mp_tz_net_request_now(void);
bool mp_tz_net_request_geo(void);
bool mp_tz_net_get_geo(mp_geo_t *out);
mp_tz_net_state_t mp_tz_net_state(void);

/* Poll from main UI / sensor loop. Returns true when a new timezone was applied. */
bool mp_tz_net_tick(mp_shell_t *sh, uint32_t now_ms);

#ifdef __cplusplus
}
#endif
