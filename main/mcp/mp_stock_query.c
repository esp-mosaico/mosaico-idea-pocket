// SPDX-License-Identifier: Apache-2.0
#include "mp_stock_query.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#endif

#define BIT_FOR(i) ((uint8_t)(1u << (i)))
#define CN_MASK (BIT_FOR(MP_MKT_SYM_SH) | BIT_FOR(MP_MKT_SYM_SZ) | BIT_FOR(MP_MKT_SYM_CYB) | BIT_FOR(MP_MKT_SYM_KC50))
#define US_MASK (BIT_FOR(MP_MKT_SYM_SPX) | BIT_FOR(MP_MKT_SYM_NDX) | BIT_FOR(MP_MKT_SYM_DJI))

static bool matches(const char *s, const char *options)
{
    if (!*s || strchr(s, '|')) return false;
    size_t n = strlen(s);
    for (const char *p = options; p; ) {
        if (!strncasecmp(p, s, n) && (!p[n] || p[n] == '|')) return true;
        p = strchr(p, '|');
        if (p) ++p;
    }
    return false;
}

static bool trim_code(const char *src, char *dst, size_t cap)
{
    if (!src) src = "";
    while (isspace((unsigned char)*src)) ++src;
    size_t n = strlen(src);
    while (n && isspace((unsigned char)src[n - 1])) --n;
    if (n >= cap) return false;
    memcpy(dst, src, n);
    dst[n] = 0;
    return true;
}

static uint8_t known_mask(const char *code)
{
    static const char *const aliases[MP_MKT_SYMBOL_COUNT] = {
        "688018|乐鑫|乐鑫股价|乐鑫科技股价|ESP|LXKJ|lexinkeji",
        "上证|沪指|上证综指|SSE", "399001|深成指|深证|深成|深证指数",
        "399006|创业板", "科创五十|科创板50|科创50指数",
        "标普|标普500指数|SPX|INX|S&P500", "纳指|纳斯达克指数|纳斯达克综合指数|IXIC",
        "道指|道琼斯指数|DJI"
    };
    if (matches(code, "A股|大盘|沪深|CN|A股大盘")) return CN_MASK;
    if (matches(code, "美股|美股大盘|US")) return US_MASK;
    for (int i = 0; i < MP_MKT_SYMBOL_COUNT; ++i) {
        const mp_mkt_meta_t *m = mp_market_get_meta(i);
        if (!strcasecmp(code, m->qt_code) || !strcasecmp(code, m->disp_code) ||
            !strcasecmp(code, m->name_en) || !strcmp(code, m->name_zh) ||
            matches(code, aliases[i])) return BIT_FOR(i);
    }
    return 0;
}

int mp_stock_symbol(const char *code)
{
    if (!code || !*code) return -1;
    uint8_t mask = known_mask(code);
    for (int i = 0; i < MP_MKT_SYMBOL_COUNT; ++i)
        if (mask == BIT_FOR(i)) return i;
    return -1;
}

/* Never emit half a UTF-8 field when returning a list of indices. */
static void append(char *out, size_t cap, const char *fmt, ...)
{
    size_t pos = strlen(out);
    if (pos >= cap) return;
    va_list args;
    va_start(args, fmt);
    int n = vsnprintf(out + pos, cap - pos, fmt, args);
    va_end(args);
    if (n < 0 || (size_t)n >= cap - pos) out[pos] = 0;
}

static void quote_text(char *out, size_t cap, const char *name, const char *symbol,
                       const mp_mkt_quote_t *q, bool stock, bool single)
{
    append(out, cap, "%s(%s) ", name, symbol);
    if (!q->valid) {
        append(out, cap, "暂无报价。");
        return;
    }
    append(out, cap, "%s %.2f%s", q->time_str[0] ? q->time_str : "时间未知",
           (double)q->price, stock ? "元" : "点");
    if (q->has_delta) append(out, cap, " %+.2f (%+.2f%%)", (double)q->change, (double)q->pct);
    if (single) {
        if (q->prev_close > 0) append(out, cap, " 昨收%.2f", (double)q->prev_close);
        if (q->has_ohl) append(out, cap, " 开%.2f 高%.2f 低%.2f",
                               (double)q->open, (double)q->high, (double)q->low);
        if (q->turnover_yi > 0) append(out, cap, " 成交%.2f亿元", (double)q->turnover_yi);
        if (q->turnover_rate > 0) append(out, cap, " 换手%.2f%%", (double)q->turnover_rate);
        if (q->pe > 0) append(out, cap, " 市盈率%.2f", (double)q->pe);
    }
    append(out, cap, "。");
}

static void describe_mask(uint8_t mask, const mp_mkt_quote_t *quotes, char *out, size_t cap)
{
    for (int i = 0; i < MP_MKT_SYMBOL_COUNT; ++i) {
        if (!(mask & BIT_FOR(i))) continue;
        const mp_mkt_meta_t *m = mp_market_get_meta(i);
        quote_text(out, cap, m->name_zh, m->disp_code, &quotes[i], m->is_stock, mask == BIT_FOR(i));
    }
}

