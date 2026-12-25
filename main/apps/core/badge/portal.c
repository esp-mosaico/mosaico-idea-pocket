// SPDX-License-Identifier: Apache-2.0
#include "app_private.h"
#include "mp_assets.h"
#include "mp_json_tiny.h"
#include "mp_storage_nand.h"
#include "mp_store.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "esp_http_server.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
extern const char k_badge_html_gz[] asm("_binary_badge_portal_html_gz_start");
extern const char k_badge_html_gz_end[] asm("_binary_badge_portal_html_gz_end");
static StaticSemaphore_t s_mtx_buf;
static SemaphoreHandle_t s_mtx = NULL;
static void p_lock(void)
{
    if (!s_mtx) s_mtx = xSemaphoreCreateMutexStatic(&s_mtx_buf);
    xSemaphoreTake(s_mtx, portMAX_DELAY);
}
static void p_unlock(void) { xSemaphoreGive(s_mtx); }
#else
#include <pthread.h>
static pthread_mutex_t s_mtx = PTHREAD_MUTEX_INITIALIZER;
static void p_lock(void) { pthread_mutex_lock(&s_mtx); }
static void p_unlock(void) { pthread_mutex_unlock(&s_mtx); }
#endif

#define BADGE_SLUG "badge"

typedef struct {
    char profile_json[1024];
    char layout_json[3584];
    bool has_prof_update;
    char pend_prof[1024];
    bool has_lay_update;
    char pend_lay[128];
    bool has_img_update;
    uint32_t rev;
} badge_bridge_t;

static badge_bridge_t *s_br = NULL;

static void copy_cstr(char *dst, size_t cap, const char *src)
{
    if (!dst || cap == 0u) return;
    if (!src) { dst[0] = '\0'; return; }
    size_t n = strnlen(src, cap - 1u);
    if (n == cap - 1u && src[n] != '\0') {
        while (n > 0u && ((unsigned char)src[n] & 0xc0u) == 0x80u) --n;
    }
    if (n) memcpy(dst, src, n);
    dst[n] = '\0';
}

void badge_profile_defaults(badge_profile_t *p, bool en)
{
    memset(p, 0, sizeof(*p));
    copy_cstr(p->nick, sizeof(p->nick), en ? "Mosaico Maker" : "Mosaico 玩家");
    copy_cstr(p->role, sizeof(p->role), en ? "Hardware Explorer" : "硬件探索者");
    copy_cstr(p->bio, sizeof(p->bio), en ? "Tap to swap cards via QR or ESP-NOW" : "点击亮码 · 碰一碰交换名片");
    copy_cstr(p->contact, sizeof(p->contact), "hello@mosaico.ai");
    copy_cstr(p->url, sizeof(p->url), "https://mosaico.ai");
}

static size_t format_profile_json(const badge_profile_t *p, const badge_prefs_t *pr,
                                  char *buf, size_t cap)
{
    char e_nick[96], e_role[96], e_bio[168], e_cnt[112], e_url[208];
    mp_json_escape(e_nick, sizeof(e_nick), p->nick);
    mp_json_escape(e_role, sizeof(e_role), p->role);
    mp_json_escape(e_bio, sizeof(e_bio), p->bio);
    mp_json_escape(e_cnt, sizeof(e_cnt), p->contact);
    mp_json_escape(e_url, sizeof(e_url), p->url);
    int n = snprintf(buf, cap,
                     "{\"nick\":\"%s\",\"role\":\"%s\",\"bio\":\"%s\","
                     "\"contact\":\"%s\",\"url\":\"%s\",\"theme\":%u,\"corner\":%u,"
                     "\"show_city\":%u,\"keep_awake\":%u}",
                     e_nick, e_role, e_bio, e_cnt, e_url,
                     (unsigned)(pr ? pr->theme : 0u),
                     (unsigned)(pr ? pr->corner : 0u),
                     (pr && (pr->flags & BADGE_F_SHOW_CITY)) ? 1u : 0u,
                     (pr && (pr->flags & BADGE_F_KEEP_AWAKE)) ? 1u : 0u);
    return (n > 0 && (size_t)n < cap) ? (size_t)n : 0u;
}

