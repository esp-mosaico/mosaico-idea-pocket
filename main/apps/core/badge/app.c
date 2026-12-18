// SPDX-License-Identifier: Apache-2.0
#include "app_private.h"
#include "mp_assets.h"
#include "mp_audio.h"
#include "mp_compact_ui.h"
#include "mp_hw_bridge.h"
#include "mp_shell.h"
#include "mp_storage_nand.h"
#include "mp_store.h"
#include "mp_tz_net.h"

#include <stdio.h>
#include <string.h>

typedef struct __attribute__((packed)) {
    uint8_t version;
    uint8_t theme;
    char nick[32];
    char role[32];
    char bio[64];
    char contact[40];
    char city[24];
} badge_wire_t;

_Static_assert(sizeof(badge_wire_t) <= MP_ESPNOW_MAX_PAYLOAD, "badge wire fits ESP-NOW v1");

static void copy_str(char *dst, size_t cap, const char *src)
{
    if (!dst || !cap) return;
    snprintf(dst, cap, "%s", src ? src : "");
}

static void mecard_escape(char *dst, size_t cap, const char *src)
{
    size_t o = 0u;
    if (!dst || !cap) return;
    for (const char *p = src ? src : ""; *p && o + 1u < cap; ++p) {
        if (*p == ';' || *p == ':' || *p == '\\' || *p == ',') {
            if (o + 2u >= cap) break;
            dst[o++] = '\\';
        }
        dst[o++] = *p;
    }
    dst[o] = '\0';
}

static const char *visible_city(mp_ctx_t *ctx, const badge_state_t *st)
{
    if (!st || !(st->prefs.flags & BADGE_F_SHOW_CITY)) return "";
    if (ctx && mp_privacy_hide_location(ctx->store)) return "";
    return st->city_cache;
}

void badge_format_qr_payload(const badge_state_t *st, const char *city, char *out, size_t cap)
{
    if (!st || !out || cap == 0u) return;
    if ((st->prefs.flags & BADGE_F_QR_URL) && st->prof.url[0]) {
        copy_str(out, cap, st->prof.url);
        return;
    }
    char n[48], r[48], b[84], c[56], u[104], a[36];
    mecard_escape(n, sizeof(n), st->prof.nick);
    mecard_escape(r, sizeof(r), st->prof.role);
    mecard_escape(b, sizeof(b), st->prof.bio);
    mecard_escape(c, sizeof(c), st->prof.contact);
    mecard_escape(u, sizeof(u), st->prof.url);
    mecard_escape(a, sizeof(a), city ? city : "");
    size_t pos = 0u;
    int k = snprintf(out + pos, cap - pos, "MECARD:N:%s;", n);
    if (k > 0 && (size_t)k < cap - pos) pos += (size_t)k;
    if (r[0] && (k = snprintf(out + pos, cap - pos, "TITLE:%s;", r)) > 0 && (size_t)k < cap - pos) pos += (size_t)k;
    if (c[0] && (k = snprintf(out + pos, cap - pos, "EMAIL:%s;", c)) > 0 && (size_t)k < cap - pos) pos += (size_t)k;
    if (u[0] && (k = snprintf(out + pos, cap - pos, "URL:%s;", u)) > 0 && (size_t)k < cap - pos) pos += (size_t)k;
    if (a[0] && (k = snprintf(out + pos, cap - pos, "ADR:%s;", a)) > 0 && (size_t)k < cap - pos) pos += (size_t)k;
    if (b[0] && (k = snprintf(out + pos, cap - pos, "NOTE:%s;", b)) > 0 && (size_t)k < cap - pos) pos += (size_t)k;
    if (pos + 1u < cap) { out[pos++] = ';'; out[pos] = '\0'; }
}

void badge_ensure_qr(badge_state_t *st, const char *text, int size)
{
    if (!st || size <= 0 || size > BADGE_QR_MAX_SIZE) return;
    const char *t = text ? text : "";
    if (st->qr_size == size && strcmp(st->qr_text, t) == 0) return;
    st->qr_size = 0;
    st->qr_text[0] = '\0';
    if (t[0] && mp_hw_qr_render(t, size, st->qr_bits, BADGE_QR_STRIDE)) {
        copy_str(st->qr_text, sizeof(st->qr_text), t);
        st->qr_size = size;
    }
}

void badge_images_free(badge_state_t *st)
{
    if (!st) return;
    mp_asset_free(st->avatar_px);
    mp_asset_free(st->bg_px);
    st->avatar_px = NULL;
    st->bg_px = NULL;
    st->avatar_w = st->avatar_h = st->bg_w = st->bg_h = 0;
}

