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

static inline const char *mp_json_find_val(const char *json, const char *key)
{
    if (!json || !key || !key[0]) return NULL;
    size_t klen = strlen(key);
    const char *p = json;
    bool in_str = false;
    while (*p) {
        if (*p == '"' && (p == json || p[-1] != '\\')) {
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
        char ch = *v++;
        if (ch == '\\' && *v) {
            char e = *v++;
            if (e == 'n') ch = '\n';
            else if (e == 'r') ch = '\r';
            else if (e == 't') ch = '\t';
            else ch = e;
        }
        if (o + 1u < cap) dst[o++] = ch;
    }
    if (*v != '"') return false;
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
