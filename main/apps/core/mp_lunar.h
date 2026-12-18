// SPDX-License-Identifier: Apache-2.0
/**
 * Thin compatibility wrapper forwarding to SDK `mosaico_lunar.h`
 * (`components/mosaico_calendar`).
 */
#pragma once

#include "mosaico_lunar.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef mosaico_lunar_t mp_lunar_t;

static inline bool mp_is_leap_year(int y) { return mosaico_is_leap_year(y); }
static inline int mp_days_in_month(int y, int m) { return mosaico_days_in_month(y, m); }
static inline int32_t mp_gregorian_to_jdn(int y, int m, int d)
{
    return mosaico_gregorian_to_jdn(y, m, d);
}
static inline int mp_weekday_of(int y, int m, int d) { return mosaico_weekday_of(y, m, d); }
static inline int32_t mp_days_between(int y1, int m1, int d1, int y2, int m2, int d2)
{
    return mosaico_days_between(y1, m1, d1, y2, m2, d2);
}
static inline bool mp_lunar_from_gregorian(int y, int m, int d, mp_lunar_t *out)
{
    return mosaico_lunar_from_gregorian(y, m, d, out);
}
static inline void mp_lunar_format_short(const mp_lunar_t *lu, char *out, size_t cap)
{
    mosaico_lunar_format_short(lu, out, cap);
}
static inline void mp_lunar_format_year_gz(int lunar_year, char *out, size_t cap)
{
    mosaico_lunar_format_year_gz(lunar_year, out, cap);
}

#ifdef __cplusplus
}
#endif
