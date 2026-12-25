// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "mp_components.h"
#include "mp_netease_net.h"
#include "mp_theme.h"
#include "vinyl_assets.h"

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NCM_QR_MAX_SIZE   185
#define NCM_QR_STRIDE     ((NCM_QR_MAX_SIZE + 7) / 8)

/* NetEase crimson + Vibe obsidian + Mosaico #FF4C01 turntable tokens */
#define NCM_C_RED         mp_rgb565(0xDC2626u)
#define NCM_C_RED_ACT     mp_rgb565(0xEF4444u)
#define NCM_C_RED_DARK    mp_rgb565(0x991B1Bu)
#define NCM_C_RED_LO      mp_rgb565(0x280D0Fu)
#define NCM_C_RED_LO_HI   mp_rgb565(0x3E1518u)
#define NCM_C_WARM_LYRIC  mp_rgb565(0xFF6B57u)
#define NCM_C_AMBER       mp_rgb565(0xE8B968u)
#define NCM_C_AMBER_LO    mp_rgb565(0x2B2214u)

#define NCM_C_VIBE_BG     mp_rgb565(0x090A0Bu)
#define NCM_C_VIBE_CARD   mp_rgb565(0x191B1Du)
#define NCM_C_VIBE_HI     mp_rgb565(0x2D3136u)
#define NCM_C_VIBE_LINE   mp_rgb565(0x3D4145u)
#define NCM_C_TEXT        mp_rgb565(0xF3F4F2u)
#define NCM_C_VIBE_SUB    mp_rgb565(0xB2B7BAu)
#define NCM_C_VIBE_DIM    mp_rgb565(0x5C6166u)

/* Shared 480x480 R60 layout geometry (1:1 bt-speaker turntable standard) */
enum {
    NCM_HDR_H          = 54,
    NCM_PLAYER_HDR_H   = 64,
    NCM_STAGE_Y0       = 64,
    NCM_STAGE_Y1       = 294,
    NCM_VINYL_CX       = 240,
    NCM_VINYL_CY       = 184,
    NCM_VINYL_R        = NCM_ASSET_VINYL_R_OUTER,
    NCM_LABEL_R        = NCM_ASSET_VINYL_R_LABEL,
    NCM_COVER_R        = 64,
    NCM_CHIP_Y         = 254,
    NCM_CHIP_H         = 34,
    NCM_CHIP_R         = 17,
    NCM_CHIP_LX        = 16,
    NCM_CHIP_RX        = 346,
    NCM_CHIP_W         = 118,
    NCM_META_Y0        = 294,
    NCM_META_Y1        = 354,
    NCM_TITLE_Y        = 298,
    NCM_SUB_Y          = 330,
    NCM_META_MAX_W     = 408,
    NCM_VRAIL_Y0       = 354,
    NCM_VRAIL_Y1       = 404,
    NCM_VRAIL_LEFT_X   = 34,
    NCM_VRAIL_RIGHT_X  = 446,
    NCM_VRAIL_TRACK_X0 = 34,
    NCM_VRAIL_TRACK_X1 = 446,
    NCM_VRAIL_TRACK_CY = 376,
    NCM_TRANS_Y0       = 404,
    NCM_TRANS_CY       = 432,
    NCM_LIST_VP_Y      = 56,
    NCM_LIST_VP_H      = 402,
    NCM_LIST_CONTENT_Y = 64,
    NCM_PL_FM_H        = 84,
    NCM_PL_START_Y     = 96,
    NCM_PL_ROW_H       = 74,
    NCM_PL_PITCH       = 82,
    NCM_TR_ROW_H       = 72,
    NCM_TR_PITCH       = 80,
};

#define NCM_ARM_PIVOT_X 398.0f
#define NCM_ARM_PIVOT_Y 86.0f
#define NCM_ARM_SCALE   0.74f

static inline float ncm_fabsf(float x)
{
    return (x < 0.0f) ? -x : x;
}

static inline int32_t ncm_iroundf(float x)
{
    return (x >= 0.0f) ? (int32_t)(x + 0.5f) : (int32_t)(x - 0.5f);
}

typedef enum {
    NCM_TAB_PLAYER = 0,
    NCM_TAB_LIST,
    NCM_TAB_LOGIN,
} ncm_tab_t;

