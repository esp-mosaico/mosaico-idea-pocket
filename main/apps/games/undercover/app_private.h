// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "mp_components.h"
#include "mp_espnow.h"
#include "mp_theme.h"
#include "mp_transfer_http.h"
#include "uc_assets.h"

#include <stdbool.h>
#include <stdint.h>

#define UC_MIN_PLAYERS   3u
#define UC_MAX_PLAYERS   8u
#define UC_MAX_ROOMS     4u
#define UC_CAT_COUNT     4u
#define UC_QR_SIZE       184
#define UC_QR_STRIDE     ((UC_QR_SIZE + 7) / 8)
#define UC_PREF_VERSION  1u

typedef enum {
    UC_MODE_MENU = 0,
    UC_MODE_PASS,    /* Single-device offline pass-and-play */
    UC_MODE_ESPNOW,  /* Pocket-to-Pocket ESP-NOW (no router required) */
    UC_MODE_WEB,     /* Single Pocket host + phone browsers via QR */
} uc_mode_t;

typedef enum {
    UC_PH_SETUP = 0,
    UC_PH_REVEAL,
    UC_PH_SPEAK,
    UC_PH_VOTE,
    UC_PH_TIEBREAK,
    UC_PH_RESULT,
} uc_phase_t;

typedef enum {
    UC_ROLE_CIV = 0,
    UC_ROLE_SPY = 1,
    UC_ROLE_BLANK = 2,
} uc_role_t;

typedef enum {
    UC_WIN_NONE = 0,
    UC_WIN_CIV = 1,
    UC_WIN_SPY = 2,
    UC_WIN_BLANK = 3,
} uc_win_t;

typedef struct {
    uint8_t version;
    uint8_t player_count;
    uint8_t spy_count;
    uint8_t blank_on;
    uint8_t cat;
    uint8_t speak_sec;
    uint8_t espnow_ch;
    uint8_t pad;
    uint16_t games;
    uint16_t civ_wins;
    uint16_t spy_wins;
    uint16_t blank_wins;
} uc_prefs_t;

_Static_assert(sizeof(uc_prefs_t) == 16u, "uc_prefs_t fits MP_APP_DATA_BYTES");

typedef struct {
    char nick[24];
    uint8_t mac[6];
    char token[17];
    uint8_t role;
    bool alive;
    int8_t vote_target; /* -1 = not voted */
    bool joined;
    bool is_local;
} uc_player_t;

typedef struct {
    const char *civ_zh;
    const char *spy_zh;
    const char *civ_en;
    const char *spy_en;
    uint8_t cat;
} uc_word_pair_t;

typedef struct {
    uc_phase_t phase;
    uint8_t count;
    uint8_t spy_count;
    bool blank_on;
    uint8_t round;
    uint8_t speaker;
    uint8_t speak_left_s;
    uint8_t tie_mask;
    uint8_t tie_rounds;
    int8_t last_elim;
    uint8_t winner;
    uint16_t word_idx;
    uint16_t room_code;
    uint32_t rev;
    uint32_t rng;
    uc_player_t p[UC_MAX_PLAYERS];
} uc_game_t;

typedef struct {
    uint8_t host_mac[6];
    uint16_t room_code;
    uint8_t count;
    uint8_t max_count;
    uint8_t phase;
    int8_t rssi;
    uint32_t seen_ms;
    char host_nick[20];
} uc_room_info_t;

/* ESP-NOW message types (app_id = MP_ESPNOW_APP_UNDERCOVER) */
#define UC_MSG_BEACON 1u
#define UC_MSG_JOIN   2u
#define UC_MSG_STATE  3u
#define UC_MSG_WORD   4u
#define UC_MSG_VOTE   5u
#define UC_MSG_RESULT 6u

