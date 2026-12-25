// SPDX-License-Identifier: Apache-2.0
#include "mp_netease_parse.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

typedef struct {
    uint64_t id;
    const char *name;
} ncm_chart_def_t;

static const ncm_chart_def_t k_charts[MP_NCM_CHART_COUNT] = {
    {3778678ULL,   "热歌榜"},
    {3779629ULL,   "新歌榜"},
    {19723756ULL,  "飙升榜"},
    {2884035ULL,   "原创榜"},
    {71385702ULL,  "古典榜"},
    {991319590ULL, "说唱榜"},
};

unsigned mp_ncm_chart_count(void) { return MP_NCM_CHART_COUNT; }

void mp_ncm_chart_get(unsigned index, mp_ncm_playlist_t *out)
{
    if (!out) return;
    memset(out, 0, sizeof(*out));
    const ncm_chart_def_t *c = &k_charts[index % MP_NCM_CHART_COUNT];
    out->id = c->id;
    out->track_count = 32u;
    out->is_chart = true;
    snprintf(out->name, sizeof(out->name), "%s", c->name);
}

static bool ascii_ieq_n(const char *a, const char *b, size_t n)
{
    for (size_t i = 0u; i < n; ++i) {
        unsigned char ca = (unsigned char)a[i];
        unsigned char cb = (unsigned char)b[i];
        if (ca >= 'A' && ca <= 'Z') ca += 'a' - 'A';
        if (cb >= 'A' && cb <= 'Z') cb += 'a' - 'A';
        if (ca != cb) return false;
    }
    return true;
}

static bool ends_with_ci(const char *s, size_t len, const char *suffix)
{
    const size_t slen = strlen(suffix);
    return len > slen && ascii_ieq_n(s + len - slen, suffix, slen);
}

bool mp_ncm_extract_cookie_key(const char *header, const char *key, char *out, size_t cap)
{
    if (!header || !key || !*key || !out || cap < 2u) return false;
    const size_t klen = strlen(key);
    const char *p = header;
    while ((p = strstr(p, key)) != NULL) {
        if ((p == header || p[-1] == ' ' || p[-1] == '\t' || p[-1] == ';' || p[-1] == ',') && p[klen] == '=') {
            const char *v = p + klen + 1u;
            const char *end = v;
            while (*end && *end != ';' && *end != ',') ++end;
            const size_t len = (size_t)(end - v);
            if (!len || len >= cap) return false;
            for (size_t i = 0u; i < len; ++i) {
                const unsigned char c = (unsigned char)v[i];
                if (c < 0x21u || c > 0x7eu || c == ',') return false;
            }
            memcpy(out, v, len);
            out[len] = '\0';
            return true;
        }
        p += klen;
    }
    return false;
}

bool mp_ncm_json_escape(const char *src, char *dst, size_t cap)
{
    if (!src || !dst || !cap) return false;
    size_t n = 0u;
    for (const unsigned char *p = (const unsigned char *)src; *p; ++p) {
        const unsigned char c = *p;
        if (c == '"' || c == '\\' || c == '\n' || c == '\r' || c == '\t') {
            if (n + 2u >= cap) return false;
            dst[n++] = '\\';
            dst[n++] = c == '\n' ? 'n' : c == '\r' ? 'r' : c == '\t' ? 't' : (char)c;
        } else if (c < 0x20u) {
            if (n + 6u >= cap) return false;
            snprintf(dst + n, cap - n, "\\u%04x", (unsigned)c);
            n += 6u;
        } else {
            if (n + 1u >= cap) return false;
            dst[n++] = (char)c;
        }
    }
    dst[n] = '\0';
    return true;
}

static bool is_private_host(const char *host, size_t len)
{
    if (!len || len > 253u) return true;
    if ((len == 9u && ascii_ieq_n(host, "localhost", 9u)) || host[0] == '[' || host[0] == '.') {
        return true;
    }
    if (len >= 6u && ascii_ieq_n(host + len - 6u, ".local", 6u)) return true;
    unsigned oct[4] = {0};
    unsigned parts = 0u;
    size_t i = 0u;
    bool all_ip = true;
    while (i < len) {
        if (parts >= 4u) { all_ip = false; break; }
        unsigned v = 0u, digits = 0u;
        while (i < len && host[i] >= '0' && host[i] <= '9') {
            v = v * 10u + (unsigned)(host[i] - '0');
            if (++digits > 3u || v > 255u) { all_ip = false; break; }
            ++i;
        }
        if (!digits || !all_ip) { all_ip = false; break; }
        oct[parts++] = v;
        if (i < len) {
            if (host[i] != '.') { all_ip = false; break; }
            ++i;
        }
    }
    if (all_ip && parts == 4u) {
        if (oct[0] == 10u || oct[0] == 127u || oct[0] == 0u) return true;
        if (oct[0] == 169u && oct[1] == 254u) return true;
        if (oct[0] == 192u && oct[1] == 168u) return true;
        if (oct[0] == 172u && oct[1] >= 16u && oct[1] <= 31u) return true;
    }
    return false;
}

