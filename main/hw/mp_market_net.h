// SPDX-License-Identifier: Apache-2.0
/**
 * Real-time market data fetcher & zero-allocation parsers for Mosaico Pocket.
 *
 * Fixed 8-symbol real market universe:
 *   [0] sh688018  乐鑫科技 (688018.SH, STAR Market, ¥)
 *   [1] sh000001  上证指数 (000001.SH)
 *   [2] sz399001  深证成指 (399001.SZ)
 *   [3] sz399006  创业板指 (399006.SZ)
 *   [4] sh000688  科创50   (000688.SH)
 *   [5] us.INX    标普500  (.INX)
 *   [6] us.IXIC   纳斯达克 (.IXIC)
 *   [7] us.DJI    道琼斯   (.DJI)
 *
 * Transport architecture:
 *   - Batch real-time quotes via HTTPS (qt.gtimg.cn).
 *   - Intraday minute curves via HTTPS (web.ifzq.gtimg.cn minute / usMinute,
 *     with daily K-line fallback for US indices if pre-market has <2 pts).
 *   - On ESP32-S31: ephemeral Core 0 FreeRTOS task (6144 B stack) with PSRAM RX
 *     buffers freed before vTaskDelete(NULL) => 0 B persistent internal SRAM.
 *   - On Host simulator: cancellable curl worker thread
 *     (cleanly stopped/joined on exit; honors MP_MARKET_OFFLINE_TEST=1).
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MP_MKT_SYMBOL_COUNT     8
#define MP_MKT_CURVE_MAX_PTS    48

typedef enum {
    MP_MKT_SYM_ESP  = 0, /* 乐鑫科技 688018.SH */
    MP_MKT_SYM_SH   = 1, /* 上证指数 000001.SH */
    MP_MKT_SYM_SZ   = 2, /* 深证成指 399001.SZ */
    MP_MKT_SYM_CYB  = 3, /* 创业板指 399006.SZ */
    MP_MKT_SYM_KC50 = 4, /* 科创50   000688.SH */
    MP_MKT_SYM_SPX  = 5, /* 标普500  .INX      */
    MP_MKT_SYM_NDX  = 6, /* 纳斯达克 .IXIC     */
    MP_MKT_SYM_DJI  = 7, /* 道琼斯   .DJI      */
} mp_mkt_sym_id_t;

typedef enum {
    MP_MKT_GROUP_ESP = 0,
    MP_MKT_GROUP_CN  = 1,
    MP_MKT_GROUP_US  = 2,
} mp_mkt_group_t;

typedef enum {
    MP_MKT_NET_IDLE = 0,
    MP_MKT_NET_SYNCING,
    MP_MKT_NET_LIVE,
    MP_MKT_NET_NO_WIFI,
    MP_MKT_NET_ERROR,
} mp_mkt_net_state_t;

typedef enum {
    MP_MKT_CURVE_NONE = 0,
    MP_MKT_CURVE_INTRADAY,
    MP_MKT_CURVE_DAILY,
} mp_mkt_curve_kind_t;

typedef enum {
    MP_MKT_REQ_NONE        = 0u,
    MP_MKT_REQ_QUOTES      = 1u << 0,
    MP_MKT_REQ_CURVE_MASK  = 1u << 1,
    MP_MKT_REQ_CURVE_DAILY = 1u << 2,
} mp_mkt_req_flags_t;

typedef struct {
    const char *qt_code;   /* Tencent quote code, e.g. "sh688018" */
    const char *disp_code; /* Display code, e.g. "688018.SH" */
    const char *name_zh;   /* Chinese name */
    const char *name_en;   /* English short name */
    const char *sub_zh;    /* Market board tag (ZH) */
    const char *sub_en;    /* Market board tag (EN) */
    const char *currency;  /* "¥" for 688018, "" for indices */
    mp_mkt_group_t group;
    bool is_us;
    bool is_stock;
} mp_mkt_meta_t;

