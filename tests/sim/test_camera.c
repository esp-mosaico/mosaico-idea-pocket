// SPDX-License-Identifier: Apache-2.0
#include "mp_camera_vision.h"
#include "mp_hw_bridge.h"
#include "mp_photo_save.h"
#include "mp_storage_nand.h"
#include "mp_transfer_http.h"
#include "mp_nand_cache.h"
#include "mp_mcp_tools.h"
#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#include "mp_vision_engine.h"
#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static uint32_t request_id, now;
static unsigned requests;
static bool accept = true;
static char message[96];

static bool ask(mp_ctx_t *ctx, const char *prompt)
{
    (void)ctx;
    assert(prompt && strlen(prompt) < 180);
    const char *p = strstr(prompt, "P");
    assert(p && sscanf(p, "P%u:", &request_id) == 1 && request_id);
    requests++;
    return accept;
}

static void toast(mp_ctx_t *ctx, const char *hint)
{
    (void)ctx;
    snprintf(message, sizeof message, "%s", hint);
}

static void tap(mp_shell_t *sh, int x, int y)
{
    mp_input_evt_t ev = {.type=MP_INP_TAP, .x=x, .y=y, .now_ms=now};
    sh->active_desc->on_input(&sh->ctx, sh->app_arena, &ev);
}

static void tick(mp_shell_t *sh, uint32_t delta)
{
    now += delta;
    sh->ctx.now_ms = now;
    sh->active_desc->on_tick(&sh->ctx, sh->app_arena, 16);
}

static bool back(mp_shell_t *sh)
{
    return sh->active_desc->on_back(&sh->ctx, sh->app_arena);
}

static void begin(mp_shell_t *sh)
{
    tick(sh, 32);
    unsigned count = requests;
    tap(sh, 390, 398);
    assert(requests == count + 1 && mp_vision_poll(request_id, NULL, 0) == MP_VISION_BUSY);
}

static mp_vision_frame_t *claim(void)
{
    bool blocked = true;
    mp_vision_frame_t *frame = mp_vision_claim(request_id, now, &blocked);
    assert(frame && !blocked && frame->id == request_id);
    assert(!mp_vision_claim(request_id, now, &blocked) && blocked);
    assert(!mp_vision_claim(0, now, &blocked) && blocked);
    return frame;
}

static void test_endpoint(void)
{
    char url[96] = "http://test.invalid/vision?q=1";
    assert(mp_vision_https(url, sizeof url) && !strcmp(url, "https://test.invalid/vision?q=1"));
    assert(mp_vision_https(url, sizeof url));
    char short_url[] = "http://test.invalid";
    assert(!mp_vision_https(short_url, sizeof short_url));
    const char *bad[] = {"", "http://", "http:///v", "http://a:80/v", "https://user@host/",
                         "http://a\\b/", "ftp://a/v", "https://a\r\nx"};
    for (unsigned i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        strcpy(url, bad[i]);
        assert(!mp_vision_https(url, sizeof url));
    }
}

static void test_local_upload(void)
{
    uint16_t pixels[2] = {0x1234, 0x5678};
    uint32_t id = mp_vision_stage(pixels, 2, 1, false, true, 100, 42);
    assert(id);
    pixels[0] = 0;
    bool denied;
    mp_vision_voice_failed();
    assert(!mp_vision_claim(id, 101, &denied) && denied);
    assert(!mp_vision_claim(0, 101, &denied) && denied);
    assert(!mp_vision_bind_local(id, 41));
    mp_vision_frame_t *f = mp_vision_bind_local(id, 42);
    assert(f && f->pixels[0] == 0x1234 && f->session == 42);
    assert(!mp_vision_bind_local(id, 42));
    mp_vision_voice_failed();
    assert(mp_vision_poll(id, NULL, 0) == MP_VISION_BUSY);
    mp_vision_cancel();
    assert(!mp_vision_stage(pixels, 2, 1, false, true, 110, 42));
    assert(!mp_vision_finish(f, MP_VISION_DONE, "late"));
    assert(mp_vision_poll(id, NULL, 0) == MP_VISION_IDLE);
    id = mp_vision_stage(pixels, 2, 1, true, false, 120, 43);
    f = mp_vision_bind_local(id, 43);
    assert(f && f->mirror && !f->en);
    assert(mp_vision_finish(f, MP_VISION_DONE, "识图结果"));
    char text[32];
    assert(mp_vision_poll(id, text, sizeof(text)) == MP_VISION_DONE);
    assert(!strcmp(text, "识图结果") && !mp_vision_claim(id, 121, &denied) && denied);
    mp_vision_cancel();
}