bool mp_ncm_validate_stream_url(const char *url, bool allow_ncm_http)
{
    if (!url || !*url) return false;
    bool is_http = false;
    size_t off = 0u;
    if (!strncmp(url, "https://", 8u)) {
        off = 8u;
    } else if (allow_ncm_http && !strncmp(url, "http://", 7u)) {
        off = 7u;
        is_http = true;
    } else {
        return false;
    }
    for (const char *c = url; *c; ++c) {
        const unsigned char u = (unsigned char)*c;
        if (u < 0x21u || u > 0x7eu || u == '\\') return false;
    }
    const char *authority = url + off;
    const size_t auth_len = strcspn(authority, "/?#");
    if (!auth_len || memchr(authority, '@', auth_len)) return false;
    const char *colon = memchr(authority, ':', auth_len);
    const size_t host_len = colon ? (size_t)(colon - authority) : auth_len;
    if (colon) {
        const size_t plen = auth_len - host_len - 1u;
        if (!plen || plen > 5u) return false;
        unsigned port = 0u;
        for (size_t i = 0u; i < plen; ++i) {
            const char d = colon[1u + i];
            if (d < '0' || d > '9') return false;
            port = port * 10u + (unsigned)(d - '0');
        }
        if (!port || port > 65535u) return false;
    }
    if (is_private_host(authority, host_len)) return false;
    if (is_http) {
        return ends_with_ci(authority, host_len, ".music.126.net") ||
               ends_with_ci(authority, host_len, ".126.net");
    }
    return true;
}

bool mp_ncm_normalize_cover_url(const char *raw, char *out, size_t cap)
{
    if (!out || cap < 24u) return false;
    out[0] = '\0';
    if (!raw || !raw[0]) return false;
    char tmp[MP_NCM_COVER_URL_CAP];
    if (!strncmp(raw, "http://", 7u)) {
        int w = snprintf(tmp, sizeof(tmp), "https://%s", raw + 7u);
        if (w <= 0 || (size_t)w >= sizeof(tmp)) return false;
    } else if (!strncmp(raw, "https://", 8u)) {
        snprintf(tmp, sizeof(tmp), "%s", raw);
    } else {
        return false;
    }
    if (!mp_ncm_validate_stream_url(tmp, false)) return false;
    const char *auth = tmp + 8;
    const size_t alen = strcspn(auth, "/?#:");
    if (!ends_with_ci(auth, alen, ".126.net") && !ends_with_ci(auth, alen, ".163.com")) {
        return false;
    }
    if (!strchr(tmp, '?')) {
        int w = snprintf(out, cap, "%s?param=128y128", tmp);
        if (w <= 0 || (size_t)w >= cap) { out[0] = '\0'; return false; }
    } else {
        int w = snprintf(out, cap, "%s", tmp);
        if (w <= 0 || (size_t)w >= cap) { out[0] = '\0'; return false; }
    }
    return true;
}

size_t mp_ncm_id3v2_size(const uint8_t *buf, size_t len)
{
    if (!buf || len < 10u) return 0u;
    if (buf[0] != 'I' || buf[1] != 'D' || buf[2] != '3') return 0u;
    if (buf[3] == 0xffu || buf[4] == 0xffu) return 0u;
    if ((buf[6] | buf[7] | buf[8] | buf[9]) & 0x80u) return 0u;
    const size_t body = ((size_t)buf[6] << 21) | ((size_t)buf[7] << 14) |
                        ((size_t)buf[8] << 7) | (size_t)buf[9];
    const size_t footer = (buf[5] & 0x10u) ? 10u : 0u;
    if (body > (4u * 1024u * 1024u)) return 0u;
    return 10u + body + footer;
}

size_t mp_ncm_find_mp3_sync(const uint8_t *buf, size_t len, size_t start)
{
    if (!buf || start >= len) return len;
    for (size_t i = start; i + 2u < len; ++i) {
        if (buf[i] == 0xffu && (buf[i + 1u] & 0xe0u) == 0xe0u &&
            (buf[i + 1u] & 0x18u) != 0x08u && (buf[i + 1u] & 0x06u) != 0x00u &&
            (buf[i + 2u] & 0xf0u) != 0xf0u && (buf[i + 2u] & 0x0cu) != 0x0cu) {
            return i;
        }
    }
    return len;
}

static bool parse_u64_lit(const char **at, uint64_t *out)
{
    const char *p = *at;
    if (*p < '0' || *p > '9') return false;
    uint64_t v = 0u;
    while (*p >= '0' && *p <= '9') {
        unsigned d = (unsigned)(*p++ - '0');
        if (v > (UINT64_MAX - d) / 10u) return false;
        v = v * 10u + d;
    }
    *out = v;
    *at = p;
    return true;
}

bool mp_ncm_parse_content_range(const char *header, mp_ncm_range_t *out)
{
    if (!out) return false;
    *out = (mp_ncm_range_t){0};
    if (!header || !ascii_ieq_n(header, "bytes ", 6u)) return false;
    const char *p = header + 6;
    mp_ncm_range_t r = {0};
    if (!parse_u64_lit(&p, &r.start) || *p++ != '-' ||
        !parse_u64_lit(&p, &r.end) || *p++ != '/' ||
        !parse_u64_lit(&p, &r.size) || *p ||
        r.end < r.start || r.size > (uint64_t)INT64_MAX || r.end >= r.size) {
        return false;
    }
    *out = r;
    return true;
}

