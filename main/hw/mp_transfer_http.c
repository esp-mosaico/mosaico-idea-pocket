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
#include "mosaico_board_product.h"
#include "lwip/inet.h"
#include "lwip/sockets.h"

static const char *TAG = "mp_http_xfer";
#endif

static mp_transfer_echo_deleted_cb_t s_echo_del_cb = NULL;

void mp_transfer_http_set_echo_delete_cb(mp_transfer_echo_deleted_cb_t cb)
{
    s_echo_del_cb = cb;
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

static esp_err_t join_session(httpd_req_t *req)
{
    char join[2];
    if (offered_file(req) && req->method == HTTP_GET) return httpd_resp_send_404(req);
    if (!hotspot_peer(req) || !portal_host(req) || req->content_len != 0 ||
        httpd_req_get_hdr_value_str(req, "X-Pocket-Join", join, sizeof(join)) != ESP_OK ||
        strcmp(join, "1")) {
        return httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "Join the Pocket hotspot");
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
    return httpd_resp_sendstr(req, s_key);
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

static bool authorized(httpd_req_t *req)
{
    char supplied[sizeof(s_key)];
    if (offered_file(req) && req->method != HTTP_GET) {
        httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "Read only");
        return false;
    }
    if ((!s_ap_requested || (portal_host(req) && hotspot_peer(req))) &&
        s_key[0] && httpd_req_get_hdr_value_len(req, "X-Pocket-Key") == sizeof(s_key) - 1 &&
        httpd_req_get_hdr_value_str(req, "X-Pocket-Key", supplied, sizeof(supplied)) == ESP_OK) {
        volatile unsigned different = 0;
        for (size_t i = 0; i < sizeof(s_key) - 1; ++i) different |= (unsigned)(s_key[i] ^ supplied[i]);
        if (!different) {
            httpd_resp_set_hdr(req, "Cache-Control", "no-store");
            httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
            return true;
        }
    }
    httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "Scan the current QR code");
    return false;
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
                       "img-src blob:; media-src blob:; connect-src 'self'");
    httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
    return httpd_resp_send(req, k_portal_html_gz, k_portal_html_gz_end - k_portal_html_gz);
}

static esp_err_t handle_api_list(httpd_req_t *req)
{
    if (!authorized(req)) return ESP_FAIL;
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

    httpd_resp_set_type(req, is_echo ? "audio/wav" : "image/jpeg");
    char disp[80];
    if (dl) {
        snprintf(disp, sizeof(disp), "attachment; filename=\"%s\"", name);
        httpd_resp_set_hdr(req, "Content-Disposition", disp);
    }

    const size_t chunk_sz = 4096u;
    uint8_t *buf = (uint8_t *)heap_caps_malloc(chunk_sz, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!buf) return httpd_resp_send_500(req);

    uint32_t off = 0u;
    esp_err_t err = ESP_OK;
    while (off < fsize) {
        size_t want = fsize - off;
        if (want > chunk_sz) want = chunk_sz;
        size_t got = mp_storage_file_read_at(is_echo, name, off, buf, want);
        if (got != want) { err = ESP_FAIL; break; }
        err = httpd_resp_send_chunk(req, (const char *)buf, (ssize_t)got);
        if (err != ESP_OK) break;
        off += (uint32_t)got;
    }
    free(buf);
    if (err == ESP_OK) {
        err = httpd_resp_send_chunk(req, NULL, 0);
        if (err == ESP_OK) {
            portENTER_CRITICAL(&s_http_mux);
            s_status.downloads++;
            memcpy(s_status.last_file, name, sizeof(s_status.last_file));
            s_status.last_file[sizeof(s_status.last_file) - 1u] = '\0';
            portEXIT_CRITICAL(&s_http_mux);
        }
    }
    return err;
}

static esp_err_t handle_get_photo(httpd_req_t *req)
{
    if (!authorized(req)) return ESP_FAIL;
    return stream_nand_file(req, false, "/api/photo/");
}

