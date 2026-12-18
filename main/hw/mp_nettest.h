// SPDX-License-Identifier: Apache-2.0
/**
 * Asynchronous Wi-Fi latency, reachability, and throughput diagnostic worker
 * for Mosaico Pocket (measures real ESP32-S31 Wi-Fi co-processor throughput).
 *
 * Uses PSRAM stack/buffers on ESP32-S31 and strictly skips network I/O when
 * MP_NET_OFFLINE_TEST=1 on host.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MP_NT_SAMPLES_MAX 24u
#define MP_NT_PROBES      3u

typedef enum {
    MP_NT_IDLE = 0,
    MP_NT_PROBING,
    MP_NT_DOWNLOAD,
    MP_NT_UPLOAD,
    MP_NT_DONE,
    MP_NT_OFFLINE,
    MP_NT_ERROR,
} mp_nt_state_t;

typedef struct {
    const char *label_zh;
    const char *label_en;
    bool ok;
    uint16_t rtt_ms;
} mp_nt_probe_t;

typedef struct {
    mp_nt_state_t state;
    uint8_t preset;
    uint8_t progress_pct;
    uint16_t rtt_ms;
    uint32_t down_kbps;
    uint32_t up_kbps;
    bool up_supported;
    uint32_t live_kbps;
    uint32_t samples[MP_NT_SAMPLES_MAX];
    uint8_t sample_count;
    mp_nt_probe_t probes[MP_NT_PROBES];
    char err_msg[32];
} mp_nt_snapshot_t;

void mp_nettest_start(uint8_t preset, bool wifi_online);
void mp_nettest_cancel(void);
void mp_nettest_snapshot(mp_nt_snapshot_t *out);
unsigned mp_nettest_preset_count(void);
const char *mp_nettest_preset_name(uint8_t preset, bool en);
uint32_t mp_nettest_calc_kbps(uint64_t bytes, uint64_t elapsed_us);

#ifdef __cplusplus
}
#endif
