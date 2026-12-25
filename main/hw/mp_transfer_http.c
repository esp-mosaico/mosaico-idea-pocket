// SPDX-License-Identifier: Apache-2.0
#include "mp_transfer_http.h"
#include "mp_assets.h"
#include "mp_storage_nand.h"
#include "mp_transfer_media.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include <stdatomic.h>

#include "esp_heap_caps.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"
#include "freertos/task.h"
#include "mosaico_board_product.h"
#include "lwip/inet.h"
#include "lwip/sockets.h"

static const char *TAG = "mp_http_xfer";
#endif

#ifdef ESP_PLATFORM
static mp_transfer_echo_deleted_cb_t s_echo_del_cb = NULL;
#endif

void mp_transfer_http_set_echo_delete_cb(mp_transfer_echo_deleted_cb_t cb)
{
#ifdef ESP_PLATFORM
    s_echo_del_cb = cb;
#else
    (void)cb;
#endif
}

size_t mp_transfer_list_capacity(void)
{
    /* Includes separators, 31-byte filenames and full-width decimal fields. */
    return 256u + 128u * MP_STORAGE_MAX_PHOTOS + 80u * MP_ECHO_SLOTS;
}

size_t mp_transfer_build_list_json(char *buf, size_t cap)
{
    if (!buf || cap < 32u) return 0u;
    mp_storage_info_t info;
    mp_storage_get_info(&info);

    size_t pos = 0u;
    int n = snprintf(buf + pos, cap - pos,
                     "{\"nand\":{\"mounted\":%s,\"total_kb\":%u,\"used_kb\":%u},\"photos\":[",
                     info.mounted ? "true" : "false",
                     (unsigned)info.total_kb, (unsigned)info.used_kb);
    if (n <= 0 || (size_t)n >= cap - pos) return 0u;
    pos += (size_t)n;

    int pcount = mp_storage_photo_count();
    bool first = true;
    for (int i = pcount - 1; i >= 0; --i) {
        mp_storage_photo_info_t pi;
        if (!mp_storage_photo_info(i, &pi)) continue;
        n = snprintf(buf + pos, cap - pos,
                     "%s{\"name\":\"%s\",\"bytes\":%u,\"w\":%u,\"h\":%u,\"ts\":%u,\"sentry\":%s}",
                     first ? "" : ",",
                     pi.name, (unsigned)pi.jpg_bytes, (unsigned)pi.width,
                     (unsigned)pi.height, (unsigned)pi.epoch_s,
                     pi.is_sentry ? "true" : "false");
        if (n <= 0 || (size_t)n >= cap - pos) return 0u;
        pos += (size_t)n;
        first = false;
    }

    n = snprintf(buf + pos, cap - pos, "],\"echos\":[");
    if (n <= 0 || (size_t)n >= cap - pos) return 0u;
    pos += (size_t)n;

    first = true;
    for (int i = 0; i < MP_ECHO_SLOTS; ++i) {
        mp_storage_echo_info_t ei;
        if (!mp_storage_echo_info(i, &ei) || !ei.valid) continue;
        n = snprintf(buf + pos, cap - pos,
                     "%s{\"slot\":%d,\"name\":\"%s\",\"bytes\":%u,\"ds\":%u}",
                     first ? "" : ",",
                     i + 1, ei.name, (unsigned)ei.wav_bytes, (unsigned)ei.duration_ds);
        if (n <= 0 || (size_t)n >= cap - pos) return 0u;
        pos += (size_t)n;
        first = false;
    }

    n = snprintf(buf + pos, cap - pos, "]}");
    if (n <= 0 || (size_t)n >= cap - pos) return 0u;
    return pos + (size_t)n;
}

#define AP_HOST "192.168.4.1"
#define AP_ROOT "http://" AP_HOST "/"

mp_http_range_status_t mp_http_parse_range(const char *hdr, uint32_t total_size,
                                           uint32_t *out_start, uint32_t *out_end)
{
    if (!hdr || !hdr[0] || !out_start || !out_end) return MP_HTTP_RANGE_NONE;
    const char *p = hdr;
    while (*p == ' ' || *p == '\t') ++p;
    static const char k_unit[] = "bytes=";
    for (size_t i = 0u; i < 6u; ++i) {
        unsigned char c = (unsigned char)p[i];
        if (c >= 'A' && c <= 'Z') c = (unsigned char)(c - 'A' + 'a');
        if (c != (unsigned char)k_unit[i]) return MP_HTTP_RANGE_NONE;
    }
    p += 6u;
    while (*p == ' ' || *p == '\t') ++p;
    if (strchr(p, ',') != NULL) return MP_HTTP_RANGE_NONE;
    if (total_size == 0u) return MP_HTTP_RANGE_UNSATISFIABLE;

    if (*p == '-') {
        ++p;
        if (*p < '0' || *p > '9') return MP_HTTP_RANGE_NONE;
        uint64_t suffix = 0u;
        while (*p >= '0' && *p <= '9') {
            if (suffix <= (uint64_t)total_size) {
                suffix = suffix * 10u + (uint64_t)(*p - '0');
            }
            ++p;
        }
        while (*p == ' ' || *p == '\t') ++p;
        if (*p != '\0') return MP_HTTP_RANGE_NONE;
        if (suffix == 0u) return MP_HTTP_RANGE_UNSATISFIABLE;
        uint32_t take = (suffix >= (uint64_t)total_size) ? total_size : (uint32_t)suffix;
        *out_start = total_size - take;
        *out_end = total_size - 1u;
        return MP_HTTP_RANGE_OK;
    }

    if (*p < '0' || *p > '9') return MP_HTTP_RANGE_NONE;
    uint64_t start = 0u;
    bool start_ovf = false;
    while (*p >= '0' && *p <= '9') {
        if (start > 0xFFFFFFFFULL) start_ovf = true;
        else start = start * 10u + (uint64_t)(*p - '0');
        ++p;
    }
    if (*p != '-') return MP_HTTP_RANGE_NONE;
    ++p;

    bool has_end = false;
    uint64_t end = (uint64_t)total_size - 1u;
    if (*p >= '0' && *p <= '9') {
        has_end = true;
        end = 0u;
        while (*p >= '0' && *p <= '9') {
            if (end <= (uint64_t)total_size) {
                end = end * 10u + (uint64_t)(*p - '0');
            }
            ++p;
        }
    }
    while (*p == ' ' || *p == '\t') ++p;
    if (*p != '\0') return MP_HTTP_RANGE_NONE;

    if (start_ovf || start >= (uint64_t)total_size) return MP_HTTP_RANGE_UNSATISFIABLE;
    if (has_end && end < start) return MP_HTTP_RANGE_UNSATISFIABLE;
    if (!has_end || end >= (uint64_t)total_size) end = (uint64_t)total_size - 1u;

    *out_start = (uint32_t)start;
    *out_end = (uint32_t)end;
    return MP_HTTP_RANGE_OK;
}