typedef struct {
    uc_prefs_t prefs;
    uc_mode_t mode;
    uc_game_t g;

    /* Pass-and-play & shared reveal/vote UI state */
    uint8_t cursor_idx;
    bool holding_reveal;
    uint32_t hold_start_ms;
    bool reveal_open;
    uint8_t elim_banner_s;
    uint32_t sec_accum_ms;
    uint32_t now_ms;
    bool stats_recorded;

    /* ESP-NOW multiplayer state */
    bool espnow_on;
    bool en_is_host;
    bool en_joined;
    int8_t en_my_idx;
    uint8_t en_my_role;
    bool en_have_word;
    bool en_my_voted;
    char en_my_word[28];
    char en_civ_word[28];
    char en_spy_word[28];
    uint8_t en_host_mac[6];
    char my_nick[20];
    uint32_t last_beacon_ms;
    uint32_t last_state_tx_ms;
    uc_room_info_t rooms[UC_MAX_ROOMS];
    uint8_t room_count;
    mp_espnow_status_t en_st;

    /* Web room (phone browser) state */
    bool web_on;
    bool web_hotspot;
    bool web_show_wifi_qr;
    mp_transfer_http_status_t http_st;
    uint8_t qr_bits[UC_QR_SIZE * UC_QR_STRIDE];
    int qr_size;
    char qr_text[128];

    /* Tactile UI & animation state */
    int8_t pressed_id;       /* -1 = none; see uc_hit_id_t */
    bool reveal_seen;        /* Player peeked during current reveal turn */
    float pulse_phase;       /* OLED glow / radar animation phase (rad) */

    /* Living Noir Tabletop & Phase Animations */
    float anim_t;            /* Continuous animation clock (seconds) */
    uint16_t deal_anim_ms;   /* Card-arrival burst timer (260 -> 0ms) */
    uint16_t seat_pop_ms;    /* Seat medallion spring-pop timer (220 -> 0ms) */
    uint16_t reveal_flash_ms;/* Dossier curtain-split flash timer (240 -> 0ms) */
    uint8_t spy_gleam_seat;  /* Seat index currently flashing spy-eye gleam */
    uint16_t spy_gleam_ms;   /* Elapsed ms within 2400ms spy-eye cycle */

    /* PSRAM-backed photorealistic assets (0 B persistent SRAM) */
    uc_assets_t assets;
} uc_state_t;

typedef enum {
    UC_HIT_NONE = -1,
    UC_HIT_BACK = 0,
    UC_HIT_HDR_RIGHT,
    /* Menu */
    UC_HIT_MENU_P3,
    UC_HIT_MENU_P4,
    UC_HIT_MENU_P5,
    UC_HIT_MENU_P6,
    UC_HIT_MENU_P7,
    UC_HIT_MENU_P8,
    UC_HIT_MENU_META,
    UC_HIT_MENU_PLAY,
    UC_HIT_MENU_ESPNOW,
    UC_HIT_MENU_WEB,
    /* Pass setup (Rules) */
    UC_HIT_PASS_PMINUS,
    UC_HIT_PASS_PPLUS,
    UC_HIT_PASS_SMINUS,
    UC_HIT_PASS_SPLUS,
    UC_HIT_PASS_BLANK,
    UC_HIT_PASS_CAT,
    UC_HIT_PASS_START,
    /* ESP-NOW lobby */
    UC_HIT_EN_ROOM0,
    UC_HIT_EN_ROOM1,
    UC_HIT_EN_ROOM2,
    UC_HIT_EN_CREATE,
    UC_HIT_EN_START,
    /* Web lobby */
    UC_HIT_WEB_QR,
    UC_HIT_WEB_QRTAG,
    UC_HIT_WEB_START,
    /* Reveal */
    UC_HIT_REVEAL_CARD,
    UC_HIT_REVEAL_NEXT,
    /* Speak */
    UC_HIT_SPEAK_NEXT,
    UC_HIT_SPEAK_VOTE,
    /* Vote seats 0..7 + tally */
    UC_HIT_SEAT_0,
    UC_HIT_SEAT_7 = UC_HIT_SEAT_0 + 7,
    UC_HIT_VOTE_TALLY,
    /* Result */
    UC_HIT_RES_HOME,
    UC_HIT_RES_AGAIN,
} uc_hit_id_t;

/* Shared UI geometry (single source of truth for rendering & hit testing) */
#define UC_BOX_HDR_BACK      ((mp_box_t){0,   0,   MP_NAV_BACK_W, 52})
#define UC_BOX_HDR_RIGHT     ((mp_box_t){MP_NAV_ACTION_X, 0, MP_LCD_W - MP_NAV_ACTION_X, 52})

#define UC_BOX_MENU_SCRUB(i) ((mp_box_t){(int16_t)(78 + (int)(i) * 54), 262, 54, 42})
#define UC_BOX_MENU_META     ((mp_box_t){44,  306, 392, 28})
#define UC_BOX_MENU_PLAY     ((mp_box_t){88,  342, 304, 54})
#define UC_BOX_MENU_ESPNOW   ((mp_box_t){28,  412, 206, 46})
#define UC_BOX_MENU_WEB      ((mp_box_t){246, 412, 206, 46})

