// SPDX-License-Identifier: Apache-2.0
#include "app_private.h"
#include "mp_assets.h"
#include "mp_bg.h"
#include "mp_netease_net.h"
#include "mp_storage_nand.h"
#include "mp_store.h"
#include "mp_tz_net.h"

#include <stdio.h>
#include <string.h>

#define RADIO_FAV_MAGIC 0x52444631u /* "RDF1" */

typedef struct __attribute__((packed)) {
    uint32_t magic;
    uint8_t count;
    uint8_t pad[3];
    mp_radio_station_t items[MP_RADIO_MAX_FAVS];
} radio_fav_blob_t;

static bool s_started = false;
static bool s_was_playing = false;

void radio_favs_load(mp_radio_station_t *favs, uint8_t *count)
{
    if (count) *count = 0u;
    radio_fav_blob_t *b = mp_asset_alloc_psram(sizeof(*b));
    if (!b) return;
    size_t len = 0u;
    if (mp_storage_app_read("radio", "favs.bin", b, sizeof(*b), &len) &&
        len >= 8u && b->magic == RADIO_FAV_MAGIC && b->count <= MP_RADIO_MAX_FAVS) {
        if (count) *count = b->count;
        if (favs) {
            for (uint8_t i = 0u; i < b->count; ++i) {
                favs[i] = b->items[i];
                favs[i].name[sizeof(favs[i].name) - 1u] = '\0';
                favs[i].url[sizeof(favs[i].url) - 1u] = '\0';
                favs[i].city[sizeof(favs[i].city) - 1u] = '\0';
            }
        }
    }
    mp_asset_free(b);
}

void radio_favs_save(const mp_radio_station_t *favs, uint8_t count)
{
    if (count > MP_RADIO_MAX_FAVS) count = MP_RADIO_MAX_FAVS;
    radio_fav_blob_t *b = mp_asset_alloc_psram(sizeof(*b));
    if (!b) return;
    memset(b, 0, sizeof(*b));
    b->magic = RADIO_FAV_MAGIC;
    b->count = count;
    if (count && favs) memcpy(b->items, favs, (size_t)count * sizeof(mp_radio_station_t));
    (void)mp_storage_app_write("radio", "favs.bin", b, 8u + (size_t)count * sizeof(mp_radio_station_t));
    mp_asset_free(b);
}

int radio_fav_find(const mp_radio_station_t *favs, uint8_t count, const char *url)
{
    if (!favs || !url || !url[0]) return -1;
    for (uint8_t i = 0u; i < count; ++i) {
        if (strcmp(favs[i].url, url) == 0) return (int)i;
    }
    return -1;
}

bool radio_fav_toggle(mp_radio_station_t *favs, uint8_t *count, const mp_radio_station_t *st)
{
    if (!favs || !count || !st || !st->url[0]) return false;
    int idx = radio_fav_find(favs, *count, st->url);
    if (idx >= 0) {
        for (uint8_t i = (uint8_t)idx + 1u; i < *count; ++i) favs[i - 1u] = favs[i];
        (*count)--;
        radio_favs_save(favs, *count);
        return false;
    }
    if (*count >= MP_RADIO_MAX_FAVS) return false;
    favs[(*count)++] = *st;
    radio_favs_save(favs, *count);
    return true;
}

void radio_service_request_fetch(mp_ctx_t *ctx, const radio_prefs_t *pr, bool force)
{
    if (!ctx || !pr) return;
    bool online = ctx->sensors && ctx->sensors->wifi_online;
    bool hide_loc = mp_privacy_hide_location(ctx->store);
    const char *city_q = NULL;
    char country[16] = {0};
    char geo_city[32] = {0};
    if (pr->city_idx > 0u && (unsigned)(pr->city_idx - 1u) < mp_radio_preset_city_count()) {
        (void)mp_radio_preset_city((unsigned)(pr->city_idx - 1u), false, &city_q);
    } else if (pr->cat == MP_RADIO_CAT_LOCAL && !hide_loc) {
        mp_geo_t g;
        if (mp_tz_net_get_geo(&g) && g.valid) {
            if (g.city[0]) { snprintf(geo_city, sizeof(geo_city), "%s", g.city); city_q = geo_city; }
            if (g.country[0]) snprintf(country, sizeof(country), "%s", g.country);
        }
    }
    (void)mp_radio_net_fetch(pr->cat, city_q, country, online, hide_loc, force);
}