typedef struct {
    bool valid;
    bool has_ohl;        /* All three session fields are from the feed. */
    bool has_delta;
    float price;         /* f[3]: latest price / index level */
    float prev_close;    /* f[4]: previous close */
    float open;          /* f[5]: today's open */
    float change;        /* f[31]: signed change */
    float pct;           /* f[32]: signed change (%) */
    float high;          /* f[33]: intraday high */
    float low;           /* f[34]: intraday low */
    float turnover_yi;   /* CN f[37]/10000 in 亿元 (0 for US) */
    float volume_m;      /* f[36]/1e6 (million shares) */
    float turnover_rate; /* CN stock f[38] (%) */
    float pe;            /* CN stock f[39] */
    float amplitude;     /* f[43] (%) */
    float mcap_yi;       /* CN stock f[45] total market cap (亿元) */
    float w52_high;      /* US index f[48] 52-week high */
    float w52_low;       /* US index f[49] 52-week low */
    char time_str[16];   /* Formatted "MM-DD HH:MM" */
} mp_mkt_quote_t;

typedef struct {
    uint8_t count;       /* 0..MP_MKT_CURVE_MAX_PTS */
    uint8_t kind;        /* mp_mkt_curve_kind_t */
    float pts[MP_MKT_CURVE_MAX_PTS];
    float min_v;
    float max_v;
    char date_str[12];   /* e.g. "12-11" */
    char start_hm[8];    /* e.g. "09:30" or "11-09" */
    char end_hm[8];      /* e.g. "15:30" or "12-11" */
    char pt_labels[MP_MKT_CURVE_MAX_PTS][6]; /* per-point "HH:MM" or "MM-DD" */
} mp_mkt_curve_t;

typedef struct {
    mp_mkt_net_state_t net_state;
    bool busy;
    uint32_t seq;        /* Monotonic counter bumped on every state/data update */
    uint32_t quote_seq;  /* Monotonic counter bumped on quote batch arrival */
    uint8_t fresh_mask;  /* Symbols returned in the latest successful batch */
    uint8_t curve_mask;  /* Bit i set when curves[i].count >= 2 */
    uint8_t daily_curve_mask; /* Bit i set when daily_curves[i].count >= 2 */
    mp_mkt_quote_t quotes[MP_MKT_SYMBOL_COUNT];
    mp_mkt_curve_t curves[MP_MKT_SYMBOL_COUNT];
    mp_mkt_curve_t daily_curves[MP_MKT_SYMBOL_COUNT];
} mp_mkt_snapshot_t;

/* Const symbol metadata lookup (returns NULL if idx out of 0..7). */
const mp_mkt_meta_t *mp_market_get_meta(int idx);

/* Pure deterministic parsers (zero heap, zero double, unit-testable offline). */
int mp_market_parse_qt_body(const char *body, size_t len,
                            mp_mkt_quote_t out_quotes[MP_MKT_SYMBOL_COUNT]);
bool mp_market_parse_single(const char *body, size_t len, const char *symbol,
                            mp_mkt_quote_t *quote);
/* Blocking, for the voice worker only. Independent of the active chart's lifetime. */
size_t mp_market_voice_fetch(const char *url, char *buf, size_t cap);
bool mp_market_parse_curve_body(const char *body, size_t len,
                                mp_mkt_curve_t *out_curve);

/* Asynchronous background fetcher lifecycle (non-blocking for UI thread). */
void mp_market_net_init(void);
bool mp_market_net_request(uint32_t req_flags, uint8_t curve_sym_mask, bool wifi_hint_online);
bool mp_market_net_request_curve_mode(uint8_t curve_sym_mask, mp_mkt_curve_kind_t kind,
                                      bool wifi_hint_online);
void mp_market_net_get_snapshot(mp_mkt_snapshot_t *out);
/* Pass a zero-initialized snapshot or one previously returned by this module. */
bool mp_market_net_sync(mp_mkt_snapshot_t *out);
void mp_market_net_stop(void);

#ifdef __cplusplus
}
#endif