bool badge_apply_profile_json(const char *json, badge_profile_t *p, badge_prefs_t *prefs)
{
    if (!json || !p) return false;
    bool any = false;
    char tmp[100];
    if (mp_json_get_str(json, "nick", tmp, sizeof(tmp))) { copy_cstr(p->nick, sizeof(p->nick), tmp); any = true; }
    if (mp_json_get_str(json, "role", tmp, sizeof(tmp))) { copy_cstr(p->role, sizeof(p->role), tmp); any = true; }
    if (mp_json_get_str(json, "bio", tmp, sizeof(tmp))) { copy_cstr(p->bio, sizeof(p->bio), tmp); any = true; }
    if (mp_json_get_str(json, "contact", tmp, sizeof(tmp))) { copy_cstr(p->contact, sizeof(p->contact), tmp); any = true; }
    if (mp_json_get_str(json, "url", tmp, sizeof(tmp))) { copy_cstr(p->url, sizeof(p->url), tmp); any = true; }
    if (prefs) {
        int32_t v = 0;
        if (mp_json_get_int(json, "theme", &v) && v >= 0 && v < (int32_t)BADGE_THEME_COUNT) {
            prefs->theme = (uint8_t)v; any = true;
        }
        if (mp_json_get_int(json, "corner", &v) && v >= 0 && v < (int32_t)BADGE_CORNER_COUNT) {
            prefs->corner = (uint8_t)v; any = true;
        }
        if (mp_json_get_int(json, "show_city", &v)) {
            if (v) prefs->flags |= BADGE_F_SHOW_CITY; else prefs->flags &= (uint8_t)~BADGE_F_SHOW_CITY;
            any = true;
        }
        if (mp_json_get_int(json, "keep_awake", &v)) {
            if (v) prefs->flags |= BADGE_F_KEEP_AWAKE; else prefs->flags &= (uint8_t)~BADGE_F_KEEP_AWAKE;
            any = true;
        }
    }
    return any;
}

bool badge_apply_layout_json(const char *json, mp_store_t *store)
{
    if (!json || !store) return false;
    char op[16];
    if (!mp_json_get_str(json, "op", op, sizeof(op))) return false;
    int32_t a = -1, b = -1;
    if (strcmp(op, "move") == 0) {
        if (!mp_json_get_int(json, "from", &a) || !mp_json_get_int(json, "to", &b)) return false;
        if (a < 0 || b < 0) return false;
        return mp_layout_move(store, (unsigned)a, (unsigned)b);
    }
    if (strcmp(op, "remove") == 0) {
        if (!mp_json_get_int(json, "id", &a) || a < 0) return false;
        return mp_layout_remove(store, (unsigned)a);
    }
    if (strcmp(op, "restore") == 0) {
        if (!mp_json_get_int(json, "id", &a) || a < 0) return false;
        return mp_layout_restore(store, (unsigned)a);
    }
    if (strcmp(op, "reset") == 0) {
        mp_layout_init(store);
        return true;
    }
    return false;
}

bool badge_profile_load(badge_profile_t *p)
{
    char buf[1024];
    size_t len = 0u;
    if (!mp_storage_app_read(BADGE_SLUG, "profile.json", buf, sizeof(buf) - 1u, &len) || len == 0u) {
        return false;
    }
    buf[len] = '\0';
    return badge_apply_profile_json(buf, p, NULL);
}

bool badge_profile_save(const badge_profile_t *p)
{
    char buf[1024];
    size_t len = format_profile_json(p, NULL, buf, sizeof(buf));
    return len > 0u && mp_storage_app_write(BADGE_SLUG, "profile.json", buf, len);
}

typedef struct __attribute__((packed)) {
    uint32_t magic;
    uint8_t count;
    uint8_t pad[3];
    badge_card_t cards[BADGE_SAVED_MAX];
} badge_cards_blob_t;

#define BADGE_CARDS_MAGIC 0x42444331u /* "BDC1" */