bool mp_ncm_range_matches(mp_ncm_range_t r, uint64_t pos, uint64_t size, int64_t clen)
{
    return r.size && r.start == pos && (!size || r.size == size) &&
           (clen <= 0 || (uint64_t)clen == r.end - r.start + 1u);
}

/* ---- Zero-Allocation JSON Scanners --------------------------------------- */
static const char *skip_ws(const char *p, const char *end)
{
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) ++p;
    return p;
}

static size_t append_utf8(uint32_t cp, char *out, size_t used, size_t cap)
{
    if (cp < 0x80u) {
        if (used + 1u < cap) out[used++] = (char)cp;
    } else if (cp < 0x800u) {
        if (used + 2u < cap) {
            out[used++] = (char)(0xc0u | (cp >> 6));
            out[used++] = (char)(0x80u | (cp & 0x3fu));
        }
    } else if (cp < 0x10000u) {
        if (used + 3u < cap) {
            out[used++] = (char)(0xe0u | (cp >> 12));
            out[used++] = (char)(0x80u | ((cp >> 6) & 0x3fu));
            out[used++] = (char)(0x80u | (cp & 0x3fu));
        }
    } else if (cp <= 0x10ffffu) {
        if (used + 4u < cap) {
            out[used++] = (char)(0xf0u | (cp >> 18));
            out[used++] = (char)(0x80u | ((cp >> 12) & 0x3fu));
            out[used++] = (char)(0x80u | ((cp >> 6) & 0x3fu));
            out[used++] = (char)(0x80u | (cp & 0x3fu));
        }
    }
    return used;
}

