// SPDX-License-Identifier: Apache-2.0
#include "app_private.h"
#include "mp_assets.h"
#include "mp_json_tiny.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "esp_http_server.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
extern const char k_uc_html_gz[] asm("_binary_undercover_portal_html_gz_start");
extern const char k_uc_html_gz_end[] asm("_binary_undercover_portal_html_gz_end");
static StaticSemaphore_t s_wmtx_buf;
static SemaphoreHandle_t s_wmtx = NULL;
static void w_lock(void)
{
    if (!s_wmtx) s_wmtx = xSemaphoreCreateMutexStatic(&s_wmtx_buf);
    xSemaphoreTake(s_wmtx, portMAX_DELAY);
}
static void w_unlock(void) { xSemaphoreGive(s_wmtx); }
#else
#include <pthread.h>
static pthread_mutex_t s_wmtx = PTHREAD_MUTEX_INITIALIZER;
static void w_lock(void) { pthread_mutex_lock(&s_wmtx); }
static void w_unlock(void) { pthread_mutex_unlock(&s_wmtx); }
#endif

static void copy_str(char *dst, size_t cap, const char *src)
{
    if (!dst || !cap) return;
    if (!src) { dst[0] = '\0'; return; }
    size_t n = strnlen(src, cap - 1u);
    if (n == cap - 1u && src[n] != '\0') {
        while (n > 0u && ((unsigned char)src[n] & 0xc0u) == 0x80u) --n;
    }
    if (n) memcpy(dst, src, n);
    dst[n] = '\0';
}

/* ── ESP-NOW Pocket-to-Pocket transport ─────────────────────────────────── */

typedef struct __attribute__((packed)) {
    uint16_t room_code;
    uint8_t count;
    uint8_t max_count;
    uint8_t phase;
    char host_nick[20];
} uc_wire_beacon_t;

typedef struct __attribute__((packed)) {
    uint16_t room_code;
    char nick[20];
} uc_wire_join_t;

typedef struct __attribute__((packed)) {
    uint16_t room_code;
    uint32_t rev;
    uint8_t phase;
    uint8_t count;
    uint8_t round;
    uint8_t speaker;
    uint8_t speak_left_s;
    uint8_t alive_mask;
    uint8_t voted_mask;
    uint8_t tie_mask;
    int8_t last_elim;
    uint8_t winner;
    char nicks[UC_MAX_PLAYERS][18];
} uc_wire_state_t;

typedef struct __attribute__((packed)) {
    uint16_t room_code;
    uint8_t player_idx;
    uint8_t role;
    uint32_t nonce;
    uint8_t word[28];
} uc_wire_word_t;

typedef struct __attribute__((packed)) {
    uint16_t room_code;
    uint8_t round;
    uint8_t phase;
    uint8_t target;
} uc_wire_vote_t;

typedef struct __attribute__((packed)) {
    uint16_t room_code;
    uint8_t winner;
    uint8_t roles[UC_MAX_PLAYERS];
    char civ[28];
    char spy[28];
} uc_wire_result_t;

_Static_assert(sizeof(uc_wire_state_t) <= MP_ESPNOW_MAX_PAYLOAD, "uc state fits ESP-NOW");
_Static_assert(sizeof(uc_wire_word_t) <= MP_ESPNOW_MAX_PAYLOAD, "uc word fits ESP-NOW");
_Static_assert(sizeof(uc_wire_result_t) <= MP_ESPNOW_MAX_PAYLOAD, "uc result fits ESP-NOW");

/* Light stream obfuscation so secret words are not plaintext in broadcast frames. */
static void xor_word(uint8_t *buf, size_t len, uint16_t room_code, uint32_t nonce, const uint8_t mac[6])
{
    uint32_t s = ((uint32_t)room_code << 16) ^ nonce ^ 0x55434F56u;
    for (int i = 0; i < 6; ++i) s = (s * 33u) ^ mac[i];
    for (size_t i = 0u; i < len; ++i) {
        s ^= s << 13; s ^= s >> 17; s ^= s << 5;
        buf[i] ^= (uint8_t)(s & 0xFFu);
    }
}