bool badge_cards_load(badge_card_t *cards, uint8_t *count)
{
    if (count) *count = 0u;
    badge_cards_blob_t *blob = mp_asset_alloc_psram(sizeof(*blob));
    if (!blob) return false;
    size_t len = 0u;
    bool ok = mp_storage_app_read(BADGE_SLUG, "cards.bin", blob, sizeof(*blob), &len) &&
              len >= 8u && blob->magic == BADGE_CARDS_MAGIC && blob->count <= BADGE_SAVED_MAX;
    if (ok && cards && count) {
        *count = blob->count;
        for (uint8_t i = 0u; i < blob->count; ++i) {
            cards[i] = blob->cards[i];
            cards[i].nick[sizeof(cards[i].nick) - 1u] = '\0';
            cards[i].role[sizeof(cards[i].role) - 1u] = '\0';
            cards[i].bio[sizeof(cards[i].bio) - 1u] = '\0';
            cards[i].contact[sizeof(cards[i].contact) - 1u] = '\0';
            cards[i].city[sizeof(cards[i].city) - 1u] = '\0';
        }
    }
    mp_asset_free(blob);
    return ok;
}

bool badge_cards_save(const badge_card_t *cards, uint8_t count)
{
    if (count > BADGE_SAVED_MAX) count = BADGE_SAVED_MAX;
    badge_cards_blob_t *blob = mp_asset_alloc_psram(sizeof(*blob));
    if (!blob) return false;
    memset(blob, 0, sizeof(*blob));
    blob->magic = BADGE_CARDS_MAGIC;
    blob->count = count;
    if (count) memcpy(blob->cards, cards, (size_t)count * sizeof(badge_card_t));
    size_t sz = 8u + (size_t)count * sizeof(badge_card_t);
    bool ok = mp_storage_app_write(BADGE_SLUG, "cards.bin", blob, sz);
    mp_asset_free(blob);
    return ok;
}

static size_t format_layout_json(const mp_store_t *st, bool en, char *buf, size_t cap)
{
    if (!st || !buf || cap < 64u) return 0u;
    int pages = mp_layout_pages(st);
    size_t pos = 0u;
    int n = snprintf(buf + pos, cap - pos, "{\"pages\":%d,\"dock\":[%u,%u,%u],\"grid\":[",
                     pages, (unsigned)st->home_quick[0], (unsigned)st->home_quick[1],
                     (unsigned)st->home_quick[2]);
    if (n <= 0 || (size_t)n >= cap - pos) return 0u;
    pos += (size_t)n;
    for (unsigned i = 0u; i < MP_APP_LIMIT; ++i) {
        n = snprintf(buf + pos, cap - pos, "%s%u", i ? "," : "", (unsigned)mp_layout_at(st, i));
        if (n <= 0 || (size_t)n >= cap - pos) return 0u;
        pos += (size_t)n;
    }
    n = snprintf(buf + pos, cap - pos, "],\"removed\":[");
    if (n <= 0 || (size_t)n >= cap - pos) return 0u;
    pos += (size_t)n;
    unsigned rcnt = mp_layout_count(st, true);
    for (unsigned i = 0u; i < rcnt; ++i) {
        n = snprintf(buf + pos, cap - pos, "%s%u", i ? "," : "", (unsigned)mp_layout_nth(st, i, true));
        if (n <= 0 || (size_t)n >= cap - pos) return 0u;
        pos += (size_t)n;
    }
    n = snprintf(buf + pos, cap - pos, "],\"apps\":[");
    if (n <= 0 || (size_t)n >= cap - pos) return 0u;
    pos += (size_t)n;
    bool first = true;
    for (unsigned id = 0u; id < MP_APP_LIMIT; ++id) {
        const mp_app_desc_t *d = mp_app_get((mp_app_id_t)id);
        if (!d) continue;
        char esc[48];
        mp_json_escape(esc, sizeof(esc), en ? d->name_en : d->name_zh);
        n = snprintf(buf + pos, cap - pos, "%s{\"id\":%u,\"n\":\"%s\"}", first ? "" : ",", id, esc);
        if (n <= 0 || (size_t)n >= cap - pos) return 0u;
        pos += (size_t)n;
        first = false;
    }
    n = snprintf(buf + pos, cap - pos, "]}");
    if (n <= 0 || (size_t)n >= cap - pos) return 0u;
    return pos + (size_t)n;
}

void badge_portal_refresh_snapshot(mp_ctx_t *ctx, const badge_state_t *st)
{
    if (!ctx || !st) return;
    p_lock();
    if (s_br) {
        format_profile_json(&st->prof, &st->prefs, s_br->profile_json, sizeof(s_br->profile_json));
        format_layout_json(ctx->store, ctx->lang_en, s_br->layout_json, sizeof(s_br->layout_json));
    }
    p_unlock();
}

