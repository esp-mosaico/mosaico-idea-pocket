// SPDX-License-Identifier: Apache-2.0
#include "mp_transfer_media.h"
#include "mp_hw_bridge.h"
#include "mp_jpeg_enc.h"
#include "mp_storage_nand.h"
#include "mp_transfer_ble.h"
#include "mp_transfer_http.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static uint8_t input[MP_MEDIA_AUDIO_BYTES];
static size_t pos, available;

static bool read_test(void *ctx, void *p, size_t n)
{
    (void)ctx;
    if (n > available - pos) return false;
    memcpy(p, input + pos, n);
    pos += n;
    return true;
}

static mp_import_result_t upload(bool photo, const void *src, size_t count, size_t size, char name[32])
{
    assert(count <= sizeof(input));
    if (count) memcpy(input, src, count);
    available = count;
    pos = 0;
    return mp_media_import(photo, size, NULL, read_test, name);
}

static void tap(mp_shell_t *sh, int x, int y)
{
    static uint32_t ms = 1000;
    mp_shell_pointer(sh, true, x, y, ms);
    mp_shell_pointer(sh, false, x, y, ms + 60);
    mp_shell_tick(sh, ms + 120, 40);
    ms += 500;
}

static void controls(mp_shell_t *sh)
{
    mp_transfer_status_t ts;
    mp_shell_open_app(sh, MP_APP_VAULT, 0);
    tap(sh, 405, 26);
    mp_hw_transfer_get_status(&ts);
    assert(!ts.http_running && !ts.ap_active);
    tap(sh, 384, 447); /* The old Share tab now selects Echo. */
    tap(sh, 334, 26);
    tap(sh, 240, 405); /* Outside the menu, must not play or open an empty slot. */
    assert(sh->view == MP_SHELL_APP && sh->active_app == MP_APP_VAULT);
    tap(sh, 334, 26);
    tap(sh, 320, 98);
    mp_hw_transfer_get_status(&ts);
    assert(!ts.http_running && !ts.ble_advertising);
    tap(sh, 240, 315);
    mp_hw_transfer_get_status(&ts);
    assert(ts.ap_active);
    tap(sh, 34, 25);
    mp_hw_transfer_get_status(&ts);
    assert(sh->active_app == MP_APP_VAULT && !ts.http_running && !ts.ap_active);
    tap(sh, 110, 447);
    tap(sh, 334, 26);
    tap(sh, 320, 98);
    mp_hw_transfer_get_status(&ts);
    assert(!ts.http_running && !ts.ble_advertising);
    tap(sh, 240, 315);
    mp_hw_transfer_get_status(&ts);
    assert(ts.ap_active && !ts.ap_connected && ts.http_running && ts.http_port == 80);
    assert(!strcmp(ts.qr_url, "WIFI:T:WPA;S:MosaicoCam-1234-ABCD;P:DemoPocket123456;;"));
    assert(!strstr(ts.wifi_url, ts.ap_pass) && !strchr(ts.wifi_url, '#'));
    uint8_t qr[152*19];
    assert(mp_hw_qr_render(ts.qr_url, 152, qr, 19));
    mp_transfer_http_sim_peer(true);
    mp_hw_transfer_get_status(&ts);
    assert(ts.ap_connected && !strcmp(ts.qr_url, "http://192.168.4.1/"));
    assert(mp_hw_qr_render(ts.qr_url, 152, qr, 19));
    tap(sh, 130, 68);
    mp_hw_transfer_get_status(&ts);
    assert(ts.ap_connected && ts.http_running && !ts.ble_advertising);
    mp_transfer_http_sim_peer(false);
    mp_hw_transfer_get_status(&ts);
    assert(!ts.ap_connected && !strncmp(ts.qr_url, "WIFI:", 5));
    tap(sh, 135, 368);
    mp_hw_transfer_get_status(&ts);
    assert(ts.http_running && !ts.ap_active && ts.http_port == 8088 && !ts.ap_pass[0]);
    const char *fragment = strchr(ts.qr_url, '#');
    assert(fragment && strlen(fragment+1) == 32 && !strncmp(ts.qr_url, ts.wifi_url, strlen(ts.wifi_url)));
    assert(mp_hw_qr_render(ts.qr_url, 152, qr, 19));
    tap(sh, 378, 72);
    mp_hw_transfer_get_status(&ts);
    assert(ts.ble_advertising && !ts.http_running && !ts.ap_active && !ts.qr_url[0]);
    tap(sh, 130, 72);
    mp_hw_transfer_get_status(&ts);
    assert(!ts.http_running && !ts.ble_advertising);
    assert(!sh->ctx.dispatch_app_mcp(&sh->ctx, "share", 0, "unsupported"));
    mp_hw_transfer_get_status(&ts);
    assert(!ts.http_running && !ts.ble_advertising);
    assert(sh->ctx.dispatch_app_mcp(&sh->ctx, "share", 0, "hotspot"));
    mp_hw_transfer_get_status(&ts);
    /* Remote MCP opens the transfer screen idle; radios require explicit on-device tap. */
    assert(!ts.ap_active && !ts.http_running && !ts.ble_advertising);
    assert(sh->ctx.dispatch_app_mcp(&sh->ctx, "next", 0, NULL));
    mp_hw_transfer_get_status(&ts);
    assert(!ts.http_running && !ts.ap_active);
    mp_shell_go_home(sh);
    mp_shell_open_app(sh, MP_APP_ECHO, 0);
    tap(sh, 64, 76);
    assert(sh->active_app == MP_APP_ECHO);
    uint32_t t = sh->ctx.now_ms + 600;
    mp_shell_pointer(sh, true, 240, 25, t);
    mp_shell_tick(sh, t + 600, 40);
    mp_shell_pointer(sh, false, 240, 25, t + 620);
    assert(sh->active_app == MP_APP_VAULT);
    mp_hw_transfer_get_status(&ts);
    assert(!ts.http_running && !ts.ble_advertising);
    /* Offline Wi-Fi: switching from Hotspot to Same Wi-Fi must keep Hotspot instead of hanging. */
    sh->sensors.wifi_online = false;
    sh->sensors.wifi_state = 0;
    mp_shell_open_app(sh, MP_APP_VAULT, 0);
    tap(sh, 334, 26);
    tap(sh, 320, 98);
    tap(sh, 240, 315);
    mp_hw_transfer_get_status(&ts);
    assert(ts.http_running && ts.ap_active);
    tap(sh, 135, 368);
    mp_hw_transfer_get_status(&ts);
    assert(ts.http_running && ts.ap_active);
    tap(sh, 34, 25);
    sh->sensors.wifi_online = true;
    sh->sensors.wifi_state = 2;
    mp_shell_go_home(sh);
}