bool mp_http_extract_cookie(const char *cookie_hdr, const char *name,
                            char *out_val, size_t cap)
{
    if (out_val && cap > 0u) out_val[0] = '\0';
    if (!cookie_hdr || !name || !name[0] || !out_val || cap < 2u) return false;
    size_t nlen = strlen(name);
    const char *p = cookie_hdr;
    while (*p) {
        while (*p == ' ' || *p == '\t' || *p == ';') ++p;
        if (!*p) break;
        const char *semi = strchr(p, ';');
        const char *pair_end = semi ? semi : (p + strlen(p));
        if ((size_t)(pair_end - p) > nlen && strncmp(p, name, nlen) == 0 && p[nlen] == '=') {
            const char *v = p + nlen + 1u;
            const char *ve = pair_end;
            while (ve > v && (ve[-1] == ' ' || ve[-1] == '\t')) --ve;
            size_t vlen = (size_t)(ve - v);
            if (vlen == 0u || vlen >= cap) return false;
            memcpy(out_val, v, vlen);
            out_val[vlen] = '\0';
            return true;
        }
        p = semi ? (semi + 1) : pair_end;
    }
    return false;
}

/* Session AP names are generated from the board ID and an independent
 * nonce. Credentials use the board's alphanumeric password alphabet. */
static void share_qr(char out[80], const char *url, const char *key,
                     const char *ssid, const char *password, bool connected)
{
    out[0] = 0;
    if (!url[0]) return;
    if (!ssid[0]) {
        if (key[0]) snprintf(out, 80, "%.27s/#%.32s", url, key);
    } else if (connected) {
        snprintf(out, 80, AP_ROOT);
    } else if (password[0] && !strpbrk(ssid, "\\;,\":") && !strpbrk(password, "\\;,:\"")) {
        snprintf(out, 80, "WIFI:T:WPA;S:%.32s;P:%.16s;;", ssid, password);
    }
}

#ifdef ESP_PLATFORM

static portMUX_TYPE s_http_mux = portMUX_INITIALIZER_UNLOCKED;
static httpd_handle_t s_server = NULL;
static mosaico_board_network_realtime_lease_t s_rt_lease = MOSAICO_BOARD_NETWORK_REALTIME_LEASE_INVALID;
static mosaico_board_network_session_ap_t s_ap_session = MOSAICO_BOARD_NETWORK_SESSION_AP_INVALID;
static bool s_ap_requested = false;
static mp_transfer_http_status_t s_status;

static bool s_custom_active = false;
static char s_custom_tag[24];
static void (*s_custom_on_stop)(void *user_ctx) = NULL;
static void *s_custom_user_ctx = NULL;

extern const char k_portal_html_gz[] asm("_binary_pocket_share_html_gz_start");
extern const char k_portal_html_gz_end[] asm("_binary_pocket_share_html_gz_end");
extern const uint8_t k_shortcut_z[] asm("_binary_pocket_shortcut_z_start");
extern const uint8_t k_shortcut_z_end[] asm("_binary_pocket_shortcut_z_end");
static char s_key[33];
static atomic_bool s_stopping;

/* LAN uses a QR fragment. The private portal hands a fresh key only to
 * the joined client, never in a probe redirect, log or voice reply. */
static void new_key(void)
{
    uint8_t random[16];
    esp_fill_random(random, sizeof(random));
    static const char hex[] = "0123456789abcdef";
    for (size_t i = 0; i < sizeof(random); ++i) {
        s_key[2*i] = hex[random[i] >> 4];
        s_key[2*i+1] = hex[random[i] & 15];
    }
    s_key[32] = 0;
}

/* The listener may briefly coexist with STA during a radio transition.
 * Admit only a peer of this live, single-client WPA hotspot. */
static bool hotspot_peer(httpd_req_t *req)
{
    mosaico_board_network_session_ap_snapshot_t ap;
    if (!s_ap_requested || atomic_load(&s_stopping) ||
        mosaico_board_network_session_ap_snapshot(s_ap_session, &ap) != ESP_OK ||
        ap.state != MOSAICO_BOARD_NETWORK_SESSION_AP_READY || !ap.client_count ||
        strcmp(ap.ipv4, AP_HOST)) return false;
    int fd = httpd_req_to_sockfd(req);
    struct sockaddr_in addr;
    socklen_t len = sizeof(addr);
    if (fd < 0 || getsockname(fd, (struct sockaddr *)&addr, &len) ||
        addr.sin_family != AF_INET || addr.sin_addr.s_addr != inet_addr(AP_HOST)) return false;
    len = sizeof(addr);
    if (getpeername(fd, (struct sockaddr *)&addr, &len) || addr.sin_family != AF_INET) return false;
    uint32_t peer = ntohl(addr.sin_addr.s_addr);
    uint32_t local = ntohl(inet_addr(AP_HOST));
    return (peer >> 8) == (local >> 8) && peer > local && (peer & 255u) != 255u;
}

static bool portal_host(httpd_req_t *req)
{
    char host[24];
    return httpd_req_get_hdr_value_str(req, "Host", host, sizeof(host)) == ESP_OK &&
           (!strcmp(host, AP_HOST) || !strcmp(host, AP_HOST ":80"));
}

/* HTTPD owns this immutable PSRAM copy until the last handler has exited. */
static const char *offered_file(httpd_req_t *req)
{
    return httpd_get_global_user_ctx(req->handle);
}

static bool drain_remaining(httpd_req_t *req, size_t rem, size_t max_drain)
{
    if (!req) return false;
    if (rem == 0u) return true;
    if (rem > max_drain) return false;
    uint8_t sink[512];
    int64_t deadline = esp_timer_get_time() + 2000000LL;
    while (rem > 0u && !atomic_load(&s_stopping) && esp_timer_get_time() < deadline) {
        size_t take = rem < sizeof(sink) ? rem : sizeof(sink);
        int got = httpd_req_recv(req, (char *)sink, take);
        if (got == HTTPD_SOCK_ERR_TIMEOUT) continue;
        if (got <= 0) return false;
        rem -= (size_t)got;
    }
    return rem == 0u;
}

static bool drain_req_body(httpd_req_t *req, size_t max_drain)
{
    return req ? drain_remaining(req, req->content_len, max_drain) : false;
}

static bool key_matches(const char *supplied, size_t len)
{
    if (!s_key[0] || !supplied || len != sizeof(s_key) - 1u) return false;
    volatile unsigned different = 0u;
    for (size_t i = 0u; i < sizeof(s_key) - 1u; ++i) {
        different |= (unsigned)((uint8_t)s_key[i] ^ (uint8_t)supplied[i]);
    }
    return different == 0u;
}

