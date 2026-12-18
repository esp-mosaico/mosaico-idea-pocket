// SPDX-License-Identifier: Apache-2.0
#ifndef ESP_PLATFORM
#define _POSIX_C_SOURCE 200809L
#endif

#include "mp_tz_net.h"

#include <stdlib.h>

#ifndef ESP_PLATFORM
static void sync_host_env(void)
{
    const char *a = getenv("MP_TZ_OFFLINE_TEST");
    const char *b = getenv("MP_BFANS_OFFLINE_TEST");
    const char *c = getenv("MP_NET_OFFLINE_TEST");
    bool offline = (a && a[0]) || (b && b[0]) || (c && c[0]);
    mosaico_tz_net_set_offline(offline);
    const char *sim_auto = getenv("MP_TZ_AUTO_SIM");
    if (sim_auto && sim_auto[0]) {
        (void)setenv("MOSAICO_TZ_AUTO_SIM", sim_auto, 0);
    }
}
#else
static void sync_host_env(void) {}
#endif

void mp_tz_net_init(void)
{
#ifdef ESP_PLATFORM
    mosaico_tz_net_set_user_agent("ESP-Mosaico-Pocket/1.1");
#else
    mosaico_tz_net_set_user_agent("ESP-Mosaico-Pocket-Sim/1.1");
#endif
    sync_host_env();
    mosaico_tz_net_init();
}

void mp_tz_net_stop(void)
{
    mosaico_tz_net_stop();
}

void mp_tz_net_wait_idle(uint32_t timeout_ms)
{
    mosaico_tz_net_wait_idle(timeout_ms);
}

void mp_tz_net_reset_auto(void)
{
    mosaico_tz_net_reset_auto();
}

bool mp_tz_net_request_now(void)
{
    sync_host_env();
    return mosaico_tz_net_request_now();
}

bool mp_tz_net_request_geo(void)
{
    sync_host_env();
    return mosaico_tz_net_request_geo();
}

bool mp_tz_net_get_geo(mp_geo_t *out)
{
    return mosaico_tz_net_get_geo(out);
}

mp_tz_net_state_t mp_tz_net_state(void)
{
    return (mp_tz_net_state_t)mosaico_tz_net_state();
}

bool mp_tz_net_tick(mp_shell_t *sh, uint32_t now_ms)
{
    sync_host_env();
    bool auto_on = (sh && sh->store) ? mp_tz_is_auto(sh->store) : false;
    bool online = (sh && sh->store) ? sh->sensors.wifi_online : false;
    const char *ssid = (sh && sh->store) ? sh->sensors.wifi_ssid : NULL;

    mosaico_tz_net_result_t res;
    if (!mosaico_tz_net_poll(auto_on, online, ssid, now_ms, &res) || !res.tz_ok ||
        !sh || !sh->store || !mp_tz_is_auto(sh->store)) {
        return false;
    }

    uint8_t prev_idx = mp_tz_get_index(sh->store);
    int16_t prev_off = mp_tz_get_custom_min(sh->store);
    bool prev_det = mp_tz_is_detected(sh->store);
    mp_tz_set_detected(sh->store, res.idx, res.custom_min);
    bool tz_changed = mp_tz_apply(sh->store);
    return tz_changed || !prev_det || prev_idx != res.idx || prev_off != res.custom_min;
}
