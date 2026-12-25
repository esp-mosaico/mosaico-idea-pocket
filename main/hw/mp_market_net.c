// SPDX-License-Identifier: Apache-2.0
/**
 * Real-time market data client & streaming parsers for Mosaico Pocket.
 *
 * - Pure C11, zero cJSON, zero double-precision math, zero GBK dependency.
 * - ESP32-S31: esp_http_client HTTPS for both quotes and curves inside an
 *   ephemeral Core 0 FreeRTOS task (6144 B stack) with PSRAM buffers freed on exit.
 * - Host simulator: cancellable posix_spawn curl
 *   inside a joinable pthread; respects MP_MARKET_OFFLINE_TEST=1 for fast CI tests.
 */
#ifndef ESP_PLATFORM
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#if defined(__APPLE__) && !defined(_DARWIN_C_SOURCE)
#define _DARWIN_C_SOURCE 1
#endif
#endif

#include "mp_market_net.h"

#include <ctype.h>
#include <math.h>
#include <stdatomic.h>
#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#ifdef CONFIG_MBEDTLS_CERTIFICATE_BUNDLE
#include "esp_crt_bundle.h"
#endif
static const char *TAG = "mp_market_net";
#else
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
extern char **environ;
#endif

#define MKT_CURVE_BUF_CAP    32768u
#define MKT_ESP_TASK_STACK   10240u
#define MKT_ESP_TASK_PRIO    3
#define MKT_ESP_TASK_CORE    0

/* Fixed 8-symbol real market universe */
static const mp_mkt_meta_t k_mkt_meta[MP_MKT_SYMBOL_COUNT] = {
    {"sh688018", "688018.SH", "乐鑫科技", "Espressif", "科创板", "STAR",     "¥", MP_MKT_GROUP_ESP, false, true},
    {"sh000001", "000001.SH", "上证指数", "SSE Comp",  "沪市",   "Shanghai", "",  MP_MKT_GROUP_CN,  false, false},
    {"sz399001", "399001.SZ", "深证成指", "SZSE Comp", "深市",   "Shenzhen", "",  MP_MKT_GROUP_CN,  false, false},
    {"sz399006", "399006.SZ", "创业板指", "ChiNext",   "创业板", "ChiNext",  "",  MP_MKT_GROUP_CN,  false, false},
    {"sh000688", "000688.SH", "科创50",   "STAR 50",   "科创板", "STAR 50",  "",  MP_MKT_GROUP_CN,  false, false},
    {"us.INX",   ".INX",      "标普500",  "S&P 500",   "美股",   "S&P 500",  "",  MP_MKT_GROUP_US,  true,  false},
    {"us.IXIC",  ".IXIC",     "纳斯达克", "Nasdaq",    "美股",   "Nasdaq",   "",  MP_MKT_GROUP_US,  true,  false},
    {"us.DJI",   ".DJI",      "道琼斯",   "Dow Jones", "美股",   "Dow 30",   "",  MP_MKT_GROUP_US,  true,  false},
};

const mp_mkt_meta_t *mp_market_get_meta(int idx)
{
    if (idx < 0 || idx >= MP_MKT_SYMBOL_COUNT) return NULL;
    return &k_mkt_meta[idx];
}

/* ============================================================================
 * Pure Zero-Allocation ASCII / JSON Parsers (Zero double, Zero cJSON)
 * ========================================================================== */

static bool mkt_parse_f32(const char *s, size_t len, float *out)
{
    if (!s || !out || len == 0u) return false;
    size_t i = 0u;
    while (i < len && (s[i] == ' ' || s[i] == '\t')) i++;
    while (len > i && (s[len - 1u] == ' ' || s[len - 1u] == '\t' || s[len - 1u] == '\r')) len--;
    if (i >= len) return false;

    bool neg = false;
    if (s[i] == '-') {
        neg = true;
        i++;
    } else if (s[i] == '+') {
        i++;
    }
    if (i >= len) return false;

    uint64_t ipart = 0u;
    float overflow_f = 0.0f;
    bool use_f = false;
    bool has_digit = false;

    while (i < len && s[i] >= '0' && s[i] <= '9') {
        has_digit = true;
        uint32_t d = (uint32_t)(s[i] - '0');
        if (!use_f) {
            if (ipart < 1000000000000000ULL) {
                ipart = ipart * 10ULL + (uint64_t)d;
            } else {
                overflow_f = (float)ipart * 10.0f + (float)d;
                use_f = true;
            }
        } else {
            overflow_f = overflow_f * 10.0f + (float)d;
        }
        i++;
    }

    uint32_t fpart = 0u;
    float fscale = 1.0f;
    if (i < len && s[i] == '.') {
        i++;
        int fdigits = 0;
        while (i < len && s[i] >= '0' && s[i] <= '9') {
            has_digit = true;
            if (fdigits < 6) {
                fpart = fpart * 10u + (uint32_t)(s[i] - '0');
                fscale *= 10.0f;
                fdigits++;
            }
            i++;
        }
    }

    if (!has_digit || i != len) return false;

    float val = use_f ? overflow_f : ((float)ipart + ((float)fpart / fscale));
    if (!isfinite(val)) return false;
    *out = neg ? -val : val;
    return true;
}