void uc_espnow_host_beacon(uc_state_t *st)
{
    if (!st || !st->espnow_on || !st->en_is_host) return;
    uc_wire_beacon_t b;
    memset(&b, 0, sizeof(b));
    b.room_code = st->g.room_code;
    b.count = st->g.count;
    b.max_count = UC_MAX_PLAYERS;
    b.phase = (uint8_t)st->g.phase;
    copy_str(b.host_nick, sizeof(b.host_nick), st->my_nick);
    (void)mp_espnow_send(MP_ESPNOW_APP_UNDERCOVER, UC_MSG_BEACON,
                         (uint8_t)(st->g.room_code & 0xFFu), NULL, &b, sizeof(b), 1u);
}

void uc_espnow_host_broadcast_state(uc_state_t *st)
{
    if (!st || !st->espnow_on || !st->en_is_host) return;
    uc_wire_state_t s;
    memset(&s, 0, sizeof(s));
    s.room_code = st->g.room_code;
    s.rev = st->g.rev;
    s.phase = (uint8_t)st->g.phase;
    s.count = st->g.count;
    s.round = st->g.round;
    s.speaker = st->g.speaker;
    s.speak_left_s = st->g.speak_left_s;
    s.alive_mask = (uint8_t)uc_game_alive_mask(&st->g);
    s.voted_mask = (uint8_t)uc_game_voted_mask(&st->g);
    s.tie_mask = st->g.tie_mask;
    s.last_elim = st->g.last_elim;
    s.winner = st->g.winner;
    for (uint8_t i = 0u; i < st->g.count; ++i) {
        copy_str(s.nicks[i], sizeof(s.nicks[i]), st->g.p[i].nick);
    }
    (void)mp_espnow_send(MP_ESPNOW_APP_UNDERCOVER, UC_MSG_STATE,
                         (uint8_t)(st->g.room_code & 0xFFu), NULL, &s, sizeof(s), 2u);
}

void uc_espnow_host_send_words(uc_state_t *st, bool en)
{
    if (!st || !st->espnow_on || !st->en_is_host) return;
    const uc_word_pair_t *wp = uc_words_get(st->g.word_idx);
    const char *cw = en ? wp->civ_en : wp->civ_zh;
    const char *sw = en ? wp->spy_en : wp->spy_zh;
    for (uint8_t i = 0u; i < st->g.count; ++i) {
        const char *mine = (st->g.p[i].role == UC_ROLE_CIV) ? cw :
                           (st->g.p[i].role == UC_ROLE_SPY ? sw : "");
        if (st->g.p[i].is_local) {
            st->en_my_idx = (int8_t)i;
            st->en_my_role = st->g.p[i].role;
            st->en_have_word = true;
            copy_str(st->en_my_word, sizeof(st->en_my_word), mine);
            continue;
        }
        uc_wire_word_t w;
        memset(&w, 0, sizeof(w));
        w.room_code = st->g.room_code;
        w.player_idx = i;
        w.role = st->g.p[i].role;
        w.nonce = st->now_ms ^ ((uint32_t)i * 0x9E3779B9u) ^ st->g.rng;
        copy_str((char *)w.word, sizeof(w.word), mine);
        xor_word(w.word, sizeof(w.word), w.room_code, w.nonce, st->g.p[i].mac);
        (void)mp_espnow_send(MP_ESPNOW_APP_UNDERCOVER, UC_MSG_WORD,
                             (uint8_t)(st->g.room_code & 0xFFu),
                             st->g.p[i].mac, &w, sizeof(w), 3u);
    }
}

void uc_espnow_host_send_result(uc_state_t *st, bool en)
{
    if (!st || !st->espnow_on || !st->en_is_host) return;
    const uc_word_pair_t *wp = uc_words_get(st->g.word_idx);
    uc_wire_result_t r;
    memset(&r, 0, sizeof(r));
    r.room_code = st->g.room_code;
    r.winner = st->g.winner;
    for (uint8_t i = 0u; i < st->g.count; ++i) r.roles[i] = st->g.p[i].role;
    copy_str(r.civ, sizeof(r.civ), en ? wp->civ_en : wp->civ_zh);
    copy_str(r.spy, sizeof(r.spy), en ? wp->spy_en : wp->spy_zh);
    (void)mp_espnow_send(MP_ESPNOW_APP_UNDERCOVER, UC_MSG_RESULT,
                         (uint8_t)(st->g.room_code & 0xFFu), NULL, &r, sizeof(r), 3u);
}

