// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "mp_audio.h"
#include "mp_netease_parse.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    MP_NCM_IDLE = 0,
    MP_NCM_BUFFERING,
    MP_NCM_PLAYING,
    MP_NCM_PAUSED,
    MP_NCM_ERR,
} mp_ncm_play_state_t;

typedef enum {
    MP_NCM_QR_NONE = 0,
    MP_NCM_QR_LOADING,
    MP_NCM_QR_WAIT_SCAN,
    MP_NCM_QR_WAIT_CONFIRM,
    MP_NCM_QR_VERIFY,
    MP_NCM_QR_EXPIRED,
    MP_NCM_QR_SUCCESS,
    MP_NCM_QR_ERROR,
} mp_ncm_qr_state_t;

typedef struct {
    mp_ncm_play_state_t play_state;
    mp_ncm_qr_state_t qr_state;
    bool logged_in;
    bool loading_lists;
    bool loading_tracks;
    bool is_fm;
    bool is_trial;
    bool liked;
    uint32_t qr_seq;
    uint32_t cover_gen;
    uint32_t pos_ms;
    uint32_t duration_ms;
    uint16_t vu_level;
    int16_t active_playlist;
    int16_t active_track;
    uint8_t playlist_count;
    uint8_t track_count;
    char nickname[MP_NCM_NICK_CAP];
    char source_name[48];
    char title[MP_NCM_TITLE_CAP];
    char artist[MP_NCM_ARTIST_CAP];
    char lyric_prev[MP_NCM_LYRIC_CAP];
    char lyric_cur[MP_NCM_LYRIC_CAP];
    char lyric_next[MP_NCM_LYRIC_CAP];
    char status_msg[64];
    char qr_url[144];
    char qr_hint[MP_NCM_NICK_CAP];
} mp_ncm_snapshot_t;

void mp_netease_net_init(mp_audio_t *audio);
void mp_netease_net_stop(void);
void mp_netease_net_set_online(bool online);

void mp_netease_net_snapshot(mp_ncm_snapshot_t *out);
bool mp_netease_net_copy_cover(uint16_t *dst_px, size_t max_pix, int *out_w, int *out_h, uint32_t *out_gen);
size_t mp_netease_net_get_playlists(mp_ncm_playlist_t *out, size_t max_out);
size_t mp_netease_net_get_tracks(mp_ncm_track_t *out, size_t max_out);

/* QR login lifecycle (3-tier EAPI/WEAPI/direct unikey + poll). */
void mp_netease_net_qr_start(void);
void mp_netease_net_qr_stop(void);
void mp_netease_net_logout(void);

/* Browse & playback controls (async worker on ESP32-S31). */
void mp_netease_net_refresh_playlists(void);
void mp_netease_net_select_playlist(int playlist_idx);
void mp_netease_net_play_track(int track_idx);
void mp_netease_net_play_fm(void);
void mp_netease_net_play_query(const char *query);
void mp_netease_net_next(void);
void mp_netease_net_prev(void);
void mp_netease_net_set_paused(bool paused);
void mp_netease_net_toggle_pause(void);
void mp_netease_net_stop_play(void);
void mp_netease_net_like_current(void);

#ifndef ESP_PLATFORM
void mp_netease_net_sim_set_login(bool logged_in, const char *nick);
void mp_netease_net_sim_set_qr(mp_ncm_qr_state_t st, const char *url, const char *hint);
void mp_netease_net_sim_set_tracks(const mp_ncm_track_t *tracks, size_t count, const char *src);
void mp_netease_net_sim_set_playing(const char *title, const char *artist, const char *lyric,
                                    uint32_t pos_ms, uint32_t dur_ms, bool paused);
void mp_netease_net_sim_set_cover(const uint16_t *px, int w, int h);
#endif

#ifdef __cplusplus
}
#endif