mp_stock_request_t mp_stock_prepare(const char *code, uint8_t visible,
                                    const mp_mkt_snapshot_t *snap, char *out, size_t cap)
{
    mp_stock_request_t req = {0};
    if (!out || !cap) return req;
    out[0] = 0;
    char trimmed[48];
    if (!trim_code(code, trimmed, sizeof(trimmed)) || strchr(trimmed, '|')) {
        append(out, cap, "请提供单个股票名称或代码。");
        return req;
    }
    code = trimmed;
    if (*code && strspn(code, "0123456789") == strlen(code) && strlen(code) != 6) {
        append(out, cap, "请确认六位证券代码。");
        return req;
    }
    bool current = !*code || matches(code, "current|当前|当前股票|当前股价|当前指数|当前大盘|这只股票|这只|当前页面|当前屏幕|屏幕|股价|行情|股票|指数|stocks");
    if (current && !visible) {
        append(out, cap, "当前没有显示行情，请询问股票名称或代码。");
        return req;
    }
    req.mask = current ? visible : known_mask(code);
    req.pending = !req.mask || !snap || snap->net_state != MP_MKT_NET_LIVE ||
                  (snap->fresh_mask & req.mask) != req.mask;
    if (req.mask && snap) {
        if (req.pending) {
            bool cached = false;
            for (int i = 0; i < MP_MKT_SYMBOL_COUNT; ++i)
                if ((req.mask & BIT_FOR(i)) && snap->quotes[i].valid) cached = true;
            append(out, cap, cached ? "未能获取完整新行情，仅供参考的缓存。" :
                    snap->net_state == MP_MKT_NET_NO_WIFI ? "网络未连接。" : "行情暂不可用。");
        }
        describe_mask(req.mask, snap->quotes, out, cap);
    } else {
        append(out, cap, "行情暂不可用，请稍后重试，不要猜测价格。");
    }
    return req;
}

typedef struct {
    char symbol[12];
    char name[40];
    bool index;
} instrument_t;

typedef struct {
    char rx[6144];
    char url[224];
    instrument_t hit;
    mp_mkt_quote_t quotes[MP_MKT_SYMBOL_COUNT];
} lookup_t;

static bool six_digits(const char *s)
{
    return strlen(s) == 6 && strspn(s, "0123456789") == 6;
}

static const char *exchange(const char *s)
{
    if (!strncasecmp(s, "sh", 2)) return "sh";
    if (!strncasecmp(s, "sz", 2)) return "sz";
    if (!strncasecmp(s, "bj", 2)) return "bj";
    return NULL;
}

static bool by_code(const char *code, instrument_t *hit)
{
    const char *prefix = NULL;
    size_t len = strlen(code);
    if (len == 8 && (prefix = exchange(code))) code += 2;
    else if (len == 9 && code[6] == '.') {
        prefix = exchange(code + 7);
        if (!prefix) return false;
    } else if (len != 6) return false;
    char digits[7];
    memcpy(digits, code, 6);
    digits[6] = 0;
    if (!six_digits(digits)) return false;
    /* A bare 000001 is Shenzhen. The Shanghai index is sh000001 or 000001.SH. */
    if (!prefix) {
        if (strchr("56", digits[0])) prefix = "sh";
        else if (strchr("013", digits[0])) prefix = "sz";
        else if (strchr("489", digits[0])) prefix = "bj";
        else return false;
    }
    snprintf(hit->symbol, sizeof(hit->symbol), "%s%s", prefix, digits);
    hit->index = (!strcmp(prefix, "sh") && !strncmp(digits, "000", 3)) ||
                 (!strcmp(prefix, "sz") && !strncmp(digits, "399", 3));
    return true;
}

/* Smartbox sends names as escaped Unicode. Only accept stock-name characters. */
static bool decode_name(const char *s, char *out, size_t cap)
{
    size_t n = 0;
    while (*s) {
        unsigned c = (unsigned char)*s++;
        if (c == '\\' && *s == 'u') {
            ++s;
            c = 0;
            for (int i = 0; i < 4; ++i) {
                unsigned char ch = *s++;
                if (!isxdigit(ch)) return false;
                c = c * 16u + (isdigit(ch) ? ch - '0' : tolower(ch) - 'a' + 10);
            }
        } else if (c >= 0xe0 && c <= 0xef && (s[0] & 0xc0) == 0x80 && (s[1] & 0xc0) == 0x80) {
            c = ((c & 15) << 12) | ((s[0] & 63) << 6) | (s[1] & 63);
            s += 2;
        }
        if (c >= 0xff01u && c <= 0xff5eu) c -= 0xfee0u; /* fullwidth ASCII e.g. Ａ -> A, （） -> () */
        if (c && c < 128 && (isalnum(c) || strchr(" *-().,&", (int)c))) {
            if (n + 1 >= cap) return false;
            out[n++] = (char)c;
        } else if (c >= 0x3400 && c <= 0x9fff && n + 3 < cap) {
            out[n++] = (char)(0xe0 | (c >> 12));
            out[n++] = (char)(0x80 | ((c >> 6) & 63));
            out[n++] = (char)(0x80 | (c & 63));
        } else return false;
    }
    out[n] = 0;
    return n != 0;
}

