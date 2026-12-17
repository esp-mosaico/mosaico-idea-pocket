// SPDX-License-Identifier: Apache-2.0
/**
 * Asynchronous HTTPS live ADS-B flight feed (Flightradar24 public feed primary
 * with adsb.fi v3 opendata fallback), adapted from the sibling plane-radar app.
 *
 * Uses PSRAM-allocated buffers and PSRAM worker stack on ESP32-S31. Never
 * fabricates fictional aircraft or routes when offline, empty, or failing.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MP_RADAR_MAX_FLIGHTS 16u

typedef enum {
    MP_RADAR_NET_IDLE = 0,
    MP_RADAR_NET_LOADING,
    MP_RADAR_NET_LIVE,
    MP_RADAR_NET_EMPTY,
    MP_RADAR_NET_STALE,
    MP_RADAR_NET_OFFLINE,
    MP_RADAR_NET_ERROR,
} mp_radar_net_state_t;

typedef struct {
    char id[12];       /* ICAO 24-bit hex (or feed record ID) */
    char callsign[12]; /* Flight / callsign */
    char reg[12];      /* Tail registration (empty if unknown) */
    char type[8];      /* ICAO aircraft type code (e.g. B738, empty if unknown) */
    char origin[6];    /* Origin airport code (empty if unknown) */
    char dest[6];      /* Destination airport code (empty if unknown) */
    float east_nm;     /* +East offset from center (nautical miles) */
    float north_nm;    /* +North offset from center (nautical miles) */
    float dist_nm;     /* Distance from center (nautical miles) */
    float heading_deg; /* Track 0..359 deg (0=N, 90=E) */
    float speed_kt;    /* Ground speed (knots) */
    int32_t alt_ft;    /* Barometric altitude (feet) */
    int32_t vrate_fpm; /* Vertical rate (ft/min) */
    float seen_s;      /* Age of last position report at parse time */
    bool widebody;
} mp_radar_flight_t;

typedef struct {
    uint32_t seq;
    mp_radar_net_state_t state;
    char provider[12]; /* "FR24" or "ADSB.FI" */
    float center_lat;
    float center_lon;
    uint32_t updated_ms;
    uint16_t total_reported;
    uint8_t count;
    mp_radar_flight_t flights[MP_RADAR_MAX_FLIGHTS];
} mp_radar_snapshot_t;

void mp_radar_net_init(void);
void mp_radar_net_stop(void);
bool mp_radar_net_request(float lat, float lon, uint16_t radius_nm, bool wifi_online, bool force);
bool mp_radar_net_sync(mp_radar_snapshot_t *out);

/* Pure-C parsers (exposed for deterministic host unit tests). */
bool mp_radar_parse_fr24(const char *json, size_t len, double center_lat, double center_lon,
                         double max_nm, int64_t now_utc, mp_radar_snapshot_t *out);
bool mp_radar_parse_adsb(const char *json, size_t len, double center_lat, double center_lon,
                         double max_nm, mp_radar_snapshot_t *out);

#ifdef __cplusplus
}
#endif
