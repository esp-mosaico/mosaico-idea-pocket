// SPDX-License-Identifier: Apache-2.0
/**
 * Minimal, allocation-free, portable JSON string/int helpers shared across
 * firmware and host ASan/UBSan tests (no cJSON dependency on host).
 */
#pragma once

#include <ctype.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static inline size_t mp_json_escape(char *dst, size_t cap, const char *src)
{
    if (!dst || cap == 0u) return 0u;
    size_t o = 0u;
    if (!src) { dst[0] = '\0'; return 0u; }
    for (const unsigned char *p = (const unsigned char *)src; *p && o + 1u < cap; ++p) {
        unsigned char c = *p;
        if (c == '"' || c == '\\') {
            if (o + 2u >= cap) break;
            dst[o++] = '\\';
            dst[o++] = (char)c;
        } else if (c == '\n' || c == '\r' || c == '\t') {
            if (o + 2u >= cap) break;
            dst[o++] = '\\';
            dst[o++] = (c == '\n') ? 'n' : (c == '\r' ? 'r' : 't');
        } else if (c < 0x20u) {
            continue;
        } else {
            dst[o++] = (char)c;
        }
    }
    dst[o] = '\0';
    return o;
}

static inline bool mp_json_quote_escaped(const char *start, const char *p)
{
    size_t bs = 0u;
    while (p > start && p[-1] == '\\') {
        ++bs;
        --p;
    }
    return (bs & 1u) != 0u;
}

static inline int mp_json_hex_digit(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static inline const char *mp_json_find_val(const char *json, const char *key)
{
    if (!json || !key || !key[0]) return NULL;
    size_t klen = strlen(key);
    const char *p = json;
    bool in_str = false;
    while (*p) {
        if (*p == '"' && !mp_json_quote_escaped(json, p)) {
            if (!in_str) {
                if (strncmp(p + 1, key, klen) == 0 && p[1 + klen] == '"') {
                    const char *q = p + 2 + klen;
                    while (*q && isspace((unsigned char)*q)) ++q;
                    if (*q == ':') {
                        ++q;
                        while (*q && isspace((unsigned char)*q)) ++q;
                        return q;
                    }
                }
            }
            in_str = !in_str;
        }
        ++p;
    }
    return NULL;
}

static inline bool mp_json_get_str(const char *json, const char *key, char *dst, size_t cap)
{
    if (!dst || cap == 0u) return false;
    const char *v = mp_json_find_val(json, key);
    if (!v || *v != '"') return false;
    ++v;
    size_t o = 0u;
    while (*v && *v != '"') {
        unsigned char ch = (unsigned char)*v++;
        if (ch == '\\' && *v) {
            char e = *v++;
            if (e == 'u' && v[0] && v[1] && v[2] && v[3]) {
                int h0 = mp_json_hex_digit(v[0]), h1 = mp_json_hex_digit(v[1]);
                int h2 = mp_json_hex_digit(v[2]), h3 = mp_json_hex_digit(v[3]);
                if (h0 >= 0 && h1 >= 0 && h2 >= 0 && h3 >= 0) {
                    uint32_t cp = (uint32_t)((h0 << 12) | (h1 << 8) | (h2 << 4) | h3);
                    v += 4;
                    if (cp < 0x80u) {
                        if (o + 1u < cap) dst[o++] = (char)cp;
                    } else if (cp < 0x800u) {
                        if (o + 2u < cap) {
                            dst[o++] = (char)(0xc0u | (cp >> 6));
                            dst[o++] = (char)(0x80u | (cp & 0x3fu));
                        }
                    } else if (cp < 0xd800u || cp > 0xdfffu) {
                        if (o + 3u < cap) {
                            dst[o++] = (char)(0xe0u | (cp >> 12));
                            dst[o++] = (char)(0x80u | ((cp >> 6) & 0x3fu));
                            dst[o++] = (char)(0x80u | (cp & 0x3fu));
                        }
                    }
                    continue;
                }
            }
            if (e == 'n') ch = '\n';
            else if (e == 'r') ch = '\r';
            else if (e == 't') ch = '\t';
            else ch = (unsigned char)e;
        }
        if (o + 1u < cap) dst[o++] = (char)ch;
    }
    if (*v != '"') return false;
    while (o > 0u && ((unsigned char)dst[o - 1u] & 0xc0u) == 0x80u) {
        size_t s = o - 1u;
        while (s > 0u && ((unsigned char)dst[s] & 0xc0u) == 0x80u) --s;
        unsigned char lead = (unsigned char)dst[s];
        size_t want = lead < 0x80u ? 1u : (lead < 0xe0u ? 2u : (lead < 0xf0u ? 3u : 4u));
        if (o - s == want) break;
        o = s;
    }
    if (o > 0u && (unsigned char)dst[o - 1u] >= 0xc0u) --o;
    dst[o] = '\0';
    return true;
}

static inline bool mp_json_get_int(const char *json, const char *key, int32_t *out)
{
    if (!out) return false;
    const char *v = mp_json_find_val(json, key);
    if (!v) return false;
    if (strncmp(v, "true", 4) == 0) { *out = 1; return true; }
    if (strncmp(v, "false", 5) == 0) { *out = 0; return true; }
    if (*v != '-' && !isdigit((unsigned char)*v)) return false;
    char *end = NULL;
    long val = strtol(v, &end, 10);
    if (end == v) return false;
    *out = (int32_t)val;
    return true;
}