static void set_session_cookie(httpd_req_t *req, char cookie_buf[96])
{
    snprintf(cookie_buf, 96u,
             "mp_sess=%s; Path=/api/; HttpOnly; SameSite=Strict", s_key);
    httpd_resp_set_hdr(req, "Set-Cookie", cookie_buf);
}

static esp_err_t join_session(httpd_req_t *req)
{
    char join[2];
    if (offered_file(req) && req->method == HTTP_GET) return httpd_resp_send_404(req);
    if (!hotspot_peer(req) || !portal_host(req) || req->content_len != 0 ||
        httpd_req_get_hdr_value_str(req, "X-Pocket-Join", join, sizeof(join)) != ESP_OK ||
        strcmp(join, "1")) {
        bool drained = drain_req_body(req, 512u * 1024u);
        esp_err_t err = httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "Join the Pocket hotspot");
        return (err == ESP_OK && drained) ? ESP_OK : ESP_FAIL;
    }
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
    httpd_resp_set_type(req, "text/plain");
    if (req->method == HTTP_GET) {
        /* The share action checks this prefix before sending any image data. */
        char session[sizeof("MosaicoPocket-") + sizeof(s_key) - 1];
        snprintf(session, sizeof(session), "MosaicoPocket-%s", s_key);
        return httpd_resp_sendstr(req, session);
    }
    char cookie[96];
    set_session_cookie(req, cookie);
    return httpd_resp_sendstr(req, s_key);
}

static esp_err_t handle_auth(httpd_req_t *req)
{
    bool drained = drain_req_body(req, 64u * 1024u);
    char supplied[sizeof(s_key)];
    bool host_ok = !s_ap_requested || (portal_host(req) && hotspot_peer(req));
    if (host_ok && s_key[0] &&
        httpd_req_get_hdr_value_len(req, "X-Pocket-Key") == sizeof(s_key) - 1u &&
        httpd_req_get_hdr_value_str(req, "X-Pocket-Key", supplied, sizeof(supplied)) == ESP_OK &&
        key_matches(supplied, sizeof(s_key) - 1u)) {
        char cookie[96];
        httpd_resp_set_hdr(req, "Cache-Control", "no-store");
        httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
        set_session_cookie(req, cookie);
        httpd_resp_set_type(req, "text/plain");
        esp_err_t err = httpd_resp_sendstr(req, "ok");
        return (err == ESP_OK && drained) ? ESP_OK : ESP_FAIL;
    }
    esp_err_t err = httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "Scan the current QR code");
    return (err == ESP_OK && drained) ? ESP_OK : ESP_FAIL;
}

static esp_err_t handle_favicon(httpd_req_t *req)
{
    httpd_resp_set_status(req, "204 No Content");
    httpd_resp_set_hdr(req, "Cache-Control", "max-age=86400");
    return httpd_resp_send(req, NULL, 0);
}

static esp_err_t handle_shortcut(httpd_req_t *req)
{
    if (offered_file(req) || !hotspot_peer(req) || !portal_host(req)) return httpd_resp_send_404(req);
    size_t zlen = (size_t)(k_shortcut_z_end - k_shortcut_z);
    if (zlen <= 8u) return httpd_resp_send_500(req);
    uint32_t raw_size = 0u, adler = 0u;
    memcpy(&raw_size, k_shortcut_z + 0, 4u);
    memcpy(&adler, k_shortcut_z + 4, 4u);
    if (raw_size == 0u || raw_size > 256u * 1024u) return httpd_resp_send_500(req);
    uint8_t *buf = (uint8_t *)mp_asset_alloc_psram(raw_size);
    if (!buf) return httpd_resp_send_500(req);
    if (!mp_zlib_inflate(k_shortcut_z + 8, zlen - 8u, buf, raw_size, adler)) {
        mp_asset_free(buf);
        return httpd_resp_send_500(req);
    }
    httpd_resp_set_type(req, "application/octet-stream");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
    httpd_resp_set_hdr(req, "Content-Disposition",
                       "attachment; filename=\"SendToPocket.shortcut\"; "
                       "filename*=UTF-8''%E5%8F%91%E5%88%B0%20Pocket.shortcut");
    esp_err_t err = httpd_resp_send(req, (const char *)buf, (ssize_t)raw_size);
    mp_asset_free(buf);
    return err;
}

static bool authorized_ex(httpd_req_t *req, bool *out_keep_alive)
{
    if (out_keep_alive) *out_keep_alive = false;
    char supplied[sizeof(s_key)];
    if (offered_file(req) && req->method != HTTP_GET) {
        bool drained = drain_req_body(req, 512u * 1024u);
        esp_err_t err = httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "Read only");
        if (out_keep_alive) *out_keep_alive = (err == ESP_OK && drained);
        return false;
    }
    bool host_ok = !s_ap_requested || (portal_host(req) && hotspot_peer(req));
    if (host_ok && s_key[0] &&
        httpd_req_get_hdr_value_len(req, "X-Pocket-Key") == sizeof(s_key) - 1u &&
        httpd_req_get_hdr_value_str(req, "X-Pocket-Key", supplied, sizeof(supplied)) == ESP_OK &&
        key_matches(supplied, sizeof(s_key) - 1u)) {
        httpd_resp_set_hdr(req, "Cache-Control", "no-store");
        httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
        return true;
    }
    /* HttpOnly session cookie is accepted for safe GET reads only (never POST/DELETE). */
    if (host_ok && s_key[0] && req->method == HTTP_GET) {
        size_t clen = httpd_req_get_hdr_value_len(req, "Cookie");
        if (clen > 0u && clen < 1024u) {
            char cookie_hdr[1024];
            if (httpd_req_get_hdr_value_str(req, "Cookie", cookie_hdr, sizeof(cookie_hdr)) == ESP_OK &&
                mp_http_extract_cookie(cookie_hdr, "mp_sess", supplied, sizeof(supplied)) &&
                key_matches(supplied, strlen(supplied))) {
                httpd_resp_set_hdr(req, "Cache-Control", "no-store");
                httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
                return true;
            }
        }
    }
    bool drained = drain_req_body(req, 512u * 1024u);
    esp_err_t err = httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "Scan the current QR code");
    if (out_keep_alive) *out_keep_alive = (err == ESP_OK && drained);
    return false;
}

static bool authorized(httpd_req_t *req)
{
    return authorized_ex(req, NULL);
}