static size_t shortcut_image(int w, int h)
{
    uint16_t *pixels = malloc(w * h * sizeof(*pixels));
    assert(pixels);
    for (int i = 0; i < w * h; ++i) pixels[i] = i < w * h / 2 ? 0xf800 : 0x07e0;
    pos = 0;
    available = mp_jpeg_encode_rgb565(pixels, w, h, false, 90, input, sizeof input);
    free(pixels);
    assert(available > 4);
    return available;
}

static void shortcut_imports(void)
{
    char name[32];
    assert(mp_media_import_jpeg(0, NULL, read_test, name) == MP_IMPORT_INVALID);
    assert(mp_media_import_jpeg(256 * 1024 + 1, NULL, read_test, name) == MP_IMPORT_INVALID);
    size_t n = shortcut_image(321, 64);
    assert(mp_media_import_jpeg(n, NULL, read_test, name) == MP_IMPORT_INVALID);
    n = shortcut_image(160, 320);
    assert(mp_media_import_jpeg(n + 10, NULL, read_test, name) == MP_IMPORT_INTERRUPTED);
    assert(mp_media_import_jpeg(n - 2, NULL, read_test, name) == MP_IMPORT_INVALID);
    pos = 0;
    input[4] = input[5] = 0xff;
    assert(mp_media_import_jpeg(n, NULL, read_test, name) == MP_IMPORT_INVALID);
    assert(!name[0] && !mp_storage_photo_count());
    /* Cross-platform JPEG decoder in mosaico_jpeg works identically on macOS and Linux. */
    const int tw = MP_STORAGE_THUMB_W, th = MP_STORAGE_THUMB_H;
    uint16_t thumb[MP_STORAGE_THUMB_W * MP_STORAGE_THUMB_H];
    for (int portrait = 0; portrait <= 1; ++portrait) {
        n = shortcut_image(portrait ? 160 : 320, portrait ? 320 : 160);
        assert(mp_media_import_jpeg(n, NULL, read_test, name) == MP_IMPORT_OK);
        assert(pos == n && mp_storage_valid_filename(name, ".jpg"));
        mp_storage_photo_info_t info;
        assert(mp_storage_photo_info(0, &info) && info.width == 320 && info.height == 240);
        assert(mp_storage_photo_read_rgb565(0, thumb, tw, th));
        assert((thumb[tw * (th / 4) + tw / 2] & 0xf000) == 0xf000);
        assert((thumb[tw * (th * 3 / 4) + tw / 2] & 0x0780) == 0x0780);
        assert((thumb[tw / 2] != 0) == portrait);
        assert((thumb[tw * th / 4] == 0) == portrait);
        assert(mp_storage_photo_delete_by_name(name) && mp_storage_photo_count() == 0);
    }

    /* 0xFF fill padding before markers + trailing bytes after EOI must import cleanly. */
    n = shortcut_image(160, 120);
    uint8_t padded[sizeof(input)];
    size_t out_n = 0u;
    padded[out_n++] = input[0];
    padded[out_n++] = input[1];
    /* Insert extra 0xFF fill bytes before the first segment marker and before EOI. */
    padded[out_n++] = 0xffu;
    padded[out_n++] = 0xffu;
    memcpy(padded + out_n, input + 2, n - 4);
    out_n += n - 4;
    padded[out_n++] = 0xffu;
    padded[out_n++] = 0xffu;
    padded[out_n++] = 0xd9u;
    static const uint8_t k_tail[] = { 'E', 'X', 'I', 'F', 0x00, 0x01, 0x02, 0x03 };
    memcpy(padded + out_n, k_tail, sizeof(k_tail));
    out_n += sizeof(k_tail);
    memcpy(input, padded, out_n);
    pos = 0;
    available = out_n;
    assert(mp_media_import_jpeg(out_n, NULL, read_test, name) == MP_IMPORT_OK);
    assert(mp_storage_valid_filename(name, ".jpg") && mp_storage_photo_count() == 1);
    assert(mp_storage_photo_delete_by_name(name) && mp_storage_photo_count() == 0);

    /* Minimal valid 8x8 grayscale (ncomp == 1) baseline JPEG must import and decode cleanly. */
    uint8_t gray[160];
    size_t g = 0u;
    gray[g++] = 0xffu; gray[g++] = 0xd8u;
    gray[g++] = 0xffu; gray[g++] = 0xdbu; gray[g++] = 0x00u; gray[g++] = 0x43u; gray[g++] = 0x00u;
    for (int q = 0; q < 64; ++q) gray[g++] = 0x01u;
    /* SOF0: 8-bit, 8x8, 1 component */
    static const uint8_t k_sof0_g[] = {
        0xff, 0xc0, 0x00, 0x0b, 0x08, 0x00, 0x08, 0x00, 0x08, 0x01, 0x01, 0x11, 0x00
    };
    memcpy(gray + g, k_sof0_g, sizeof(k_sof0_g)); g += sizeof(k_sof0_g);
    /* DHT DC table 0: code '0' -> sym 0 */
    gray[g++] = 0xffu; gray[g++] = 0xc4u; gray[g++] = 0x00u; gray[g++] = 0x14u; gray[g++] = 0x00u;
    gray[g++] = 0x01u; memset(gray + g, 0, 15u); g += 15u; gray[g++] = 0x00u;
    /* DHT AC table 0: code '0' -> sym 0 (EOB) */
    gray[g++] = 0xffu; gray[g++] = 0xc4u; gray[g++] = 0x00u; gray[g++] = 0x14u; gray[g++] = 0x10u;
    gray[g++] = 0x01u; memset(gray + g, 0, 15u); g += 15u; gray[g++] = 0x00u;
    /* SOS: 1 component + 1-byte entropy (DC=0, AC=EOB, 1-pad) + EOI */
    static const uint8_t k_sos_g[] = {
        0xff, 0xda, 0x00, 0x08, 0x01, 0x01, 0x00, 0x00, 0x3f, 0x00, 0x3f, 0xff, 0xd9
    };
    memcpy(gray + g, k_sos_g, sizeof(k_sos_g)); g += sizeof(k_sos_g);
    memcpy(input, gray, g);
    pos = 0;
    available = g;
    assert(mp_media_import_jpeg(g, NULL, read_test, name) == MP_IMPORT_OK);
    assert(mp_storage_photo_read_rgb565(0, thumb, tw, th));
    assert(thumb[tw * (th / 2) + (tw / 2)] != 0u);
    assert(mp_storage_photo_delete_by_name(name) && mp_storage_photo_count() == 0);
}