void uc_espnow_client_join(uc_state_t *st, uint8_t room_idx)
{
    if (!st || !st->espnow_on || room_idx >= st->room_count) return;
    const uc_room_info_t *rm = &st->rooms[room_idx];
    memcpy(st->en_host_mac, rm->host_mac, 6);
    st->g.room_code = rm->room_code;
    st->g.rev = 0u;
    st->en_is_host = false;
    st->en_joined = true;
    st->en_my_idx = -1;
    st->en_have_word = false;
    st->en_my_voted = false;
    uc_wire_join_t j;
    memset(&j, 0, sizeof(j));
    j.room_code = rm->room_code;
    copy_str(j.nick, sizeof(j.nick), st->my_nick);
    (void)mp_espnow_send(MP_ESPNOW_APP_UNDERCOVER, UC_MSG_JOIN,
                         (uint8_t)(rm->room_code & 0xFFu), rm->host_mac, &j, sizeof(j), 3u);
}

void uc_espnow_client_vote(uc_state_t *st, uint8_t target)
{
    if (!st || !st->espnow_on || st->en_is_host || !st->en_joined || st->en_my_voted) return;
    uc_wire_vote_t v = {
        .room_code = st->g.room_code,
        .round = st->g.round,
        .phase = (uint8_t)st->g.phase,
        .target = target,
    };
    if (mp_espnow_send(MP_ESPNOW_APP_UNDERCOVER, UC_MSG_VOTE,
                       (uint8_t)(st->g.room_code & 0xFFu), st->en_host_mac, &v, sizeof(v), 3u)) {
        st->en_my_voted = true;
    }
}

void uc_espnow_on_rx(const mp_espnow_rx_t *msg, void *user_ctx)
{
    uc_state_t *st = (uc_state_t *)user_ctx;
    if (!st || !msg || st->mode != UC_MODE_ESPNOW) return;

    if (msg->msg_type == UC_MSG_BEACON && msg->len >= sizeof(uc_wire_beacon_t) && !st->en_is_host) {
        uc_wire_beacon_t b;
        memcpy(&b, msg->payload, sizeof(b));
        b.host_nick[sizeof(b.host_nick) - 1u] = '\0';
        int slot = -1;
        for (uint8_t i = 0u; i < st->room_count; ++i) {
            if (memcmp(st->rooms[i].host_mac, msg->src_mac, 6) == 0) { slot = (int)i; break; }
        }
        if (slot < 0 && st->room_count < UC_MAX_ROOMS) slot = (int)st->room_count++;
        if (slot >= 0) {
            uc_room_info_t *rm = &st->rooms[slot];
            memcpy(rm->host_mac, msg->src_mac, 6);
            rm->room_code = b.room_code;
            rm->count = b.count;
            rm->max_count = b.max_count;
            rm->phase = b.phase;
            rm->rssi = msg->rssi;
            rm->seen_ms = st->now_ms;
            copy_str(rm->host_nick, sizeof(rm->host_nick), b.host_nick);
        }
    } else if (msg->msg_type == UC_MSG_JOIN && msg->len >= sizeof(uc_wire_join_t) && st->en_is_host) {
        uc_wire_join_t j;
        memcpy(&j, msg->payload, sizeof(j));
        j.nick[sizeof(j.nick) - 1u] = '\0';
        if (j.room_code == st->g.room_code && st->g.phase == UC_PH_SETUP) {
            if (uc_game_add_player(&st->g, j.nick[0] ? j.nick : "Player", msg->src_mac, false) >= 0) {
                uc_espnow_host_broadcast_state(st);
            }
        }
    } else if (msg->msg_type == UC_MSG_VOTE && msg->len >= sizeof(uc_wire_vote_t) && st->en_is_host) {
        uc_wire_vote_t v;
        memcpy(&v, msg->payload, sizeof(v));
        if (v.room_code == st->g.room_code && v.round == st->g.round && v.phase == (uint8_t)st->g.phase) {
            for (uint8_t i = 0u; i < st->g.count; ++i) {
                if (memcmp(st->g.p[i].mac, msg->src_mac, 6) == 0) {
                    if (uc_game_cast_vote(&st->g, i, v.target)) {
                        uc_espnow_host_broadcast_state(st);
                    }
                    break;
                }
            }
        }
    } else if (msg->msg_type == UC_MSG_STATE && msg->len >= sizeof(uc_wire_state_t) &&
               !st->en_is_host && st->en_joined) {
        uc_wire_state_t s;
        memcpy(&s, msg->payload, sizeof(s));
        if (s.room_code != st->g.room_code || s.rev <= st->g.rev) return;
        uc_phase_t prev_ph = st->g.phase;
        st->g.rev = s.rev;
        st->g.phase = (s.phase <= (uint8_t)UC_PH_RESULT) ? (uc_phase_t)s.phase : UC_PH_SETUP;
        st->g.count = (s.count <= UC_MAX_PLAYERS) ? s.count : UC_MAX_PLAYERS;
        st->g.round = s.round;
        st->g.speaker = s.speaker;
        st->g.speak_left_s = s.speak_left_s;
        st->g.tie_mask = s.tie_mask;
        st->g.last_elim = s.last_elim;
        st->g.winner = s.winner;
        for (uint8_t i = 0u; i < st->g.count; ++i) {
            s.nicks[i][17] = '\0';
            copy_str(st->g.p[i].nick, sizeof(st->g.p[i].nick), s.nicks[i]);
            st->g.p[i].alive = (s.alive_mask & (1u << i)) != 0u;
            st->g.p[i].vote_target = (s.voted_mask & (1u << i)) ? 0 : -1;
        }
        if (st->g.phase != prev_ph && (st->g.phase == UC_PH_VOTE || st->g.phase == UC_PH_TIEBREAK)) {
            st->en_my_voted = false;
        }
    } else if (msg->msg_type == UC_MSG_WORD && msg->len >= sizeof(uc_wire_word_t) &&
               !st->en_is_host && st->en_joined) {
        uc_wire_word_t w;
        memcpy(&w, msg->payload, sizeof(w));
        if (w.room_code != st->g.room_code) return;
        uint8_t me[6];
        mp_espnow_get_mac(me);
        xor_word(w.word, sizeof(w.word), w.room_code, w.nonce, me);
        w.word[sizeof(w.word) - 1u] = '\0';
        st->en_my_idx = (int8_t)w.player_idx;
        st->en_my_role = w.role;
        st->en_have_word = true;
        st->reveal_open = false;
        copy_str(st->en_my_word, sizeof(st->en_my_word), (const char *)w.word);
    } else if (msg->msg_type == UC_MSG_RESULT && msg->len >= sizeof(uc_wire_result_t) &&
               !st->en_is_host && st->en_joined) {
        uc_wire_result_t r;
        memcpy(&r, msg->payload, sizeof(r));
        if (r.room_code != st->g.room_code) return;
        r.civ[sizeof(r.civ) - 1u] = '\0';
        r.spy[sizeof(r.spy) - 1u] = '\0';
        st->g.winner = r.winner;
        st->g.phase = UC_PH_RESULT;
        for (uint8_t i = 0u; i < st->g.count; ++i) st->g.p[i].role = r.roles[i];
        copy_str(st->en_civ_word, sizeof(st->en_civ_word), r.civ);
        copy_str(st->en_spy_word, sizeof(st->en_spy_word), r.spy);
    }
}

