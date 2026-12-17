// SPDX-License-Identifier: Apache-2.0
/**
 * Timezone catalog, zero-migration V4 store persistence, POSIX TZ application,
 * DST-aware offset helpers, and pure-C IP-geolocation JSON parsing.
 *
 * Uses unused bytes 1..5 of mp_store_t.app_data[MP_APP_SETTINGS] (byte 0 owns
 * eco_on) so sizeof(mp_store_t) and existing NVS blobs stay untouched.
 */
#pragma once

#include "mp_app.h"
#include "mp_store.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Special index stored when IP lookup returns an unlisted UTC offset. */
#define MP_TZ_CUSTOM 0xFFu

/* Bounds for valid UTC offsets in minutes (-12:00 .. +14:00). */
#define MP_TZ_MIN_OFFSET_MIN (-720)
#define MP_TZ_MAX_OFFSET_MIN 840

typedef struct {
    const char *iana;
    const char *zh;
    const char *en;
    const char *posix;
    int16_t std_off_min;
    bool has_dst;
} mp_tz_entry_t;

/* Catalog access (index 0 is always Asia/Shanghai so zeroed stores default to CST-8). */
unsigned mp_tz_count(void);
const mp_tz_entry_t *mp_tz_get(uint8_t idx);
/* Maps UI picker row (0..count-1, sorted west-to-east) to stable catalog index. */
uint8_t mp_tz_display_index(unsigned pos);

/* Store helpers (zero-initialized store => Auto=true, idx=0, detected=false). */
bool mp_tz_is_auto(const mp_store_t *s);
void mp_tz_set_auto(mp_store_t *s, bool auto_on);
bool mp_tz_is_detected(const mp_store_t *s);
uint8_t mp_tz_get_index(const mp_store_t *s);
int16_t mp_tz_get_custom_min(const mp_store_t *s);
void mp_tz_set_manual(mp_store_t *s, uint8_t idx);
void mp_tz_set_detected(mp_store_t *s, uint8_t idx, int16_t custom_min);
void mp_tz_sanitize(mp_store_t *s);

/* POSIX TZ string formatting (note inverted POSIX sign for MP_TZ_CUSTOM). */
void mp_tz_posix(const mp_store_t *s, char *out, size_t cap);

/* Apply store's timezone via setenv("TZ", ..., 1) + tzset(). Returns true on change. */
bool mp_tz_apply(const mp_store_t *s);
/* Monotonic counter incremented whenever mp_tz_apply() changes the active TZ. */
uint32_t mp_tz_generation(void);
/* Refresh calendar fields in `sensors` from `sensors->epoch_s` under the active TZ. */
void mp_tz_sync_sensors(mp_sensors_t *sensors);

/* Offset & display formatting helpers. */
int mp_tz_std_offset_min(const mp_store_t *s);
int mp_tz_offset_min_at(time_t t);
int mp_tz_current_offset_min(const mp_store_t *s, uint32_t epoch_s);
uint32_t mp_tz_local_day_sec(const mp_store_t *s, uint32_t epoch_s);
void mp_tz_format_offset(int off_min, char *out, size_t cap);
void mp_tz_city_label(const mp_store_t *s, bool en, char *out, size_t cap);
void mp_tz_short_label(const mp_store_t *s, uint32_t epoch_s, bool en, char *out, size_t cap);

/* Pure-C JSON parser supporting ipwho.is, api.ip.sb, get.geojs.io, ipapi.is, ipinfo.io. */
bool mp_tz_parse_json(const char *json, char *out_iana, size_t iana_cap,
                      int *out_off_min, bool *has_off);

typedef struct {
    bool valid;
    float lat;
    float lon;
    char city[32];
    char country[16];
} mp_geo_t;

/* Parse approximate latitude/longitude/city/country from IP-geo JSON. */
bool mp_tz_parse_geo(const char *json, mp_geo_t *out);

/* Resolve IANA name (and/or UTC offset in minutes) into catalog index or MP_TZ_CUSTOM. */
bool mp_tz_resolve(const char *iana, bool has_off, int off_min,
                   uint8_t *out_idx, int16_t *out_custom_min);

#ifdef __cplusplus
}
#endif