static bool load_jpeg_psram(const char *name, size_t max_pix,
                            uint16_t **out_px, int *out_w, int *out_h)
{
    if (!mp_storage_app_exists("badge", name)) return false;
    uint8_t *jpg = mp_asset_alloc_psram(BADGE_MAX_IMG_BYTES);
    if (!jpg) return false;
    size_t len = 0u;
    bool ok = mp_storage_app_read("badge", name, jpg, BADGE_MAX_IMG_BYTES, &len) && len > 32u;
    uint16_t *px = NULL;
    int w = 0, h = 0;
    if (ok) {
        px = mp_asset_alloc_psram(max_pix * sizeof(uint16_t));
        ok = px && mp_jpeg_decode_rgb565(jpg, len, px, max_pix, &w, &h) && w > 0 && h > 0;
    }
    mp_asset_free(jpg);
    if (!ok) {
        mp_asset_free(px);
        return false;
    }
    *out_px = px;
    *out_w = w;
    *out_h = h;
    return true;
}

void badge_images_reload(badge_state_t *st)
{
    badge_images_free(st);
    if (load_jpeg_psram("avatar.jpg", (size_t)BADGE_AVATAR_SIDE * BADGE_AVATAR_SIDE,
                        &st->avatar_px, &st->avatar_w, &st->avatar_h)) {
        st->prefs.flags |= BADGE_F_HAS_AVATAR;
    } else {
        st->prefs.flags &= (uint8_t)~BADGE_F_HAS_AVATAR;
    }
    if (load_jpeg_psram("bg.jpg", BADGE_BG_MAX_PIX, &st->bg_px, &st->bg_w, &st->bg_h)) {
        st->prefs.flags |= BADGE_F_HAS_BG;
    } else {
        st->prefs.flags &= (uint8_t)~BADGE_F_HAS_BG;
    }
}

void badge_espnow_send_card(badge_state_t *st, const char *city)
{
    if (!st || !st->espnow_on) return;
    badge_wire_t w;
    memset(&w, 0, sizeof(w));
    w.version = 1u;
    w.theme = st->prefs.theme;
    copy_str(w.nick, sizeof(w.nick), st->prof.nick);
    copy_str(w.role, sizeof(w.role), st->prof.role);
    copy_str(w.bio, sizeof(w.bio), st->prof.bio);
    copy_str(w.contact, sizeof(w.contact), st->prof.contact);
    copy_str(w.city, sizeof(w.city), city ? city : "");
    if (mp_espnow_send(MP_ESPNOW_APP_BADGE, BADGE_MSG_CARD, 0u, NULL, &w, sizeof(w), 3u)) {
        st->last_tx_ms = st->now_ms;
    }
}

void badge_espnow_on_rx(const mp_espnow_rx_t *msg, void *user_ctx)
{
    badge_state_t *st = (badge_state_t *)user_ctx;
    if (!st || !msg || msg->msg_type != BADGE_MSG_CARD || msg->len < sizeof(badge_wire_t)) return;
    badge_wire_t w;
    memcpy(&w, msg->payload, sizeof(w));
    if (w.version != 1u) return;
    w.nick[sizeof(w.nick) - 1u] = '\0';
    w.role[sizeof(w.role) - 1u] = '\0';
    w.bio[sizeof(w.bio) - 1u] = '\0';
    w.contact[sizeof(w.contact) - 1u] = '\0';
    w.city[sizeof(w.city) - 1u] = '\0';
    if (!w.nick[0]) return;

    int slot = -1;
    for (uint8_t i = 0u; i < st->nearby_count; ++i) {
        if (memcmp(st->nearby[i].mac, msg->src_mac, 6) == 0) { slot = (int)i; break; }
    }
    if (slot < 0) {
        if (st->nearby_count < BADGE_NEARBY_MAX) {
            slot = (int)st->nearby_count++;
        } else {
            slot = 0;
            for (uint8_t i = 1u; i < BADGE_NEARBY_MAX; ++i) {
                if ((int32_t)(st->nearby[i].seen_ms - st->nearby[slot].seen_ms) < 0) slot = (int)i;
            }
        }
    }
    badge_card_t *c = &st->nearby[slot];
    memset(c, 0, sizeof(*c));
    memcpy(c->mac, msg->src_mac, 6);
    c->rssi = msg->rssi;
    c->theme = (uint8_t)(w.theme % BADGE_THEME_COUNT);
    c->seen_ms = st->now_ms;
    copy_str(c->nick, sizeof(c->nick), w.nick);
    copy_str(c->role, sizeof(c->role), w.role);
    copy_str(c->bio, sizeof(c->bio), w.bio);
    copy_str(c->contact, sizeof(c->contact), w.contact);
    copy_str(c->city, sizeof(c->city), w.city);
}