#ifdef ESP_PLATFORM
static esp_err_t h_root(httpd_req_t *req)
{
    return mp_transfer_http_send_gzip_html(req, k_badge_html_gz,
                                           (size_t)(k_badge_html_gz_end - k_badge_html_gz));
}

static esp_err_t h_get_prof(httpd_req_t *req)
{
    if (!mp_transfer_http_check_auth(req)) return ESP_FAIL;
    char out[1024] = "{}";
    p_lock();
    if (s_br && s_br->profile_json[0]) copy_cstr(out, sizeof(out), s_br->profile_json);
    p_unlock();
    httpd_resp_set_type(req, "application/json; charset=utf-8");
    return httpd_resp_sendstr(req, out);
}

static esp_err_t h_post_prof(httpd_req_t *req)
{
    if (!mp_transfer_http_check_auth(req)) return ESP_FAIL;
    char body[1024];
    size_t len = 0u;
    if (!mp_transfer_http_read_body(req, body, sizeof(body) - 1u, &len)) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad body");
    }
    body[len] = '\0';
    p_lock();
    if (s_br) {
        memcpy(s_br->pend_prof, body, len + 1u);
        s_br->has_prof_update = true;
        s_br->rev++;
    }
    p_unlock();
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

static esp_err_t h_get_lay(httpd_req_t *req)
{
    if (!mp_transfer_http_check_auth(req)) return ESP_FAIL;
    char *out = mp_asset_alloc_psram(3584u);
    if (!out) return httpd_resp_send_500(req);
    p_lock();
    if (s_br && s_br->layout_json[0]) copy_cstr(out, 3584u, s_br->layout_json);
    else copy_cstr(out, 3584u, "{}");
    p_unlock();
    httpd_resp_set_type(req, "application/json; charset=utf-8");
    esp_err_t err = httpd_resp_sendstr(req, out);
    mp_asset_free(out);
    return err;
}

static esp_err_t h_post_lay(httpd_req_t *req)
{
    if (!mp_transfer_http_check_auth(req)) return ESP_FAIL;
    char body[128];
    size_t len = 0u;
    if (!mp_transfer_http_read_body(req, body, sizeof(body) - 1u, &len)) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad body");
    }
    body[len] = '\0';
    p_lock();
    if (s_br) {
        memcpy(s_br->pend_lay, body, len + 1u);
        s_br->has_lay_update = true;
        s_br->rev++;
    }
    p_unlock();
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

static const char *img_name_from_req(httpd_req_t *req)
{
    if (strstr(req->uri, "kind=bg")) return "bg.jpg";
    if (strstr(req->uri, "kind=avatar")) return "avatar.jpg";
    return NULL;
}

static esp_err_t h_post_img(httpd_req_t *req)
{
    if (!mp_transfer_http_check_auth(req)) return ESP_FAIL;
    const char *name = img_name_from_req(req);
    if (!name || req->content_len < 128u || req->content_len > BADGE_MAX_IMG_BYTES) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad image");
    }
    uint8_t *buf = mp_asset_alloc_psram(req->content_len);
    if (!buf) return httpd_resp_send_500(req);
    size_t len = 0u;
    bool ok = mp_transfer_http_read_body(req, buf, req->content_len, &len) &&
              len >= 3u && buf[0] == 0xFFu && buf[1] == 0xD8u &&
              mp_storage_app_write(BADGE_SLUG, name, buf, len);
    mp_asset_free(buf);
    if (!ok) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "save failed");
    p_lock();
    if (s_br) { s_br->has_img_update = true; s_br->rev++; }
    p_unlock();
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