static void protocol_helpers(void)
{
    /* HTTP Range parser */
    uint32_t s = 0u, e = 0u;
    assert(mp_http_parse_range(NULL, 1000u, &s, &e) == MP_HTTP_RANGE_NONE);
    assert(mp_http_parse_range("", 1000u, &s, &e) == MP_HTTP_RANGE_NONE);
    assert(mp_http_parse_range("items=0-1", 1000u, &s, &e) == MP_HTTP_RANGE_NONE);
    assert(mp_http_parse_range("bytes=0-1, 4-5", 1000u, &s, &e) == MP_HTTP_RANGE_NONE);
    assert(mp_http_parse_range("bytes=abc", 1000u, &s, &e) == MP_HTTP_RANGE_NONE);
    assert(mp_http_parse_range("bytes=0-1", 1000u, &s, &e) == MP_HTTP_RANGE_OK && s == 0u && e == 1u);
    assert(mp_http_parse_range("bytes=0-", 1000u, &s, &e) == MP_HTTP_RANGE_OK && s == 0u && e == 999u);
    assert(mp_http_parse_range("BYTES=100-200", 1000u, &s, &e) == MP_HTTP_RANGE_OK && s == 100u && e == 200u);
    assert(mp_http_parse_range("bytes=900-5000", 1000u, &s, &e) == MP_HTTP_RANGE_OK && s == 900u && e == 999u);
    assert(mp_http_parse_range("bytes=-100", 1000u, &s, &e) == MP_HTTP_RANGE_OK && s == 900u && e == 999u);
    assert(mp_http_parse_range("bytes=-5000", 1000u, &s, &e) == MP_HTTP_RANGE_OK && s == 0u && e == 999u);
    assert(mp_http_parse_range("bytes=1000-1001", 1000u, &s, &e) == MP_HTTP_RANGE_UNSATISFIABLE);
    assert(mp_http_parse_range("bytes=500-400", 1000u, &s, &e) == MP_HTTP_RANGE_UNSATISFIABLE);
    assert(mp_http_parse_range("bytes=-0", 1000u, &s, &e) == MP_HTTP_RANGE_UNSATISFIABLE);
    assert(mp_http_parse_range("bytes=0-0", 0u, &s, &e) == MP_HTTP_RANGE_UNSATISFIABLE);

    /* HTTP Cookie extractor */
    char val[40];
    assert(mp_http_extract_cookie("mp_sess=0123456789abcdef0123456789abcdef", "mp_sess", val, sizeof(val)));
    assert(strcmp(val, "0123456789abcdef0123456789abcdef") == 0);
    assert(mp_http_extract_cookie("foo=bar; not_mp_sess=wrong; mp_sess=deadbeef ; z=9", "mp_sess", val, sizeof(val)));
    assert(strcmp(val, "deadbeef") == 0);
    assert(!mp_http_extract_cookie("not_mp_sess=wrong", "mp_sess", val, sizeof(val)));
    assert(!mp_http_extract_cookie("mp_sess=", "mp_sess", val, sizeof(val)));
    assert(!mp_http_extract_cookie("mp_sess=toolongvalue", "mp_sess", val, 5u));
    assert(!mp_http_extract_cookie(NULL, "mp_sess", val, sizeof(val)));

    /* BLE protocol command parser */
    mp_ble_cmd_t cmd;
    assert(mp_ble_proto_parse_cmd("LIST\r\n", 6u, &cmd) && cmd.kind == MP_BLE_CMD_LIST);
    assert(mp_ble_proto_parse_cmd("STATUS ", 7u, &cmd) && cmd.kind == MP_BLE_CMD_STATUS);
    assert(mp_ble_proto_parse_cmd("STOP", 4u, &cmd) && cmd.kind == MP_BLE_CMD_STOP);
    assert(mp_ble_proto_parse_cmd("GET P:IMG_001.jpg", 17u, &cmd) &&
           cmd.kind == MP_BLE_CMD_GET_PHOTO && strcmp(cmd.filename, "IMG_001.jpg") == 0);
    assert(mp_ble_proto_parse_cmd("GET E:ECHO_01.wav\n", 18u, &cmd) &&
           cmd.kind == MP_BLE_CMD_GET_ECHO && strcmp(cmd.filename, "ECHO_01.wav") == 0);
    assert(mp_ble_proto_parse_cmd("DEL P:SENTRY_009.jpg", 20u, &cmd) &&
           cmd.kind == MP_BLE_CMD_DEL_PHOTO && strcmp(cmd.filename, "SENTRY_009.jpg") == 0);
    assert(mp_ble_proto_parse_cmd("DEL E:ECHO_08.wav", 17u, &cmd) &&
           cmd.kind == MP_BLE_CMD_DEL_ECHO && strcmp(cmd.filename, "ECHO_08.wav") == 0);
    assert(!mp_ble_proto_parse_cmd("", 0u, &cmd));
    assert(!mp_ble_proto_parse_cmd("GET P:ECHO_01.wav", 17u, &cmd));
    assert(!mp_ble_proto_parse_cmd("DEL E:IMG_001.jpg", 17u, &cmd));
    assert(!mp_ble_proto_parse_cmd("GET P:../secret.jpg", 19u, &cmd));
    assert(!mp_ble_proto_parse_cmd("UNKNOWN", 7u, &cmd));
}

