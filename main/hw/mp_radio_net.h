// SPDX-License-Identifier: Apache-2.0
/**
 * Online city/genre internet radio backend (Radio Browser 3-mirror catalog +
 * HTTP/HTTPS MP3 streaming into mp_audio PSRAM PCM ring).
 *
 * Uses PSRAM buffers and PSRAM worker stack on ESP32-S31 so persistent internal
 * SRAM overhead stays minimal. Rejects private/loopback stream URLs and honors
 * MP_NET_OFFLINE_TEST=1 on host.
 */
#pragma once

#include "mp_audio.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MP_RADIO_MAX_STATIONS 20u
#define MP_RADIO_MAX_FAVS     16u

typedef enum {
    MP_RADIO_CAT_LOCAL = 0,
    MP_RADIO_CAT_CHINESE,
    MP_RADIO_CAT_TOP,
    MP_RADIO_CAT_LOFI,
    MP_RADIO_CAT_JAZZ,
    MP_RADIO_CAT_CLASSICAL,
    MP_RADIO_CAT_POP,
    MP_RADIO_CAT_NEWS,
    MP_RADIO_CAT_COUNT,
} mp_radio_cat_t;

typedef enum {
    MP_RADIO_CAT_IDLE = 0,
    MP_RADIO_CAT_LOADING,
    MP_RADIO_CAT_READY,
    MP_RADIO_CAT_OFFLINE,
    MP_RADIO_CAT_ERROR,
} mp_radio_cat_state_t;

typedef enum {
    MP_RADIO_STOPPED = 0,
    MP_RADIO_CONNECTING,
    MP_RADIO_BUFFERING,
    MP_RADIO_PLAYING,
    MP_RADIO_PAUSED,
    MP_RADIO_ERR,
} mp_radio_play_state_t;

typedef struct {
    char name[48];
    char url[192];
    char city[24];
    uint16_t bitrate;
} mp_radio_station_t;

typedef struct {
    mp_radio_cat_state_t cat_state;
    mp_radio_play_state_t play_state;
    uint8_t active_cat;
    uint8_t count;
    mp_radio_station_t stations[MP_RADIO_MAX_STATIONS];
    char playing_name[48];
    char playing_url[192];
    uint16_t playing_bitrate;
    uint32_t sample_rate;
    uint8_t channels;
    uint16_t vu_level;
    char err_msg[32];
} mp_radio_snapshot_t;

void mp_radio_net_init(mp_audio_t *audio);
void mp_radio_net_stop(void);

/* Fetch MP3-only station list for category (or explicit city name if city_override != ""). */
bool mp_radio_net_fetch(uint8_t cat, const char *city_override, const char *country_code,
                        bool wifi_online, bool hide_location, bool force);

/* Stream control (safe from Shell thread; actual HTTP/MP3 runs in PSRAM worker). */
bool mp_radio_net_play(const mp_radio_station_t *st, bool wifi_online);
void mp_radio_net_pause(bool pause);
void mp_radio_net_stop_play(void);

void mp_radio_net_snapshot(mp_radio_snapshot_t *out);

/* Pure-C helpers exposed for host unit tests. */
bool mp_radio_url_allowed(const char *url);
bool mp_radio_content_type_supported(const char *content_type);
size_t mp_radio_parse_catalog(const char *json, size_t len,
                              mp_radio_station_t *out, size_t cap);
size_t mp_radio_fill_fallback(uint8_t cat, mp_radio_station_t *out, size_t cap);
size_t mp_radio_build_candidates(const mp_radio_station_t *primary,
                                 const mp_radio_station_t *catalog, size_t cat_count,
                                 mp_radio_station_t *out, size_t max_cand);
size_t mp_radio_skip_id3v2(const uint8_t *buf, size_t len);
const char *mp_radio_cat_name(uint8_t cat, bool en);
unsigned mp_radio_preset_city_count(void);
const char *mp_radio_preset_city(unsigned idx, bool en, const char **out_query);

#ifdef __cplusplus
}
#endif