static void mkt_format_time(const char *raw, size_t len, char out[16])
{
    out[0] = '\0';
    if (!raw || len == 0u) return;

    /* Case 1: CN 14-digit timestamp "20261211161500" -> "12-11 16:15" */
    if (len >= 12u) {
        bool all_digits = true;
        for (size_t i = 0u; i < 12u; ++i) {
            if (raw[i] < '0' || raw[i] > '9') {
                all_digits = false;
                break;
            }
        }
        if (all_digits) {
            out[0]  = raw[4];
            out[1]  = raw[5];
            out[2]  = '-';
            out[3]  = raw[6];
            out[4]  = raw[7];
            out[5]  = ' ';
            out[6]  = raw[8];
            out[7]  = raw[9];
            out[8]  = ':';
            out[9]  = raw[10];
            out[10] = raw[11];
            out[11] = '\0';
            return;
        }
    }

    /* Case 2: US "2026-12-11 17:15:59" -> "12-11 17:15" */
    if (len >= 16u && raw[4] == '-' && raw[7] == '-' && raw[10] == ' ' && raw[13] == ':') {
        for (size_t i = 0; i < 16; ++i) {
            if (i != 4 && i != 7 && i != 10 && i != 13 && !isdigit((unsigned char)raw[i])) return;
        }
        memcpy(out, raw + 5, 11u);
        out[11] = '\0';
    }
}

static bool mkt_parse_qt_line(const char *line, size_t len, const char *requested,
                              int *out_sym_idx, mp_mkt_quote_t *out_q)
{
    if (!line || !out_sym_idx || !out_q) return false;
    while (len > 0u && (*line == ' ' || *line == '\t' || *line == '\r')) {
        line++;
        len--;
    }
    if (len < 6u || line[0] != 'v' || line[1] != '_') return false;

    const char *end = line + len;
    const char *eq = memchr(line + 2, '=', len - 2u);
    if (!eq || end - eq < 3 || eq[1] != '"') return false;
    size_t clen = (size_t)(eq - (line + 2));
    if (requested && (strlen(requested) != clen || memcmp(line + 2, requested, clen))) return false;
    int sym_idx = -1;
    for (int i = 0; i < MP_MKT_SYMBOL_COUNT; ++i) {
        if (strlen(k_mkt_meta[i].qt_code) == clen && !memcmp(line + 2, k_mkt_meta[i].qt_code, clen)) {
            sym_idx = i;
            break;
        }
    }
    if (sym_idx < 0 && !requested) return false;
    const char *p = eq + 2;
    const char *q_end = (const char *)memchr(p, '"', (size_t)(end - p));
    if (!q_end || q_end <= p) return false;

    mp_mkt_quote_t q;
    memset(&q, 0, sizeof(q));
    bool has_change = false;
    bool has_pct = false;
    bool is_us = sym_idx >= 0 && k_mkt_meta[sym_idx].is_us;
    bool is_stock = sym_idx < 0 || k_mkt_meta[sym_idx].is_stock;

    int field_idx = 0;
    const char *cur = p;
    while (cur <= q_end && field_idx <= 52) {
        const char *sep = (const char *)memchr(cur, '~', (size_t)(q_end - cur));
        const char *fend = sep ? sep : q_end;
        size_t flen = (size_t)(fend - cur);
        float v = 0.0f;

        switch (field_idx) {
        case 3:
            if (mkt_parse_f32(cur, flen, &v)) q.price = v;
            break;
        case 4:
            if (mkt_parse_f32(cur, flen, &v)) q.prev_close = v;
            break;
        case 5:
            if (mkt_parse_f32(cur, flen, &v)) q.open = v;
            break;
        case 30:
            mkt_format_time(cur, flen, q.time_str);
            break;
        case 31:
            if (mkt_parse_f32(cur, flen, &v)) {
                q.change = v;
                has_change = true;
            }
            break;
        case 32:
            if (mkt_parse_f32(cur, flen, &v)) {
                q.pct = v;
                has_pct = true;
            }
            break;
        case 33:
            if (mkt_parse_f32(cur, flen, &v)) q.high = v;
            break;
        case 34:
            if (mkt_parse_f32(cur, flen, &v)) q.low = v;
            break;
        case 36:
            if (mkt_parse_f32(cur, flen, &v) && v > 0.0f) {
                q.volume_m = v * 1e-6f;
            }
            break;
        case 37:
            if (!is_us && mkt_parse_f32(cur, flen, &v) && v >= 0.0f) {
                /* A-share f[37] is turnover in 万元 -> convert to 亿元 */
                q.turnover_yi = v * 0.0001f;
            }
            break;
        case 38:
            if (is_stock && mkt_parse_f32(cur, flen, &v)) q.turnover_rate = v;
            break;
        case 39:
            if (is_stock && mkt_parse_f32(cur, flen, &v)) q.pe = v;
            break;
        case 43:
            if (mkt_parse_f32(cur, flen, &v) && v >= 0.0f) q.amplitude = v;
            break;
        case 45:
            if (is_stock && mkt_parse_f32(cur, flen, &v) && v > 0.0f) q.mcap_yi = v;
            break;
        case 48:
            if (is_us && mkt_parse_f32(cur, flen, &v) && v > 0.0f) q.w52_high = v;
            break;
        case 49:
            if (is_us && mkt_parse_f32(cur, flen, &v) && v > 0.0f) q.w52_low = v;
            break;
        default:
            break;
        }

        if (!sep) break;
        cur = sep + 1;
        field_idx++;
    }

    if (!(q.price > 0.0f) || q.price >= 1e8f) return false;
    q.has_ohl = q.open > 0 && q.high > 0 && q.low > 0;
    q.has_delta = (has_change && has_pct) || q.prev_close > 0;

    if (!has_change && q.prev_close > 0.0f) {
        q.change = q.price - q.prev_close;
    }
    if (!has_pct && q.prev_close > 0.0f) {
        q.pct = ((q.price - q.prev_close) / q.prev_close) * 100.0f;
    }
    if (!(q.high > 0.0f)) q.high = q.price;
    if (!(q.low > 0.0f)) q.low = q.price;
    if (!(q.open > 0.0f)) q.open = (q.prev_close > 0.0f) ? q.prev_close : q.price;

    q.valid = true;
    *out_sym_idx = sym_idx;
    *out_q = q;
    return true;
}

bool mp_market_parse_single(const char *body, size_t len, const char *symbol,
                            mp_mkt_quote_t *quote)
{
    int idx;
    return symbol && *symbol && mkt_parse_qt_line(body, len, symbol, &idx, quote);
}