static void outgoing(mp_shell_t *sh, const char *photo)
{
    char file[32], tiny[8];
    assert(mp_media_select(false, 0, file) && !strcmp(file, photo));
    assert(!mp_media_offer_json(file, tiny, sizeof tiny));
    assert(!mp_transfer_http_send("") && !mp_transfer_http_send("../bogus.jpg"));
    char json[192];
    assert(mp_media_offer_json(file, json, sizeof(json)));
    assert(strstr(json, "\"send\":true") && strstr(json, photo) && !strstr(json, "ECHO_"));
    assert(mp_media_select(true, 1, file) && !strcmp(file, "ECHO_02.wav"));
    assert(mp_media_offer_json(file, json, sizeof(json)));
    assert(strstr(json, file) && !strstr(json, photo) && !strstr(json, "ECHO_01"));
    mp_storage_echo_sync_store(sh->store);
    mp_transfer_status_t ts;
    bool online = sh->sensors.wifi_online;
    sh->sensors.wifi_online = false;
    mp_shell_open_app(sh, MP_APP_VAULT, 0);
    tap(sh, 400, 25);
    mp_hw_transfer_get_status(&ts);
    assert(ts.http_running && ts.ap_active && !ts.ble_advertising && !strcmp(ts.last_file, photo));
    assert(!strncmp(ts.qr_url, "WIFI:", 5));
    uint8_t qr[224*28];
    assert(mp_hw_qr_render(ts.qr_url, 224, qr, 28));
    mp_transfer_http_sim_peer(true);
    tap(sh, 340, 68);  /* The file name has no hidden mode tabs. */
    tap(sh, 336, 234);
    tap(sh, 240, 397);
    mp_hw_transfer_get_status(&ts);
    assert(ts.ap_connected && !strcmp(ts.last_file, photo) && !ts.ble_advertising);
    assert(!strcmp(ts.qr_url, "http://192.168.4.1/"));
    tap(sh, 400, 25);
    mp_hw_transfer_get_status(&ts);
    assert(!ts.http_running && !ts.ap_active && !ts.last_file[0] && !ts.qr_url[0]);
    tap(sh, 240, 207); /* Fullscreen shares the same selection. */
    tap(sh, 400, 25);
    mp_hw_transfer_get_status(&ts);
    assert(ts.ap_active && !strcmp(ts.last_file, photo));
    tap(sh, 34, 26);
    tap(sh, 34, 26);
    assert(sh->active_app == MP_APP_VAULT);
    tap(sh, 390, 446);
    tap(sh, 335, 116);
    tap(sh, 405, 26);
    mp_hw_transfer_get_status(&ts);
    assert(ts.ap_active && ts.http_running && !strcmp(ts.last_file, file));
    tap(sh, 35, 25);
    mp_hw_transfer_get_status(&ts);
    assert(!ts.http_running && !ts.ap_active);
    mp_shell_open_app(sh, MP_APP_ECHO, 1);
    tap(sh, 67, 79);
    mp_hw_transfer_get_status(&ts);
    assert(sh->active_app == MP_APP_VAULT && ts.ap_active && !strcmp(ts.last_file, file));
    tap(sh, 34, 26);
    mp_hw_transfer_get_status(&ts);
    assert(sh->active_app == MP_APP_ECHO && sh->ctx.initial_tab == 1 && !ts.ap_active);
    mp_shell_go_home(sh);
    sh->sensors.wifi_online = online;
}

