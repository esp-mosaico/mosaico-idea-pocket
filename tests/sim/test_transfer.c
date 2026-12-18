// SPDX-License-Identifier: Apache-2.0
#include "mp_transfer_media.h"
#include "mp_hw_bridge.h"
#include "mp_jpeg_enc.h"
#include "mp_storage_nand.h"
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
    assert(upload(false, NULL, 0, 1, audio) == MP_IMPORT_INVALID);
    assert(upload(false, NULL, 0, MP_MEDIA_AUDIO_BYTES + 2, audio) == MP_IMPORT_INVALID);
    int16_t pcm[1600];
    for (int i = 0; i < 1600; ++i) pcm[i] = (int16_t)(i - 800);
    assert(upload(false, pcm, 2, sizeof pcm, audio) == MP_IMPORT_INTERRUPTED);
    assert(!mp_media_take_echo_change());
    assert(upload(false, pcm, sizeof pcm, sizeof pcm, audio) == MP_IMPORT_OK);
    assert(mp_media_take_echo_change() && !mp_media_take_echo_change());
    assert(!strcmp(audio, "ECHO_01.wav"));
    assert(mp_storage_file_read_at(true, audio, 0, input, 44 + sizeof pcm) == 44 + sizeof pcm);
    assert(!memcmp(input, "RIFF", 4) && !memcmp(input + 44, pcm, sizeof pcm));
    assert(mp_transfer_build_list_json((char *)input, sizeof(input)));
    assert(strstr((char *)input, name) && strstr((char *)input, audio));
    for (int i = 1; i < MP_ECHO_SLOTS; ++i)
        assert(upload(false, pcm, sizeof pcm, sizeof pcm, audio) == MP_IMPORT_OK);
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
    controls(sh);
    shortcut_imports();
    transfers(sh);
    mp_hw_deinit();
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