int mp_market_parse_qt_body(const char *body, size_t len,
                            mp_mkt_quote_t out_quotes[MP_MKT_SYMBOL_COUNT])
{
    if (!body || len == 0u || !out_quotes) return 0;

    int parsed = 0;
    uint8_t seen_mask = 0u;
    const char *cur = body;
    const char *end = body + len;

    while (cur < end) {
        const char *nl = (const char *)memchr(cur, '\n', (size_t)(end - cur));
        const char *lend = nl ? nl : end;
        int idx = -1;
        mp_mkt_quote_t q;
        if (mkt_parse_qt_line(cur, (size_t)(lend - cur), NULL, &idx, &q)) {
            if (idx >= 0 && idx < MP_MKT_SYMBOL_COUNT) {
                out_quotes[idx] = q;
                if ((seen_mask & (uint8_t)(1u << idx)) == 0u) {
                    seen_mask |= (uint8_t)(1u << idx);
                    parsed++;
                }
            }
        }
        if (!nl) break;
        cur = nl + 1;
    }
    return parsed;
}

/* Find JSON key followed by ':' and '[' within [base, end), returning pointer after '['. */
static const char *mkt_find_json_array(const char *base, const char *end, const char *key_quoted)
{
    if (!base || !end || !key_quoted) return NULL;
    size_t klen = strlen(key_quoted);
    const char *p = base;
    while (p + klen < end) {
        const char *hit = (const char *)memchr(p, '"', (size_t)(end - p));
        if (!hit || hit + klen >= end) return NULL;
        if (memcmp(hit, key_quoted, klen) == 0) {
            const char *q = hit + klen;
            while (q < end && (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n')) q++;
            if (q < end && *q == ':') {
                q++;
                while (q < end && (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n')) q++;
                if (q < end && *q == '[') {
                    return q + 1;
                }
            }
        }
        p = hit + 1;
    }
    return NULL;
}

/* Parse single minute item: "0930 144.60 69952 10115059.00" -> hhmm + price */
static bool mkt_parse_minute_entry(const char *s, size_t len, float *out_price, char out_hm[8])
{
    if (!s || len < 6u || !out_price) return false;
    const char *sp1 = (const char *)memchr(s, ' ', len);
    if (!sp1 || sp1 == s) return false;
    const char *pstart = sp1 + 1;
    const char *end = s + len;
    while (pstart < end && *pstart == ' ') pstart++;
    if (pstart >= end) return false;

    const char *sp2 = (const char *)memchr(pstart, ' ', (size_t)(end - pstart));
    const char *pend = sp2 ? sp2 : end;

    float price = 0.0f;
    if (!mkt_parse_f32(pstart, (size_t)(pend - pstart), &price) || !(price > 0.0f)) {
        return false;
    }

    *out_price = price;
    if (out_hm) {
        size_t tlen = (size_t)(sp1 - s);
        if (tlen == 4u && isdigit((unsigned char)s[0]) && isdigit((unsigned char)s[1]) &&
            isdigit((unsigned char)s[2]) && isdigit((unsigned char)s[3])) {
            out_hm[0] = s[0];
            out_hm[1] = s[1];
            out_hm[2] = ':';
            out_hm[3] = s[2];
            out_hm[4] = s[3];
            out_hm[5] = '\0';
        } else {
            out_hm[0] = '\0';
        }
    }
    return true;
}

static bool mkt_parse_minute_array(const char *arr_start, const char *end, mp_mkt_curve_t *out)
{
    /* Pass 1: count valid minute points, track exact global min/max and start/end HH:MM */
    uint32_t total = 0u;
    uint32_t min_idx = 0u;
    uint32_t max_idx = 0u;
    float min_v = 0.0f;
    float max_v = 0.0f;
    char first_hm[8] = {0};
    char last_hm[8] = {0};
    char min_hm[8] = {0};
    char max_hm[8] = {0};

    const char *p = arr_start;
    const char *arr_end = end;
    while (p < end) {
        while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n' || *p == ',')) p++;
        if (p >= end || *p == ']') {
            arr_end = p;
            break;
        }
        if (*p != '"') {
            /* Unexpected token inside minute array -> not a string minute list */
            return false;
        }
        p++;
        const char *q = (const char *)memchr(p, '"', (size_t)(end - p));
        if (!q) return false;

        float val = 0.0f;
        char hm[8] = {0};
        if (mkt_parse_minute_entry(p, (size_t)(q - p), &val, hm)) {
            if (total == 0u) {
                min_v = val;
                max_v = val;
                min_idx = 0u;
                max_idx = 0u;
                if (hm[0]) {
                    memcpy(first_hm, hm, sizeof(first_hm));
                    memcpy(min_hm, hm, sizeof(min_hm));
                    memcpy(max_hm, hm, sizeof(max_hm));
                }
            } else {
                if (val < min_v) {
                    min_v = val;
                    min_idx = total;
                    if (hm[0]) memcpy(min_hm, hm, sizeof(min_hm));
                }
                if (val > max_v) {
                    max_v = val;
                    max_idx = total;
                    if (hm[0]) memcpy(max_hm, hm, sizeof(max_hm));
                }
            }
            if (hm[0]) memcpy(last_hm, hm, sizeof(last_hm));
            total++;
        }
        p = q + 1;
    }

    if (total < 2u) return false;

    uint32_t target_n = (total <= MP_MKT_CURVE_MAX_PTS) ? total : (uint32_t)MP_MKT_CURVE_MAX_PTS;
    uint32_t sample_idx[MP_MKT_CURVE_MAX_PTS];
    for (uint32_t k = 0u; k < target_n; ++k) {
        sample_idx[k] = (k * (total - 1u)) / (target_n - 1u);
    }

    /* Pass 2: sample chronologically at exact stride indices */
    memset(out, 0, sizeof(*out));
    uint32_t seen = 0u;
    uint32_t next_k = 0u;
    p = arr_start;
    while (p < arr_end && next_k < target_n) {
        while (p < arr_end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n' || *p == ',')) p++;
        if (p >= arr_end || *p != '"') break;
        p++;
        const char *q = (const char *)memchr(p, '"', (size_t)(arr_end - p));
        if (!q) break;

        float val = 0.0f;
        char hm[8] = {0};
        if (mkt_parse_minute_entry(p, (size_t)(q - p), &val, hm)) {
            while (next_k < target_n && sample_idx[next_k] == seen) {
                out->pts[next_k] = val;
                if (hm[0]) {
                    snprintf(out->pt_labels[next_k], sizeof(out->pt_labels[next_k]), "%.5s", hm);
                }
                next_k++;
            }
            seen++;
        }
        p = q + 1;
    }

    if (next_k < 2u) return false;

    /* Preserve exact global intraday peak and trough in their proportional time bins */
    if (total > MP_MKT_CURVE_MAX_PTS) {
        uint32_t b_min = (min_idx * (next_k - 1u)) / (total - 1u);
        uint32_t b_max = (max_idx * (next_k - 1u)) / (total - 1u);
        if (b_min > 0u && b_min < next_k - 1u) {
            out->pts[b_min] = min_v;
            if (min_hm[0]) {
                snprintf(out->pt_labels[b_min], sizeof(out->pt_labels[b_min]), "%.5s", min_hm);
            }
        }
        if (b_max > 0u && b_max < next_k - 1u && b_max != b_min) {
            out->pts[b_max] = max_v;
            if (max_hm[0]) {
                snprintf(out->pt_labels[b_max], sizeof(out->pt_labels[b_max]), "%.5s", max_hm);
            }
        }
    }

    /* Recompute min/max across stored pts to match rendered range exactly */
    float lo = out->pts[0];
    float hi = out->pts[0];
    for (uint32_t i = 1u; i < next_k; ++i) {
        if (out->pts[i] < lo) lo = out->pts[i];
        if (out->pts[i] > hi) hi = out->pts[i];
    }

    out->count = (uint8_t)next_k;
    out->kind = (uint8_t)MP_MKT_CURVE_INTRADAY;
    out->min_v = lo;
    out->max_v = hi;
    snprintf(out->start_hm, sizeof(out->start_hm), "%s", first_hm[0] ? first_hm : "09:30");
    snprintf(out->end_hm, sizeof(out->end_hm), "%s", last_hm[0] ? last_hm : "15:00");

    /* Extract optional "date":"YYYYMMDD" after the array */
    const char *dp = arr_end;
    while (dp + 10 < end) {
        const char *hit = (const char *)memchr(dp, '"', (size_t)(end - dp));
        if (!hit || hit + 10 >= end) break;
        if (memcmp(hit, "\"date\":\"", 8u) == 0) {
            const char *ds = hit + 8;
            if (ds + 8 <= end && isdigit((unsigned char)ds[0]) && isdigit((unsigned char)ds[7])) {
                out->date_str[0] = ds[4];
                out->date_str[1] = ds[5];
                out->date_str[2] = '-';
                out->date_str[3] = ds[6];
                out->date_str[4] = ds[7];
                out->date_str[5] = '\0';
            }
            break;
        }
        dp = hit + 1;
    }
    return true;
}

/* Parse daily K-line array: [["2026-11-09","open","close","high","low","vol"], ...] */
static bool mkt_parse_kline_array(const char *arr_start, const char *end, mp_mkt_curve_t *out)
{
    memset(out, 0, sizeof(*out));
    float ring[MP_MKT_CURVE_MAX_PTS];
    char dt_ring[MP_MKT_CURVE_MAX_PTS][8];
    uint32_t total = 0u;
    memset(dt_ring, 0, sizeof(dt_ring));

    const char *p = arr_start;
    while (p < end) {
        while (p < end && *p != '[' && *p != ']') p++;
        if (p >= end || *p == ']') break;
        p++; /* enter tuple '[' */

        /* Extract string tokens 0 (date) and 2 (close) inside this tuple */
        int elem = 0;
        char dt_buf[8] = {0};
        float close_v = 0.0f;
        bool has_close = false;
        int brace_depth = 0;

        while (p < end) {
            while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n' || *p == ',')) p++;
            if (p >= end) break;
            if (*p == ']' && brace_depth == 0) {
                p++;
                break;
            }
            if (*p == '{') {
                brace_depth++;
                p++;
                continue;
            }
            if (*p == '}') {
                if (brace_depth > 0) brace_depth--;
                p++;
                continue;
            }
            if (brace_depth > 0) {
                p++;
                continue;
            }
            if (*p == '"') {
                p++;
                const char *q = (const char *)memchr(p, '"', (size_t)(end - p));
                if (!q) return false;
                size_t slen = (size_t)(q - p);
                if (elem == 0 && slen >= 10u && p[4] == '-' && p[7] == '-') {
                    memcpy(dt_buf, p + 5, 5u);
                    dt_buf[5] = '\0';
                } else if (elem == 2) {
                    if (mkt_parse_f32(p, slen, &close_v) && close_v > 0.0f) {
                        has_close = true;
                    }
                }
                elem++;
                p = q + 1;
            } else {
                /* Numeric / bare token */
                const char *t0 = p;
                while (p < end && *p != ',' && *p != ']' && *p != ' ') p++;
                if (elem == 2 && mkt_parse_f32(t0, (size_t)(p - t0), &close_v) && close_v > 0.0f) {
                    has_close = true;
                }
                elem++;
            }
        }

        if (has_close) {
            if (total < MP_MKT_CURVE_MAX_PTS) {
                ring[total] = close_v;
                memcpy(dt_ring[total], dt_buf, sizeof(dt_buf));
            } else {
                memmove(ring, ring + 1, (MP_MKT_CURVE_MAX_PTS - 1u) * sizeof(float));
                memmove(dt_ring, dt_ring + 1, (MP_MKT_CURVE_MAX_PTS - 1u) * sizeof(dt_ring[0]));
                ring[MP_MKT_CURVE_MAX_PTS - 1u] = close_v;
                memcpy(dt_ring[MP_MKT_CURVE_MAX_PTS - 1u], dt_buf, sizeof(dt_buf));
            }
            total++;
        }
    }

    uint32_t cnt = (total <= MP_MKT_CURVE_MAX_PTS) ? total : (uint32_t)MP_MKT_CURVE_MAX_PTS;
    if (cnt < 2u) return false;

    float lo = ring[0];
    float hi = ring[0];
    for (uint32_t i = 0u; i < cnt; ++i) {
        out->pts[i] = ring[i];
        snprintf(out->pt_labels[i], sizeof(out->pt_labels[i]), "%.5s", dt_ring[i]);
        if (ring[i] < lo) lo = ring[i];
        if (ring[i] > hi) hi = ring[i];
    }
    out->count = (uint8_t)cnt;
    out->kind = (uint8_t)MP_MKT_CURVE_DAILY;
    out->min_v = lo;
    out->max_v = hi;
    snprintf(out->date_str, sizeof(out->date_str), "%s", dt_ring[cnt - 1u]);
    snprintf(out->start_hm, sizeof(out->start_hm), "%s", dt_ring[0]);
    snprintf(out->end_hm, sizeof(out->end_hm), "%s", dt_ring[cnt - 1u]);
    return true;
}

bool mp_market_parse_curve_body(const char *body, size_t len, mp_mkt_curve_t *out_curve)
{
    if (!body || len < 16u || !out_curve) return false;
    const char *end = body + len;

    /* Priority 1: intraday minute array `"data":[...]` */
    const char *arr = mkt_find_json_array(body, end, "\"data\"");
    if (arr && mkt_parse_minute_array(arr, end, out_curve)) {
        return true;
    }

    /* Priority 2: daily K-line fallback `"day":[...]` or `"qfqday":[...]` */
    arr = mkt_find_json_array(body, end, "\"day\"");
    if (!arr) arr = mkt_find_json_array(body, end, "\"qfqday\"");
    if (arr && mkt_parse_kline_array(arr, end, out_curve)) {
        return true;
    }

    return false;
}

/* ============================================================================
 * Shared Thread-Safe Snapshot & Pending Request Queue
 * ========================================================================== */

static mp_mkt_snapshot_t s_snap;
static uint32_t s_pending_flags = 0u;
static uint8_t s_pending_curve_mask = 0u;
static uint8_t s_pending_daily_mask = 0u;
/* A quick reopen must never uncancel an in-flight request from the old screen. */
static _Atomic uint32_t s_generation;
static uint32_t s_worker_generation; /* Only the single chart worker reads/writes this. */
static uint32_t s_received_ms;

static bool mkt_cancelled(void)
{
    return s_worker_generation != atomic_load_explicit(&s_generation, memory_order_acquire);
}

static uint32_t mkt_now_ms(void)
{
    struct timespec ts = {0};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)ts.tv_sec * 1000u + (uint32_t)ts.tv_nsec / 1000000u;
}

static bool s_worker_running = false;

#ifdef ESP_PLATFORM
static StaticSemaphore_t s_lock_buf;
static SemaphoreHandle_t s_lock = NULL;

static void mkt_lock_init(void)
{
    if (!s_lock) {
        s_lock = xSemaphoreCreateMutexStatic(&s_lock_buf);
    }
}

static void mkt_lock(void)
{
    mkt_lock_init();
    if (s_lock) (void)xSemaphoreTake(s_lock, portMAX_DELAY);
}

static void mkt_unlock(void)
{
    if (s_lock) (void)xSemaphoreGive(s_lock);
}
#else
static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_t s_worker_tid;
static bool s_worker_joinable = false;

static void mkt_lock_init(void) {}
static void mkt_lock(void) { (void)pthread_mutex_lock(&s_lock); }
static void mkt_unlock(void) { (void)pthread_mutex_unlock(&s_lock); }
#endif

static void mkt_commit_quotes(const mp_mkt_quote_t *quotes, int parsed)
{
    mkt_lock();
    if (mkt_cancelled()) { mkt_unlock(); return; }
    s_snap.fresh_mask = 0;
    if (parsed > 0) {
        for (int i = 0; i < MP_MKT_SYMBOL_COUNT; ++i) {
            if (quotes[i].valid) {
                s_snap.quotes[i] = quotes[i];
                s_snap.fresh_mask |= (uint8_t)(1u << i);
            }
        }
        s_received_ms = mkt_now_ms();
        s_snap.net_state = MP_MKT_NET_LIVE;
        s_snap.quote_seq++;
        s_snap.seq++;
    } else {
        s_snap.net_state = MP_MKT_NET_ERROR;
        s_snap.seq++;
    }
    mkt_unlock();
}

static void mkt_commit_curve(int sym_idx, const mp_mkt_curve_t *curve, bool daily_slot)
{
    if (sym_idx < 0 || sym_idx >= MP_MKT_SYMBOL_COUNT || !curve || curve->count < 2u) return;
    mkt_lock();
    if (mkt_cancelled()) { mkt_unlock(); return; }
    if (daily_slot) {
        s_snap.daily_curves[sym_idx] = *curve;
        s_snap.daily_curve_mask |= (uint8_t)(1u << sym_idx);
    } else {
        s_snap.curves[sym_idx] = *curve;
        s_snap.curve_mask |= (uint8_t)(1u << sym_idx);
        if (curve->kind == MP_MKT_CURVE_DAILY &&
            (s_snap.daily_curve_mask & (uint8_t)(1u << sym_idx)) == 0u) {
            s_snap.daily_curves[sym_idx] = *curve;
            s_snap.daily_curve_mask |= (uint8_t)(1u << sym_idx);
        }
    }
    s_snap.seq++;
    mkt_unlock();
}

static const char k_quote_url[] =
    "https://qt.gtimg.cn/q=sh688018,sh000001,sz399001,sz399006,sh000688,us.INX,us.IXIC,us.DJI";

static void mkt_build_curve_url(int sym_idx, bool daily_fallback, char *url, size_t cap)
{
    const char *code = k_mkt_meta[sym_idx].qt_code;
    if (daily_fallback) {
        snprintf(url, cap,
                 "https://web.ifzq.gtimg.cn/appstock/app/kline/kline?param=%s,day,,,30,",
                 code);
    } else if (k_mkt_meta[sym_idx].is_us) {
        snprintf(url, cap,
                 "https://web.ifzq.gtimg.cn/appstock/app/usMinute/query?code=%s",
                 code);
    } else {
        snprintf(url, cap,
                 "https://web.ifzq.gtimg.cn/appstock/app/minute/query?code=%s",
                 code);
    }
}

/* ============================================================================
 * ESP32-S31 Platform Transport (esp_http_client HTTPS)
 * ========================================================================== */
#ifdef ESP_PLATFORM

static bool esp_wifi_has_ip(void)
{
    esp_netif_t *netif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    if (!netif) return false;
    esp_netif_ip_info_t ip;
    memset(&ip, 0, sizeof(ip));
    if (esp_netif_get_ip_info(netif, &ip) != ESP_OK) return false;
    return ip.ip.addr != 0u;
}

typedef struct {
    char *buf;
    size_t cap;
    size_t len;
    bool voice;
    bool overflow;
} esp_http_rx_t;

static esp_err_t mkt_http_evt(esp_http_client_event_t *evt)
{
    if (!evt || !evt->user_data) return ESP_OK;
    if (evt->event_id == HTTP_EVENT_ON_DATA && evt->data && evt->data_len > 0) {
        esp_http_rx_t *rx = (esp_http_rx_t *)evt->user_data;
        if (!rx->voice && mkt_cancelled()) {
            return ESP_FAIL;
        }
        size_t avail = (rx->cap > rx->len + 1u) ? (rx->cap - 1u - rx->len) : 0u;
        size_t take = ((size_t)evt->data_len < avail) ? (size_t)evt->data_len : avail;
        if (take < (size_t)evt->data_len) rx->overflow = true;
        if (take > 0u) {
            memcpy(rx->buf + rx->len, evt->data, take);
            rx->len += take;
            rx->buf[rx->len] = '\0';
        }
    }
    return ESP_OK;
}

static size_t mkt_fetch_https(const char *url, char *rx_buf, size_t rx_cap, bool voice)
{
    if (!url || !rx_buf || rx_cap < 64u) return 0u;
    rx_buf[0] = '\0';

    esp_http_rx_t rx = { .buf = rx_buf, .cap = rx_cap, .voice = voice };
    esp_http_client_config_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.url = url;
    cfg.method = HTTP_METHOD_GET;
    cfg.timeout_ms = voice ? 3000 : 4500;
    cfg.disable_auto_redirect = true;
    cfg.buffer_size = 1024;
    cfg.buffer_size_tx = 512;
    cfg.event_handler = mkt_http_evt;
    cfg.user_data = &rx;
    cfg.keep_alive_enable = false;
#ifdef CONFIG_MBEDTLS_CERTIFICATE_BUNDLE
    cfg.crt_bundle_attach = esp_crt_bundle_attach;
#endif

    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client) return 0u;

    esp_err_t err = esp_http_client_perform(client);
    int status = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);

    if (err != ESP_OK || status != 200 || rx.overflow) {
        ESP_LOGW(TAG, "HTTPS %s fetch failed (err=%d, status=%d)", voice ? "voice" : "market", (int)err, status);
        return 0u;
    }
    return rx.len;
}

#else /* Host POSIX Simulator Transport */

static bool host_offline_env_enabled(void)
{
    const char *v = getenv("MP_MARKET_OFFLINE_TEST");
    return (v && v[0] != '\0' && strcmp(v, "0") != 0);
}

static size_t mkt_fetch_https(const char *url, char *rx_buf, size_t rx_cap, bool voice)
{
    if (!url || !rx_buf || rx_cap < 64u) return 0u;
    if (!voice && mkt_cancelled()) return 0u;
    rx_buf[0] = '\0';

    int pipefd[2] = { -1, -1 };
    if (pipe(pipefd) != 0) return 0u;

    int rflags = fcntl(pipefd[0], F_GETFL, 0);
    if (rflags >= 0) (void)fcntl(pipefd[0], F_SETFL, rflags | O_NONBLOCK);
    (void)fcntl(pipefd[0], F_SETFD, FD_CLOEXEC);
    (void)fcntl(pipefd[1], F_SETFD, FD_CLOEXEC);

    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, pipefd[1], STDOUT_FILENO);
    posix_spawn_file_actions_addclose(&fa, pipefd[0]);
    posix_spawn_file_actions_addclose(&fa, pipefd[1]);
    posix_spawn_file_actions_addopen(&fa, STDERR_FILENO, "/dev/null", O_WRONLY, 0);

    char url_mut[224];
    snprintf(url_mut, sizeof(url_mut), "%s", url);
    char arg0[] = "curl";
    char arg1[] = "-fsS";
    char arg2[] = "--connect-timeout";
    char arg3[] = "2";
    char arg4[] = "--max-time";
    char arg5[] = "4";
    char *argv[] = { arg0, arg1, arg2, arg3, arg4, arg5, url_mut, NULL };

    pid_t pid = -1;
    int rc = posix_spawnp(&pid, "curl", &fa, NULL, argv, environ);
    posix_spawn_file_actions_destroy(&fa);
    close(pipefd[1]);

    if (rc != 0 || pid <= 0) {
        close(pipefd[0]);
        return 0u;
    }

    size_t total = 0u;
    int waited = 0;
    bool cancelled = false;
    while (total + 1u < rx_cap && waited < 4500) {
        if (!voice && mkt_cancelled()) {
            cancelled = true;
            break;
        }
        struct pollfd pfd = { .fd = pipefd[0], .events = POLLIN, .revents = 0 };
        int pr = poll(&pfd, 1, 25);
        if (pr > 0) {
            ssize_t r = read(pipefd[0], rx_buf + total, rx_cap - 1u - total);
            if (r > 0) {
                total += (size_t)r;
            } else if (r == 0) {
                break;
            } else if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
                break;
            }
        } else if (pr < 0 && errno != EINTR) {
            break;
        } else {
            waited += 25;
        }
    }

    close(pipefd[0]);

    int status = 0;
    if (cancelled || waited >= 4500) {
        (void)kill(pid, SIGTERM);
    }
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}

    if (cancelled || !WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        rx_buf[0] = '\0';
        return 0u;
    }
    rx_buf[total] = '\0';
    return total;
}