/* Resolve exact matches before offering multiple partial matches for confirmation. */
static bool search_name(lookup_t *w, const char *code, mp_stock_fetch_t fetch, char *out, size_t cap)
{
    static const char hex[] = "0123456789ABCDEF";
    size_t pos = (size_t)snprintf(w->url, sizeof(w->url), "https://smartbox.gtimg.cn/s3/?v=2&q=");
    for (const unsigned char *p = (const unsigned char *)code; *p; ++p) {
        if (pos + 16 >= sizeof(w->url)) return false;
        w->url[pos++] = '%';
        w->url[pos++] = hex[*p >> 4];
        w->url[pos++] = hex[*p & 15];
    }
    strcpy(w->url + pos, "&t=all&c=1");
    if (!fetch(w->url, w->rx, sizeof(w->rx))) return false;
    char *rec = strstr(w->rx, "v_hint=\"");
    if (!rec) return false;
    rec += 8;
    char *end = strchr(rec, '"');
    if (!end) return false;
    *end = 0;
    unsigned count = 0, exact = 0;
    out[0] = 0;
    while (*rec) {
        char *next = strchr(rec, '^');
        if (next) *next++ = 0;
        char *fields[5] = {rec};
        int num = 1;
        for (char *p = rec; *p; ++p) {
            if (*p != '~') continue;
            *p = 0;
            if (num == 5) break;
            fields[num++] = p + 1;
        }
        instrument_t hit = {0};
        if (num == 5 && strlen(fields[0]) == 2 && exchange(fields[0]) && six_digits(fields[1]) &&
            (!strncmp(fields[4], "GP-A", 4) || !strcmp(fields[4], "ZS") || !strcmp(fields[4], "ETF")) &&
            decode_name(fields[2], hit.name, sizeof(hit.name))) {
            hit.index = !strcmp(fields[4], "ZS");
            snprintf(hit.symbol, sizeof(hit.symbol), "%.2s%.6s", exchange(fields[0]), fields[1]);
            bool match = !strcasecmp(code, hit.name) || !strcasecmp(code, fields[3]);
            if (!count || match) w->hit = hit;
            exact += match;
            if (++count <= 4) append(out, cap, "%s(%s) ", hit.name, hit.symbol);
        }
        if (!next) break;
        rec = next;
    }
    if (exact == 1 || count == 1) return true;
    append(out, cap, count ? "匹配多只，请确认代码后再查。" : "未匹配到股票，请确认名称或六位代码。");
    return false;
}

static void lookup(lookup_t *w, uint8_t mask, const char *code, mp_stock_fetch_t fetch,
                   char *out, size_t cap)
{
    strcpy(w->url, "https://qt.gtimg.cn/q=");
    if (mask) {
        for (int i = 0; i < MP_MKT_SYMBOL_COUNT; ++i) {
            if (mask & BIT_FOR(i)) append(w->url, sizeof(w->url), "%s,", mp_market_get_meta(i)->qt_code);
        }
        w->url[strlen(w->url) - 1] = 0;
        size_t n = fetch(w->url, w->rx, sizeof(w->rx));
        if (!n || !mp_market_parse_qt_body(w->rx, n, w->quotes)) return;
        out[0] = 0;
        describe_mask(mask, w->quotes, out, cap);
        return;
    }
    if (!code || !*code) return;
    if (!by_code(code, &w->hit)) {
        if (isdigit((unsigned char)code[0]) ||
            (exchange(code) && isdigit((unsigned char)code[2]))) {
            out[0] = 0;
            append(out, cap, "请确认交易所和六位证券代码。");
            return;
        }
        if (!search_name(w, code, fetch, out, cap)) return;
    }
    snprintf(w->url, sizeof(w->url), "https://qt.gtimg.cn/q=%s", w->hit.symbol);
    out[0] = 0;
    size_t n = fetch(w->url, w->rx, sizeof(w->rx));
    if (!n || !mp_market_parse_single(w->rx, n, w->hit.symbol, w->quotes)) {
        append(out, cap, "%s(%s) 暂无有效报价，请稍后重试。", w->hit.name, w->hit.symbol);
        return;
    }
    quote_text(out, cap, w->hit.name[0] ? w->hit.name : "证券", w->hit.symbol,
               w->quotes, !w->hit.index, true);
}

void mp_stock_finish(mp_stock_request_t request, const char *code, mp_stock_fetch_t fetch,
                     char *out, size_t cap)
{
    if (!request.pending || !out || !cap || !fetch) return;
#ifdef ESP_PLATFORM
    lookup_t *w = heap_caps_calloc(1, sizeof(*w), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    lookup_t *w = calloc(1, sizeof(*w));
#endif
    if (!w) return;
    char trimmed[48];
    if (trim_code(code, trimmed, sizeof(trimmed))) lookup(w, request.mask, trimmed, fetch, out, cap);
    free(w);
}