static void finish_save(mp_shell_t *sh)
{
    for (int i = 0; i < 2000 && mp_photo_save_pending(); ++i) {
        mp_shell_tick(sh, ++now, 1);
        if (mp_photo_save_pending()) usleep(1000);
    }
    assert(!mp_photo_save_pending());
}

static void check_album(const char *root, int count, const mp_photo_meta_t *first)
{
    char path[192];
    snprintf(path, sizeof(path), "%s/pocket/photos/index.bin", root);
    struct stat st;
    assert(stat(path, &st) == 0 && st.st_size == 16 + 48 * count);
    FILE *f = fopen(path, "rb");
    uint32_t header[4];
    assert(f && fread(header, sizeof(header), 1, f) == 1);
    fclose(f);
    assert(header[0] == 0x4D505048u && header[1] == (count == 32 ? 1u : 2u));
    assert(header[2] == (uint32_t)count + 2 && header[3] == (uint32_t)count);
    mp_storage_deinit();
    assert(mp_storage_init() && mp_hw_photo_count() == count);
    mp_photo_meta_t found;
    assert(mp_hw_photo_meta(0, &found) && found.is_sentry && !strcmp(first->name, found.name));
    assert(found.epoch_s == first->epoch_s && found.width == 16 && found.height == 16);
    assert(mp_hw_photo_meta(count - 1, &found));
    char last[32];
    snprintf(last, sizeof(last), "IMG_%03d.jpg", count + 2);
    assert(!strcmp(found.name, last));
}

static void check_transfer_list(void)
{
    size_t cap = mp_transfer_list_capacity();
    char *json = malloc(cap);
    assert(json && mp_transfer_build_list_json(json, 8192) == 0);
    size_t len = mp_transfer_build_list_json(json, cap);
    assert(len > 8192 && len == strlen(json) && !strcmp(json + len - 2, "]}"));
    const char *next = json;
    for (int i = 127; i >= 0; --i) {
        mp_storage_photo_info_t info;
        assert(mp_storage_photo_info(i, &info));
        next = strstr(next, info.name);
        assert(next);
        next += strlen(info.name);
    }
    assert(!strstr(next, ".jpg"));
    free(json);
}

