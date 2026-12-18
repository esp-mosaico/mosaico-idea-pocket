// SPDX-License-Identifier: Apache-2.0
#ifndef ESP_PLATFORM
#define _POSIX_C_SOURCE 200809L
#endif

#include "mp_tz.h"

/* Settings app_data layout (byte 0 is eco_on in mp_store.h). */
#define TZ_B_MODE        1u /* 0 = Auto (IP), 1 = Manual */
#define TZ_B_IDX         2u /* 0..count-1, or MP_TZ_CUSTOM (0xFF) */
#define TZ_B_FLAGS       3u /* bit 0 = cached IP detection */
#define TZ_B_OFF_LO      4u /* little-endian int16_t custom offset (minutes) */
#define TZ_B_OFF_HI      5u
#define TZ_FLAG_DETECTED 0x01u

_Static_assert(MP_APP_DATA_BYTES >= 6u, "MP_APP_SETTINGS app_data needs at least 6 bytes");

static int16_t decode_i16_le(const uint8_t *b)
{
    uint16_t u = (uint16_t)b[0] | (uint16_t)((uint16_t)b[1] << 8);
    return (int16_t)u;
}

static void encode_i16_le(uint8_t *b, int16_t v)
{
    uint16_t u = (uint16_t)v;
    b[0] = (uint8_t)(u & 0xFFu);
    b[1] = (uint8_t)((u >> 8) & 0xFFu);
}

bool mp_tz_is_auto(const mp_store_t *s)
{
    return !s || s->app_data[MP_APP_SETTINGS][TZ_B_MODE] == 0u;
}

void mp_tz_set_auto(mp_store_t *s, bool auto_on)
{
    if (!s) return;
    s->app_data[MP_APP_SETTINGS][TZ_B_MODE] = auto_on ? 0u : 1u;
}

bool mp_tz_is_detected(const mp_store_t *s)
{
    return s && (s->app_data[MP_APP_SETTINGS][TZ_B_FLAGS] & TZ_FLAG_DETECTED) != 0u;
}

uint8_t mp_tz_get_index(const mp_store_t *s)
{
    if (!s) return 0u;
    uint8_t idx = s->app_data[MP_APP_SETTINGS][TZ_B_IDX];
    if (idx < mosaico_tz_count()) return idx;
    if (idx == MP_TZ_CUSTOM &&
        mosaico_tz_valid_offset_min(decode_i16_le(&s->app_data[MP_APP_SETTINGS][TZ_B_OFF_LO]))) {
        return MP_TZ_CUSTOM;
    }
    return 0u;
}

int16_t mp_tz_get_custom_min(const mp_store_t *s)
{
    if (!s) return 0;
    int16_t v = decode_i16_le(&s->app_data[MP_APP_SETTINGS][TZ_B_OFF_LO]);
    return mosaico_tz_valid_offset_min(v) ? v : 0;
}

void mp_tz_set_manual(mp_store_t *s, uint8_t idx)
{
    if (!s || idx >= mosaico_tz_count()) return;
    uint8_t *d = s->app_data[MP_APP_SETTINGS];
    d[TZ_B_MODE] = 1u;
    d[TZ_B_IDX] = idx;
    d[TZ_B_FLAGS] &= (uint8_t)~TZ_FLAG_DETECTED;
    encode_i16_le(&d[TZ_B_OFF_LO], 0);
}

void mp_tz_set_detected(mp_store_t *s, uint8_t idx, int16_t custom_min)
{
    if (!s) return;
    uint8_t *d = s->app_data[MP_APP_SETTINGS];
    if (idx < mosaico_tz_count()) {
        d[TZ_B_IDX] = idx;
        encode_i16_le(&d[TZ_B_OFF_LO], 0);
        d[TZ_B_FLAGS] |= TZ_FLAG_DETECTED;
    } else if (idx == MP_TZ_CUSTOM && mosaico_tz_valid_offset_min(custom_min)) {
        d[TZ_B_IDX] = MP_TZ_CUSTOM;
        encode_i16_le(&d[TZ_B_OFF_LO], custom_min);
        d[TZ_B_FLAGS] |= TZ_FLAG_DETECTED;
    }
}

void mp_tz_sanitize(mp_store_t *s)
{
    if (!s) return;
    uint8_t *d = s->app_data[MP_APP_SETTINGS];
    if (d[TZ_B_MODE] > 1u) d[TZ_B_MODE] = 0u;
    d[TZ_B_FLAGS] &= TZ_FLAG_DETECTED;
    if (d[TZ_B_IDX] == MP_TZ_CUSTOM) {
        int16_t off = decode_i16_le(&d[TZ_B_OFF_LO]);
        if (!mosaico_tz_valid_offset_min(off)) {
            d[TZ_B_IDX] = 0u;
            encode_i16_le(&d[TZ_B_OFF_LO], 0);
            d[TZ_B_FLAGS] = 0u;
        }
    } else if (d[TZ_B_IDX] >= mosaico_tz_count()) {
        d[TZ_B_IDX] = 0u;
        encode_i16_le(&d[TZ_B_OFF_LO], 0);
        d[TZ_B_FLAGS] = 0u;
    }
}

void mp_tz_posix(const mp_store_t *s, char *out, size_t cap)
{
    mosaico_tz_format_posix(mp_tz_get_index(s), mp_tz_get_custom_min(s), out, cap);
}

bool mp_tz_apply(const mp_store_t *s)
{
    return mosaico_tz_apply(mp_tz_get_index(s), mp_tz_get_custom_min(s));
}

void mp_tz_sync_sensors(mp_sensors_t *sensors)
{
    if (!sensors || sensors->epoch_s == 0u) return;
    time_t t = (time_t)sensors->epoch_s;
    struct tm lt;
#ifdef _WIN32
    if (localtime_s(&lt, &t) != 0) return;
#else
    if (!localtime_r(&t, &lt)) return;
#endif
    sensors->year = (uint16_t)(lt.tm_year + 1900);
    sensors->month = (uint8_t)(lt.tm_mon + 1);
    sensors->day = (uint8_t)lt.tm_mday;
    sensors->weekday = (uint8_t)lt.tm_wday;
    sensors->hour = (uint8_t)lt.tm_hour;
    sensors->minute = (uint8_t)lt.tm_min;
    sensors->second = (uint8_t)lt.tm_sec;
}

int mp_tz_std_offset_min(const mp_store_t *s)
{
    return mosaico_tz_std_offset_min(mp_tz_get_index(s), mp_tz_get_custom_min(s));
}

int mp_tz_current_offset_min(const mp_store_t *s, uint32_t epoch_s)
{
    return mosaico_tz_current_offset_min(
        mp_tz_get_index(s), mp_tz_get_custom_min(s), epoch_s, s ? s->last_epoch_s : 0u);
}

uint32_t mp_tz_local_day_sec(const mp_store_t *s, uint32_t epoch_s)
{
    return mosaico_tz_local_day_sec(
        mp_tz_get_index(s), mp_tz_get_custom_min(s), epoch_s, s ? s->last_epoch_s : 0u);
}

void mp_tz_city_label(const mp_store_t *s, bool en, char *out, size_t cap)
{
    mosaico_tz_city_label(mp_tz_get_index(s), en, out, cap);
}

void mp_tz_short_label(const mp_store_t *s, uint32_t epoch_s, bool en, char *out, size_t cap)
{
    mosaico_tz_short_label(
        mp_tz_get_index(s), mp_tz_get_custom_min(s), epoch_s, s ? s->last_epoch_s : 0u,
        en, out, cap);
}