bool badge_save_nearby_card(badge_state_t *st, uint8_t idx)
{
    if (!st || idx >= st->nearby_count) return false;
    const badge_card_t *src = &st->nearby[idx];
    for (uint8_t i = 0u; i < st->saved_count; ++i) {
        if (memcmp(st->saved[i].mac, src->mac, 6) == 0) {
            st->saved[i] = *src;
            (void)badge_cards_save(st->saved, st->saved_count);
            return true;
        }
    }
    if (st->saved_count >= BADGE_SAVED_MAX) return false;
    st->saved[st->saved_count++] = *src;
    (void)badge_cards_save(st->saved, st->saved_count);
    return true;
}

void badge_delete_saved_card(badge_state_t *st, uint8_t idx)
{
    if (!st || idx >= st->saved_count) return;
    for (uint8_t i = idx + 1u; i < st->saved_count; ++i) st->saved[i - 1u] = st->saved[i];
    st->saved_count--;
    (void)badge_cards_save(st->saved, st->saved_count);
}

int badge_wallet_max_scroll(const badge_state_t *st)
{
    if (!st || st->saved_count == 0u) return 0;
    int total_h = (BADGE_WALLET_Y0 - BADGE_WALLET_TOP) + (int)st->saved_count * BADGE_WALLET_STRIDE;
    return (total_h > BADGE_WALLET_VIEW_H) ? (total_h - BADGE_WALLET_VIEW_H) : 0;
}

bool badge_is_mac_saved(const badge_state_t *st, const uint8_t mac[6])
{
    if (!st || !mac) return false;
    for (uint8_t i = 0u; i < st->saved_count; ++i) {
        if (memcmp(st->saved[i].mac, mac, 6) == 0) return true;
    }
    return false;
}

static void cycle_theme(mp_ctx_t *ctx, badge_state_t *st)
{
    static const char *const k_names_zh[BADGE_THEME_COUNT] = {
        "主题: 瑞士工业橙",
        "主题: 暖白迪特纸",
        "主题: 黑曜钛金",
        "主题: 东京夜空",
        "主题: 翡翠实验室",
    };
    static const char *const k_names_en[BADGE_THEME_COUNT] = {
        "Theme: Swiss Orange",
        "Theme: Dieter Paper",
        "Theme: Titanium",
        "Theme: Tokyo Studio",
        "Theme: Emerald Lab",
    };
    st->prefs.theme = (uint8_t)((st->prefs.theme + 1u) % BADGE_THEME_COUNT);
    st->theme_flash_ms = 240u;
    if (ctx) {
        (void)mp_app_save(ctx, MP_ID_BADGE, &st->prefs, sizeof(st->prefs));
        badge_portal_refresh_snapshot(ctx, st);
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        if (ctx->toast) {
            ctx->toast(ctx, ctx->lang_en ? k_names_en[st->prefs.theme] : k_names_zh[st->prefs.theme]);
        }
    }
}