static void test_shutter(mp_shell_t *sh, const char *root)
{
    /* Stall the real writer while it owns the filesystem mutex. Any UI
     * call taking that mutex would deadlock before we open the pipe. */
    char fifo[192], jpeg[192], index_tmp[192];
    snprintf(fifo, sizeof fifo, "%s/pocket/photos/IMG_001.rgb", root);
    snprintf(jpeg, sizeof jpeg, "%s/pocket/photos/IMG_001.jpg", root);
    snprintf(index_tmp, sizeof index_tmp, "%s/pocket/photos/index.tmp", root);
    assert(mkfifo(fifo, 0600) == 0);
    uint16_t *pixels = calloc(480u * 480u, sizeof(*pixels));
    mp_canvas_t fb;
    assert(pixels);
    mp_canvas_init(&fb, pixels, 480, 480);
    mp_shell_open_app(sh, MP_APP_CAMERA, 0);
    tick(sh, 32);
    alarm(8);
    tap(sh, 240, 398);
    struct stat file = {0};
    for (int i = 0; i < 2000; ++i) {
        if (stat(jpeg, &file) == 0 && file.st_size > 0) break;
        usleep(1000);
    }
    assert(file.st_size > 0 && mp_photo_save_pending());
    assert(!mp_hw_photo_count());
    tap(sh, 240, 398);
    assert(strstr(message, "Saving") && !mp_photo_save_full());
    tick(sh, 300);
    mp_shell_render(sh, &fb);
    tap(sh, 240, 398);
    assert(mp_photo_save_full());
    int width, height;
    bool mirror;
    const uint16_t *preview = mp_photo_save_preview(&width, &height, &mirror);
    assert(preview && width == 240 && height == 180);
    assert(!mp_photo_save_start(&sh->ctx, preview, width, height, mirror, false));
    tap(sh, 392, 398);
    assert(sh->active_app == MP_APP_VAULT);
    mp_shell_render(sh, &fb);
    assert(pixels[220 * 480 + 240] != pixels[220 * 480 + 2]);
    tap(sh, 425, 24);
    assert(sh->active_app == MP_APP_CAMERA);
    tap(sh, 392, 398);
    assert(sh->active_app == MP_APP_VAULT);
    tap(sh, 32, 24);
    assert(sh->view == MP_SHELL_APP && sh->active_app == MP_APP_CAMERA);
    /* Camera -> Vault -> Camera -> Vault must not leave a cycle in Back. */
    mp_shell_on_ai_click(sh, ++now);
    assert(sh->view == MP_SHELL_HOME);
    mp_shell_render(sh, &fb);
    FILE *reader = fopen(fifo, "rb");
    assert(reader);
    uint16_t thumb[MP_STORAGE_THUMB_W * MP_STORAGE_THUMB_H];
    assert(fread(thumb, 1, sizeof thumb, reader) == sizeof thumb);
    fclose(reader);
    finish_save(sh);
    alarm(0);
    assert(mp_hw_photo_count() == 2 && strstr(message, "Saved"));
    assert(mp_hw_photo_delete(0) && mp_hw_photo_delete(0));
    free(pixels);

    /* An index failure must not count a photo or eat the last good file. */
    uint16_t test[16 * 16];
    for (int i = 0; i < 16 * 16; ++i) test[i] = i % 16 < 8 ? 0xf800 : 0x001f;
    assert(mp_photo_save_start(&sh->ctx, test, 16, 16, true, true));
    memset(test, 0, sizeof test);
    finish_save(sh);
    assert(mp_hw_photo_count() == 1 && sh->store->sentry_events_total == 1);
    assert(mp_hw_photo_read_rgb565(0, thumb, MP_STORAGE_THUMB_W, MP_STORAGE_THUMB_H));
    assert(thumb[0] == 0x001f && thumb[MP_STORAGE_THUMB_W - 1] == 0xf800);
    mp_photo_meta_t first;
    assert(mp_hw_photo_meta(0, &first) && first.is_sentry);
    assert(MP_STORAGE_MAX_PHOTOS == 128);
    for (int i = 1; i < MP_STORAGE_MAX_PHOTOS; ++i) {
        if (i == 32) {
            check_album(root, 32, &first);
            assert(mkdir(index_tmp, 0700) == 0);
            assert(!mp_hw_camera_save(&sh->ctx, test, 16, 16, false, NULL, 0));
            assert(rmdir(index_tmp) == 0);
            check_album(root, 32, &first);
        }
        assert(mp_hw_camera_save(&sh->ctx, test, 16, 16, false, NULL, 0));
        if (i == 32) check_album(root, 33, &first);
    }
    check_album(root, 128, &first);
    check_transfer_list();
    assert(mkdir(index_tmp, 0700) == 0);
    assert(!mp_hw_photo_delete(0));
    assert(mp_photo_save_start(&sh->ctx, test, 16, 16, false, false));
    finish_save(sh);
    assert(strstr(message, "failed") && mp_hw_photo_count() == MP_STORAGE_MAX_PHOTOS);
    assert(mp_hw_photo_meta(0, &first) && first.is_sentry);
    assert(mp_hw_photo_read_rgb565(0, thumb, MP_STORAGE_THUMB_W, MP_STORAGE_THUMB_H));
    assert(thumb[0] == 0x001f);
    assert(rmdir(index_tmp) == 0);
    assert(mp_photo_save_start(&sh->ctx, test, 16, 16, false, false));
    finish_save(sh);
    assert(mp_hw_photo_count() == MP_STORAGE_MAX_PHOTOS && strstr(message, "Saved"));
    assert(mp_hw_photo_meta(0, &first) && !first.is_sentry);
    assert(requests == 0);
    puts("[PASS] blocked disk, repeat tap, vault, home, owned pixels, failure and retry");
}