void radio_service_play(mp_ctx_t *ctx, const mp_radio_station_t *st)
{
    if (!ctx || !st || !st->url[0]) return;
    bool online = ctx->sensors && ctx->sensors->wifi_online;
    if (!online) {
        if (ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Wi-Fi offline" : "请先连接 Wi-Fi");
        return;
    }
    mp_netease_net_stop_play();
    if (mp_radio_net_play(st, true)) {
        if (ctx->bg) mp_bg_radio_set(ctx->bg, true, false, st->name);
        s_was_playing = true;
    } else if (ctx->toast) {
        ctx->toast(ctx, ctx->lang_en ? "Unsupported station URL" : "电台地址不受支持");
    }
}

void radio_service_toggle_pause(mp_ctx_t *ctx)
{
    if (!ctx) return;
    mp_radio_snapshot_t snap;
    mp_radio_net_snapshot(&snap);
    if (snap.play_state == MP_RADIO_PLAYING || snap.play_state == MP_RADIO_BUFFERING ||
        snap.play_state == MP_RADIO_CONNECTING) {
        mp_radio_net_pause(true);
        if (ctx->bg) mp_bg_radio_set(ctx->bg, false, true, snap.playing_name);
        s_was_playing = false;
    } else if (snap.play_state == MP_RADIO_PAUSED) {
        mp_radio_net_pause(false);
        if (ctx->bg) mp_bg_radio_set(ctx->bg, true, false, snap.playing_name);
        s_was_playing = true;
    }
}

void radio_service_stop(mp_ctx_t *ctx)
{
    mp_radio_net_stop_play();
    if (ctx && ctx->bg) mp_bg_radio_stop(ctx->bg);
    s_was_playing = false;
}

static void svc_start(mp_ctx_t *ctx)
{
    if (s_started || !ctx) return;
    mp_radio_net_init(ctx->audio);
    s_started = true;
}

static void svc_tick(mp_ctx_t *ctx, bool visible)
{
    (void)visible;
    if (!ctx || !s_started) return;
    if (ctx->bg && ctx->bg->radio_cmd != 0u) {
        uint8_t cmd = ctx->bg->radio_cmd;
        ctx->bg->radio_cmd = 0u;
        if (cmd == 1u) mp_radio_net_pause(false);
        else if (cmd == 2u) mp_radio_net_pause(true);
        else if (cmd == 3u) mp_radio_net_stop_play();
    }
    if (ctx->bg && (ctx->bg->radio_playing || ctx->bg->radio_paused || s_was_playing)) {
        mp_radio_snapshot_t snap;
        mp_radio_net_snapshot(&snap);
        bool active = (snap.play_state == MP_RADIO_PLAYING ||
                       snap.play_state == MP_RADIO_BUFFERING ||
                       snap.play_state == MP_RADIO_CONNECTING);
        bool paused = (snap.play_state == MP_RADIO_PAUSED);
        if (active != ctx->bg->radio_playing || paused != ctx->bg->radio_paused ||
            (active && snap.playing_name[0] &&
             strncmp(ctx->bg->radio_station, snap.playing_name,
                     sizeof(ctx->bg->radio_station) - 1u) != 0)) {
            mp_bg_radio_set(ctx->bg, active, paused, snap.playing_name);
        }
        s_was_playing = active || paused;
    }
}

static void svc_stop(mp_ctx_t *ctx)
{
    if (!s_started) return;
    mp_radio_net_stop();
    if (ctx && ctx->bg) mp_bg_radio_stop(ctx->bg);
    s_started = false;
    s_was_playing = false;
}

const mp_service_t mp_service_radio = {
    .start = svc_start,
    .tick = svc_tick,
    .stop = svc_stop,
};