/* ── Phone browser Web room (for phones without ESP-NOW) ────────────────── */

typedef struct {
    uc_game_t snap;
    bool en;
    bool dirty_from_web;
    uint32_t web_seq;
} uc_web_bridge_t;

static uc_web_bridge_t *s_wb = NULL;

#ifdef ESP_PLATFORM
static esp_err_t wh_root(httpd_req_t *req)
{
    return mp_transfer_http_send_gzip_html(req, k_uc_html_gz,
                                           (size_t)(k_uc_html_gz_end - k_uc_html_gz));
}

static int find_by_token(const uc_game_t *g, const char *tok)
{
    if (!tok || strlen(tok) != 16u) return -1;
    for (uint8_t i = 0u; i < g->count; ++i) {
        if (strcmp(g->p[i].token, tok) == 0) return (int)i;
    }
    return -1;
}

static esp_err_t wh_join(httpd_req_t *req)
{
    if (!mp_transfer_http_check_auth(req)) return ESP_FAIL;
    char body[96];
    size_t len = 0u;
    if (!mp_transfer_http_read_body(req, body, sizeof(body) - 1u, &len)) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad body");
    }
    body[len] = '\0';
    char nick[24] = {0};
    if (!mp_json_get_str(body, "nick", nick, sizeof(nick)) || !nick[0]) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "nick required");
    }
    char tok[17] = {0};
    int idx = -1;
    w_lock();
    if (s_wb && s_wb->snap.phase == UC_PH_SETUP) {
        idx = uc_game_add_player(&s_wb->snap, nick, NULL, false);
        if (idx >= 0) {
            copy_str(tok, sizeof(tok), s_wb->snap.p[idx].token);
            s_wb->dirty_from_web = true;
            s_wb->web_seq++;
        }
    }
    w_unlock();
    if (idx < 0) {
        httpd_resp_set_status(req, "409 Conflict");
        return httpd_resp_sendstr(req, "room full or started");
    }
    char resp[64];
    snprintf(resp, sizeof(resp), "{\"idx\":%d,\"token\":\"%s\"}", idx, tok);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, resp);
}