static void test_nand_record_cache(void)
{
    mp_nand_cache_t *cache = calloc(1, sizeof(*cache));
    assert(cache);
    uint8_t src[MP_NAND_RECORD_BYTES], dst[MP_NAND_RECORD_BYTES];
    memset(src, 0x51, sizeof(src));
    const uint32_t base = 131072u, offset = base + 32u;
    assert(!mp_nand_cache_read(cache, offset, dst));
    mp_nand_cache_fill(cache, offset, src);
    mp_nand_cache_forget(cache, 0, base);
    mp_nand_cache_forget(cache, offset + sizeof(src), 2048);
    assert(mp_nand_cache_read(cache, offset, dst) && !memcmp(src, dst, sizeof(src)));
    mp_nand_cache_forget(cache, offset + sizeof(src) - 1, 1);
    assert(!mp_nand_cache_read(cache, offset, dst));
    mp_nand_cache_fill(cache, offset, src);
    mp_nand_cache_forget(cache, base, 2048);
    assert(!mp_nand_cache_read(cache, offset, dst));

    /* Same hash, different physical address. Neither stale bytes nor a
     * previous mount's tags may satisfy a new lookup. */
    uint32_t alias = offset + 1;
    while (mp_nand_cache_slot(alias) != mp_nand_cache_slot(offset)) ++alias;
    mp_nand_cache_fill(cache, offset, src);
    memset(src, 0x13, sizeof(src));
    mp_nand_cache_fill(cache, alias, src);
    assert(!mp_nand_cache_read(cache, offset, dst));
    assert(mp_nand_cache_read(cache, alias, dst) && !memcmp(src, dst, sizeof(src)));
    mp_nand_cache_forget(cache, base, 131072);
    assert(!mp_nand_cache_read(cache, alias, dst));
    free(cache);
}

void test_camera_session(void);

static uint16_t dark_cam_frame[160 * 120];
static uint32_t dark_cam_seq;
static bool grab_dark_frame(mp_ctx_t *ctx, const uint16_t **out_rgb565, int *out_w, int *out_h, uint32_t *out_seq)
{
    (void)ctx;
    *out_rgb565 = dark_cam_frame;
    *out_w = 160;
    *out_h = 120;
    *out_seq = ++dark_cam_seq;
    return true;
}