static void refresh_urls_unlocked(bool running_val)
{
    bool connected = false;
    char wifi_url[64] = {0};
    char mdns_url[64] = {0};
    char ap_ssid[36] = {0};
    char ap_pass[20] = {0};

    if (s_ap_requested && s_ap_session != MOSAICO_BOARD_NETWORK_SESSION_AP_INVALID) {
        mosaico_board_network_session_ap_snapshot_t aps;
        memset(&aps, 0, sizeof(aps));
        if (mosaico_board_network_session_ap_snapshot(s_ap_session, &aps) != ESP_OK ||
            (aps.state != MOSAICO_BOARD_NETWORK_SESSION_AP_READY &&
             aps.state != MOSAICO_BOARD_NETWORK_SESSION_AP_OPENING)) {
            mp_transfer_http_stop();
            return;
        }
        if (aps.state == MOSAICO_BOARD_NETWORK_SESSION_AP_READY && aps.ipv4[0]) {
            connected = aps.client_count != 0;
            snprintf(ap_ssid, sizeof(ap_ssid), "%.35s", aps.ssid);
            snprintf(ap_pass, sizeof(ap_pass), "%.19s", aps.passphrase);
            strlcpy(wifi_url, AP_ROOT, sizeof(wifi_url));
        }
    }

    if (!s_ap_requested) {
        mosaico_board_network_snapshot_t net;
        memset(&net, 0, sizeof(net));
        if (mosaico_board_network_snapshot(&net) &&
            net.state == MOSAICO_BOARD_NETWORK_ONLINE && net.ipv4[0]) {
            snprintf(wifi_url, sizeof(wifi_url),
                     "http://%s:%u", net.ipv4, (unsigned)MP_TRANSFER_HTTP_PORT);
            char host[40];
            if (mosaico_board_network_mdns_hostname(host, sizeof(host)) && host[0]) {
                snprintf(mdns_url, sizeof(mdns_url),
                         "http://%.36s.local:%u", host, (unsigned)MP_TRANSFER_HTTP_PORT);
            }
        }
    }

    char qr[sizeof(s_status.qr_url)] = {0};
    share_qr(qr, wifi_url, s_key, ap_ssid, ap_pass, connected);
    portENTER_CRITICAL(&s_http_mux);
    memcpy(s_status.qr_url, qr, sizeof(qr));
    s_status.running = running_val;
    s_status.port = s_ap_requested ? MP_TRANSFER_PORTAL_PORT : MP_TRANSFER_HTTP_PORT;
    s_status.ap_active = s_ap_requested;
    s_status.ap_connected = connected;
    memcpy(s_status.wifi_url, wifi_url, sizeof(s_status.wifi_url));
    memcpy(s_status.mdns_url, mdns_url, sizeof(s_status.mdns_url));
    memcpy(s_status.ap_ssid, ap_ssid, sizeof(s_status.ap_ssid));
    memcpy(s_status.ap_pass, ap_pass, sizeof(s_status.ap_pass));
    portEXIT_CRITICAL(&s_http_mux);
}

static bool extract_name_from_uri(const char *uri, const char *prefix,
                                  char *out_name, size_t cap, bool *out_dl)
{
    if (!uri || !prefix || !out_name || cap == 0u) return false;
    size_t plen = strlen(prefix);
    if (strncmp(uri, prefix, plen) != 0) return false;
    const char *p = uri + plen;
    const char *q = strchr(p, '?');
    size_t nlen = q ? (size_t)(q - p) : strlen(p);
    if (nlen == 0u || nlen >= cap) return false;
    memcpy(out_name, p, nlen);
    out_name[nlen] = '\0';
    if (out_dl) *out_dl = (q != NULL && strstr(q, "dl=1") != NULL);
    return true;
}

/* Never serve the gallery under a system probe's or a third party's host. */
static esp_err_t portal_redirect(httpd_req_t *req)
{
    if (!hotspot_peer(req)) return httpd_resp_send_404(req);
    httpd_resp_set_status(req, "303 See Other");
    httpd_resp_set_hdr(req, "Location", AP_ROOT);
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_sendstr(req, "<!doctype html><meta http-equiv=refresh content=\"0;url="
                              AP_ROOT "\"><a href=\"" AP_ROOT "\">Open Mosaico Pocket</a>");
}

static esp_err_t handle_root(httpd_req_t *req)
{
    if (s_ap_requested) {
        if (!portal_host(req)) return portal_redirect(req);
        if (!hotspot_peer(req)) return httpd_resp_send_404(req);
    }
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_hdr(req, "Referrer-Policy", "no-referrer");
    httpd_resp_set_hdr(req, "X-Frame-Options", "DENY");
    httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
    httpd_resp_set_hdr(req, "Content-Security-Policy",
                       "default-src 'none'; script-src 'unsafe-inline'; style-src 'unsafe-inline'; "
                       "img-src 'self' blob:; media-src 'self' blob:; connect-src 'self'");
    httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
    return httpd_resp_send(req, k_portal_html_gz, k_portal_html_gz_end - k_portal_html_gz);
}

static esp_err_t handle_api_list(httpd_req_t *req)
{
    bool keep_alive = false;
    if (!authorized_ex(req, &keep_alive)) return keep_alive ? ESP_OK : ESP_FAIL;
    const char *file = offered_file(req);
    const size_t cap = file ? 192 : mp_transfer_list_capacity();
    char *buf = (char *)heap_caps_malloc(cap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!buf) return httpd_resp_send_500(req);

    size_t len = file ? mp_media_offer_json(file, buf, cap) : mp_transfer_build_list_json(buf, cap);
    if (!len) {
        free(buf);
        return httpd_resp_send_500(req);
    }
    httpd_resp_set_type(req, "application/json; charset=utf-8");
    esp_err_t err = httpd_resp_send(req, buf, (ssize_t)len);
    free(buf);
    return err;
}

