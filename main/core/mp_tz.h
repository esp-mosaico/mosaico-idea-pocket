// SPDX-License-Identifier: Apache-2.0
/**
 * Thin Pocket store/sensor adapter over SDK `mosaico_tz`.
 *
 * Persists timezone settings in bytes 1..5 of mp_store_t.app_data[MP_APP_SETTINGS]
 * (byte 0 owns eco_on) so sizeof(mp_store_t) and existing NVS blobs stay untouched.
 */
#pragma once

#include "mosaico_tz.h"
#include "mp_app.h"
#include "mp_store.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MP_TZ_CUSTOM         MOSAICO_TZ_CUSTOM
#define MP_TZ_MIN_OFFSET_MIN MOSAICO_TZ_MIN_OFFSET_MIN
#define MP_TZ_MAX_OFFSET_MIN MOSAICO_TZ_MAX_OFFSET_MIN

typedef mosaico_tz_entry_t mp_tz_entry_t;
typedef mosaico_geo_t mp_geo_t;

/* Catalog access (forwarded to SDK mosaico_tz). */
static inline unsigned mp_tz_count(void)
{
    return mosaico_tz_count();
}

static inline const mp_tz_entry_t *mp_tz_get(uint8_t idx)
{
    return mosaico_tz_get(idx);
}

static inline uint8_t mp_tz_display_index(unsigned pos)
{
    return mosaico_tz_display_index(pos);
}

/* Store helpers (zero-initialized store => Auto=true, idx=0, detected=false). */
bool mp_tz_is_auto(const mp_store_t *s);
void mp_tz_set_auto(mp_store_t *s, bool auto_on);
bool mp_tz_is_detected(const mp_store_t *s);
uint8_t mp_tz_get_index(const mp_store_t *s);
int16_t mp_tz_get_custom_min(const mp_store_t *s);
void mp_tz_set_manual(mp_store_t *s, uint8_t idx);
void mp_tz_set_detected(mp_store_t *s, uint8_t idx, int16_t custom_min);
void mp_tz_sanitize(mp_store_t *s);

/* POSIX TZ string formatting & application. */
void mp_tz_posix(const mp_store_t *s, char *out, size_t cap);
bool mp_tz_apply(const mp_store_t *s);
static inline uint32_t mp_tz_generation(void)
{
    return mosaico_tz_generation();
}

/* Refresh calendar fields in `sensors` from `sensors->epoch_s` under active TZ. */
void mp_tz_sync_sensors(mp_sensors_t *sensors);

/* Offset & display formatting helpers. */
int mp_tz_std_offset_min(const mp_store_t *s);
static inline int mp_tz_offset_min_at(time_t t)
{
    return mosaico_tz_offset_min_at(t);
}
int mp_tz_current_offset_min(const mp_store_t *s, uint32_t epoch_s);
uint32_t mp_tz_local_day_sec(const mp_store_t *s, uint32_t epoch_s);
static inline void mp_tz_format_offset(int off_min, char *out, size_t cap)
{
    mosaico_tz_format_offset(off_min, out, cap);
}
void mp_tz_city_label(const mp_store_t *s, bool en, char *out, size_t cap);
void mp_tz_short_label(const mp_store_t *s, uint32_t epoch_s, bool en, char *out, size_t cap);

/* Pure-C IP-geolocation JSON parsing & IANA resolution (forwarded to SDK). */
static inline bool mp_tz_parse_json(const char *json, char *out_iana, size_t iana_cap,
                                    int *out_off_min, bool *has_off)
{
    return mosaico_tz_parse_json(json, out_iana, iana_cap, out_off_min, has_off);
}

static inline bool mp_tz_parse_geo(const char *json, mp_geo_t *out)
{
    return mosaico_tz_parse_geo(json, out);
}

static inline bool mp_tz_resolve(const char *iana, bool has_off, int off_min,
                                 uint8_t *out_idx, int16_t *out_custom_min)
{
    return mosaico_tz_resolve(iana, has_off, off_min, out_idx, out_custom_min);
}

#ifdef __cplusplus
}
#endif