static void test_motion_no_mosaic(mp_shell_t *sh)
{
    mp_vis_engine_t *scratch = calloc(1, sizeof *scratch);
    assert(scratch);
    scratch->active_mode = 1u;
    scratch->mot_ready = true;
    memset(scratch->u.mot.flags, 0xFF, sizeof scratch->u.mot.flags);
    memset(scratch->u.mot.activity, 0xAA, sizeof scratch->u.mot.activity);
    mp_vis_reset_motion(scratch);
    assert(!scratch->mot_ready && !scratch->u.mot.initialized);
    for (size_t i = 0; i < MP_VIS_MOT_N; ++i) {
        assert(scratch->u.mot.flags[i] == 0u && scratch->u.mot.activity[i] == 0u);
    }
    free(scratch);

    /* Non-uniform cool dark gradient (varies across any sampling stride, never amber/orange). */
    for (int y = 0; y < 120; ++y) {
        for (int x = 0; x < 160; ++x) {
            uint32_t r = (uint32_t)(16 + (x * 48) / 160);
            uint32_t g = (uint32_t)(24 + (y * 56) / 120);
            uint32_t b = (uint32_t)(48 + ((x + y) * 72) / 280);
            dark_cam_frame[y * 160 + x] = mp_rgb565((r << 16) | (g << 8) | b);
        }
    }
    dark_cam_seq = 0;
    sh->sensors.camera_ready = true;
    sh->sensors.camera_streaming = true;
    mp_shell_set_camera_hooks(sh, grab_dark_frame, mp_hw_camera_save, mp_hw_camera_set_flash);
    mp_shell_open_app(sh, MP_APP_CAMERA, 1);
    mp_vis_engine_t *vis = (mp_vis_engine_t *)sh->app_arena;
    for (int i = 0; i < 60 && !vis->mot_ready; ++i) tick(sh, 100);
    assert(vis->active_mode == 1u && vis->mot_ready);
    /* Inject noisy per-cell motion activity with zero tracking boxes: must not paint mosaic blocks. */
    memset(vis->u.mot.flags, 0xFF, sizeof vis->u.mot.flags);
    memset(vis->u.mot.activity, 0xFF, sizeof vis->u.mot.activity);

    uint16_t *pixels = calloc(480u * 480u, sizeof *pixels);
    assert(pixels);
    mp_canvas_t fb;
    mp_canvas_init(&fb, pixels, 480, 480);
    mp_shell_render(sh, &fb);
    const uint16_t amber = mp_rgb565(0xFDA711u);
    for (int y = 92; y <= 300; ++y) {
        for (int x = 22; x <= 458; ++x) {
            uint16_t px = pixels[y * 480 + x];
            assert(px != amber && px != MP_C_ORANGE);
        }
    }
    free(pixels);
    mp_shell_go_home(sh);
    mp_shell_set_camera_hooks(sh, mp_hw_camera_grab, mp_hw_camera_save, mp_hw_camera_set_flash);
}