static int hex_val(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static const char *read_json_string_ex(const char *p, const char *end,
                                       char *out, size_t cap, bool keep_nl)
{
    if (p >= end || *p != '"') return NULL;
    ++p;
    size_t used = 0u;
    while (p < end && *p != '"') {
        unsigned char c = (unsigned char)*p++;
        if (c == '\\') {
            if (p >= end) return NULL;
            char e = *p++;
            if (e == 'u' && end - p >= 4) {
                int h0 = hex_val(p[0]), h1 = hex_val(p[1]), h2 = hex_val(p[2]), h3 = hex_val(p[3]);
                if (h0 < 0 || h1 < 0 || h2 < 0 || h3 < 0) return NULL;
                uint32_t cp = (uint32_t)((h0 << 12) | (h1 << 8) | (h2 << 4) | h3);
                p += 4;
                if (cp >= 0xd800u && cp <= 0xdbffu && end - p >= 6 && p[0] == '\\' && p[1] == 'u') {
                    int l0 = hex_val(p[2]), l1 = hex_val(p[3]), l2 = hex_val(p[4]), l3 = hex_val(p[5]);
                    if (l0 >= 0 && l1 >= 0 && l2 >= 0 && l3 >= 0) {
                        uint32_t lo = (uint32_t)((l0 << 12) | (l1 << 8) | (l2 << 4) | l3);
                        if (lo >= 0xdc00u && lo <= 0xdfffu) {
                            cp = 0x10000u + (((cp - 0xd800u) << 10) | (lo - 0xdc00u));
                            p += 6;
                        }
                    }
                }
                if (out && cap) used = append_utf8(cp, out, used, cap);
                continue;
            }
            char mapped = e == 'n' ? (keep_nl ? '\n' : ' ') : e == 'r' ? ' ' : e == 't' ? ' ' : e;
            if (out && cap && used + 1u < cap) out[used++] = mapped;
        } else {
            if (c < 0x20u && !(keep_nl && c == '\n')) c = ' ';
            if (out && cap && used + 1u < cap) out[used++] = (char)c;
        }
    }
    if (p >= end || *p != '"') return NULL;
    if (out && cap) {
        while (used && ((unsigned char)out[used - 1u] & 0xc0u) == 0x80u) {
            size_t start = used - 1u;
            while (start && ((unsigned char)out[start] & 0xc0u) == 0x80u) --start;
            unsigned char lead = (unsigned char)out[start];
            size_t want = lead < 0x80u ? 1u : lead < 0xe0u ? 2u : lead < 0xf0u ? 3u : 4u;
            if (used - start == want) break;
            used = start;
        }
        if (used && (unsigned char)out[used - 1u] >= 0xc0u) --used;
        out[used] = '\0';
    }
    return p + 1;
}

static const char *read_json_string(const char *p, const char *end, char *out, size_t cap)
{
    return read_json_string_ex(p, end, out, cap, false);
}

static const char *skip_json_value(const char *p, const char *end, unsigned depth)
{
    if (depth > 32u) return NULL;
    p = skip_ws(p, end);
    if (p >= end) return NULL;
    if (*p == '"') return read_json_string(p, end, NULL, 0u);
    if (*p == '{' || *p == '[') {
        const char close = *p == '{' ? '}' : ']';
        ++p;
        for (;;) {
            p = skip_ws(p, end);
            if (p >= end) return NULL;
            if (*p == close) return p + 1;
            if (close == '}') {
                p = read_json_string(p, end, NULL, 0u);
                if (!p) return NULL;
                p = skip_ws(p, end);
                if (p >= end || *p != ':') return NULL;
                ++p;
            }
            p = skip_json_value(p, end, depth + 1u);
            if (!p) return NULL;
            p = skip_ws(p, end);
            if (p >= end) return NULL;
            if (*p == ',') { ++p; continue; }
            if (*p == close) return p + 1;
            return NULL;
        }
    }
    while (p < end && *p != ',' && *p != '}' && *p != ']' &&
           *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') ++p;
    return p;
}

static const char *find_key(const char *obj, const char *end, const char *key)
{
    const char *p = skip_ws(obj, end);
    if (p >= end || *p != '{') return NULL;
    ++p;
    char name[48];
    for (;;) {
        p = skip_ws(p, end);
        if (p >= end || *p == '}') return NULL;
        const char *after = read_json_string(p, end, name, sizeof(name));
        if (!after) return NULL;
        p = skip_ws(after, end);
        if (p >= end || *p != ':') return NULL;
        ++p;
        p = skip_ws(p, end);
        if (!strcmp(name, key)) return p;
        p = skip_json_value(p, end, 0u);
        if (!p) return NULL;
        p = skip_ws(p, end);
        if (p >= end || *p == '}') return NULL;
        if (*p != ',') return NULL;
        ++p;
    }
}

static bool read_u64(const char *p, const char *end, uint64_t *out)
{
    p = skip_ws(p, end);
    if (p >= end || *p < '0' || *p > '9') return false;
    uint64_t v = 0u;
    while (p < end && *p >= '0' && *p <= '9') {
        if (v > (UINT64_MAX - 9u) / 10u) return false;
        v = v * 10u + (uint64_t)(*p++ - '0');
    }
    *out = v;
    return true;
}

static bool read_i32(const char *p, const char *end, int32_t *out)
{
    p = skip_ws(p, end);
    if (p >= end) return false;
    bool neg = false;
    if (*p == '-') { neg = true; ++p; }
    uint64_t v = 0u;
    if (!read_u64(p, end, &v) || v > (uint64_t)INT32_MAX) return false;
    *out = neg ? -(int32_t)v : (int32_t)v;
    return true;
}

bool mp_ncm_parse_qr_unikey(const char *json, size_t len, char *key, size_t cap)
{
    if (!json || !len || !key || cap < 8u) return false;
    const char *end = json + len;
    const char *v = find_key(json, end, "unikey");
    return v && read_json_string(v, end, key, cap) && key[0] != '\0';
}

int mp_ncm_parse_qr_poll(const char *json, size_t len, char *nick, size_t nick_cap)
{
    if (nick && nick_cap) nick[0] = '\0';
    if (!json || !len) return -1;
    const char *end = json + len;
    const char *vc = find_key(json, end, "code");
    int32_t code = -1;
    if (!vc || !read_i32(vc, end, &code)) return -1;
    if (nick && nick_cap) {
        const char *vn = find_key(json, end, "nickname");
        if (vn) (void)read_json_string(vn, end, nick, nick_cap);
    }
    return (int)code;
}

bool mp_ncm_parse_account(const char *json, size_t len, char *nick, size_t cap, uint64_t *uid)
{
    if (nick && cap) nick[0] = '\0';
    if (uid) *uid = 0u;
    if (!json || !len) return false;
    const char *end = json + len;
    const char *prof = find_key(json, end, "profile");
    if (!prof || *prof != '{') return false;
    if (uid) {
        const char *vu = find_key(prof, end, "userId");
        if (vu) (void)read_u64(vu, end, uid);
    }
    const char *vn = find_key(prof, end, "nickname");
    const bool got_nick = vn && nick && cap && read_json_string(vn, end, nick, cap) && nick[0];
    return got_nick || (uid && *uid > 0u);
}

size_t mp_ncm_parse_playlists(const char *json, size_t len, mp_ncm_playlist_t *out, size_t max_out)
{
    if (!json || !len || !out || !max_out) return 0u;
    const char *end = json + len;
    const char *arr = find_key(json, end, "playlist");
    if (!arr || *arr != '[') return 0u;
    const char *p = arr + 1;
    size_t count = 0u;
    while (p < end && count < max_out) {
        p = skip_ws(p, end);
        if (p >= end || *p == ']') break;
        if (*p == '{') {
            mp_ncm_playlist_t pl;
            memset(&pl, 0, sizeof(pl));
            const char *vid = find_key(p, end, "id");
            const char *vn = find_key(p, end, "name");
            const char *vc = find_key(p, end, "trackCount");
            uint64_t tc = 0u;
            if (vid && vn && read_u64(vid, end, &pl.id) && pl.id &&
                read_json_string(vn, end, pl.name, sizeof(pl.name)) && pl.name[0]) {
                if (vc && read_u64(vc, end, &tc)) pl.track_count = tc > 9999u ? 9999u : (uint16_t)tc;
                out[count++] = pl;
            }
        }
        p = skip_json_value(p, end, 0u);
        if (!p) break;
        p = skip_ws(p, end);
        if (p < end && *p == ',') ++p;
    }
    return count;
}

static void parse_track_obj(const char *obj, const char *end, mp_ncm_track_t *t)
{
    memset(t, 0, sizeof(*t));
    const char *vid = find_key(obj, end, "id");
    const char *vname = find_key(obj, end, "name");
    if (!vid || !vname || !read_u64(vid, end, &t->id) || !t->id) { t->id = 0u; return; }
    if (!read_json_string(vname, end, t->title, sizeof(t->title)) || !t->title[0]) {
        t->id = 0u;
        return;
    }
    const char *ar = find_key(obj, end, "artists");
    if (!ar) ar = find_key(obj, end, "ar");
    if (ar && *ar == '[') {
        const char *ap = ar + 1;
        size_t aused = 0u;
        int acnt = 0;
        while (ap < end && acnt < 2) {
            ap = skip_ws(ap, end);
            if (ap >= end || *ap == ']') break;
            if (*ap == '{') {
                char nm[32] = {0};
                const char *an = find_key(ap, end, "name");
                if (an && read_json_string(an, end, nm, sizeof(nm)) && nm[0]) {
                    int w = snprintf(t->artist + aused, sizeof(t->artist) - aused,
                                     "%s%s", acnt ? " / " : "", nm);
                    if (w > 0 && aused + (size_t)w < sizeof(t->artist)) aused += (size_t)w;
                    acnt++;
                }
            }
            ap = skip_json_value(ap, end, 0u);
            if (!ap) break;
            ap = skip_ws(ap, end);
            if (ap < end && *ap == ',') ++ap;
        }
    }
    const char *vd = find_key(obj, end, "dt");
    if (!vd) vd = find_key(obj, end, "duration");
    if (vd) {
        uint64_t ms = 0u;
        if (read_u64(vd, end, &ms) && ms <= 7200000u) t->duration_ms = (uint32_t)ms;
    }
    const char *al = find_key(obj, end, "al");
    if (!al || *al != '{') al = find_key(obj, end, "album");
    if (al && *al == '{') {
        const char *vp = find_key(al, end, "picUrl");
        char raw_pic[MP_NCM_COVER_URL_CAP] = {0};
        if (vp && *vp == '"' && read_json_string(vp, end, raw_pic, sizeof(raw_pic))) {
            (void)mp_ncm_normalize_cover_url(raw_pic, t->cover_url, sizeof(t->cover_url));
        }
    }
}

size_t mp_ncm_parse_tracks(const char *json, size_t len, mp_ncm_track_t *out, size_t max_tracks)
{
    if (!json || !len || !out || !max_tracks) return 0u;
    const char *end = json + len;
    const char *arr = NULL;
    const char *res = find_key(json, end, "result");
    if (res && *res == '{') arr = find_key(res, end, "songs");
    if (!arr) {
        const char *pl = find_key(json, end, "playlist");
        if (pl && *pl == '{') arr = find_key(pl, end, "tracks");
    }
    if (!arr) {
        const char *data = find_key(json, end, "data");
        if (data && *data == '[') arr = data;
    }
    if (!arr || *arr != '[') return 0u;
    const char *p = arr + 1;
    size_t count = 0u;
    while (p < end && count < max_tracks) {
        p = skip_ws(p, end);
        if (p >= end || *p == ']') break;
        if (*p == '{') {
            mp_ncm_track_t t;
            parse_track_obj(p, end, &t);
            if (t.id) out[count++] = t;
        }
        p = skip_json_value(p, end, 0u);
        if (!p) break;
        p = skip_ws(p, end);
        if (p < end && *p == ',') ++p;
    }
    return count;
}

int mp_ncm_parse_song_url(const char *json, size_t len, char *url, size_t cap,
                          bool *is_trial, uint32_t *duration_ms)
{
    if (url && cap) url[0] = '\0';
    if (is_trial) *is_trial = false;
    if (duration_ms) *duration_ms = 0u;
    if (!json || !len) return -1;
    const char *end = json + len;
    const char *data = find_key(json, end, "data");
    if (!data || *data != '[') return -1;
    const char *obj = skip_ws(data + 1, end);
    if (obj >= end || *obj != '{') return -1;
    const char *vc = find_key(obj, end, "code");
    int32_t code = 200;
    if (vc) (void)read_i32(vc, end, &code);
    const char *vu = find_key(obj, end, "url");
    if (vu && *vu == '"' && url && cap) (void)read_json_string(vu, end, url, cap);
    const char *vt = find_key(obj, end, "freeTrialInfo");
    if (is_trial && vt && *vt == '{') *is_trial = true;
    if (duration_ms) {
        const char *vtm = find_key(obj, end, "time");
        uint64_t ms = 0u;
        if (vtm && read_u64(vtm, end, &ms) && ms <= 7200000u) *duration_ms = (uint32_t)ms;
    }
    return (int)code;
}

bool mp_ncm_parse_lyric(const char *json, size_t len, char *out, size_t cap, bool *instrumental)
{
    if (out && cap) out[0] = '\0';
    if (instrumental) *instrumental = false;
    if (!json || !len || !out || !cap) return false;
    const char *end = json + len;
    const char *no = find_key(json, end, "nolyric");
    if (no && !strncmp(no, "true", 4u)) {
        if (instrumental) *instrumental = true;
        return false;
    }
    const char *lrc = find_key(json, end, "lrc");
    if (!lrc || *lrc != '{') return false;
    const char *txt = find_key(lrc, end, "lyric");
    return txt && *txt == '"' && read_json_string_ex(txt, end, out, cap, true) && out[0] != '\0';
}

bool mp_ncm_parse_lrclib(const char *json, size_t len, char *out, size_t cap, bool *instrumental)
{
    if (out && cap) out[0] = '\0';
    if (instrumental) *instrumental = false;
    if (!json || !len || !out || !cap) return false;
    const char *end = json + len;
    const char *inst = find_key(json, end, "instrumental");
    if (inst && !strncmp(inst, "true", 4u)) {
        if (instrumental) *instrumental = true;
        return false;
    }
    const char *txt = find_key(json, end, "syncedLyrics");
    return txt && *txt == '"' && read_json_string_ex(txt, end, out, cap, true) && out[0] != '\0';
}

/* ---- Causal 3-Tap Anti-Alias Resampler to 16 kHz Mono -------------------- */
static inline int16_t frame_mono(const int16_t *src, size_t idx, unsigned channels)
{
    if (channels == 1u) return src[idx];
    return (int16_t)(((int32_t)src[idx * 2u] + (int32_t)src[idx * 2u + 1u]) / 2);
}

static inline int32_t raw_mono_at(const mp_ncm_resampler_t *rs, const int16_t *src,
                                  unsigned ch, int64_t idx)
{
    if (idx >= 0) return frame_mono(src, (size_t)idx, ch);
    if (idx == -1) return rs->hist >= 1u ? rs->prev_raw : frame_mono(src, 0u, ch);
    if (rs->hist >= 2u) return rs->prev2_raw;
    return rs->hist >= 1u ? rs->prev_raw : frame_mono(src, 0u, ch);
}

static inline int32_t filt_mono_at(const mp_ncm_resampler_t *rs, const int16_t *src,
                                   unsigned ch, size_t idx, bool aa)
{
    const int32_t c = frame_mono(src, idx, ch);
    if (!aa) return c;
    const int32_t p1 = raw_mono_at(rs, src, ch, (int64_t)idx - 1);
    const int32_t p2 = raw_mono_at(rs, src, ch, (int64_t)idx - 2);
    const int32_t sum = p2 + 2 * p1 + c;
    return (sum >= 0 ? sum + 2 : sum - 2) / 4;
}

size_t mp_ncm_resample_16k(mp_ncm_resampler_t *rs, const int16_t *src, size_t src_frames,
                           unsigned channels, uint32_t src_rate,
                           int16_t *dst, size_t dst_cap, size_t *consumed_frames)
{
    if (consumed_frames) *consumed_frames = 0u;
    if (!rs || !src || !dst || !src_frames || !dst_cap ||
        (channels != 1u && channels != 2u) || src_rate < 8000u || src_rate > 96000u) {
        return 0u;
    }
    const bool aa = src_rate >= 32000u;
    if (src_rate == 16000u && rs->phase_fp == 0u) {
        const size_t n = src_frames < dst_cap ? src_frames : dst_cap;
        for (size_t i = 0u; i < n; ++i) dst[i] = frame_mono(src, i, channels);
        rs->prev_filt = dst[n - 1u];
        if (n >= 2u) {
            rs->prev2_raw = dst[n - 2u];
            rs->prev_raw = dst[n - 1u];
            rs->hist = 2u;
        } else {
            rs->prev2_raw = rs->hist ? rs->prev_raw : dst[0];
            rs->prev_raw = dst[0];
            if (rs->hist < 2u) ++rs->hist;
        }
        if (consumed_frames) *consumed_frames = n;
        return n;
    }
    const uint32_t step = (uint32_t)(((uint64_t)src_rate << 16) / 16000ULL);
    uint32_t pos = rs->phase_fp;
    size_t out = 0u;
    while (out < dst_cap) {
        const uint32_t idx = pos >> 16;
        if (idx >= src_frames) break;
        const uint32_t frac = pos & 0xffffu;
        const int32_t s1 = filt_mono_at(rs, src, channels, idx, aa);
        const int32_t s0 = idx ? filt_mono_at(rs, src, channels, idx - 1u, aa)
                               : (rs->hist ? (int32_t)rs->prev_filt : s1);
        dst[out++] = (int16_t)(s0 + (int32_t)(((int64_t)(s1 - s0) * (int64_t)frac) / 65536));
        pos += step;
    }
    const size_t consumed = (pos >> 16) <= src_frames ? (size_t)(pos >> 16) : src_frames;
    if (consumed) {
        rs->prev_filt = (int16_t)filt_mono_at(rs, src, channels, consumed - 1u, aa);
        if (consumed >= 2u) {
            rs->prev2_raw = frame_mono(src, consumed - 2u, channels);
            rs->prev_raw = frame_mono(src, consumed - 1u, channels);
            rs->hist = 2u;
        } else {
            const int16_t s0 = frame_mono(src, 0u, channels);
            rs->prev2_raw = rs->hist ? rs->prev_raw : s0;
            rs->prev_raw = s0;
            if (rs->hist < 2u) ++rs->hist;
        }
    }
    rs->phase_fp = pos - ((uint32_t)consumed << 16);
    if (consumed_frames) *consumed_frames = consumed;
    return out;
}

/* ---- Synced LRC Timeline ------------------------------------------------- */
void mp_ncm_lyrics_init(mp_ncm_lyrics_t *lrc, mp_ncm_lrc_entry_t *entries, size_t entry_cap,
                        char *pool, size_t pool_cap)
{
    if (!lrc) return;
    *lrc = (mp_ncm_lyrics_t){
        .entries = entries, .entry_cap = entry_cap, .pool = pool, .pool_cap = pool_cap,
    };
}

void mp_ncm_lyrics_clear(mp_ncm_lyrics_t *lrc)
{
    if (!lrc) return;
    lrc->kind = MP_NCM_LRC_NONE;
    lrc->entry_count = 0u;
    lrc->pool_used = 0u;
}

static int cmp_lrc(const void *a, const void *b)
{
    const mp_ncm_lrc_entry_t *ea = (const mp_ncm_lrc_entry_t *)a;
    const mp_ncm_lrc_entry_t *eb = (const mp_ncm_lrc_entry_t *)b;
    if (ea->time_ms != eb->time_ms) return ea->time_ms < eb->time_ms ? -1 : 1;
    if (ea->off != eb->off) return ea->off < eb->off ? -1 : 1;
    return 0;
}

static const char *parse_ts(const char *s, const char *end, uint32_t *out_ms)
{
    if (s >= end || *s != '[') return NULL;
    const char *p = s + 1;
    if (p >= end || !isdigit((unsigned char)*p)) return NULL;
    uint32_t mins = 0u;
    int md = 0;
    while (p < end && isdigit((unsigned char)*p) && md < 4) {
        mins = mins * 10u + (uint32_t)(*p++ - '0');
        ++md;
    }
    if (p >= end || *p != ':') return NULL;
    ++p;
    if (p >= end || !isdigit((unsigned char)*p)) return NULL;
    uint32_t secs = 0u;
    int sd = 0;
    while (p < end && isdigit((unsigned char)*p) && sd < 2) {
        secs = secs * 10u + (uint32_t)(*p++ - '0');
        ++sd;
    }
    uint32_t frac = 0u;
    if (p < end && (*p == '.' || *p == ':')) {
        ++p;
        uint32_t scale = 100u;
        while (p < end && isdigit((unsigned char)*p)) {
            if (scale) { frac += (uint32_t)(*p - '0') * scale; scale /= 10u; }
            ++p;
        }
    }
    if (p >= end || *p != ']') return NULL;
    *out_ms = mins * 60000u + secs * 1000u + frac;
    return p + 1;
}

static bool is_inst_hint(const char *s, size_t len)
{
    char tmp[96];
    size_t n = len < sizeof(tmp) - 1u ? len : sizeof(tmp) - 1u;
    memcpy(tmp, s, n);
    tmp[n] = '\0';
    return strstr(tmp, "纯音乐") || strstr(tmp, "请欣赏") || strstr(tmp, "Instrumental");
}

bool mp_ncm_lyrics_load(mp_ncm_lyrics_t *lrc, const char *text, size_t len)
{
    if (!lrc || !lrc->entries || !lrc->pool || !lrc->entry_cap || !lrc->pool_cap) return false;
    mp_ncm_lyrics_clear(lrc);
    if (!text || !len) return false;
    const char *p = text;
    const char *end = text + len;
    if (len >= 3u && (uint8_t)p[0] == 0xefu && (uint8_t)p[1] == 0xbbu && (uint8_t)p[2] == 0xbfu) p += 3;
    int32_t offset_ms = 0;
    size_t non_empty = 0u;
    bool saw_inst = false;
    while (p < end) {
        const char *ls = p;
        while (p < end && *p != '\n' && *p != '\r') ++p;
        const char *le = p;
        while (p < end && (*p == '\n' || *p == '\r')) ++p;
        while (ls < le && (*ls == ' ' || *ls == '\t')) ++ls;
        while (le > ls && (le[-1] == ' ' || le[-1] == '\t')) --le;
        if (ls >= le) continue;
        uint32_t ts[8];
        int tsc = 0;
        const char *cur = ls;
        while (cur < le && tsc < 8) {
            uint32_t ms = 0u;
            const char *after = parse_ts(cur, le, &ms);
            if (!after) break;
            ts[tsc++] = ms;
            cur = after;
        }
        if (!tsc) {
            if (le - ls >= 9 && !strncasecmp(ls, "[offset:", 8u)) {
                char num[16] = {0};
                size_t nn = (size_t)(le - (ls + 8));
                if (nn >= sizeof(num)) nn = sizeof(num) - 1u;
                memcpy(num, ls + 8, nn);
                int v = atoi(num);
                if (v > -60000 && v < 60000) offset_ms = v;
            }
            if (is_inst_hint(ls, (size_t)(le - ls))) saw_inst = true;
            continue;
        }
        while (cur < le && (*cur == ' ' || *cur == '\t')) ++cur;
        size_t tlen = (size_t)(le - cur);
        if (tlen >= MP_NCM_LYRIC_CAP) {
            tlen = MP_NCM_LYRIC_CAP - 1u;
            while (tlen && (((uint8_t)cur[tlen] & 0xc0u) == 0x80u)) --tlen;
        }
        if (tlen) {
            ++non_empty;
            if (is_inst_hint(cur, tlen)) saw_inst = true;
        }
        if (lrc->pool_used + tlen + 1u > lrc->pool_cap || lrc->pool_used > UINT16_MAX) break;
        const uint16_t off = (uint16_t)lrc->pool_used;
        if (tlen) memcpy(lrc->pool + off, cur, tlen);
        lrc->pool[off + tlen] = '\0';
        lrc->pool_used += tlen + 1u;
        for (int i = 0; i < tsc && lrc->entry_count < lrc->entry_cap; ++i) {
            int64_t adj = (int64_t)ts[i] - (int64_t)offset_ms;
            if (adj < 0) adj = 0;
            lrc->entries[lrc->entry_count++] = (mp_ncm_lrc_entry_t){
                .time_ms = (uint32_t)adj, .off = off, .len = (uint16_t)tlen,
            };
        }
    }
    if (lrc->entry_count > 1u) {
        qsort(lrc->entries, lrc->entry_count, sizeof(mp_ncm_lrc_entry_t), cmp_lrc);
    }
    if (saw_inst && non_empty <= 1u) lrc->kind = MP_NCM_LRC_INSTRUMENTAL;
    else if (non_empty > 0u) lrc->kind = MP_NCM_LRC_SYNCED;
    return lrc->kind != MP_NCM_LRC_NONE;
}

static void copy_utf8_trunc(char *dst, size_t cap, const char *src, size_t slen)
{
    if (!dst || !cap) return;
    size_t n = slen;
    if (n >= cap) {
        n = cap - 1u;
        while (n && (((uint8_t)src[n] & 0xc0u) == 0x80u)) --n;
    }
    if (n) memcpy(dst, src, n);
    dst[n] = '\0';
}

bool mp_ncm_lyrics_window(const mp_ncm_lyrics_t *lrc, uint32_t pos_ms,
                          char *prev, size_t prev_cap,
                          char *cur, size_t cur_cap,
                          char *next, size_t next_cap)
{
    if (prev && prev_cap) prev[0] = '\0';
    if (cur && cur_cap) cur[0] = '\0';
    if (next && next_cap) next[0] = '\0';
    if (!lrc || lrc->kind == MP_NCM_LRC_NONE) return false;
    if (lrc->kind == MP_NCM_LRC_INSTRUMENTAL) {
        const char *msg = "纯音乐，请欣赏";
        copy_utf8_trunc(cur, cur_cap, msg, strlen(msg));
        return true;
    }
    if (!lrc->entry_count) return false;
    int lo = 0, hi = (int)lrc->entry_count - 1, idx = -1;
    while (lo <= hi) {
        int mid = lo + (hi - lo) / 2;
        if (lrc->entries[mid].time_ms <= pos_ms) { idx = mid; lo = mid + 1; }
        else hi = mid - 1;
    }
    if (idx < 0) {
        for (size_t i = 0u; i < lrc->entry_count; ++i) {
            if (lrc->entries[i].len) {
                copy_utf8_trunc(next, next_cap, lrc->pool + lrc->entries[i].off, lrc->entries[i].len);
                break;
            }
        }
        return false;
    }
    const uint32_t t0 = lrc->entries[idx].time_ms;
    int first = idx;
    while (first > 0 && lrc->entries[first - 1].time_ms == t0) --first;
    while (first < idx && lrc->entries[first].len == 0u) ++first;
    const mp_ncm_lrc_entry_t *e = &lrc->entries[first];
    if (e->len) copy_utf8_trunc(cur, cur_cap, lrc->pool + e->off, e->len);
    for (int i = first - 1; i >= 0; --i) {
        if (lrc->entries[i].time_ms < t0 && lrc->entries[i].len) {
            copy_utf8_trunc(prev, prev_cap, lrc->pool + lrc->entries[i].off, lrc->entries[i].len);
            break;
        }
    }
    for (size_t i = (size_t)first + 1u; i < lrc->entry_count; ++i) {
        if (lrc->entries[i].time_ms > t0 && lrc->entries[i].len) {
            copy_utf8_trunc(next, next_cap, lrc->pool + lrc->entries[i].off, lrc->entries[i].len);
            break;
        }
    }
    return e->len > 0u;
}