static esp_err_t wh_vote(httpd_req_t *req)
{
    if (!mp_transfer_http_check_auth(req)) return ESP_FAIL;
    char body[96];
    size_t len = 0u;
    if (!mp_transfer_http_read_body(req, body, sizeof(body) - 1u, &len)) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad body");
    }
    body[len] = '\0';
    char tok[20] = {0};
    int32_t target = -1;
    if (!mp_json_get_str(body, "token", tok, sizeof(tok)) ||
        !mp_json_get_int(body, "target", &target) || target < 0 || target >= (int32_t)UC_MAX_PLAYERS) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad vote");
    }
    bool ok = false;
    w_lock();
    if (s_wb) {
        int me = find_by_token(&s_wb->snap, tok);
        if (me >= 0 && uc_game_cast_vote(&s_wb->snap, (uint8_t)me, (uint8_t)target)) {
            s_wb->dirty_from_web = true;
            s_wb->web_seq++;
            ok = true;
        }
    }
    w_unlock();
    if (!ok) {
        httpd_resp_set_status(req, "409 Conflict");
        return httpd_resp_sendstr(req, "invalid vote");
    }
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

static esp_err_t wh_state(httpd_req_t *req)
{
    if (!mp_transfer_http_check_auth(req)) return ESP_FAIL;
    char q[96] = {0}, vstr[16] = {0}, tok[20] = {0};
    uint32_t want_rev = 0u;
    if (httpd_req_get_url_query_str(req, q, sizeof(q)) == ESP_OK) {
        if (httpd_query_key_value(q, "v", vstr, sizeof(vstr)) == ESP_OK) want_rev = (uint32_t)strtoul(vstr, NULL, 10);
        (void)httpd_query_key_value(q, "t", tok, sizeof(tok));
    }
    char *buf = mp_asset_alloc_psram(1536u);
    if (!buf) return httpd_resp_send_500(req);
    int code = 200;
    w_lock();
    if (!s_wb) {
        code = 404;
    } else if (want_rev != 0u && want_rev == s_wb->snap.rev) {
        code = 204;
    } else {
        const uc_game_t *g = &s_wb->snap;
        int me = find_by_token(g, tok);
        const uc_word_pair_t *wp = uc_words_get(g->word_idx);
        const char *cw = s_wb->en ? wp->civ_en : wp->civ_zh;
        const char *sw = s_wb->en ? wp->spy_en : wp->spy_zh;
        const char *mw = "";
        if (me >= 0 && g->phase != UC_PH_SETUP) {
            mw = g->p[me].role == UC_ROLE_CIV ? cw : (g->p[me].role == UC_ROLE_SPY ? sw : "");
        }
        char emw[48], ecw[48], esw[48];
        mp_json_escape(emw, sizeof(emw), mw);
        mp_json_escape(ecw, sizeof(ecw), g->phase == UC_PH_RESULT ? cw : "");
        mp_json_escape(esw, sizeof(esw), g->phase == UC_PH_RESULT ? sw : "");
        int w = snprintf(
            buf, 1536u,
            "{\"rev\":%u,\"room\":%u,\"phase\":%u,\"round\":%u,\"spk\":%u,"
            "\"tie\":%u,\"win\":%u,\"me\":%d,\"voted\":%s,\"word\":\"%s\","
            "\"cw\":\"%s\",\"uw\":\"%s\",\"players\":[",
            (unsigned)g->rev, (unsigned)g->room_code, (unsigned)g->phase,
            (unsigned)g->round, (unsigned)g->speaker, (unsigned)g->tie_mask,
            (unsigned)g->winner, me,
            (me >= 0 && g->p[me].vote_target >= 0) ? "true" : "false",
            emw, ecw, esw);
        size_t pos = (w > 0 && (size_t)w < 1536u) ? (size_t)w : 0u;
        for (uint8_t i = 0u; pos > 0u && i < g->count && pos + 80u < 1536u; ++i) {
            char enick[48];
            mp_json_escape(enick, sizeof(enick), g->p[i].nick);
            int pw = snprintf(buf + pos, 1536u - pos,
                              "%s{\"n\":\"%s\",\"a\":%s,\"v\":%s,\"r\":%u}",
                              i ? "," : "", enick,
                              g->p[i].alive ? "true" : "false",
                              g->p[i].vote_target >= 0 ? "true" : "false",
                              g->phase == UC_PH_RESULT ? (unsigned)g->p[i].role : 0u);
            if (pw <= 0 || pos + (size_t)pw >= 1536u - 4u) break;
            pos += (size_t)pw;
        }
        if (pos > 0u && pos + 3u <= 1536u) snprintf(buf + pos, 1536u - pos, "]}");
        else copy_str(buf, 1536u, "{}");
    }
    w_unlock();
    esp_err_t err = ESP_OK;
    if (code == 204) {
        httpd_resp_set_status(req, "204 No Content");
        err = httpd_resp_send(req, NULL, 0);
    } else if (code == 404) {
        err = httpd_resp_send_404(req);
    } else {
        httpd_resp_set_type(req, "application/json; charset=utf-8");
        err = httpd_resp_sendstr(req, buf);
    }
    mp_asset_free(buf);
    return err;
}