static int8_t hit_control(const badge_state_t *st, int x, int y)
{
    if (!st) return BADGE_BTN_NONE;
    if (st->tab == BADGE_TAB_CARD) {
        if (mp_box_hit(k_badge_card_back, x, y)) return BADGE_BTN_CARD_BACK;
        if (mp_box_hit(k_badge_card_qr_pill, x, y)) return BADGE_BTN_CARD_QR_PILL;
        for (int i = 0; i < 3; ++i) {
            if (mp_box_hit(k_badge_card_btns[i], x, y)) return (int8_t)(BADGE_BTN_CARD_ACT_QR + i);
        }
        return BADGE_BTN_NONE;
    }
    if (mp_compact_hit_back(x, y)) return BADGE_BTN_HDR_BACK;
    if (st->tab == BADGE_TAB_QR) {
        if (mp_compact_hit_right(x, y)) return BADGE_BTN_HDR_RIGHT;
        if (mp_box_hit(k_badge_qr_card, x, y)) return BADGE_BTN_QR_CARD;
        if (mp_box_hit(k_badge_qr_flip, x, y)) return BADGE_BTN_QR_FLIP;
        if (mp_box_hit(k_badge_qr_edit, x, y)) return BADGE_BTN_QR_EDIT;
        return BADGE_BTN_NONE;
    }
    if (st->tab == BADGE_TAB_NEARBY) {
        if (st->view_saved_idx >= 0) {
            if (mp_box_hit(k_badge_saved_back, x, y)) return BADGE_BTN_NB_SAVED_BACK;
            if (mp_box_hit(k_badge_saved_del, x, y)) return BADGE_BTN_NB_SAVED_DEL;
            return BADGE_BTN_NONE;
        }
        if (mp_compact_hit_right(x, y)) return BADGE_BTN_HDR_RIGHT;
        if (mp_box_hit(k_badge_nb_bcast, x, y)) return BADGE_BTN_NB_BCAST;
        if (st->nearby_sub == 0u) {
            for (int i = 0; i < 3 && i < (int)st->nearby_count; ++i) {
                if (mp_ui_hit_rect(x, y, 24, 190 + i * 57, 432, 55)) {
                    return (int8_t)(BADGE_BTN_NB_SAVE0 + i);
                }
            }
        }
        return BADGE_BTN_NONE;
    }
    if (st->tab == BADGE_TAB_EDIT) {
        if (st->portal_on && mp_compact_hit_right(x, y)) return BADGE_BTN_HDR_RIGHT;
        if (mp_box_hit(k_badge_ed_lan, x, y)) return BADGE_BTN_ED_LAN;
        if (mp_box_hit(k_badge_ed_ap, x, y)) return BADGE_BTN_ED_AP;
        if (mp_box_hit(k_badge_ed_city, x, y)) return BADGE_BTN_ED_CITY;
        if (mp_box_hit(k_badge_ed_awake, x, y)) return BADGE_BTN_ED_AWAKE;
    }
    return BADGE_BTN_NONE;
}

static void switch_tab(mp_ctx_t *ctx, badge_state_t *st, badge_tab_t next)
{
    if (st->tab == next) return;
    badge_tab_t prev = st->tab;
    if (prev == BADGE_TAB_NEARBY && st->espnow_on) {
        mp_espnow_release(MP_ESPNOW_APP_BADGE);
        st->espnow_on = false;
    }
    if (prev == BADGE_TAB_EDIT && st->portal_on) {
        badge_portal_stop(st);
    }
    st->tab = next;
    st->pressed_id = BADGE_BTN_NONE;
    st->view_saved_idx = -1;
    st->wallet_dragging = false;
    st->wallet_drag_moved = false;
    st->wallet_motion = (mp_scroll_t){0};
    if ((prev == BADGE_TAB_CARD && next == BADGE_TAB_QR) ||
        (prev == BADGE_TAB_QR && next == BADGE_TAB_CARD)) {
        st->flip_ms = 160u;
    } else {
        st->flip_ms = 0u;
    }
    if (next == BADGE_TAB_QR) {
        char q[256];
        badge_format_qr_payload(st, visible_city(ctx, st), q, sizeof(q));
        badge_ensure_qr(st, q, 212);
    } else if (next == BADGE_TAB_NEARBY) {
        st->wallet_scroll = 0;
        if (st->prefs.espnow_ch >= 1u && st->prefs.espnow_ch <= 13u) {
            mp_espnow_set_offline_channel(st->prefs.espnow_ch);
        }
        st->espnow_on = mp_espnow_acquire(MP_ESPNOW_APP_BADGE, badge_espnow_on_rx, st);
        mp_espnow_get_status(&st->en_st);
        st->last_beacon_ms = st->now_ms - 5000u; /* Beacon shortly after entering */
    } else if (next == BADGE_TAB_EDIT) {
        st->qr_size = 0;
        st->qr_text[0] = '\0';
    }
    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
}

static void badge_enter(mp_ctx_t *ctx, void *state, uint8_t tab)
{
    badge_state_t *st = (badge_state_t *)state;
    memset(st, 0, sizeof(*st));
    st->pressed_id = BADGE_BTN_NONE;
    st->view_saved_idx = -1;
    st->now_ms = ctx ? ctx->now_ms : 0u;
    if (ctx) (void)mp_app_read(ctx, MP_ID_BADGE, &st->prefs, sizeof(st->prefs));
    if (st->prefs.version != BADGE_PREF_VERSION) {
        memset(&st->prefs, 0, sizeof(st->prefs));
        st->prefs.version = BADGE_PREF_VERSION;
        st->prefs.flags = BADGE_F_SHOW_CITY;
        st->prefs.espnow_ch = MP_ESPNOW_DEFAULT_CHANNEL;
    }
    if (st->prefs.theme >= BADGE_THEME_COUNT) st->prefs.theme = 0u;
    if (st->prefs.corner >= BADGE_CORNER_COUNT) st->prefs.corner = 0u;
    badge_profile_defaults(&st->prof, ctx && ctx->lang_en);
    (void)badge_profile_load(&st->prof);
    (void)badge_cards_load(st->saved, &st->saved_count);
    mp_geo_t geo;
    if (mp_tz_net_get_geo(&geo) && geo.valid && geo.city[0]) {
        copy_str(st->city_cache, sizeof(st->city_cache), geo.city);
    } else if (ctx && ctx->store) {
        mp_tz_city_label(ctx->store, ctx->lang_en, st->city_cache, sizeof(st->city_cache));
    }
    badge_images_reload(st);
    (void)badge_assets_ensure(&st->assets);
    if (tab <= (uint8_t)BADGE_TAB_EDIT) switch_tab(ctx, st, (badge_tab_t)tab);
}