static void transfers(mp_shell_t *sh)
{
    const uint32_t pixels = MP_MEDIA_WIDTH * MP_MEDIA_HEIGHT, bytes = pixels * 2;
    uint16_t *rgb = malloc(bytes);
    assert(rgb);
    for (unsigned i = 0; i < pixels; ++i) rgb[i] = i < pixels / 2 ? 0xf800 : 0x07e0;
    char name[32], audio[32];
    assert(upload(true, rgb, bytes - 1, bytes, name) == MP_IMPORT_INTERRUPTED);
    assert(upload(true, NULL, 0, UINT32_MAX, name) == MP_IMPORT_INVALID);
    assert(mp_storage_photo_count() == 0);
    assert(upload(true, rgb, bytes, bytes, name) == MP_IMPORT_OK);
    assert(mp_storage_photo_count() == 1 && mp_storage_valid_filename(name, ".jpg"));
    assert(mp_storage_photo_read_rgb565(0, rgb, MP_STORAGE_THUMB_W, MP_STORAGE_THUMB_H));
    assert(rgb[0] == 0xf800 && rgb[MP_STORAGE_THUMB_W * MP_STORAGE_THUMB_H - 1] == 0x07e0);
    uint32_t size;
    uint32_t crc = mp_storage_file_crc32(false, name, &size);
    assert(size >= 4 && size <= sizeof(input));
    assert(mp_storage_file_read_at(false, name, 0, input, size) == size);
    assert(crc == mp_crc32_update(0, input, size));
    assert(input[0] == 0xff && input[1] == 0xd8);
    /* Single-handle streaming read must match mp_storage_file_read_at byte-for-byte. */
    mp_storage_file_stream_t stream;
    assert(mp_storage_file_open_read(false, name, &stream) && stream.size == size);
    uint8_t *stream_buf = malloc(size);
    assert(stream_buf);
    uint32_t soff = 0u;
    while (soff < size) {
        size_t want = (size - soff > 257u) ? 257u : (size - soff);
        assert(mp_storage_file_read_stream(&stream, soff, stream_buf + soff, want) == want);
        soff += (uint32_t)want;
    }
    assert(memcmp(stream_buf, input, size) == 0);
    /* Seek backwards on same open handle. */
    uint8_t head2[2] = {0};
    assert(mp_storage_file_read_stream(&stream, 0u, head2, 2u) == 2u && head2[0] == 0xffu && head2[1] == 0xd8u);
    mp_storage_file_close(&stream);
    free(stream_buf);
    assert(upload(false, NULL, 0, 1, audio) == MP_IMPORT_INVALID);
    assert(upload(false, NULL, 0, MP_MEDIA_AUDIO_BYTES + 2, audio) == MP_IMPORT_INVALID);
    int16_t pcm[1600];
    for (int i = 0; i < 1600; ++i) pcm[i] = (int16_t)(i - 800);
    assert(upload(false, pcm, 2, sizeof pcm, audio) == MP_IMPORT_INTERRUPTED);
    assert(!mp_media_take_echo_change());
    assert(mp_media_take_echo_import_mask() == 0u);
    /* Seed stale RAM cache & pitch_mode on slot 0 so import eviction is verified. */
    int16_t stale_pcm[160] = { 1234 };
    assert(mp_audio_echo_load_pcm(&sh->audio, 0, stale_pcm, 160u));
    sh->store->echo_slots[0].pitch_mode = 2u;
    sh->store->echo_slots[0].repeat_daily = 1u;
    assert(upload(false, pcm, sizeof pcm, sizeof pcm, audio) == MP_IMPORT_OK);
    assert(mp_media_take_echo_import_mask() == (1u << 0));
    assert(mp_media_take_echo_import_mask() == 0u);
    assert(!strcmp(audio, "ECHO_01.wav"));
    assert(mp_storage_file_read_at(true, audio, 0, input, 44 + sizeof pcm) == 44 + sizeof pcm);
    assert(!memcmp(input, "RIFF", 4) && !memcmp(input + 44, pcm, sizeof pcm));
    assert(mp_transfer_build_list_json((char *)input, sizeof(input)));
    assert(strstr((char *)input, name) && strstr((char *)input, audio));
    /* Import slots 1 and 2 together, then verify bitmask OR and poll_sensors RAM cache eviction. */
    assert(mp_audio_echo_load_pcm(&sh->audio, 1, stale_pcm, 160u));
    sh->store->echo_slots[1].pitch_mode = 1u;
    sh->store->echo_slots[1].repeat_daily = 1u;
    assert(upload(false, pcm, sizeof pcm, sizeof pcm, audio) == MP_IMPORT_OK);
    assert(upload(false, pcm, sizeof pcm, sizeof pcm, audio) == MP_IMPORT_OK);
    /* Poll sensors consumes mask (1<<1)|(1<<2), evicts RAM slot 1, resets pitch/repeat, syncs store. */
    mp_hw_poll_sensors(sh, 5000u);
    assert(mp_media_take_echo_import_mask() == 0u);
    assert(mp_audio_echo_samples(&sh->audio, 1) == 0u);
    assert(sh->store->echo_slots[1].valid == 1u && sh->store->echo_slots[1].pitch_mode == 0u &&
           sh->store->echo_slots[1].repeat_daily == 0u);
    for (int i = 3; i < MP_ECHO_SLOTS; ++i)
        assert(upload(false, pcm, sizeof pcm, sizeof pcm, audio) == MP_IMPORT_OK);
    assert(mp_media_take_echo_import_mask() == 0xF8u);
    outgoing(sh, name);
    assert(upload(false, pcm, sizeof pcm, sizeof pcm, audio) == MP_IMPORT_FULL);
    assert(!mp_storage_echo_import(0, pcm + 1, 1599));
    while (mp_storage_photo_count() < MP_STORAGE_MAX_PHOTOS)
        assert(mp_storage_photo_import(rgb, 16, 16, 0, NULL, 0));
    assert(upload(true, rgb, bytes, bytes, audio) == MP_IMPORT_FULL);
    size_t n = shortcut_image(160, 320);
    char rejected[32];
    assert(mp_media_import_jpeg(n, NULL, read_test, rejected) == MP_IMPORT_FULL);
    assert(pos == n && !rejected[0]);
    assert(!mp_storage_photo_import(rgb, 16, 16, 0, NULL, 0));
    assert(crc == mp_storage_file_crc32(false, name, &size));
    free(rgb);
}

