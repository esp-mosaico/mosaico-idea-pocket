// SPDX-License-Identifier: Apache-2.0
#include "app_private.h"
#include "mp_audio.h"
#include "mp_bg.h"
#include "mp_netease_net.h"
#include "mp_radio_net.h"
#include "mp_shell.h"
#include "mp_storage_nand.h"
#include "mp_store.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static bool fb_has_nonblack_in(const uint16_t *px, int x0, int y0, int x1, int y1)
{
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            if (px[y * MP_LCD_W + x] != MP_C_BG) return true;
        }
    }
    return false;
}

int main(void)
{
    /* URL SSRF filter */
    assert(mp_radio_url_allowed("https://stream.example.com/live.mp3"));
    assert(mp_radio_url_allowed("http://icecast.example.org:8000/radio"));
    assert(!mp_radio_url_allowed("http://localhost/a.mp3"));
    assert(!mp_radio_url_allowed("http://127.0.0.1/a.mp3"));
    assert(!mp_radio_url_allowed("http://10.0.0.5/a.mp3"));
    assert(!mp_radio_url_allowed("http://192.168.1.1/a.mp3"));
    assert(!mp_radio_url_allowed("http://172.16.0.1/a.mp3"));
    assert(!mp_radio_url_allowed("http://[::1]/a.mp3"));
    assert(!mp_radio_url_allowed("http://box.local/a.mp3"));
    assert(!mp_radio_url_allowed("file:///etc/passwd"));
    assert(!mp_radio_url_allowed("ftp://example.com/a.mp3"));

    /* ID3v2 header skipper */
    const uint8_t id3[12] = {'I','D','3', 3, 0, 0, 0, 0, 0, 2, 0xFF, 0xFB};
    assert(mp_radio_skip_id3v2(id3, sizeof(id3)) == 12u);
    const uint8_t raw_mp3[4] = {0xFF, 0xFB, 0x90, 0x00};
    assert(mp_radio_skip_id3v2(raw_mp3, sizeof(raw_mp3)) == 0u);

    /* Radio Browser JSON parser: drops private URLs, non-MP3, empty names, HLS */
    const char *sample =
        "["
        "{\"name\":\"LoFi FM\",\"url_resolved\":\"https://lofi.example.com/a.mp3\",\"codec\":\"MP3\",\"bitrate\":128,\"state\":\"Shanghai\"},"
        "{\"name\":\"Bad Local\",\"url_resolved\":\"http://192.168.1.2/x.mp3\",\"codec\":\"MP3\",\"bitrate\":128},"
        "{\"name\":\"AAC Only\",\"url_resolved\":\"https://aac.example.com/x.aac\",\"codec\":\"AAC\",\"bitrate\":64},"
        "{\"name\":\"HLS Stream\",\"url_resolved\":\"https://hls.example.com/x.m3u8\",\"codec\":\"MP3\",\"bitrate\":128,\"hls\":1},"
        "{\"name\":\"Jazz 24\",\"url_resolved\":\"http://jazz.example.org/stream\",\"codec\":\"mp3\",\"bitrate\":96,\"state\":\"\"}"
        "]";
    mp_radio_station_t out[8];
    size_t n = mp_radio_parse_catalog(sample, strlen(sample), out, 8u);
    assert(n == 2u);
    assert(strcmp(out[0].name, "LoFi FM") == 0 && out[0].bitrate == 128u);
    assert(strcmp(out[1].name, "Jazz 24") == 0 && out[1].bitrate == 96u);

    /* Content-Type filter & curated fallback catalog */
    assert(mp_radio_content_type_supported(NULL));
    assert(mp_radio_content_type_supported(""));
    assert(mp_radio_content_type_supported("audio/mpeg"));
    assert(mp_radio_content_type_supported("audio/mpeg; charset=utf-8"));
    assert(mp_radio_content_type_supported("application/octet-stream"));
    assert(!mp_radio_content_type_supported("text/html; charset=utf-8"));
    assert(!mp_radio_content_type_supported("audio/aacp"));
    assert(!mp_radio_content_type_supported("application/vnd.apple.mpegurl"));
    for (uint8_t c = 0u; c < MP_RADIO_CAT_COUNT; ++c) {
        mp_radio_station_t fb[8];
        size_t fn = mp_radio_fill_fallback(c, fb, 8u);
        assert(fn >= 3u);
        for (size_t i = 0u; i < fn; ++i) {
            assert(fb[i].name[0] != '\0' && mp_radio_url_allowed(fb[i].url));
        }
    }

    /* Dead-station auto-skip candidate builder: wraps around, dedupes, preserves Favorites */
    {
        mp_radio_station_t cat[4] = {0};
        snprintf(cat[0].name, sizeof(cat[0].name), "S0");
        snprintf(cat[0].url,  sizeof(cat[0].url),  "http://s0.example.com/a.mp3");
        snprintf(cat[1].name, sizeof(cat[1].name), "S1");
        snprintf(cat[1].url,  sizeof(cat[1].url),  "http://s1.example.com/a.mp3");
        snprintf(cat[2].name, sizeof(cat[2].name), "S1Dup");
        snprintf(cat[2].url,  sizeof(cat[2].url),  "http://s1.example.com/a.mp3");
        snprintf(cat[3].name, sizeof(cat[3].name), "S3");
        snprintf(cat[3].url,  sizeof(cat[3].url),  "http://s3.example.com/a.mp3");
        mp_radio_station_t cands[3];
        size_t cn = mp_radio_build_candidates(&cat[0], cat, 4u, cands, 3u);
        assert(cn == 3u);
        assert(strcmp(cands[0].url, cat[0].url) == 0);
        assert(strcmp(cands[1].url, cat[1].url) == 0);
        assert(strcmp(cands[2].url, cat[3].url) == 0); /* skipped dup cat[2] */
        /* Wrap-around from last element */
        cn = mp_radio_build_candidates(&cat[3], cat, 4u, cands, 3u);
        assert(cn == 3u && strcmp(cands[0].url, cat[3].url) == 0 &&
               strcmp(cands[1].url, cat[0].url) == 0 && strcmp(cands[2].url, cat[1].url) == 0);
        /* Favorite not in catalog never jumps to unrelated catalog stations */
        mp_radio_station_t fav = {0};
        snprintf(fav.name, sizeof(fav.name), "MyFav");
        snprintf(fav.url, sizeof(fav.url), "https://fav.example.com/live.mp3");
        cn = mp_radio_build_candidates(&fav, cat, 4u, cands, 3u);
        assert(cn == 1u && strcmp(cands[0].url, fav.url) == 0);
    }

    /* Streaming PCM ring + resampler + underrun fade + cross-stop ownership safety */
    mp_audio_t au;
    mp_audio_init(&au);
    mp_netease_net_init(&au);
    mp_radio_net_init(&au);
    assert(mp_audio_stream_open(&au, 4096u, 640u));
    /* Neither NetEase nor Radio owns this stream; stopping either must NOT close it! */
    mp_netease_net_stop_play();
    mp_radio_net_stop_play();
    int16_t src48[480 * 2]; /* 10 ms stereo 48 kHz -> ~160 samples mono 16 kHz */
    for (int i = 0; i < 480; ++i) { src48[i * 2] = 10000; src48[i * 2 + 1] = 10000; }
    for (int k = 0; k < 5; ++k) {
        assert(mp_audio_stream_write_resample(&au, src48, 480u, 48000u, 2u) == 480u);
    }
    assert(mp_audio_stream_buffered(&au) >= 640u);
    int16_t frame[MP_AUDIO_FRAME_SAMPLES];
    assert(mp_audio_render_frame(&au, frame, 1.0f));
    assert(mp_audio_stream_is_playing(&au));
    mp_audio_stream_set_paused(&au, true);
    assert(!mp_audio_stream_is_playing(&au));
    mp_audio_stream_close(&au);
    mp_radio_net_stop();
    mp_netease_net_stop();
    mp_audio_deinit(&au);

    /* Mutual exclusion between noise and radio in mp_bg */
    mp_bg_t bg;
    mp_bg_init(&bg);
    mp_bg_noise_start(&bg, 15u);
    assert(bg.noise_playing);
    mp_bg_radio_set(&bg, true, false, "LoFi FM");
    assert(bg.radio_playing && !bg.noise_playing && bg.noise_paused);
    mp_bg_noise_toggle(&bg);
    assert(bg.noise_playing && !bg.radio_playing && bg.radio_paused && bg.radio_cmd == 2u);
    mp_bg_radio_stop(&bg);
    assert(!bg.radio_playing && !bg.radio_paused);

    /* Shell + alias + offline fetch + favorites */
    char tmpl[] = "/tmp/mp_radio_test_XXXXXX";
    char *root = mkdtemp(tmpl);
    assert(root != NULL);
    mp_storage_set_host_root(root);
    assert(mp_storage_init());

    mp_store_t st;
    mp_store_defaults(&st);
    mp_shell_t *sh = calloc(1, sizeof(*sh));
    assert(sh && mp_shell_init(sh, &st, NULL));
    mp_app_id_t id = MP_APP_NONE;
    assert(mp_app_resolve_alias("城市电台", &id, NULL) && id == MP_ID_RADIO);
    assert(mp_app_resolve_alias("收音机", &id, NULL) && id == MP_ID_RADIO);

    mp_shell_open_app(sh, MP_ID_RADIO, 0);
    radio_state_t *rs = (radio_state_t *)sh->app_arena;
    assert(rs->assets.bg_rgb565 != NULL && rs->assets.knob_raw != NULL);
    assert(rs->assets.knob_rgb565 != NULL && rs->assets.knob_alpha != NULL);

    /* Direct PSRAM asset lifecycle ensure/release test */
    radio_assets_t tmp_assets = {0};
    assert(radio_assets_ensure(&tmp_assets));
    assert(tmp_assets.bg_rgb565 != NULL && tmp_assets.knob_raw != NULL);
    assert(tmp_assets.knob_rgb565 != NULL && tmp_assets.knob_alpha != NULL);
    assert(radio_assets_ensure(&tmp_assets));
    radio_assets_release(&tmp_assets);
    assert(tmp_assets.bg_rgb565 == NULL && tmp_assets.knob_raw == NULL);
    assert(tmp_assets.knob_rgb565 == NULL && tmp_assets.knob_alpha == NULL);
    assert(rs->snap.cat_state == MP_RADIO_CAT_OFFLINE || rs->snap.cat_state == MP_RADIO_CAT_IDLE);
    assert(radio_fav_toggle(rs->favs, &rs->fav_count, &out[0]) && rs->fav_count == 1u);
    assert(!radio_fav_toggle(rs->favs, &rs->fav_count, &out[0]) && rs->fav_count == 0u);

    /* Interaction test 1: Piano-key press/cancel + vintage dial drag + knurled knob drag + spring settle */
    for (int i = 0; i < 6; ++i) {
        mp_radio_station_t s = {.bitrate = (uint16_t)(96 + i * 16)};
        snprintf(s.name, sizeof(s.name), "Test FM %d", i + 1);
        snprintf(s.url, sizeof(s.url), "https://radio.example.com/ch%d.mp3", i + 1);
        snprintf(s.city, sizeof(s.city), "Shanghai");
        assert(radio_fav_toggle(rs->favs, &rs->fav_count, &s));
    }
    rs->list_sub = 1u;
    rs->selected_idx = 0;
    rs->dial_pos = 0.0f;

    /* Tactile orange Play button press & drag-out cancel */
    mp_input_evt_t ev = {.type = MP_INP_DOWN, .x = 240, .y = 440, .now_ms = 100u};
    mp_app_radio.on_input(&sh->ctx, rs, &ev);
    assert(rs->pressed_id == RAD_HIT_PLAY);
    ev = (mp_input_evt_t){.type = MP_INP_MOVE, .x = 10, .y = 10, .now_ms = 116u};
    mp_app_radio.on_input(&sh->ctx, rs, &ev);
    assert(rs->pressed_id == RAD_HIT_NONE);
    ev = (mp_input_evt_t){.type = MP_INP_CANCEL, .x = 10, .y = 10, .now_ms = 132u};
    mp_app_radio.on_input(&sh->ctx, rs, &ev);
    assert(rs->pressed_id == RAD_HIT_NONE);

    /* Circular Next / Prev press highlight + cancel */
    ev = (mp_input_evt_t){.type = MP_INP_DOWN, .x = 309, .y = 440, .now_ms = 140u};
    mp_app_radio.on_input(&sh->ctx, rs, &ev);
    assert(rs->pressed_id == RAD_HIT_NEXT);
    ev = (mp_input_evt_t){.type = MP_INP_CANCEL, .x = 309, .y = 440, .now_ms = 156u};
    mp_app_radio.on_input(&sh->ctx, rs, &ev);
    assert(rs->pressed_id == RAD_HIT_NONE);
    ev = (mp_input_evt_t){.type = MP_INP_DOWN, .x = 171, .y = 440, .now_ms = 160u};
    mp_app_radio.on_input(&sh->ctx, rs, &ev);
    assert(rs->pressed_id == RAD_HIT_PREV);
    ev = (mp_input_evt_t){.type = MP_INP_CANCEL, .x = 171, .y = 440, .now_ms = 168u};
    mp_app_radio.on_input(&sh->ctx, rs, &ev);
    assert(rs->pressed_id == RAD_HIT_NONE);

    /* Backlit ivory dial drag left by 100px advances >=2 stations and spring-lerps on release */
    ev = (mp_input_evt_t){.type = MP_INP_DOWN, .x = 280, .y = 135, .now_ms = 200u};
    mp_app_radio.on_input(&sh->ctx, rs, &ev);
    assert(rs->dragging && rs->drag_source == 1u);
    ev = (mp_input_evt_t){.type = MP_INP_MOVE, .x = 180, .y = 135, .now_ms = 220u};
    mp_app_radio.on_input(&sh->ctx, rs, &ev);
    assert(rs->dial_moved && rs->dial_pos > 1.5f && rs->selected_idx >= 2);
    ev = (mp_input_evt_t){.type = MP_INP_UP, .x = 180, .y = 135, .now_ms = 240u};
    mp_app_radio.on_input(&sh->ctx, rs, &ev);
    assert(!rs->dragging && rs->drag_source == 0u);
    for (int t = 0; t < 20; ++t) {
        sh->ctx.now_ms += 20u;
        mp_app_radio.on_tick(&sh->ctx, rs, 20u);
    }
    assert(rad_fabsf(rs->dial_pos - (float)rs->selected_idx) < 0.05f);

    /* Studio-lit rotary tuning wheel clockwise rotary drag advances stations */
    int before_knob = rs->selected_idx;
    ev = (mp_input_evt_t){.type = MP_INP_DOWN, .x = RAD_KNOB_CX, .y = RAD_KNOB_CY - 40, .now_ms = 650u};
    mp_app_radio.on_input(&sh->ctx, rs, &ev);
    assert(rs->dragging && rs->drag_source == 2u);
    ev = (mp_input_evt_t){.type = MP_INP_MOVE, .x = RAD_KNOB_CX + 40, .y = RAD_KNOB_CY, .now_ms = 670u};
    mp_app_radio.on_input(&sh->ctx, rs, &ev);
    assert(rs->dial_moved && rs->selected_idx > before_knob);
    ev = (mp_input_evt_t){.type = MP_INP_UP, .x = RAD_KNOB_CX + 40, .y = RAD_KNOB_CY, .now_ms = 690u};
    mp_app_radio.on_input(&sh->ctx, rs, &ev);
    assert(!rs->dragging && rs->drag_source == 0u);

    /* Wheel upper/lower half tap steps -1 / +1 */
    int before_ktap = rs->selected_idx;
    ev = (mp_input_evt_t){.type = MP_INP_TAP, .x = RAD_KNOB_CX, .y = RAD_KNOB_CY - 28, .now_ms = 710u};
    mp_app_radio.on_input(&sh->ctx, rs, &ev);
    assert(rs->selected_idx == before_ktap - 1);
    ev = (mp_input_evt_t){.type = MP_INP_TAP, .x = RAD_KNOB_CX, .y = RAD_KNOB_CY + 28, .now_ms = 720u};
    mp_app_radio.on_input(&sh->ctx, rs, &ev);
    assert(rs->selected_idx == before_ktap);

    /* Dial left/right half tap steps -1 / +1 */
    int before_tap = rs->selected_idx;
    ev = (mp_input_evt_t){.type = MP_INP_TAP, .x = 100, .y = 135, .now_ms = 730u};
    mp_app_radio.on_input(&sh->ctx, rs, &ev);
    assert(rs->selected_idx == before_tap - 1);
    ev = (mp_input_evt_t){.type = MP_INP_TAP, .x = 300, .y = 135, .now_ms = 750u};
    mp_app_radio.on_input(&sh->ctx, rs, &ev);
    assert(rs->selected_idx == before_tap);

    /* Heart favorite button tap at (434, 34) toggles favorite */
    uint8_t fav_before = rs->fav_count;
    ev = (mp_input_evt_t){.type = MP_INP_TAP, .x = 434, .y = 34, .now_ms = 760u};
    mp_app_radio.on_input(&sh->ctx, rs, &ev);
    assert(rs->fav_count == fav_before - 1u);
    assert(radio_fav_toggle(rs->favs, &rs->fav_count, &out[0]) && rs->fav_count == fav_before);

    /* Interaction + Render test 2: Render all 3 tabs + kinetic list scroll */
    uint16_t *fb_px = calloc(MP_LCD_W * MP_LCD_H, sizeof(uint16_t));
    assert(fb_px != NULL);
    mp_canvas_t fb;
    mp_canvas_init(&fb, fb_px, MP_LCD_W, MP_LCD_H);

    rs->tab = RADIO_TAB_TUNER;
    rs->snap.play_state = MP_RADIO_PLAYING;
    rs->snap.vu_level = 9000u;
    rs->vu_smooth = 0.72f;
    snprintf(rs->snap.playing_url, sizeof(rs->snap.playing_url), "%s", rs->favs[rs->selected_idx].url);
    radio_render(&sh->ctx, rs, &fb);
    assert(fb_has_nonblack_in(fb_px, 52, 103, 424, 167));
    assert(fb_has_nonblack_in(fb_px, 36, 188, 444, 238));
    assert(fb_has_nonblack_in(fb_px, 60, 246, 210, 386));
    assert(fb_has_nonblack_in(fb_px, 310, 248, 446, 384));
    assert(fb_has_nonblack_in(fb_px, 28, 412, 452, 468));

    /* Verify luminous ivory glass pixel and orange play button pixel */
    uint32_t dial_px = mp_rgb888_from_565(fb_px[150 * MP_LCD_W + 260]);
    assert(((dial_px >> 16) & 0xFFu) > 180u && ((dial_px >> 8) & 0xFFu) > 160u);
    uint32_t play_px = mp_rgb888_from_565(fb_px[440 * MP_LCD_W + 224]);
    assert(((play_px >> 16) & 0xFFu) > 180u && (play_px & 0xFFu) < 60u);

    /* Switch to List tab via List pill (x=70, y=440), test kinetic scroll + render */
    ev = (mp_input_evt_t){.type = MP_INP_TAP, .x = 70, .y = 440, .now_ms = 800u};
    mp_app_radio.on_input(&sh->ctx, rs, &ev);
    assert(rs->tab == RADIO_TAB_LIST);
    rs->list_scroll = 0;
    ev = (mp_input_evt_t){.type = MP_INP_DOWN, .x = 240, .y = 300, .now_ms = 820u};
    mp_app_radio.on_input(&sh->ctx, rs, &ev);
    ev = (mp_input_evt_t){.type = MP_INP_MOVE, .x = 240, .y = 220, .now_ms = 850u};
    mp_app_radio.on_input(&sh->ctx, rs, &ev);
    ev = (mp_input_evt_t){.type = MP_INP_UP, .x = 240, .y = 220, .now_ms = 860u};
    mp_app_radio.on_input(&sh->ctx, rs, &ev);
    assert(rs->list_scroll > 0);
    int16_t scroll_at_release = rs->list_scroll;
    sh->ctx.now_ms = 880u;
    mp_app_radio.on_tick(&sh->ctx, rs, 20u);
    assert(rs->list_scroll >= scroll_at_release);
    radio_render(&sh->ctx, rs, &fb);
    assert(fb_has_nonblack_in(fb_px, 20, 58, 458, 420));

    /* Back to tuner, then City tab render via Band pill (x=410, y=440) */
    assert(mp_app_radio.on_back(&sh->ctx, rs) && rs->tab == RADIO_TAB_TUNER);
    ev = (mp_input_evt_t){.type = MP_INP_TAP, .x = 410, .y = 440, .now_ms = 920u};
    mp_app_radio.on_input(&sh->ctx, rs, &ev);
    assert(rs->tab == RADIO_TAB_CITY);
    radio_render(&sh->ctx, rs, &fb);
    assert(fb_has_nonblack_in(fb_px, 21, 94, 459, 398));

    /* radio_exit frees PSRAM assets cleanly; render_tuner lazily re-ensures them */
    assert(mp_app_radio.on_exit != NULL);
    mp_app_radio.on_exit(&sh->ctx, rs);
    assert(rs->assets.bg_rgb565 == NULL && rs->assets.knob_raw == NULL);
    assert(rs->assets.knob_rgb565 == NULL && rs->assets.knob_alpha == NULL);
    rs->tab = RADIO_TAB_TUNER;
    radio_render(&sh->ctx, rs, &fb);
    assert(rs->assets.bg_rgb565 != NULL && rs->assets.knob_raw != NULL);

    free(fb_px);
    mp_shell_deinit(sh);
    free(sh);
    mp_storage_deinit();
    printf("test_radio PASS\n");
    return 0;
}