static esp_err_t stream_nand_file(httpd_req_t *req, bool is_echo, const char *prefix)
{
    char name[36];
    bool dl = false;
    if (!extract_name_from_uri(req->uri, prefix, name, sizeof(name), &dl)) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad filename");
    }
    uint32_t fsize = 0u;
    const char *file = offered_file(req);
    if ((file && strcmp(name, file)) || !mp_storage_file_stat(is_echo, name, &fsize) || fsize == 0u) {
        return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "not found");
    }

    uint32_t range_start = 0u;
    uint32_t range_end = fsize - 1u;
    bool is_partial = false;
    char range_hdr[96];
    if (httpd_req_get_hdr_value_str(req, "Range", range_hdr, sizeof(range_hdr)) == ESP_OK) {
        mp_http_range_status_t rs = mp_http_parse_range(range_hdr, fsize, &range_start, &range_end);
        if (rs == MP_HTTP_RANGE_UNSATISFIABLE) {
            char cr[48];
            snprintf(cr, sizeof(cr), "bytes */%u", (unsigned)fsize);
            httpd_resp_set_status(req, "416 Range Not Satisfiable");
            httpd_resp_set_hdr(req, "Accept-Ranges", "bytes");
            httpd_resp_set_hdr(req, "Content-Range", cr);
            httpd_resp_set_type(req, "text/plain");
            return httpd_resp_send(req, "", 0);
        }
        if (rs == MP_HTTP_RANGE_OK) {
            is_partial = true;
        }
    }

    uint32_t send_len = (range_end - range_start) + 1u;
    httpd_resp_set_type(req, is_echo ? "audio/wav" : "image/jpeg");
    httpd_resp_set_hdr(req, "Accept-Ranges", "bytes");
    char content_range[64];
    if (is_partial) {
        httpd_resp_set_status(req, "206 Partial Content");
        snprintf(content_range, sizeof(content_range), "bytes %u-%u/%u",
                 (unsigned)range_start, (unsigned)range_end, (unsigned)fsize);
        httpd_resp_set_hdr(req, "Content-Range", content_range);
    }
    char disp[80];
    if (dl) {
        snprintf(disp, sizeof(disp), "attachment; filename=\"%s\"", name);
        httpd_resp_set_hdr(req, "Content-Disposition", disp);
    }

    esp_err_t err = ESP_OK;
    /* Exact Content-Length via single NAND read into temporary PSRAM buffer for
     * <= 384 KiB transfers (all photos & 10s WAVs): zero chunked-encoding quirks
     * and native iOS Safari <audio> Range / <a download> compatibility. */
    uint8_t *whole = (send_len <= 384u * 1024u)
        ? (uint8_t *)heap_caps_malloc(send_len, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
        : NULL;
    if (whole) {
        size_t got = mp_storage_file_read_at(is_echo, name, range_start, whole, send_len);
        if (got != send_len) {
            free(whole);
            return httpd_resp_send_500(req);
        }
        err = httpd_resp_send(req, (const char *)whole, (ssize_t)send_len);
        free(whole);
    } else {
        const size_t chunk_sz = 4096u;
        uint8_t *buf = (uint8_t *)heap_caps_malloc(chunk_sz, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!buf) return httpd_resp_send_500(req);
        mp_storage_file_stream_t stream;
        if (!mp_storage_file_open_read(is_echo, name, &stream)) {
            free(buf);
            return httpd_resp_send_500(req);
        }
        uint32_t off = range_start;
        uint32_t rem = send_len;
        while (rem > 0u) {
            size_t want = rem > chunk_sz ? chunk_sz : (size_t)rem;
            size_t got = mp_storage_file_read_stream(&stream, off, buf, want);
            if (got != want) { err = ESP_FAIL; break; }
            err = httpd_resp_send_chunk(req, (const char *)buf, (ssize_t)got);
            if (err != ESP_OK) break;
            off += (uint32_t)got;
            rem -= (uint32_t)got;
        }
        mp_storage_file_close(&stream);
        free(buf);
        if (err == ESP_OK) {
            err = httpd_resp_send_chunk(req, NULL, 0);
        }
    }

    if (err == ESP_OK && (!is_partial || range_end + 1u == fsize)) {
        portENTER_CRITICAL(&s_http_mux);
        s_status.downloads++;
        memcpy(s_status.last_file, name, sizeof(s_status.last_file));
        s_status.last_file[sizeof(s_status.last_file) - 1u] = '\0';
        portEXIT_CRITICAL(&s_http_mux);
    }
    return err;
}

static esp_err_t handle_get_photo(httpd_req_t *req)
{
    bool keep_alive = false;
    if (!authorized_ex(req, &keep_alive)) return keep_alive ? ESP_OK : ESP_FAIL;
    return stream_nand_file(req, false, "/api/photo/");
}

static esp_err_t handle_get_echo(httpd_req_t *req)
{
    bool keep_alive = false;
    if (!authorized_ex(req, &keep_alive)) return keep_alive ? ESP_OK : ESP_FAIL;
    return stream_nand_file(req, true, "/api/echo/");
}

static esp_err_t handle_del_photo(httpd_req_t *req)
{
    bool keep_alive = false;
    if (!authorized_ex(req, &keep_alive)) return keep_alive ? ESP_OK : ESP_FAIL;
    char name[36];
    if (!extract_name_from_uri(req->uri, "/api/photo/", name, sizeof(name), NULL)) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad filename");
    }
    bool ok = mp_storage_photo_delete_by_name(name);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, ok ? "{\"deleted\":true}" : "{\"deleted\":false}");
}

static esp_err_t handle_del_echo(httpd_req_t *req)
{
    bool keep_alive = false;
    if (!authorized_ex(req, &keep_alive)) return keep_alive ? ESP_OK : ESP_FAIL;
    char name[36];
    if (!extract_name_from_uri(req->uri, "/api/echo/", name, sizeof(name), NULL)) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad filename");
    }
    int slot = -1;
    bool ok = mp_storage_echo_delete_by_name(name, &slot);
    if (ok && slot >= 0 && s_echo_del_cb) {
        s_echo_del_cb(slot);
    }
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, ok ? "{\"deleted\":true}" : "{\"deleted\":false}");
}

typedef struct {
    httpd_req_t *req;
    size_t consumed;
} upload_rx_t;

static bool receive_upload(void *arg, void *dst, size_t length)
{
    upload_rx_t *rx = (upload_rx_t *)arg;
    uint8_t *data = dst;
    int64_t deadline = esp_timer_get_time() + 30000000;
    while (length && !atomic_load(&s_stopping) && esp_timer_get_time() < deadline) {
        int count = httpd_req_recv(rx->req, (char *)data, length < 4096 ? length : 4096);
        if (count == HTTPD_SOCK_ERR_TIMEOUT) continue;
        if (count <= 0) return false;
        length -= (size_t)count;
        data += count;
        rx->consumed += (size_t)count;
    }
    return length == 0 && !atomic_load(&s_stopping);
}

static esp_err_t handle_upload(httpd_req_t *req)
{
    bool keep_alive = false;
    if (!authorized_ex(req, &keep_alive)) return keep_alive ? ESP_OK : ESP_FAIL;
    char name[32];
    bool photo = !strcmp(req->uri, "/api/import/photo");
    bool jpeg = s_ap_requested && !strcmp(req->uri, "/api/import/jpeg");
    if (!photo && !jpeg && strcmp(req->uri, "/api/import/audio")) {
        bool drained = drain_req_body(req, 512u * 1024u);
        esp_err_t err = httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Unknown format");
        return (err == ESP_OK && drained) ? ESP_OK : ESP_FAIL;
    }
    upload_rx_t rx = { .req = req, .consumed = 0u };
    mp_import_result_t result = jpeg
        ? mp_media_import_jpeg(req->content_len, &rx, receive_upload, name)
        : mp_media_import(photo, req->content_len, &rx, receive_upload, name);
    if (result == MP_IMPORT_INTERRUPTED) return ESP_FAIL;
    if (result != MP_IMPORT_OK) {
        size_t rem = (req->content_len > rx.consumed) ? (req->content_len - rx.consumed) : 0u;
        bool drained = drain_remaining(req, rem, 512u * 1024u);
        if (jpeg) httpd_resp_set_type(req, "text/plain; charset=utf-8");
        esp_err_t err;
        if (result == MP_IMPORT_INVALID) {
            if (jpeg) {
                httpd_resp_set_status(req, "400 Bad Request");
                err = httpd_resp_sendstr(req, "图片格式或尺寸不支持，请用快传网页发送。");
            } else {
                err = httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid size");
            }
        } else if (result == MP_IMPORT_FULL) {
            httpd_resp_set_status(req, "409 Conflict");
            err = httpd_resp_sendstr(req, jpeg ? "Pocket 相册已满" : "Full");
        } else {
            err = httpd_resp_send_500(req);
        }
        return (err == ESP_OK && drained) ? ESP_OK : ESP_FAIL;
    }
    portENTER_CRITICAL(&s_http_mux);
    ++s_status.uploads;
    strlcpy(s_status.last_file, name, sizeof(s_status.last_file));
    portEXIT_CRITICAL(&s_http_mux);
    if (jpeg) {
        char receipt[72];
        httpd_resp_set_type(req, "text/plain; charset=utf-8");
        snprintf(receipt, sizeof(receipt), "已存入 Pocket 相册 · %s", name);
        return httpd_resp_sendstr(req, receipt);
    }
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    return httpd_resp_sendstr(req, name);
}