int main(void)
{
    test_nand_record_cache();
    test_endpoint();
    test_camera_session();
    test_local_upload();
    mp_store_t store;
    mp_store_defaults(&store);
    store.lang_en = true;
    mp_shell_t *sh = calloc(1, sizeof *sh);
    assert(sh && mp_shell_init(sh, &store, NULL));
    char root[] = "/tmp/pocket_camera_XXXXXX";
    assert(mkdtemp(root));
    mp_storage_set_host_root(root);
    mp_hw_init(sh);
    mp_shell_set_camera_hooks(sh, mp_hw_camera_grab, mp_hw_camera_save, mp_hw_camera_set_flash);
    sh->ctx.trigger_xiaozhi = ask;
    sh->ctx.toast = toast;
    test_shutter(sh, root);
    mp_shell_open_app(sh, MP_APP_CAMERA, 3);

    /* Live preview and manual report both recover after cloud failures. */
    begin(sh);
    mp_vision_frame_t *f = claim();
    assert(f->w == 240 && f->h == 180);
    assert(mp_vision_finish(f, MP_VISION_NO_SERVICE, NULL));
    tick(sh, 100);
    assert(strstr(message, "not ready") && !back(sh));
    begin(sh);
    mp_shell_on_voice_event(sh, 9, "", now);
    tick(sh, 30);
    assert(!back(sh) && strstr(message, "timed out"));
    sh->sensors.camera_ready = false;
    unsigned before = requests;
    tap(sh, 390, 398);
    assert(before == requests && !back(sh));
    sh->sensors.camera_ready = true;
    tap(sh, 240, 398);
    begin(sh);
    f = claim();
    assert(f->w == 160 && f->h == 120);
    assert(mp_vision_finish(f, MP_VISION_ERR, NULL));
    tick(sh, 100);
    assert(!back(sh));

    /* A late result cannot replace a newer request, even across tab changes. */
    begin(sh);
    f = claim();
    tap(sh, 68, 450);
    tap(sh, 395, 450);
    assert(!back(sh));
    begin(sh);
    assert(!mp_vision_finish(f, MP_VISION_DONE, "late"));
    assert(mp_vision_poll(request_id, NULL, 0) == MP_VISION_BUSY);
    assert(mp_vision_finish(claim(), MP_VISION_DONE, "red cup"));
    tick(sh, 33);
    assert(back(sh) && !back(sh));
    tap(sh, 240, 398);
    tap(sh, 68, 450);
    tap(sh, 395, 450);
    assert(!back(sh));

    /* Cancel, connection loss, rejected turn, timer wrap, and home. */
    begin(sh);
    tap(sh, 390, 398);
    bool blocked;
    assert(!mp_vision_claim(request_id, now, &blocked) && blocked && !back(sh));
    begin(sh);
    assert(back(sh) && !back(sh));
    begin(sh);
    sh->sensors.wifi_online = false;
    tick(sh, 100);
    assert(!back(sh) && strstr(message, "Wi-Fi"));
    unsigned count = requests;
    tap(sh, 390, 398);
    assert(count == requests);
    sh->sensors.wifi_online = true;
    accept = false;
    tap(sh, 390, 398);
    assert(mp_vision_poll(request_id, NULL, 0) == MP_VISION_IDLE && !back(sh));
    accept = true;
    now = UINT32_MAX - 3000;
    begin(sh);
    tick(sh, MP_VISION_TIMEOUT_MS);
    assert(strstr(message, "timed out") && !back(sh));
    assert(!mp_vision_claim(request_id, now, &blocked) && blocked);
    begin(sh);
    f = claim();
    mp_shell_go_home(sh);
    assert(!mp_vision_finish(f, MP_VISION_DONE, "after exit"));
    assert(sh->view == MP_SHELL_HOME);

    mp_mcp_cmd_t cmd = {.tool=MP_MCP_TOOL_APP_ACTION,.app="camera",.action="vision"};
    mp_mcp_reply_t reply;
    count = requests;
    mp_mcp_execute_on_owner(&sh->ctx, &cmd, &reply);
    assert(reply.ok && strstr(reply.json, "\"source\":\"local\"") && count == requests);
    assert(sh->active_app == MP_APP_CAMERA && !back(sh));
    mp_shell_go_home(sh);
    test_motion_no_mosaic(sh);
    /* Shutdown immediately after an accepted shot. The worker cannot
     * outlive the filesystem or the shell. Check the remounted index. */
    uint16_t final_frame[16 * 16] = {0};
    assert(mp_photo_save_start(&sh->ctx, final_frame, 16, 16, false, false));
    assert(mp_photo_save_start(&sh->ctx, final_frame, 16, 16, false, true));
    mp_hw_deinit();
    assert(!mp_photo_save_pending() && !mp_storage_is_mounted());
    assert(mp_storage_init());
    mp_photo_meta_t last;
    assert(mp_hw_photo_meta(MP_STORAGE_MAX_PHOTOS - 1, &last) && last.is_sentry);
    mp_storage_wipe_pocket();
    mp_storage_deinit();
    char folder[192];
    snprintf(folder, sizeof folder, "%s/pocket/photos", root);
    assert(rmdir(folder) == 0);
    snprintf(folder, sizeof folder, "%s/pocket/echo", root);
    assert(rmdir(folder) == 0);
    snprintf(folder, sizeof folder, "%s/pocket", root);
    assert(rmdir(folder) == 0);
    assert(rmdir(root) == 0);
    mp_shell_deinit(sh);
    free(sh);
    puts("[PASS] camera preview, scoped requests, failure recovery, cancelled and stale results");
}