#define UC_BOX_PASS_PMINUS ((mp_box_t){256, 67,  64,  52})
#define UC_BOX_PASS_PPLUS  ((mp_box_t){380, 67,  64,  52})
#define UC_BOX_PASS_SMINUS ((mp_box_t){256, 139, 64,  52})
#define UC_BOX_PASS_SPLUS  ((mp_box_t){380, 139, 64,  52})
#define UC_BOX_PASS_BLANK  ((mp_box_t){260, 211, 184, 52})
#define UC_BOX_PASS_CAT    ((mp_box_t){260, 283, 184, 52})
#define UC_BOX_PASS_START  ((mp_box_t){32,  370, 416, 70})

#define UC_BOX_EN_ROOM(i)  ((mp_box_t){24,  (int16_t)(88 + (int)(i) * 84), 432, 74})
#define UC_BOX_EN_CTA      ((mp_box_t){32,  370, 416, 70})

#define UC_BOX_WEB_QR      ((mp_box_t){140, 56,  200, 200})
#define UC_BOX_WEB_QRTAG   ((mp_box_t){302, 266, 142, 34})
#define UC_BOX_WEB_START   ((mp_box_t){32,  370, 416, 70})

#define UC_BOX_DOSSIER     ((mp_box_t){44,  90,  392, 256})
#define UC_BOX_REVEAL_NEXT ((mp_box_t){40,  366, 400, 64})

#define UC_BOX_SPEAK_RING  ((mp_box_t){120, 76,  240, 240})
#define UC_BOX_SPEAK_NEXT  ((mp_box_t){24,  368, 208, 68})
#define UC_BOX_SPEAK_VOTE  ((mp_box_t){248, 368, 208, 68})

#define UC_BOX_SEAT(i)     ((mp_box_t){(int16_t)(24 + ((int)(i) % 2) * 224), \
                                       (int16_t)(98 + ((int)(i) / 2) * 64), 208, 56})
#define UC_BOX_VOTE_TALLY  ((mp_box_t){40,  372, 400, 64})

#define UC_BOX_RES_HOME    ((mp_box_t){24,  370, 208, 66})
#define UC_BOX_RES_AGAIN   ((mp_box_t){248, 370, 208, 66})
#define UC_BOX_RES_SINGLE  ((mp_box_t){40,  370, 400, 66})

_Static_assert(sizeof(uc_state_t) <= MP_APP_STATE_ARENA_BYTES, "undercover fits 64 KiB arena");

unsigned uc_words_count(void);
const uc_word_pair_t *uc_words_get(unsigned idx);
const char *uc_cat_name(uint8_t cat, bool en);

void uc_game_reset(uc_game_t *g, uint32_t seed);
int uc_game_add_player(uc_game_t *g, const char *nick, const uint8_t mac[6], bool is_local);
bool uc_game_start(uc_game_t *g, uint8_t spy_count, bool blank_on, uint8_t cat, uint8_t speak_sec);
void uc_game_begin_speak(uc_game_t *g, uint8_t speak_sec);
void uc_game_next_speaker(uc_game_t *g, uint8_t speak_sec);
void uc_game_begin_vote(uc_game_t *g);
bool uc_game_cast_vote(uc_game_t *g, uint8_t voter, uint8_t target);
bool uc_game_all_voted(const uc_game_t *g);
/* Tallies votes, eliminates or enters tiebreak, updates winner. Returns true if finished/eliminated. */
bool uc_game_tally(uc_game_t *g, uint8_t speak_sec);
uint8_t uc_game_check_winner(const uc_game_t *g);
uint16_t uc_game_alive_mask(const uc_game_t *g);
uint16_t uc_game_voted_mask(const uc_game_t *g);

void uc_espnow_on_rx(const mp_espnow_rx_t *msg, void *user_ctx);
void uc_espnow_host_beacon(uc_state_t *st);
void uc_espnow_host_broadcast_state(uc_state_t *st);
void uc_espnow_host_send_words(uc_state_t *st, bool en);
void uc_espnow_host_send_result(uc_state_t *st, bool en);
void uc_espnow_client_join(uc_state_t *st, uint8_t room_idx);
void uc_espnow_client_vote(uc_state_t *st, uint8_t target);

bool uc_web_start(uc_state_t *st, bool hotspot, bool en);
void uc_web_stop(uc_state_t *st);
void uc_web_sync(uc_state_t *st, bool en);
bool uc_web_consume(uc_state_t *st, bool en);

void uc_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb);
bool uc_mcp(mp_ctx_t *ctx, void *state, const char *action, int32_t p1,
            const char *p2, char *reply, size_t cap);