static bool register_uc_routes(void *handle, void *user_ctx)
{
    (void)user_ctx;
    httpd_handle_t h = (httpd_handle_t)handle;
    static const httpd_uri_t uris[] = {
        { .uri = "/",             .method = HTTP_GET,  .handler = wh_root },
        { .uri = "/api/uc/join",  .method = HTTP_POST, .handler = wh_join },
        { .uri = "/api/uc/vote",  .method = HTTP_POST, .handler = wh_vote },
        { .uri = "/api/uc/state", .method = HTTP_GET,  .handler = wh_state },
    };
    for (size_t i = 0u; i < sizeof(uris) / sizeof(uris[0]); ++i) {
        if (httpd_register_uri_handler(h, &uris[i]) != ESP_OK) return false;
    }
    return true;
}
#else
static bool register_uc_routes(void *handle, void *user_ctx)
{
    (void)handle; (void)user_ctx; return true;
}
#endif

static void on_uc_web_stop(void *user_ctx)
{
    (void)user_ctx;
    w_lock();
    uc_web_bridge_t *b = s_wb;
    s_wb = NULL;
    w_unlock();
    mp_asset_free(b);
}

bool uc_web_start(uc_state_t *st, bool hotspot, bool en)
{
    uc_web_stop(st);
    uc_web_bridge_t *b = mp_asset_alloc_psram(sizeof(*b));
    if (!b) return false;
    memset(b, 0, sizeof(*b));
    b->snap = st->g;
    b->en = en;
    w_lock();
    s_wb = b;
    w_unlock();
    mp_portal_app_t app = {
        .tag = "undercover",
        .max_routes = 4u,
        .multi_client = true,
        .register_routes = register_uc_routes,
        .on_stop = on_uc_web_stop,
        .user_ctx = NULL,
    };
    if (!mp_transfer_http_start_custom(hotspot, &app)) {
        on_uc_web_stop(NULL);
        return false;
    }
    st->web_on = true;
    st->web_hotspot = hotspot;
    st->web_show_wifi_qr = hotspot;
    mp_transfer_http_get_status(&st->http_st);
    return true;
}

void uc_web_stop(uc_state_t *st)
{
    mp_transfer_http_stop_tag("undercover");
    on_uc_web_stop(NULL);
    if (st) {
        st->web_on = false;
        memset(&st->http_st, 0, sizeof(st->http_st));
    }
}

void uc_web_sync(uc_state_t *st, bool en)
{
    if (!st || !st->web_on) return;
    w_lock();
    if (s_wb) {
        s_wb->snap = st->g;
        s_wb->en = en;
        s_wb->dirty_from_web = false;
    }
    w_unlock();
}

bool uc_web_consume(uc_state_t *st, bool en)
{
    if (!st || !st->web_on) return false;
    bool changed = false;
    w_lock();
    if (s_wb && s_wb->dirty_from_web) {
        st->g = s_wb->snap;
        s_wb->en = en;
        s_wb->dirty_from_web = false;
        changed = true;
    }
    w_unlock();
    return changed;
}
