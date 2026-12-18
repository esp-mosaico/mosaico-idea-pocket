// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "badge_assets.h"
#include "mp_components.h"
#include "mp_espnow.h"
#include "mp_store.h"
#include "mp_theme.h"
#include "mp_transfer_http.h"

#include <stdbool.h>
#include <stdint.h>

#define BADGE_THEME_COUNT   5u
#define BADGE_CORNER_COUNT  5u
#define BADGE_QR_MAX_SIZE   220
#define BADGE_QR_STRIDE     ((BADGE_QR_MAX_SIZE + 7) / 8)
#define BADGE_NEARBY_MAX    6u
#define BADGE_SAVED_MAX     12u
#define BADGE_AVATAR_SIDE   160
#define BADGE_BG_MAX_PIX    (480u * 480u)
#define BADGE_MAX_IMG_BYTES (96u * 1024u)

#define BADGE_MSG_CARD      1u

#define BADGE_PREF_VERSION  1u
#define BADGE_F_SHOW_CITY   (1u << 0)
#define BADGE_F_KEEP_AWAKE  (1u << 1)
#define BADGE_F_QR_URL      (1u << 2)
#define BADGE_F_HAS_AVATAR  (1u << 3)
#define BADGE_F_HAS_BG      (1u << 4)

typedef struct {
    uint8_t version;
    uint8_t theme;
    uint8_t corner;
    uint8_t flags;
    uint8_t espnow_ch;
    uint8_t reserved[11];
} badge_prefs_t;

_Static_assert(sizeof(badge_prefs_t) == 16u, "badge_prefs_t fits MP_APP_DATA_BYTES");

typedef struct {
    char nick[40];
    char role[40];
    char bio[76];
    char contact[48];
    char url[96];
} badge_profile_t;

typedef struct {
    uint8_t mac[6];
    int8_t rssi;
    uint8_t theme;
    uint32_t seen_ms;
    char nick[32];
    char role[32];
    char bio[64];
    char contact[40];
    char city[24];
} badge_card_t;

typedef enum {
    BADGE_TAB_CARD = 0,
    BADGE_TAB_QR,
    BADGE_TAB_NEARBY,
    BADGE_TAB_EDIT,
} badge_tab_t;

typedef struct {
    badge_prefs_t prefs;
    badge_profile_t prof;
    badge_tab_t tab;
    uint8_t nearby_sub;      /* 0=live discovered, 1=saved wallet */
    int8_t pressed_id;       /* -1=none */
    int8_t view_saved_idx;   /* -1=list, 0..=detail card */
    bool espnow_on;
    bool portal_on;
    bool portal_hotspot;
    uint32_t last_beacon_ms;
    uint32_t last_tx_ms;
    uint32_t portal_rev;
    uint32_t now_ms;
    char city_cache[32];

    /* PSRAM-backed decoded images (freed on exit). */
    uint16_t *avatar_px;
    int avatar_w, avatar_h;
    uint16_t *bg_px;
    int bg_w, bg_h;
    badge_assets_t assets;

    /* Cached QR bitmap (220x220 1-bpp = 6160 B). */
    uint8_t qr_bits[BADGE_QR_MAX_SIZE * BADGE_QR_STRIDE];
    int qr_size;
    char qr_text[256];

    badge_card_t nearby[BADGE_NEARBY_MAX];
    uint8_t nearby_count;
    badge_card_t saved[BADGE_SAVED_MAX];
    uint8_t saved_count;
    mp_espnow_status_t en_st;
    mp_transfer_http_status_t http_st;

    /* Tactile UI & kinetic wallet scroll state */
    mp_scroll_t wallet_motion;
    int16_t wallet_scroll;
    int16_t touch_start_x;
    int16_t touch_start_y;
    bool wallet_dragging;
    bool wallet_drag_moved;
    bool flipped_from_body;
    uint16_t flip_ms;
    uint16_t theme_flash_ms;
    uint32_t last_flip_ms;
} badge_state_t;

_Static_assert(sizeof(badge_state_t) <= MP_APP_STATE_ARENA_BYTES, "badge fits 64 KiB arena");