int main(void)
{
    char root[] = "/tmp/pocket_transfer_XXXXXX";
    assert(mkdtemp(root));
    mp_storage_set_host_root(root);
    assert(mp_storage_init());
    mp_store_t store;
    mp_store_defaults(&store);
    mp_shell_t *sh = calloc(1, sizeof *sh);
    assert(sh && mp_shell_init(sh, &store, NULL));
    mp_hw_init(sh);
    protocol_helpers();
    controls(sh);
    shortcut_imports();
    transfers(sh);
    /* Verify missing .rgb thumbnail fallback decodes persisted .jpg cleanly. */
    mp_storage_photo_info_t pi0;
    assert(mp_storage_photo_info(0, &pi0));
    char rpath[200];
    snprintf(rpath, sizeof(rpath), "%s/pocket/photos/%s", root, pi0.name);
    char *ext = strstr(rpath, ".jpg");
    assert(ext);
    memcpy(ext, ".rgb", 4u);
    assert(unlink(rpath) == 0);
    uint16_t fb_thumb[MP_STORAGE_THUMB_W * MP_STORAGE_THUMB_H];
    assert(mp_storage_photo_read_rgb565(0, fb_thumb, MP_STORAGE_THUMB_W, MP_STORAGE_THUMB_H));
    assert((fb_thumb[0] & 0xf000u) == 0xf000u);
    mp_hw_deinit();
    /* Unmounted NAND: mp_hw_echo_save must honestly report false. */
    assert(!mp_storage_is_mounted());
    assert(!mp_hw_echo_save(&sh->audio, 0));
    mp_shell_deinit(sh);
    free(sh);
    assert(mp_storage_init());
    assert(mp_storage_photo_count() == MP_STORAGE_MAX_PHOTOS);
    mp_storage_echo_sync_store(&store);
    assert(store.echo_slots[0].valid && store.echo_slots[0].duration_ds == 1);
    puts("[PASS] Direct QR send, hidden receive, shortcut JPEG, bounded imports, interrupted transfers, JPEG/WAV and full storage");
    mp_storage_wipe_pocket();
    mp_storage_deinit();
    char path[160];
    const char *dirs[] = {"/pocket/photos", "/pocket/echo", "/pocket", ""};
    for (unsigned i = 0; i < 4; ++i) {
        snprintf(path, sizeof(path), "%s%s", root, dirs[i]);
        assert(!rmdir(path));
    }
}