static esp_err_t handle_get_echo(httpd_req_t *req)
{
    if (!authorized(req)) return ESP_FAIL;
    return stream_nand_file(req, true, "/api/echo/");
}

static esp_err_t handle_del_photo(httpd_req_t *req)
{
    if (!authorized(req)) return ESP_FAIL;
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
    if (!authorized(req)) return ESP_FAIL;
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

static bool receive_upload(void *arg, void *dst, size_t length)
{
    httpd_req_t *req = arg;
    uint8_t *data = dst;
    int64_t deadline = esp_timer_get_time() + 30000000;
    while (length && !atomic_load(&s_stopping) && esp_timer_get_time() < deadline) {
        int count = httpd_req_recv(req, (char *)data, length < 4096 ? length : 4096);
        if (count <= 0) return false;
        length -= count;
        data += count;
    }
    return length == 0 && !atomic_load(&s_stopping);
}

static esp_err_t handle_upload(httpd_req_t *req)
{
    if (!authorized(req)) return ESP_FAIL;
    char name[32];
    bool photo = !strcmp(req->uri, "/api/import/photo");
    bool jpeg = s_ap_requested && !strcmp(req->uri, "/api/import/jpeg");
    if (!photo && !jpeg && strcmp(req->uri, "/api/import/audio")) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Unknown format");
        return ESP_FAIL;
    }
    mp_import_result_t result = jpeg
        ? mp_media_import_jpeg(req->content_len, req, receive_upload, name)
        : mp_media_import(photo, req->content_len, req, receive_upload, name);
    if (result == MP_IMPORT_INTERRUPTED) return ESP_FAIL;
    if (jpeg) httpd_resp_set_type(req, "text/plain; charset=utf-8");
    if (result == MP_IMPORT_INVALID) {
        if (jpeg) {
            httpd_resp_set_status(req, "400 Bad Request");
            return httpd_resp_sendstr(req, "图片格式或尺寸不支持，请用快传网页发送。");
        }
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid size");
        return ESP_FAIL;
    }
    if (result == MP_IMPORT_FULL) {
        httpd_resp_set_status(req, "409 Conflict");
        return httpd_resp_sendstr(req, jpeg ? "Pocket 相册已满" : "Full");
    }
    if (result != MP_IMPORT_OK) {
        httpd_resp_send_500(req);
        return ESP_FAIL;
    }
    portENTER_CRITICAL(&s_http_mux);
    ++s_status.uploads;
    strlcpy(s_status.last_file, name, sizeof(s_status.last_file));
    portEXIT_CRITICAL(&s_http_mux);
    if (jpeg) {
        char receipt[72];
        snprintf(receipt, sizeof(receipt), "已存入 Pocket 相册 · %s", name);
        return httpd_resp_sendstr(req, receipt);
    }
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    return httpd_resp_sendstr(req, name);
}

static bool start_http(bool prefer_hotspot, const char *file)
{
    if (s_custom_active ||
        (s_server && (prefer_hotspot != s_ap_requested || file || httpd_get_global_user_ctx(s_server))))
        mp_transfer_http_stop();
    if (prefer_hotspot && !s_ap_requested) {
        mosaico_board_network_session_ap_t sess = MOSAICO_BOARD_NETWORK_SESSION_AP_INVALID;
        if (mosaico_board_network_session_ap_open(&sess) != ESP_OK ||
            sess == MOSAICO_BOARD_NETWORK_SESSION_AP_INVALID) return false;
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
        (void)mosaico_board_network_session_ap_close(s_ap_session);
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
        if (mosaico_board_network_session_ap_open(&sess) != ESP_OK ||
            sess == MOSAICO_BOARD_NETWORK_SESSION_AP_INVALID) return false;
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
    cfg.max_open_sockets = app->multi_client ? 6u : 4u;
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
    if (!req || !dst || req->content_len > max_len) return false;
    if (req->content_len == 0u) return true;
    if (!receive_upload(req, dst, req->content_len)) return false;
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