static void badge_exit(mp_ctx_t *ctx, void *state)
{
    (void)ctx;
    badge_state_t *st = (badge_state_t *)state;
    if (st->espnow_on) {
        mp_espnow_release(MP_ESPNOW_APP_BADGE);
        st->espnow_on = false;
    }
    badge_portal_stop(st);
    badge_images_free(st);
    badge_assets_release(&st->assets);
}

static void on_tick(mp_ctx_t *ctx, void *state, uint32_t dt_ms)
{
    badge_state_t *st = (badge_state_t *)state;
    if (!ctx) return;
    st->now_ms = ctx->now_ms;
    if (st->flip_ms > 0u) {
        st->flip_ms = (dt_ms < (uint32_t)st->flip_ms) ? (uint16_t)(st->flip_ms - dt_ms) : 0u;
    }
    if (st->theme_flash_ms > 0u) {
        st->theme_flash_ms = (dt_ms < (uint32_t)st->theme_flash_ms) ? (uint16_t)(st->theme_flash_ms - dt_ms) : 0u;
    }
    if ((st->prefs.flags & BADGE_F_KEEP_AWAKE) && ctx->owner) {
        ctx->owner->last_activity_ms = ctx->now_ms;
    }
    if (st->tab == BADGE_TAB_QR && st->qr_size == 0) {
        char q[256];
        badge_format_qr_payload(st, visible_city(ctx, st), q, sizeof(q));
        badge_ensure_qr(st, q, 212);
    }
    if (st->tab == BADGE_TAB_NEARBY && st->nearby_sub == 1u && st->view_saved_idx < 0 &&
        !st->wallet_dragging && st->wallet_motion.speed) {
        (void)mp_ui_scroll_coast(&st->wallet_motion, &st->wallet_scroll,
                                 badge_wallet_max_scroll(st), st->now_ms);
    }
    if (st->espnow_on) {
        mp_espnow_poll();
        mp_espnow_get_status(&st->en_st);
        if ((uint32_t)(st->now_ms - st->last_beacon_ms) >= 5000u) {
            st->last_beacon_ms = st->now_ms;
            badge_espnow_send_card(st, visible_city(ctx, st));
        }
        /* Prune stale live discoveries after 30 s. */
        uint8_t w = 0u;
        for (uint8_t i = 0u; i < st->nearby_count; ++i) {
            if ((uint32_t)(st->now_ms - st->nearby[i].seen_ms) <= 30000u) {
                if (w != i) st->nearby[w] = st->nearby[i];
                w++;
            }
        }
        st->nearby_count = w;
    }
    if (st->portal_on) {
        mp_transfer_http_poll();
        mp_transfer_http_get_status(&st->http_st);
        if (st->http_st.running) {
            badge_ensure_qr(st, st->http_st.qr_url, 180);
        } else {
            st->portal_on = false;
        }
        bool reload_imgs = false;
        if (badge_portal_consume_pending(ctx, st, &reload_imgs)) {
            if (reload_imgs) badge_images_reload(st);
            if (ctx->audio) mp_audio_sfx(ctx->audio, MP_SFX_SUCCESS);
            if (ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Badge / layout updated" : "工牌与桌面已同步");
        }
    }
}

static bool on_back(mp_ctx_t *ctx, void *state)
{
    badge_state_t *st = (badge_state_t *)state;
    if (st->tab == BADGE_TAB_NEARBY && st->view_saved_idx >= 0) {
        st->view_saved_idx = -1;
        st->pressed_id = BADGE_BTN_NONE;
        return true;
    }
    if (st->tab != BADGE_TAB_CARD) {
        switch_tab(ctx, st, BADGE_TAB_CARD);
        return true;
    }
    return false;
}

static void on_input(mp_ctx_t *ctx, void *state, const mp_input_evt_t *ev)
{
    badge_state_t *st = (badge_state_t *)state;
    if (!ctx || !ev) return;

    if (ev->type == MP_INP_BOOT_CLICK) {
        st->flipped_from_body = false;
        if (st->tab == BADGE_TAB_CARD) switch_tab(ctx, st, BADGE_TAB_QR);
        else if (st->tab == BADGE_TAB_QR) switch_tab(ctx, st, BADGE_TAB_CARD);
        else if (st->tab == BADGE_TAB_NEARBY) {
            badge_espnow_send_card(st, visible_city(ctx, st));
            if (ctx->audio) mp_audio_sfx(ctx->audio, MP_SFX_POP);
            if (ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Card broadcast" : "已广播名片");
        }
        return;
    }

    if (ev->type == MP_INP_CANCEL) {
        st->pressed_id = BADGE_BTN_NONE;
        st->wallet_dragging = false;
        st->wallet_drag_moved = false;
        return;
    }

    if (ev->type == MP_INP_DOWN) {
        st->touch_start_x = ev->x;
        st->touch_start_y = ev->y;
        st->pressed_id = hit_control(st, ev->x, ev->y);
        if (st->tab == BADGE_TAB_NEARBY && st->nearby_sub == 1u && st->view_saved_idx < 0 &&
            ev->y >= BADGE_WALLET_TOP && ev->y < BADGE_WALLET_BOT) {
            st->wallet_dragging = true;
            st->wallet_drag_moved = false;
            st->wallet_motion.speed = 0;
        }
        return;
    }

    if (ev->type == MP_INP_MOVE) {
        if (st->pressed_id != BADGE_BTN_NONE && hit_control(st, ev->x, ev->y) != st->pressed_id) {
            st->pressed_id = BADGE_BTN_NONE;
        }
        if (st->tab == BADGE_TAB_NEARBY && st->nearby_sub == 1u &&
            st->view_saved_idx < 0 && st->wallet_dragging) {
            int dy_tot = ev->y - st->touch_start_y;
            if (!st->wallet_drag_moved && (dy_tot >= 8 || dy_tot <= -8)) {
                st->wallet_drag_moved = true;
                st->pressed_id = BADGE_BTN_NONE;
            }
            if (st->wallet_drag_moved) {
                int max_s = badge_wallet_max_scroll(st);
                int prev = st->wallet_scroll;
                int next = mp_clampi(prev - ev->dy, 0, max_s);
                if (next != prev) {
                    mp_shell_detent(ctx, prev, next, 52, 0, max_s);
                    mp_ui_scroll_drag(&st->wallet_motion, next - prev, ev->now_ms);
                    st->wallet_scroll = (int16_t)next;
                } else {
                    st->wallet_motion.speed = 0;
                }
            }
        }
        return;
    }

    if (ev->type == MP_INP_UP) {
        st->pressed_id = BADGE_BTN_NONE;
        st->wallet_dragging = false;
        return;
    }

    if (ev->type == MP_INP_LONG_PRESS) {
        st->pressed_id = BADGE_BTN_NONE;
        if (st->tab == BADGE_TAB_CARD && ev->y >= 40 && ev->y < 364 &&
            !mp_box_hit(k_badge_card_back, ev->x, ev->y) &&
            !mp_box_hit(k_badge_card_qr_pill, ev->x, ev->y)) {
            cycle_theme(ctx, st);
        }
        return;
    }

    if (ev->type == MP_INP_DOUBLE_TAP) {
        st->pressed_id = BADGE_BTN_NONE;
        if (st->tab == BADGE_TAB_CARD && ev->y >= 40 && ev->y < 364 &&
            !mp_box_hit(k_badge_card_back, ev->x, ev->y) &&
            !mp_box_hit(k_badge_card_qr_pill, ev->x, ev->y)) {
            cycle_theme(ctx, st);
            return;
        }
        if (st->tab == BADGE_TAB_QR && st->flipped_from_body &&
            (uint32_t)(ev->now_ms - st->last_flip_ms) <= 450u) {
            st->flipped_from_body = false;
            switch_tab(ctx, st, BADGE_TAB_CARD);
            cycle_theme(ctx, st);
        }
        return;
    }

    if (ev->type == MP_INP_SWIPE_LEFT || ev->type == MP_INP_SWIPE_RIGHT) {
        bool swipe_left = (ev->type == MP_INP_SWIPE_LEFT);
        bool swipe_right = (ev->type == MP_INP_SWIPE_RIGHT) && ((ev->x - ev->dx) > 36);
        st->pressed_id = BADGE_BTN_NONE;
        st->wallet_dragging = false;
        st->wallet_drag_moved = false;
        st->flipped_from_body = false;

        if (st->tab == BADGE_TAB_CARD) {
            if (swipe_left) {
                st->nearby_sub = 0u;
                switch_tab(ctx, st, BADGE_TAB_NEARBY);
            } else if (swipe_right) {
                st->nearby_sub = 1u;
                switch_tab(ctx, st, BADGE_TAB_NEARBY);
            }
        } else if (st->tab == BADGE_TAB_QR) {
            if (swipe_left || swipe_right) switch_tab(ctx, st, BADGE_TAB_CARD);
        } else if (st->tab == BADGE_TAB_NEARBY && st->view_saved_idx < 0) {
            if (swipe_left) switch_tab(ctx, st, BADGE_TAB_EDIT);
            else if (swipe_right) switch_tab(ctx, st, BADGE_TAB_CARD);
        } else if (st->tab == BADGE_TAB_EDIT) {
            if (swipe_right) switch_tab(ctx, st, BADGE_TAB_NEARBY);
            else if (swipe_left) switch_tab(ctx, st, BADGE_TAB_CARD);
        }
        return;
    }

    if (ev->type != MP_INP_TAP) return;
    int x = ev->x, y = ev->y;
    bool was_scroll = st->wallet_drag_moved;
    st->pressed_id = BADGE_BTN_NONE;
    st->wallet_dragging = false;
    st->wallet_drag_moved = false;

    if (st->tab == BADGE_TAB_CARD) {
        if (mp_box_hit(k_badge_card_back, x, y)) {
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            ctx->go_home(ctx);
            return;
        }
        if (mp_box_hit(k_badge_card_qr_pill, x, y)) {
            st->flipped_from_body = false;
            switch_tab(ctx, st, BADGE_TAB_QR);
            return;
        }
        if (mp_box_hit(k_badge_card_btns[0], x, y)) {
            st->flipped_from_body = false;
            switch_tab(ctx, st, BADGE_TAB_QR);
            return;
        }
        if (mp_box_hit(k_badge_card_btns[1], x, y)) {
            st->flipped_from_body = false;
            st->nearby_sub = 0u;
            switch_tab(ctx, st, BADGE_TAB_NEARBY);
            return;
        }
        if (mp_box_hit(k_badge_card_btns[2], x, y)) {
            st->flipped_from_body = false;
            switch_tab(ctx, st, BADGE_TAB_EDIT);
            return;
        }
        if (y >= 40 && y < 364) {
            st->flipped_from_body = true;
            st->last_flip_ms = ev->now_ms ? ev->now_ms : st->now_ms;
            switch_tab(ctx, st, BADGE_TAB_QR);
        }
        return;
    }

    if (mp_compact_hit_back(x, y)) {
        st->flipped_from_body = false;
        if (!on_back(ctx, st)) ctx->go_home(ctx);
        return;
    }

    if (st->tab == BADGE_TAB_QR) {
        if (mp_compact_hit_right(x, y)) {
            st->prefs.flags ^= BADGE_F_QR_URL;
            (void)mp_app_save(ctx, MP_ID_BADGE, &st->prefs, sizeof(st->prefs));
            char q[256];
            badge_format_qr_payload(st, visible_city(ctx, st), q, sizeof(q));
            badge_ensure_qr(st, q, 212);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        } else if (mp_box_hit(k_badge_qr_card, x, y) || mp_box_hit(k_badge_qr_flip, x, y)) {
            st->flipped_from_body = false;
            switch_tab(ctx, st, BADGE_TAB_CARD);
        } else if (mp_box_hit(k_badge_qr_edit, x, y)) {
            st->flipped_from_body = false;
            switch_tab(ctx, st, BADGE_TAB_EDIT);
        }
    } else if (st->tab == BADGE_TAB_NEARBY) {
        if (st->view_saved_idx >= 0) {
            if (mp_box_hit(k_badge_saved_back, x, y)) {
                st->view_saved_idx = -1;
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            } else if (mp_box_hit(k_badge_saved_del, x, y)) {
                badge_delete_saved_card(st, (uint8_t)st->view_saved_idx);
                st->view_saved_idx = -1;
                st->wallet_scroll = (int16_t)mp_clampi(st->wallet_scroll, 0, badge_wallet_max_scroll(st));
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
                if (ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Removed" : "已删除名片");
            }
            return;
        }
        int ctab = mp_compact_tab_at(x, y, 2);
        if (ctab >= 0) {
            if ((uint8_t)ctab != st->nearby_sub) {
                st->nearby_sub = (uint8_t)ctab;
                st->wallet_motion = (mp_scroll_t){0};
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            }
            return;
        }
        if (mp_compact_hit_right(x, y)) {
            if (!st->en_st.sta_bound) {
                uint8_t ch = (st->prefs.espnow_ch == 1u) ? 6u : (st->prefs.espnow_ch == 6u ? 11u : 1u);
                st->prefs.espnow_ch = ch;
                mp_espnow_set_offline_channel(ch);
                mp_espnow_get_status(&st->en_st);
                (void)mp_app_save(ctx, MP_ID_BADGE, &st->prefs, sizeof(st->prefs));
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                if (ctx->toast) {
                    char msg[24];
                    snprintf(msg, sizeof(msg), "ESP-NOW CH %u", (unsigned)ch);
                    ctx->toast(ctx, msg);
                }
            } else if (ctx->toast) {
                ctx->toast(ctx, ctx->lang_en ? "Channel locked by Wi-Fi" : "Wi-Fi 已锁定当前信道");
            }
            return;
        }
        if (st->nearby_sub == 0u) {
            if (mp_box_hit(k_badge_nb_bcast, x, y)) {
                badge_espnow_send_card(st, visible_city(ctx, st));
                if (ctx->audio) mp_audio_sfx(ctx->audio, MP_SFX_POP);
                if (ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Broadcast via ESP-NOW" : "已通过 ESP-NOW 广播");
                return;
            }
            for (int i = 0; i < 3 && i < (int)st->nearby_count; ++i) {
                if (!mp_ui_hit_rect(x, y, 24, 190 + i * 57, 432, 55)) continue;
                if (badge_save_nearby_card(st, (uint8_t)i)) {
                    if (ctx->audio) mp_audio_sfx(ctx->audio, MP_SFX_SUCCESS);
                    if (ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Card saved" : "已收入名片夹");
                } else if (ctx->toast) {
                    ctx->toast(ctx, ctx->lang_en ? "Wallet full (12)" : "名片夹已满 (12)");
                }
                return;
            }
        } else if (!was_scroll && y >= BADGE_WALLET_TOP && y < BADGE_WALLET_BOT &&
                   x >= BADGE_WALLET_CARD_X && x < BADGE_WALLET_CARD_X + BADGE_WALLET_CARD_W) {
            int rel = (y - BADGE_WALLET_Y0) + st->wallet_scroll;
            if (rel >= 0 && (rel % BADGE_WALLET_STRIDE) < BADGE_WALLET_CARD_H) {
                int idx = rel / BADGE_WALLET_STRIDE;
                if (idx >= 0 && idx < (int)st->saved_count) {
                    st->view_saved_idx = (int8_t)idx;
                    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                }
            }
        }
    } else if (st->tab == BADGE_TAB_EDIT) {
        if (mp_box_hit(k_badge_ed_lan, x, y)) {
            if (!badge_portal_start(ctx, st, false) && ctx->toast) {
                ctx->toast(ctx, ctx->lang_en ? "Connect Wi-Fi first" : "请先连接 Wi-Fi");
            }
        } else if (mp_box_hit(k_badge_ed_ap, x, y)) {
            if (!badge_portal_start(ctx, st, true) && ctx->toast) {
                ctx->toast(ctx, ctx->lang_en ? "Hotspot unavailable" : "无法开启临时热点");
            }
        } else if (mp_box_hit(k_badge_ed_city, x, y)) {
            st->prefs.flags ^= BADGE_F_SHOW_CITY;
            (void)mp_app_save(ctx, MP_ID_BADGE, &st->prefs, sizeof(st->prefs));
            badge_portal_refresh_snapshot(ctx, st);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        } else if (mp_box_hit(k_badge_ed_awake, x, y)) {
            st->prefs.flags ^= BADGE_F_KEEP_AWAKE;
            (void)mp_app_save(ctx, MP_ID_BADGE, &st->prefs, sizeof(st->prefs));
            badge_portal_refresh_snapshot(ctx, st);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        } else if (st->portal_on && mp_compact_hit_right(x, y)) {
            badge_portal_stop(st);
            st->qr_size = 0;
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        }
    }
}

const mp_app_desc_t mp_app_badge = {
    MP_INFO_BADGE,
    .state_size = sizeof(badge_state_t),
    .on_enter = badge_enter,
    .on_exit = badge_exit,
    .on_tick = on_tick,
    .on_render = badge_render,
    .on_input = on_input,
    .on_back = on_back,
    .on_mcp_cmd = badge_mcp,
};
