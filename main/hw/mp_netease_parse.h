// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    MP_NCM_CHART_COUNT   = 6,
    MP_NCM_MAX_PLAYLISTS = 16,
    MP_NCM_MAX_TRACKS    = 32,
    MP_NCM_TITLE_CAP     = 64,
    MP_NCM_ARTIST_CAP    = 48,
    MP_NCM_COVER_URL_CAP = 144,
    MP_NCM_COVER_MAX_DIM = 160,
    MP_NCM_NICK_CAP      = 40,
    MP_NCM_LYRIC_CAP     = 96,
    MP_NCM_LRC_MAX_LINES = 256,
    MP_NCM_LRC_POOL_CAP  = 20480,
};

typedef struct {
    uint64_t id;
    uint16_t track_count;
    bool is_chart;
    char name[48];
} mp_ncm_playlist_t;

typedef struct {
    uint64_t id;
    uint32_t duration_ms;
    char title[MP_NCM_TITLE_CAP];
    char artist[MP_NCM_ARTIST_CAP];
    char cover_url[MP_NCM_COVER_URL_CAP];
} mp_ncm_track_t;

typedef struct {
    uint64_t start;
    uint64_t end;
    uint64_t size;
} mp_ncm_range_t;

typedef struct {
    uint32_t phase_fp;
    int16_t prev_raw;
    int16_t prev2_raw;
    int16_t prev_filt;
    uint8_t hist;
} mp_ncm_resampler_t;

typedef enum {
    MP_NCM_LRC_NONE = 0,
    MP_NCM_LRC_SYNCED,
    MP_NCM_LRC_INSTRUMENTAL,
} mp_ncm_lrc_kind_t;

typedef struct {
    uint32_t time_ms;
    uint16_t off;
    uint16_t len;
} mp_ncm_lrc_entry_t;

typedef struct {
    mp_ncm_lrc_kind_t kind;
    mp_ncm_lrc_entry_t *entries;
    size_t entry_cap;
    size_t entry_count;
    char *pool;
    size_t pool_cap;
    size_t pool_used;
} mp_ncm_lyrics_t;

/* Built-in public NetEase charts (playable without login, also kept after login). */
unsigned mp_ncm_chart_count(void);
void mp_ncm_chart_get(unsigned index, mp_ncm_playlist_t *out);

bool mp_ncm_extract_cookie_key(const char *header, const char *key, char *out, size_t cap);
bool mp_ncm_json_escape(const char *src, char *dst, size_t cap);
bool mp_ncm_validate_stream_url(const char *url, bool allow_ncm_http);
bool mp_ncm_normalize_cover_url(const char *raw, char *out, size_t cap);
size_t mp_ncm_id3v2_size(const uint8_t *buf, size_t len);
size_t mp_ncm_find_mp3_sync(const uint8_t *buf, size_t len, size_t start);
bool mp_ncm_parse_content_range(const char *header, mp_ncm_range_t *out);
bool mp_ncm_range_matches(mp_ncm_range_t r, uint64_t pos, uint64_t size, int64_t clen);

/* Zero-allocation JSON scanners for NetEase responses (no cJSON required). */
bool mp_ncm_parse_qr_unikey(const char *json, size_t len, char *key, size_t cap);
int  mp_ncm_parse_qr_poll(const char *json, size_t len, char *nick, size_t nick_cap);
bool mp_ncm_parse_account(const char *json, size_t len, char *nick, size_t cap, uint64_t *uid);
size_t mp_ncm_parse_playlists(const char *json, size_t len, mp_ncm_playlist_t *out, size_t max_out);
size_t mp_ncm_parse_tracks(const char *json, size_t len, mp_ncm_track_t *out, size_t max_tracks);
int  mp_ncm_parse_song_url(const char *json, size_t len, char *url, size_t cap,
                           bool *is_trial, uint32_t *duration_ms);
bool mp_ncm_parse_lyric(const char *json, size_t len, char *out, size_t cap, bool *instrumental);
bool mp_ncm_parse_lrclib(const char *json, size_t len, char *out, size_t cap, bool *instrumental);

/* Anti-aliased 3-tap lowpass + linear resampler to 16 kHz mono. */
size_t mp_ncm_resample_16k(mp_ncm_resampler_t *rs, const int16_t *src, size_t src_frames,
                           unsigned channels, uint32_t src_rate,
                           int16_t *dst, size_t dst_cap, size_t *consumed_frames);

/* Caller-owned LRC timeline store (PSRAM-backed on ESP32-S31). */
void mp_ncm_lyrics_init(mp_ncm_lyrics_t *lrc, mp_ncm_lrc_entry_t *entries, size_t entry_cap,
                        char *pool, size_t pool_cap);
void mp_ncm_lyrics_clear(mp_ncm_lyrics_t *lrc);
bool mp_ncm_lyrics_load(mp_ncm_lyrics_t *lrc, const char *text, size_t len);
bool mp_ncm_lyrics_window(const mp_ncm_lyrics_t *lrc, uint32_t pos_ms,
                          char *prev, size_t prev_cap,
                          char *cur, size_t cur_cap,
                          char *next, size_t next_cap);

#ifdef __cplusplus
}
#endif