static void stop_httpd_only(void)
{
    atomic_store(&s_stopping, true);
    if (s_server) {
        (void)httpd_stop(s_server);
        s_server = NULL;
    }
    portENTER_CRITICAL(&s_http_mux);
    volatile char *kp = s_key;
    for (size_t i = 0u; i < sizeof(s_key); ++i) kp[i] = 0;
    s_status.uploads = s_status.downloads = 0u;
    s_status.last_file[0] = '\0';
    s_status.running = false;
    portEXIT_CRITICAL(&s_http_mux);
}

static bool start_http(bool prefer_hotspot, const char *file)
{
    bool reuse_ap = false;
    if (!s_custom_active && prefer_hotspot && s_ap_requested &&
        s_ap_session != MOSAICO_BOARD_NETWORK_SESSION_AP_INVALID) {
        mosaico_board_network_session_ap_snapshot_t aps;
        memset(&aps, 0, sizeof(aps));
        if (mosaico_board_network_session_ap_snapshot(s_ap_session, &aps) == ESP_OK &&
            (aps.state == MOSAICO_BOARD_NETWORK_SESSION_AP_OPENING ||
             aps.state == MOSAICO_BOARD_NETWORK_SESSION_AP_READY)) {
            reuse_ap = true;
        }
    }

    if (reuse_ap) {
        if (s_server && !file && !httpd_get_global_user_ctx(s_server)) {
            refresh_urls_unlocked(true);
            return s_server != NULL;
        }
        /* Keep the live Session AP up while restarting httpd with a fresh key/file. */
        stop_httpd_only();
    } else if (s_custom_active ||
               (s_server && (prefer_hotspot != s_ap_requested || file || httpd_get_global_user_ctx(s_server)))) {
        mp_transfer_http_stop();
    }

    if (prefer_hotspot && !s_ap_requested) {
        mosaico_board_network_session_ap_t sess = MOSAICO_BOARD_NETWORK_SESSION_AP_INVALID;
        esp_err_t ap_err = ESP_FAIL;
        for (int tries = 0; tries < 10; ++tries) {
            ap_err = mosaico_board_network_session_ap_open(&sess);
            if (ap_err == ESP_OK && sess != MOSAICO_BOARD_NETWORK_SESSION_AP_INVALID) break;
            if (ap_err != ESP_ERR_INVALID_STATE) break;
            vTaskDelay(pdMS_TO_TICKS(40));
        }
        if (ap_err != ESP_OK || sess == MOSAICO_BOARD_NETWORK_SESSION_AP_INVALID) return false;
        s_ap_session = sess;
        s_ap_requested = true;
        ESP_LOGW(TAG, "Opened private Wi-Fi transfer hotspot");
    }

    if (s_server != NULL) {
        refresh_urls_unlocked(true);
        return s_server != NULL;
    }

    if (s_rt_lease == MOSAICO_BOARD_NETWORK_REALTIME_LEASE_INVALID) {
        s_rt_lease = mosaico_board_network_realtime_lease_acquire();
    }

    atomic_store(&s_stopping, false);
    new_key();
    static const httpd_uri_t common[] = {
        { .uri = "/",           .method = HTTP_GET,    .handler = handle_root },
        { .uri = "/favicon.ico",.method = HTTP_GET,    .handler = handle_favicon },
        { .uri = "/api/auth",   .method = HTTP_POST,   .handler = handle_auth },
        { .uri = "/api/list",   .method = HTTP_GET,    .handler = handle_api_list },
        { .uri = "/api/photo/*",.method = HTTP_GET,    .handler = handle_get_photo },
        { .uri = "/api/echo/*", .method = HTTP_GET,    .handler = handle_get_echo },
        { .uri = "/api/import/photo", .method = HTTP_POST, .handler = handle_upload },
        { .uri = "/api/import/audio", .method = HTTP_POST, .handler = handle_upload },
        { .uri = "/api/photo/*",.method = HTTP_DELETE, .handler = handle_del_photo },
        { .uri = "/api/echo/*", .method = HTTP_DELETE, .handler = handle_del_echo },
    };
    static const httpd_uri_t hotspot[] = {
        { .uri = "/api/session", .method = HTTP_POST, .handler = join_session },
        { .uri = "/SendToPocket.shortcut", .method = HTTP_GET, .handler = handle_shortcut },
        { .uri = "/api/shortcut/session", .method = HTTP_GET, .handler = join_session },
        { .uri = "/api/import/jpeg", .method = HTTP_POST, .handler = handle_upload },
        { .uri = "/*", .method = HTTP_GET, .handler = portal_redirect },
    };
    const size_t shared = sizeof(common) / sizeof(common[0]);
    const size_t routes = shared + (prefer_hotspot ? sizeof(hotspot) / sizeof(hotspot[0]) : 0);
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.server_port = prefer_hotspot ? MP_TRANSFER_PORTAL_PORT : MP_TRANSFER_HTTP_PORT;
    cfg.ctrl_port = (uint16_t)(32768u + 88u);
    cfg.stack_size = 12288u;
    cfg.recv_wait_timeout = 2u;
    cfg.task_caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
    cfg.max_req_hdr_len = 2048;
    cfg.task_priority = 4u;
    cfg.core_id = 0;
    cfg.max_open_sockets = 4u;
    cfg.max_uri_handlers = routes;
    cfg.lru_purge_enable = true;
    cfg.uri_match_fn = httpd_uri_match_wildcard;
    if (file) {
        cfg.global_user_ctx = heap_caps_malloc(strlen(file) + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!cfg.global_user_ctx) {
            mp_transfer_http_stop();
            return false;
        }
        memcpy(cfg.global_user_ctx, file, strlen(file) + 1);
    }

    esp_err_t err = httpd_start(&s_server, &cfg);
    if (err != ESP_OK) {
        free(cfg.global_user_ctx);
        ESP_LOGW(TAG, "httpd_start(:%u) failed: %s", (unsigned)cfg.server_port, esp_err_to_name(err));
        s_server = NULL;
        mp_transfer_http_stop();
        return false;
    }

    for (size_t i = 0; i < routes; ++i) {
        const httpd_uri_t *route = i < shared ? &common[i] : &hotspot[i - shared];
        if (httpd_register_uri_handler(s_server, route) != ESP_OK) {
            mp_transfer_http_stop();
            return false;
        }
    }

    refresh_urls_unlocked(true);
    if (!s_server) return false;
    char log_url[64];
    portENTER_CRITICAL(&s_http_mux);
    memcpy(log_url, s_status.wifi_url, sizeof(log_url));
    portEXIT_CRITICAL(&s_http_mux);
    ESP_LOGW(TAG, "Wi-Fi transfer server listening on %s", log_url[0] ? log_url :
             (prefer_hotspot ? ":80" : ":8088"));
    return true;
}