typedef enum {
    NCM_HIT_NONE          = -1,
    NCM_HIT_BACK          = 0,
    NCM_HIT_HDR_PILL,
    NCM_HIT_HDR_RIGHT,
    NCM_HIT_VOL_BTN,
    NCM_HIT_STAGE,
    NCM_HIT_LIKE,
    NCM_HIT_CHIP_L,
    NCM_HIT_CHIP_R,
    NCM_HIT_RAIL,
    NCM_HIT_FM_BTN,
    NCM_HIT_PREV,
    NCM_HIT_PLAY,
    NCM_HIT_NEXT,
    NCM_HIT_LIST_BTN,
    NCM_HIT_FM_BANNER,
    NCM_HIT_LOGIN_REFRESH,
    NCM_HIT_LOGIN_FM,
    NCM_HIT_LOGIN_LISTS,
    NCM_HIT_LOGIN_LOGOUT,
    NCM_HIT_LIST_ROW_BASE = 100,
} ncm_hit_t;

typedef struct {
    ncm_tab_t tab;
    bool list_tracks;       /* false=playlists, true=tracks inside active_playlist */
    bool lists_requested;   /* true once auto-refresh triggered while online */
    bool full_lyrics;       /* true=3-line synced lyrics stage, false=vinyl turntable */
    bool auto_play_on_load; /* true when waiting for chart track load to auto-play */
    bool vol_mode;          /* true=dual rail shows interactive volume slider */
    bool vol_dragging;      /* true while dragging horizontal volume slider */
    bool dragging;
    bool moved;
    bool drag_scrolled;
    uint8_t last_haptic_vol;
    int16_t pressed_id;
    int16_t press_start_id;
    uint32_t vol_until_ms;
    float disc_rad;         /* vinyl rotation angle in radians */
    float disc_omega;       /* angular velocity (rad/s) for spin-up/down inertia */
    float arm_t;            /* 0.0=parked, 1.0=tracking on vinyl groove */
    float swipe_dx;         /* horizontal spring offset on turntable swipe */
    int16_t scroll_y;
    int16_t drag_sy;
    int16_t drag_sx;
    int16_t drag_base;
    mp_scroll_t scroll_motion;
    ncm_vinyl_assets_t assets;
    mp_ncm_snapshot_t snap;
    mp_ncm_playlist_t playlists[MP_NCM_MAX_PLAYLISTS];
    uint8_t playlist_count;
    mp_ncm_track_t tracks[MP_NCM_MAX_TRACKS];
    uint8_t track_count;
    uint32_t cover_gen_drawn;
    int cover_w;
    int cover_h;
    uint16_t *cover_px;
    uint32_t qr_seq_drawn;
    int qr_size;
    uint8_t qr_bits[NCM_QR_MAX_SIZE * NCM_QR_STRIDE];
} ncm_state_t;

_Static_assert(sizeof(ncm_state_t) <= MP_APP_STATE_ARENA_BYTES, "netease fits 64 KiB arena");

static const mp_box_t k_ncm_stage         = {26, 76, 428, 168};
static const mp_box_t k_ncm_like          = {416, 284, 56, 44};
static const mp_box_t k_ncm_chip_l        = {NCM_CHIP_LX, NCM_CHIP_Y - 4, NCM_CHIP_W + 4, NCM_CHIP_H + 8};
static const mp_box_t k_ncm_chip_r        = {NCM_CHIP_RX - 4, NCM_CHIP_Y - 4, NCM_CHIP_W + 4, NCM_CHIP_H + 8};
static const mp_box_t k_ncm_login_refresh = {104, 368, 272, 60};
static const mp_box_t k_ncm_login_fm      = {24, 224, 208, 68};
static const mp_box_t k_ncm_login_lists   = {248, 224, 208, 68};
static const mp_box_t k_ncm_login_logout  = {24, 314, 432, 58};

void ncm_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb);
bool ncm_mcp(mp_ctx_t *ctx, void *state, const char *action, int32_t p1,
             const char *p2, char *reply, size_t cap);
void ncm_service_sync_bg(mp_ctx_t *ctx);

#ifdef __cplusplus
}
#endif