#endif /* ESP_PLATFORM */

typedef struct {
    mp_mkt_quote_t quotes[MP_MKT_SYMBOL_COUNT];
    mp_mkt_curve_t curve;
    char url[128];
    char rx[MKT_CURVE_BUF_CAP];
} mkt_work_t;

static void mkt_run_worker(void)
{
#ifdef ESP_PLATFORM
    mkt_work_t *wk = heap_caps_malloc(sizeof(*wk), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    mkt_work_t *wk = malloc(sizeof(*wk));
#endif
    if (!wk) {
        mkt_lock();
        s_worker_running = false;
        s_snap.busy = false;
        s_snap.net_state = MP_MKT_NET_ERROR;
        s_snap.seq++;
        mkt_unlock();
        return;
    }

    for (;;) {
        mkt_lock();
        s_worker_generation = atomic_load_explicit(&s_generation, memory_order_acquire);
        uint32_t req = s_pending_flags;
        uint8_t cmask = s_pending_curve_mask;
        uint8_t dmask = s_pending_daily_mask;
        s_pending_flags = 0u;
        s_pending_curve_mask = 0u;
        s_pending_daily_mask = 0u;
        if (req == 0u && cmask == 0u && dmask == 0u) {
            s_worker_running = false;
            s_snap.busy = false;
            s_snap.seq++;
            mkt_unlock();
            break;
        }
        mkt_unlock();

        if ((req & MP_MKT_REQ_QUOTES) && !mkt_cancelled()) {
            size_t n = mkt_fetch_https(k_quote_url, wk->rx, sizeof(wk->rx), false);
            memset(wk->quotes, 0, sizeof(wk->quotes));
            int parsed = n ? mp_market_parse_qt_body(wk->rx, n, wk->quotes) : 0;
            mkt_commit_quotes(wk->quotes, parsed);
        }

        if ((req & MP_MKT_REQ_CURVE_MASK) != 0u && cmask != 0u) {
            for (int i = 0; i < MP_MKT_SYMBOL_COUNT; ++i) {
                if ((cmask & (uint8_t)(1u << i)) == 0u) continue;
                /* Prioritize the latest page and quote refresh over old charts. */
                mkt_lock();
                bool superseded = mkt_cancelled() ||
                    ((s_pending_flags & (MP_MKT_REQ_CURVE_MASK | MP_MKT_REQ_CURVE_DAILY)) != 0u);
                mkt_unlock();
                if (superseded) break;

                mkt_build_curve_url(i, false, wk->url, sizeof(wk->url));
                size_t len = mkt_fetch_https(wk->url, wk->rx, sizeof(wk->rx), false);
                bool ok = (len > 0u) && mp_market_parse_curve_body(wk->rx, len, &wk->curve);

                /* US indices fallback to recent 30-day close trend if pre-market has <2 mins */
                if (!ok && k_mkt_meta[i].is_us &&
                    !mkt_cancelled()) {
                    mkt_build_curve_url(i, true, wk->url, sizeof(wk->url));
                    len = mkt_fetch_https(wk->url, wk->rx, sizeof(wk->rx), false);
                    ok = (len > 0u) && mp_market_parse_curve_body(wk->rx, len, &wk->curve);
                }

                if (ok && !mkt_cancelled()) {
                    mkt_commit_curve(i, &wk->curve, false);
                }
            }
        }

        if ((req & MP_MKT_REQ_CURVE_DAILY) != 0u && dmask != 0u) {
            for (int i = 0; i < MP_MKT_SYMBOL_COUNT; ++i) {
                if ((dmask & (uint8_t)(1u << i)) == 0u) continue;
                mkt_lock();
                bool superseded = mkt_cancelled() ||
                    ((s_pending_flags & (MP_MKT_REQ_CURVE_MASK | MP_MKT_REQ_CURVE_DAILY)) != 0u);
                mkt_unlock();
                if (superseded) break;

                mkt_build_curve_url(i, true, wk->url, sizeof(wk->url));
                size_t len = mkt_fetch_https(wk->url, wk->rx, sizeof(wk->rx), false);
                bool ok = (len > 0u) && mp_market_parse_curve_body(wk->rx, len, &wk->curve);
                if (ok && !mkt_cancelled()) {
                    mkt_commit_curve(i, &wk->curve, true);
                }
            }
        }
    }

    free(wk);
}

#ifdef ESP_PLATFORM
static void esp_market_worker_task(void *arg)
{
    (void)arg;
    mkt_run_worker();
    vTaskDeleteWithCaps(NULL);
}
#else
static void *host_market_worker_thread(void *arg)
{
    (void)arg;
    mkt_run_worker();
    return NULL;
}
#endif

/* ============================================================================
 * Public Lifecycle API
 * ========================================================================== */

size_t mp_market_voice_fetch(const char *url, char *buf, size_t cap)
{
    if (!url || (strncmp(url, "https://qt.gtimg.cn/q=", sizeof("https://qt.gtimg.cn/q=")-1) &&
                 strncmp(url, "https://smartbox.gtimg.cn/s3/?", sizeof("https://smartbox.gtimg.cn/s3/?")-1))) return 0;
#ifdef ESP_PLATFORM
    return esp_wifi_has_ip() ? mkt_fetch_https(url, buf, cap, true) : 0;
#else
    return host_offline_env_enabled() ? 0 : mkt_fetch_https(url, buf, cap, true);
#endif
}

void mp_market_net_init(void)
{
    mkt_lock_init();
    mkt_lock();
    s_snap.fresh_mask = 0;
    s_snap.net_state = MP_MKT_NET_IDLE;
    s_snap.seq++;
    mkt_unlock();
}

bool mp_market_net_request(uint32_t req_flags, uint8_t curve_sym_mask, bool wifi_hint_online)
{
    if (req_flags == 0u && curve_sym_mask == 0u) return false;
    mkt_lock_init();

#ifdef ESP_PLATFORM
    (void)wifi_hint_online;
    if (!esp_wifi_has_ip()) {
        mkt_lock();
        s_snap.net_state = MP_MKT_NET_NO_WIFI;
        s_snap.seq++;
        mkt_unlock();
        return false;
    }
#else
    if (!wifi_hint_online || host_offline_env_enabled()) {
        mkt_lock();
        s_snap.net_state = MP_MKT_NET_NO_WIFI;
        s_snap.seq++;
        mkt_unlock();
        return false;
    }
#endif


    bool need_spawn = false;
    mkt_lock();
    s_pending_flags |= req_flags;
    if (req_flags & MP_MKT_REQ_CURVE_MASK) s_pending_curve_mask = curve_sym_mask;
    if (req_flags & MP_MKT_REQ_CURVE_DAILY) s_pending_daily_mask = curve_sym_mask;
    if (!s_snap.fresh_mask) {
        s_snap.net_state = MP_MKT_NET_SYNCING;
    }
    s_snap.busy = true;
    s_snap.seq++;
    if (!s_worker_running) {
        s_worker_running = true;
        need_spawn = true;
    }
    mkt_unlock();

    if (!need_spawn) {
        return true;
    }

#ifdef ESP_PLATFORM
    BaseType_t rc = xTaskCreatePinnedToCoreWithCaps(esp_market_worker_task, "mp_mkt_net",
                                                    MKT_ESP_TASK_STACK, NULL,
                                                    MKT_ESP_TASK_PRIO, NULL, MKT_ESP_TASK_CORE,
                                                    MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (rc != pdPASS) {
        ESP_LOGW(TAG, "Failed to spawn market worker task");
        mkt_lock();
        s_worker_running = false;
        s_snap.busy = false;
        s_snap.net_state = MP_MKT_NET_ERROR;
        s_snap.seq++;
        mkt_unlock();
        return false;
    }
    return true;
#else
    /* Reap any previous finished thread before spawning a fresh one */
    mkt_lock();
    bool was_joinable = s_worker_joinable;
    pthread_t old_tid = s_worker_tid;
    s_worker_joinable = false;
    mkt_unlock();
    if (was_joinable) {
        (void)pthread_join(old_tid, NULL);
    }

    pthread_t tid;
    if (pthread_create(&tid, NULL, host_market_worker_thread, NULL) != 0) {
        mkt_lock();
        s_worker_running = false;
        s_snap.busy = false;
        s_snap.net_state = MP_MKT_NET_ERROR;
        s_snap.seq++;
        mkt_unlock();
        return false;
    }
    mkt_lock();
    s_worker_tid = tid;
    s_worker_joinable = true;
    mkt_unlock();
    return true;
#endif
}

bool mp_market_net_request_curve_mode(uint8_t curve_sym_mask, mp_mkt_curve_kind_t kind,
                                      bool wifi_hint_online)
{
    uint32_t flag = (kind == MP_MKT_CURVE_DAILY) ? MP_MKT_REQ_CURVE_DAILY : MP_MKT_REQ_CURVE_MASK;
    return mp_market_net_request(flag, curve_sym_mask, wifi_hint_online);
}

static bool mkt_snapshot(mp_mkt_snapshot_t *out, bool changed_only)
{
    if (!out) return false;
    mkt_lock();
    /* Expire a batch after three missed polls, including time under overlays. */
    if (s_snap.fresh_mask && mkt_now_ms() - s_received_ms >= 45000u) {
        s_snap.fresh_mask = 0;
        s_snap.seq++;
    }
    bool changed = !changed_only || out->seq != s_snap.seq;
    if (changed) *out = s_snap;
    mkt_unlock();
    return changed;
}

void mp_market_net_get_snapshot(mp_mkt_snapshot_t *out)
{
    mkt_snapshot(out, false);
}

bool mp_market_net_sync(mp_mkt_snapshot_t *out)
{
    return mkt_snapshot(out, true);
}

void mp_market_net_stop(void)
{
    mkt_lock();
    atomic_fetch_add_explicit(&s_generation, 1, memory_order_release);
    s_pending_flags = 0u;
    s_pending_curve_mask = 0u;
    s_pending_daily_mask = 0u;
    s_snap.busy = false;
    mkt_unlock();

#ifndef ESP_PLATFORM
    mkt_lock();
    bool joinable = s_worker_joinable;
    pthread_t tid = s_worker_tid;
    s_worker_joinable = false;
    mkt_unlock();
    if (joinable) {
        (void)pthread_join(tid, NULL);
    }
    mkt_lock();
    s_worker_running = false;
    s_snap.busy = false;
    mkt_unlock();
#endif
}