void mp_transfer_http_stop(void)
{
    void (*on_stop)(void *) = s_custom_active ? s_custom_on_stop : NULL;
    void *stop_ctx = s_custom_active ? s_custom_user_ctx : NULL;
    s_custom_active = false;
    s_custom_tag[0] = '\0';
    s_custom_on_stop = NULL;
    s_custom_user_ctx = NULL;
    atomic_store(&s_stopping, true);
    if (s_server) {
        (void)httpd_stop(s_server);
        s_server = NULL;
    }
    if (s_ap_requested && s_ap_session != MOSAICO_BOARD_NETWORK_SESSION_AP_INVALID) {
        mosaico_board_network_session_ap_t closing_sess = s_ap_session;
        (void)mosaico_board_network_session_ap_close(closing_sess);
        const int64_t deadline_us = esp_timer_get_time() + 1200000LL;
        while (esp_timer_get_time() < deadline_us) {
            mosaico_board_network_session_ap_snapshot_t aps;
            memset(&aps, 0, sizeof(aps));
            if (mosaico_board_network_session_ap_snapshot(closing_sess, &aps) != ESP_OK ||
                (aps.state != MOSAICO_BOARD_NETWORK_SESSION_AP_OPENING &&
                 aps.state != MOSAICO_BOARD_NETWORK_SESSION_AP_READY &&
                 aps.state != MOSAICO_BOARD_NETWORK_SESSION_AP_CLOSING)) {
                break;
            }
            vTaskDelay(pdMS_TO_TICKS(20));
        }
        s_ap_session = MOSAICO_BOARD_NETWORK_SESSION_AP_INVALID;
        s_ap_requested = false;
    }
    if (s_rt_lease != MOSAICO_BOARD_NETWORK_REALTIME_LEASE_INVALID) {
        (void)mosaico_board_network_realtime_lease_release(s_rt_lease);
        s_rt_lease = MOSAICO_BOARD_NETWORK_REALTIME_LEASE_INVALID;
    }
    portENTER_CRITICAL(&s_http_mux);
    volatile char *kp = s_key;
    for (size_t i = 0; i < sizeof(s_key); ++i) kp[i] = 0;
    memset(s_status.qr_url, 0, sizeof(s_status.qr_url));
    s_status.uploads = s_status.downloads = 0;
    s_status.last_file[0] = 0;
    s_status.running = false;
    s_status.ap_active = false;
    s_status.ap_connected = false;
    s_status.wifi_url[0] = '\0';
    s_status.mdns_url[0] = '\0';
    s_status.ap_ssid[0] = '\0';
    s_status.ap_pass[0] = '\0';
    portEXIT_CRITICAL(&s_http_mux);
    if (on_stop) on_stop(stop_ctx);
}

bool mp_transfer_http_start_custom(bool prefer_hotspot, const mp_portal_app_t *app)
{
    if (!app || !app->tag || !app->tag[0] || !app->register_routes || app->max_routes == 0u) return false;
    mp_transfer_http_stop();
    if (prefer_hotspot) {
        mosaico_board_network_session_ap_t sess = MOSAICO_BOARD_NETWORK_SESSION_AP_INVALID;
        esp_err_t ap_err = ESP_FAIL;
        for (int tries = 0; tries < 10; ++tries) {
            ap_err = mosaico_board_network_session_ap_open(&sess);
            if (ap_err == ESP_OK && sess != MOSAICO_BOARD_NETWORK_SESSION_AP_INVALID) break;
            if (ap_err != ESP_ERR_INVALID_STATE) break;
            vTaskDelay(pdMS_TO_TICKS(40));
        }
        if (ap_err != ESP_OK || sess == MOSAICO_BOARD_NETWORK_SESSION_AP_INVALID) return false;
        s_ap_session = sess;
        s_ap_requested = true;
    }
    if (s_rt_lease == MOSAICO_BOARD_NETWORK_REALTIME_LEASE_INVALID) {
        s_rt_lease = mosaico_board_network_realtime_lease_acquire();
    }
    atomic_store(&s_stopping, false);
    new_key();
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.server_port = prefer_hotspot ? MP_TRANSFER_PORTAL_PORT : MP_TRANSFER_HTTP_PORT;
    cfg.ctrl_port = (uint16_t)(32768u + 88u);
    cfg.stack_size = 12288u;
    cfg.recv_wait_timeout = 2u;
    cfg.task_caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
    cfg.max_req_hdr_len = 2048;
    cfg.task_priority = 4u;
    cfg.core_id = 0;
    cfg.max_open_sockets = 4u;
    cfg.max_uri_handlers = (uint16_t)(app->max_routes + (prefer_hotspot ? 2u : 0u));
    cfg.lru_purge_enable = true;
    cfg.uri_match_fn = httpd_uri_match_wildcard;
    if (httpd_start(&s_server, &cfg) != ESP_OK) {
        s_server = NULL;
        mp_transfer_http_stop();
        return false;
    }
    s_custom_active = true;
    snprintf(s_custom_tag, sizeof(s_custom_tag), "%s", app->tag);
    s_custom_on_stop = app->on_stop;
    s_custom_user_ctx = app->user_ctx;
    if (!app->register_routes(s_server, app->user_ctx)) {
        mp_transfer_http_stop();
        return false;
    }
    if (prefer_hotspot) {
        static const httpd_uri_t join_u = { .uri = "/api/session", .method = HTTP_POST, .handler = join_session };
        static const httpd_uri_t redir_u = { .uri = "/*", .method = HTTP_GET, .handler = portal_redirect };
        if (httpd_register_uri_handler(s_server, &join_u) != ESP_OK ||
            httpd_register_uri_handler(s_server, &redir_u) != ESP_OK) {
            mp_transfer_http_stop();
            return false;
        }
    }
    refresh_urls_unlocked(true);
    return s_server != NULL;
}