/* Tactile button IDs for pressed-state visual feedback */
enum {
    BADGE_BTN_NONE = -1,
    BADGE_BTN_CARD_BACK = 0,
    BADGE_BTN_CARD_QR_PILL,
    BADGE_BTN_CARD_ACT_QR,
    BADGE_BTN_CARD_ACT_NEARBY,
    BADGE_BTN_CARD_ACT_EDIT,
    BADGE_BTN_QR_CARD,
    BADGE_BTN_QR_FLIP,
    BADGE_BTN_QR_EDIT,
    BADGE_BTN_NB_BCAST,
    BADGE_BTN_NB_SAVE0,
    BADGE_BTN_NB_SAVE1,
    BADGE_BTN_NB_SAVE2,
    BADGE_BTN_NB_SAVED_BACK,
    BADGE_BTN_NB_SAVED_DEL,
    BADGE_BTN_ED_LAN,
    BADGE_BTN_ED_AP,
    BADGE_BTN_ED_CITY,
    BADGE_BTN_ED_AWAKE,
    BADGE_BTN_HDR_BACK,
    BADGE_BTN_HDR_RIGHT,
};

/* Shared hitboxes & wallet scroll metrics */
#define BADGE_CARD_X            18
#define BADGE_CARD_Y            14
#define BADGE_CARD_W            444
#define BADGE_CARD_H            452
#define BADGE_CARD_R            42

#define BADGE_WALLET_TOP        56
#define BADGE_WALLET_BOT        424
#define BADGE_WALLET_VIEW_H     (BADGE_WALLET_BOT - BADGE_WALLET_TOP)
#define BADGE_WALLET_CARD_X     24
#define BADGE_WALLET_CARD_W     428
#define BADGE_WALLET_CARD_H     92
#define BADGE_WALLET_STRIDE     104
#define BADGE_WALLET_Y0         64

static const mp_box_t k_badge_card_back    = {18, 26, 66, 56};
static const mp_box_t k_badge_card_qr_pill = {394, 28, 62, 56};
static const mp_box_t k_badge_card_btns[3] = {
    {46, 392, 124, 48},
    {178, 392, 124, 48},
    {310, 392, 124, 48},
};
static const mp_box_t k_badge_qr_card      = {122, 66, 236, 236};
static const mp_box_t k_badge_qr_flip      = {36, 382, 198, 52};
static const mp_box_t k_badge_qr_edit      = {246, 382, 198, 52};
static const mp_box_t k_badge_nb_bcast     = {24, 366, 432, 48};
static const mp_box_t k_badge_saved_back   = {24, 372, 204, 52};
static const mp_box_t k_badge_saved_del    = {244, 372, 212, 52};
static const mp_box_t k_badge_ed_lan       = {24, 56, 210, 46};
static const mp_box_t k_badge_ed_ap        = {246, 56, 210, 46};
static const mp_box_t k_badge_ed_city      = {24, 336, 432, 52};
static const mp_box_t k_badge_ed_awake     = {24, 394, 432, 52};

int badge_wallet_max_scroll(const badge_state_t *st);
bool badge_is_mac_saved(const badge_state_t *st, const uint8_t mac[6]);

void badge_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb);
bool badge_mcp(mp_ctx_t *ctx, void *state, const char *action, int32_t p1,
               const char *p2, char *reply, size_t cap);

void badge_profile_defaults(badge_profile_t *p, bool en);
bool badge_profile_load(badge_profile_t *p);
bool badge_profile_save(const badge_profile_t *p);
bool badge_cards_load(badge_card_t *cards, uint8_t *count);
bool badge_cards_save(const badge_card_t *cards, uint8_t count);
void badge_format_qr_payload(const badge_state_t *st, const char *city,
                             char *out, size_t cap);
void badge_ensure_qr(badge_state_t *st, const char *text, int size);

void badge_espnow_send_card(badge_state_t *st, const char *city);
void badge_espnow_on_rx(const mp_espnow_rx_t *msg, void *user_ctx);
bool badge_save_nearby_card(badge_state_t *st, uint8_t idx);
void badge_delete_saved_card(badge_state_t *st, uint8_t idx);

bool badge_portal_start(mp_ctx_t *ctx, badge_state_t *st, bool hotspot);
void badge_portal_stop(badge_state_t *st);
bool badge_portal_consume_pending(mp_ctx_t *ctx, badge_state_t *st, bool *out_reload_imgs);
void badge_portal_refresh_snapshot(mp_ctx_t *ctx, const badge_state_t *st);
void badge_images_reload(badge_state_t *st);
void badge_images_free(badge_state_t *st);

/* Exposed for unit tests: apply profile/layout JSON directly on shell thread. */
bool badge_apply_profile_json(const char *json, badge_profile_t *p, badge_prefs_t *prefs);
bool badge_apply_layout_json(const char *json, mp_store_t *store);