static esp_err_t h_del_img(httpd_req_t *req)
{
    if (!mp_transfer_http_check_auth(req)) return ESP_FAIL;
    const char *name = img_name_from_req(req);
    if (!name) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad kind");
    (void)mp_storage_app_delete(BADGE_SLUG, name);
    p_lock();
    if (s_br) { s_br->has_img_update = true; s_br->rev++; }
    p_unlock();
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

static bool register_badge_routes(void *handle, void *user_ctx)
{
    (void)user_ctx;
    httpd_handle_t h = (httpd_handle_t)handle;
    static const httpd_uri_t uris[] = {
        { .uri = "/",                 .method = HTTP_GET,    .handler = h_root },
        { .uri = "/api/badge/profile",.method = HTTP_GET,    .handler = h_get_prof },
        { .uri = "/api/badge/profile",.method = HTTP_POST,   .handler = h_post_prof },
        { .uri = "/api/badge/layout", .method = HTTP_GET,    .handler = h_get_lay },
        { .uri = "/api/badge/layout", .method = HTTP_POST,   .handler = h_post_lay },
        { .uri = "/api/badge/image",  .method = HTTP_POST,   .handler = h_post_img },
        { .uri = "/api/badge/image",  .method = HTTP_DELETE, .handler = h_del_img },
    };
    for (size_t i = 0u; i < sizeof(uris) / sizeof(uris[0]); ++i) {
        if (httpd_register_uri_handler(h, &uris[i]) != ESP_OK) return false;
    }
    return true;
}
#else
static bool register_badge_routes(void *handle, void *user_ctx)
{
    (void)handle; (void)user_ctx; return true;
}
#endif

static void on_badge_portal_stop(void *user_ctx)
{
    (void)user_ctx;
    p_lock();
    badge_bridge_t *b = s_br;
    s_br = NULL;
    p_unlock();
    mp_asset_free(b);
}

bool badge_portal_start(mp_ctx_t *ctx, badge_state_t *st, bool hotspot)
{
    badge_portal_stop(st);
    badge_bridge_t *b = mp_asset_alloc_psram(sizeof(*b));
    if (!b) return false;
    memset(b, 0, sizeof(*b));
    p_lock();
    s_br = b;
    p_unlock();
    badge_portal_refresh_snapshot(ctx, st);
    mp_portal_app_t app = {
        .tag = BADGE_SLUG,
        .max_routes = 7u,
        .multi_client = false,
        .register_routes = register_badge_routes,
        .on_stop = on_badge_portal_stop,
        .user_ctx = NULL,
    };
    if (!mp_transfer_http_start_custom(hotspot, &app)) {
        on_badge_portal_stop(NULL);
        return false;
    }
    st->portal_on = true;
    st->portal_hotspot = hotspot;
    st->portal_rev = 0u;
    mp_transfer_http_get_status(&st->http_st);
    return true;
}

void badge_portal_stop(badge_state_t *st)
{
    mp_transfer_http_stop_tag(BADGE_SLUG);
    on_badge_portal_stop(NULL);
    if (st) {
        st->portal_on = false;
        memset(&st->http_st, 0, sizeof(st->http_st));
    }
}

bool badge_portal_consume_pending(mp_ctx_t *ctx, badge_state_t *st, bool *out_reload_imgs)
{
    if (out_reload_imgs) *out_reload_imgs = false;
    if (!st || !st->portal_on) return false;
    bool got_prof = false, got_lay = false, got_img = false;
    char pbuf[1024], lbuf[128];
    p_lock();
    if (s_br && s_br->rev != st->portal_rev) {
        st->portal_rev = s_br->rev;
        if (s_br->has_prof_update) {
            memcpy(pbuf, s_br->pend_prof, sizeof(pbuf));
            s_br->has_prof_update = false;
            got_prof = true;
        }
        if (s_br->has_lay_update) {
            memcpy(lbuf, s_br->pend_lay, sizeof(lbuf));
            s_br->has_lay_update = false;
            got_lay = true;
        }
        if (s_br->has_img_update) {
            s_br->has_img_update = false;
            got_img = true;
        }
    }
    p_unlock();
    bool changed = false;
    if (got_prof && badge_apply_profile_json(pbuf, &st->prof, &st->prefs)) {
        (void)badge_profile_save(&st->prof);
        (void)mp_app_save(ctx, MP_ID_BADGE, &st->prefs, sizeof(st->prefs));
        changed = true;
    }
    if (got_lay && ctx && badge_apply_layout_json(lbuf, ctx->store)) {
        if (ctx->request_save) ctx->request_save(ctx);
        changed = true;
    }
    if (got_img) {
        if (out_reload_imgs) *out_reload_imgs = true;
        changed = true;
    }
    if (changed) badge_portal_refresh_snapshot(ctx, st);
    return changed;
}