void mp_transfer_http_stop_tag(const char *tag)
{
    if (tag && s_custom_active && strcmp(s_custom_tag, tag) == 0) mp_transfer_http_stop();
}

const char *mp_transfer_http_active_tag(void)
{
    if (s_custom_active) return s_custom_tag;
    return s_server ? "vault" : "";
}

bool mp_transfer_http_check_auth(void *httpd_req)
{
    return httpd_req ? authorized((httpd_req_t *)httpd_req) : false;
}

int mp_transfer_http_send_gzip_html(void *httpd_req, const char *gz, size_t len)
{
    httpd_req_t *req = (httpd_req_t *)httpd_req;
    if (!req || !gz || len == 0u) return ESP_FAIL;
    if (s_ap_requested) {
        if (!portal_host(req)) return portal_redirect(req);
        if (!hotspot_peer(req)) return httpd_resp_send_404(req);
    }
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_hdr(req, "Referrer-Policy", "no-referrer");
    httpd_resp_set_hdr(req, "X-Frame-Options", "DENY");
    httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
    httpd_resp_set_hdr(req, "Content-Security-Policy",
                       "default-src 'none'; script-src 'unsafe-inline'; style-src 'unsafe-inline'; "
                       "img-src blob: data:; connect-src 'self'");
    httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
    return httpd_resp_send(req, gz, (ssize_t)len);
}

bool mp_transfer_http_read_body(void *httpd_req, void *dst, size_t max_len, size_t *out_len)
{
    httpd_req_t *req = (httpd_req_t *)httpd_req;
    if (out_len) *out_len = 0u;
    if (!req || !dst) return false;
    if (req->content_len > max_len) {
        (void)drain_req_body(req, 64u * 1024u);
        return false;
    }
    if (req->content_len == 0u) return true;
    upload_rx_t rx = { .req = req, .consumed = 0u };
    if (!receive_upload(&rx, dst, req->content_len)) return false;
    if (out_len) *out_len = req->content_len;
    return true;
}

void mp_transfer_http_poll(void)
{
    if (!s_server) return;
    refresh_urls_unlocked(true);
}

void mp_transfer_http_get_status(mp_transfer_http_status_t *out)
{
    if (!out) return;
    portENTER_CRITICAL(&s_http_mux);
    *out = s_status;
    portEXIT_CRITICAL(&s_http_mux);
}

#else /* Host simulator stub */

static mp_transfer_http_status_t s_sim_http;
static bool s_sim_custom = false;
static char s_sim_tag[24];
static void (*s_sim_on_stop)(void *) = NULL;
static void *s_sim_stop_ctx = NULL;

static bool start_http(bool prefer_hotspot, const char *file)
{
    mp_transfer_http_stop();
    memset(&s_sim_http, 0, sizeof(s_sim_http));
    if (file) snprintf(s_sim_http.last_file, sizeof(s_sim_http.last_file), "%s", file);
    s_sim_http.running = true;
    s_sim_http.ap_active = prefer_hotspot;
    s_sim_http.port = prefer_hotspot ? MP_TRANSFER_PORTAL_PORT : MP_TRANSFER_HTTP_PORT;
    if (prefer_hotspot) {
        snprintf(s_sim_http.ap_ssid, sizeof(s_sim_http.ap_ssid), "MosaicoCam-1234-ABCD");
        snprintf(s_sim_http.ap_pass, sizeof(s_sim_http.ap_pass), "DemoPocket123456");
        snprintf(s_sim_http.wifi_url, sizeof(s_sim_http.wifi_url), AP_ROOT);
        s_sim_http.mdns_url[0] = '\0';
    } else {
        s_sim_http.ap_ssid[0] = '\0';
        s_sim_http.ap_pass[0] = '\0';
        snprintf(s_sim_http.wifi_url, sizeof(s_sim_http.wifi_url), "http://192.168.1.42:8088");
        snprintf(s_sim_http.mdns_url, sizeof(s_sim_http.mdns_url), "http://mosaico-pocket.local:8088");
    }
    share_qr(s_sim_http.qr_url, s_sim_http.wifi_url, "0123456789abcdef0123456789abcdef",
             s_sim_http.ap_ssid, s_sim_http.ap_pass, false);
    return true;
}

void mp_transfer_http_stop(void)
{
    void (*on_stop)(void *) = s_sim_custom ? s_sim_on_stop : NULL;
    void *ctx = s_sim_custom ? s_sim_stop_ctx : NULL;
    s_sim_custom = false;
    s_sim_tag[0] = '\0';
    s_sim_on_stop = NULL;
    s_sim_stop_ctx = NULL;
    memset(&s_sim_http, 0, sizeof(s_sim_http));
    if (on_stop) on_stop(ctx);
}

bool mp_transfer_http_start_custom(bool prefer_hotspot, const mp_portal_app_t *app)
{
    if (!app || !app->tag || !app->tag[0]) return false;
    if (!start_http(prefer_hotspot, NULL)) return false;
    s_sim_custom = true;
    snprintf(s_sim_tag, sizeof(s_sim_tag), "%s", app->tag);
    s_sim_on_stop = app->on_stop;
    s_sim_stop_ctx = app->user_ctx;
    return true;
}

void mp_transfer_http_stop_tag(const char *tag)
{
    if (tag && s_sim_custom && strcmp(s_sim_tag, tag) == 0) mp_transfer_http_stop();
}

const char *mp_transfer_http_active_tag(void)
{
    if (s_sim_custom) return s_sim_tag;
    return s_sim_http.running ? "vault" : "";
}

bool mp_transfer_http_check_auth(void *httpd_req) { (void)httpd_req; return true; }
int mp_transfer_http_send_gzip_html(void *httpd_req, const char *gz, size_t len)
{
    (void)httpd_req; (void)gz; (void)len; return 0;
}
bool mp_transfer_http_read_body(void *httpd_req, void *dst, size_t max_len, size_t *out_len)
{
    (void)httpd_req; (void)dst; (void)max_len; if (out_len) *out_len = 0u; return false;
}

void mp_transfer_http_poll(void) {}

void mp_transfer_http_sim_peer(bool connected)
{
    if (!s_sim_http.ap_active) return;
    s_sim_http.ap_connected = connected;
    share_qr(s_sim_http.qr_url, s_sim_http.wifi_url, "",
             s_sim_http.ap_ssid, s_sim_http.ap_pass, connected);
}

void mp_transfer_http_get_status(mp_transfer_http_status_t *out)
{
    if (out) *out = s_sim_http;
}
#endif

bool mp_transfer_http_start(bool prefer_hotspot)
{
    return start_http(prefer_hotspot, NULL);
}

bool mp_transfer_http_send(const char *file)
{
    return (mp_storage_valid_filename(file, ".jpg") || mp_storage_valid_filename(file, ".wav")) &&
           start_http(true, file);
}
