// SPDX-License-Identifier: Apache-2.0
#include "app_private.h"
#include "mp_audio.h"
#include "mp_bg.h"
#include "mp_mcp_tools.h"
#include "mp_netease_crypto.h"
#include "mp_netease_net.h"
#include "mp_netease_parse.h"
#include "mp_shell.h"
#include "mp_store.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint8_t s_vol_cb_val = 0u;
static int s_vol_cb_calls = 0;

static void test_set_volume_hook(mp_ctx_t *ctx, uint8_t pct)
{
    (void)ctx;
    s_vol_cb_val = pct;
    s_vol_cb_calls++;
}

static void test_crypto_vectors(void)
{
    /* RFC 1321 MD5("abc") = 900150983cd24fb0d6963f7d28e17f72 */
    uint8_t md5[16];
    mp_ncm_md5((const uint8_t *)"abc", 3u, md5);
    static const uint8_t k_exp_md5[16] = {
        0x90,0x01,0x50,0x98,0x3c,0xd2,0x4f,0xb0,0xd6,0x96,0x3f,0x7d,0x28,0xe1,0x7f,0x72
    };
    assert(memcmp(md5, k_exp_md5, 16u) == 0);

    /* FIPS-197 AES-128 ECB test vector */
    static const uint8_t k_key[16] = {0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15};
    static const uint8_t k_pt[16]  = {0x00,0x11,0x22,0x33,0x44,0x55,0x66,0x77,
                                      0x88,0x99,0xaa,0xbb,0xcc,0xdd,0xee,0xff};
    static const uint8_t k_ct[16]  = {0x69,0xc4,0xe0,0xd8,0x6a,0x7b,0x04,0x30,
                                      0xd8,0xcd,0xb7,0x80,0x70,0xb4,0xc5,0x5a};
    uint8_t out[16];
    mp_ncm_aes128_ecb(k_key, k_pt, out);
    assert(memcmp(out, k_ct, 16u) == 0);

    /* WEAPI & EAPI deterministic output */
    char body1[1024], body2[1024];
    size_t n1 = mp_ncm_encrypt_weapi("{\"type\":3}", "0123456789abcdef", body1, sizeof(body1));
    size_t n2 = mp_ncm_encrypt_weapi("{\"type\":3}", "0123456789abcdef", body2, sizeof(body2));
    assert(n1 > 280u && n1 == n2 && strcmp(body1, body2) == 0);
    assert(strncmp(body1, "params=", 7u) == 0 && strstr(body1, "&encSecKey=") != NULL);

    size_t e1 = mp_ncm_encrypt_eapi("/api/login/qrcode/unikey", "{\"type\":3}", body1, sizeof(body1));
    assert(e1 > 64u && strncmp(body1, "params=", 7u) == 0);
}

static void test_parsers_and_lyrics(void)
{
    /* Cookie extraction (standard, comma-folded, and long modern MUSIC_U > 420 bytes) */
    char mu[640], cs[64];
    assert(mp_ncm_extract_cookie_key("MUSIC_U=abc123XYZ; Max-Age=1296000; Path=/", "MUSIC_U", mu, sizeof(mu)));
    assert(strcmp(mu, "abc123XYZ") == 0);
    assert(mp_ncm_extract_cookie_key("foo=1; __csrf=deadbeef; Path=/", "__csrf", cs, sizeof(cs)));
    assert(strcmp(cs, "deadbeef") == 0);
    assert(mp_ncm_extract_cookie_key("NMTID=aaa,MUSIC_U=folded999, __csrf=cafe01; Path=/", "MUSIC_U", mu, sizeof(mu)));
    assert(strcmp(mu, "folded999") == 0);
    assert(mp_ncm_extract_cookie_key("NMTID=aaa,MUSIC_U=folded999, __csrf=cafe01; Path=/", "__csrf", cs, sizeof(cs)));
    assert(strcmp(cs, "cafe01") == 0);
    char big_hdr[600];
    memcpy(big_hdr, "MUSIC_U=", 8u);
    memset(big_hdr + 8u, 'A', 500u);
    memcpy(big_hdr + 508u, "; Path=/", 9u);
    assert(mp_ncm_extract_cookie_key(big_hdr, "MUSIC_U", mu, sizeof(mu)));
    assert(strlen(mu) == 500u);

    /* Stream URL SSRF validation */
    assert(mp_ncm_validate_stream_url("https://m701.music.126.net/song.mp3", true));
    assert(mp_ncm_validate_stream_url("http://m8.music.126.net/song.mp3", true));
    assert(!mp_ncm_validate_stream_url("http://example.com/song.mp3", true));
    assert(!mp_ncm_validate_stream_url("http://127.0.0.1/a.mp3", true));
    assert(!mp_ncm_validate_stream_url("https://192.168.1.10/a.mp3", true));
    assert(!mp_ncm_validate_stream_url("https://printer.local/a.mp3", true));
    assert(!mp_ncm_validate_stream_url("https://[::1]/a.mp3", true));

    /* QR unikey & poll & account */
    char key[64], nick[40];
    uint64_t uid = 0u;
    const char *j_uk = "{\"code\":200,\"unikey\":\"test-key-001\"}";
    assert(mp_ncm_parse_qr_unikey(j_uk, strlen(j_uk), key, sizeof(key)) && strcmp(key, "test-key-001") == 0);
    const char *j_p802 = "{\"code\":802,\"nickname\":\"MosaicoFan\"}";
    assert(mp_ncm_parse_qr_poll(j_p802, strlen(j_p802), nick, sizeof(nick)) == 802);
    assert(strcmp(nick, "MosaicoFan") == 0);
    const char *j_p462 = "{\"code\":-462,\"message\":\"verify\"}";
    assert(mp_ncm_parse_qr_poll(j_p462, strlen(j_p462), nick, sizeof(nick)) == -462);
    const char *j_acc = "{\"code\":200,\"profile\":{\"userId\":123456,\"nickname\":\"Alice\"}}";
    assert(mp_ncm_parse_account(j_acc, strlen(j_acc), nick, sizeof(nick), &uid));
    assert(uid == 123456ULL && strcmp(nick, "Alice") == 0);

    /* User playlists & tracks & song url */
    const char *j_pl = "{\"playlist\":[{\"id\":111,\"name\":\"我喜欢的音乐\",\"trackCount\":42},"
                       "{\"id\":222,\"name\":\"Coding Lo-Fi\",\"trackCount\":18}]}";
    mp_ncm_playlist_t pls[4];
    assert(mp_ncm_parse_playlists(j_pl, strlen(j_pl), pls, 4u) == 2u);
    assert(pls[0].id == 111ULL && pls[0].track_count == 42u);

    const char *j_tr = "{\"playlist\":{\"tracks\":[{\"id\":9001,\"name\":\"晴天\","
                       "\"ar\":[{\"name\":\"周杰伦\"}],\"al\":{\"picUrl\":\"http://p1.music.126.net/a.jpg\"},\"dt\":269000}]}}";
    mp_ncm_track_t trs[4];
    assert(mp_ncm_parse_tracks(j_tr, strlen(j_tr), trs, 4u) == 1u);
    assert(trs[0].id == 9001ULL && strcmp(trs[0].title, "晴天") == 0 && trs[0].duration_ms == 269000u);
    assert(strcmp(trs[0].cover_url, "https://p1.music.126.net/a.jpg?param=128y128") == 0);

    /* Cover URL normalization rejects non-NetEase/private hosts */
    char cov[MP_NCM_COVER_URL_CAP];
    assert(!mp_ncm_normalize_cover_url("http://127.0.0.1/a.jpg", cov, sizeof(cov)));
    assert(!mp_ncm_normalize_cover_url("https://evil.example.com/a.jpg", cov, sizeof(cov)));

    /* LRCLIB fallback parser */
    char lout[128];
    bool inst = false;
    const char *j_lrc = "{\"syncedLyrics\":\"[00:02.00]Hello World\\n\"}";
    assert(mp_ncm_parse_lrclib(j_lrc, strlen(j_lrc), lout, sizeof(lout), &inst));
    assert(!inst && strstr(lout, "Hello World") != NULL);
    const char *j_inst = "{\"instrumental\":true,\"syncedLyrics\":null}";
    assert(!mp_ncm_parse_lrclib(j_inst, strlen(j_inst), lout, sizeof(lout), &inst) && inst);

    const char *j_url = "{\"data\":[{\"code\":200,\"url\":\"http://m7.music.126.net/a.mp3\","
                        "\"time\":30000,\"freeTrialInfo\":{\"start\":0,\"end\":30}}]}";
    char url[128];
    bool trial = false;
    uint32_t dur = 0u;
    assert(mp_ncm_parse_song_url(j_url, strlen(j_url), url, sizeof(url), &trial, &dur) == 200);
    assert(trial && dur == 30000u && strcmp(url, "http://m7.music.126.net/a.mp3") == 0);

    /* Synced 3-line LRC window */
    mp_ncm_lrc_entry_t entries[16];
    char pool[512];
    mp_ncm_lyrics_t lrc;
    mp_ncm_lyrics_init(&lrc, entries, 16u, pool, sizeof(pool));
    const char *raw_lrc = "[00:01.00]Line One\n[00:05.50]Line Two\n[00:10.00]Line Three\n";
    assert(mp_ncm_lyrics_load(&lrc, raw_lrc, strlen(raw_lrc)));
    char p[64], c[64], nx[64];
    assert(mp_ncm_lyrics_window(&lrc, 6000u, p, sizeof(p), c, sizeof(c), nx, sizeof(nx)));
    assert(strcmp(p, "Line One") == 0 && strcmp(c, "Line Two") == 0 && strcmp(nx, "Line Three") == 0);

    /* Resampler 44.1 kHz stereo -> 16 kHz mono */
    int16_t src[882 * 2];
    for (int i = 0; i < 882; ++i) { src[i * 2] = 4000; src[i * 2 + 1] = 4000; }
    int16_t dst[512];
    mp_ncm_resampler_t rs = {0};
    size_t consumed = 0u;
    size_t wrote = mp_ncm_resample_16k(&rs, src, 882u, 2u, 44100u, dst, 512u, &consumed);
    assert(wrote >= 315u && wrote <= 325u && consumed == 882u && dst[wrote - 1u] == 4000);
}

int main(void)
{
    test_crypto_vectors();
    test_parsers_and_lyrics();

    mp_store_t st;
    mp_store_defaults(&st);
    mp_shell_t *sh = calloc(1, sizeof(*sh));
    assert(sh && mp_shell_init(sh, &st, NULL));
    mp_shell_set_platform_hooks(sh, NULL, NULL, NULL, test_set_volume_hook,
                                NULL, NULL, NULL, NULL, NULL, NULL);

    /* Alias resolution */
    mp_app_id_t id = MP_APP_NONE;
    assert(mp_app_resolve_alias("网易云", &id, NULL) && id == MP_ID_NETEASE);
    assert(mp_app_resolve_alias("网易云音乐", &id, NULL) && id == MP_ID_NETEASE);
    assert(mp_app_resolve_alias("听歌", &id, NULL) && id == MP_ID_NETEASE);

    /* Open app while logged out -> lands directly on QR login; Back exits cleanly */
    mp_shell_open_app(sh, MP_ID_NETEASE, 0);
    ncm_state_t *ns = (ncm_state_t *)sh->app_arena;
    assert(ns->tab == NCM_TAB_LOGIN);
    assert(ns->playlist_count == MP_NCM_CHART_COUNT);
    assert(ns->assets.raw_buf != NULL && ns->assets.vinyl_rgb565 != NULL && ns->assets.tonearm_rgb565 != NULL);
    assert(!mp_app_netease.on_back(&sh->ctx, ns));

    /* Simulate QR ready -> QR bitmap renders */
    mp_netease_net_sim_set_qr(MP_NCM_QR_WAIT_SCAN, "https://music.163.com/login?codekey=abc123", "");
    sh->sensors.wifi_online = true;
    sh->sensors.time_synced = true;
    sh->sensors.hour = 10;
    sh->sensors.minute = 9;
    mp_shell_tick(sh, 1000, 50);
    assert(ns->qr_size == NCM_QR_MAX_SIZE);

    /* Simulate login -> auto-switches straight to Player so user can play immediately */
    mp_netease_net_sim_set_login(true, "Alice");
    mp_ncm_track_t tr = {.id = 1001ULL, .duration_ms = 200000u, .title = "晴天", .artist = "周杰伦"};
    mp_netease_net_sim_set_tracks(&tr, 1u, "我喜欢的音乐");
    mp_netease_net_sim_set_playing("晴天", "周杰伦", "故事的小黄花", 15000u, 200000u, false);
    mp_shell_tick(sh, 1050, 50);
    assert(ns->tab == NCM_TAB_PLAYER);
    assert(sh->bg.ncm_playing && strcmp(sh->bg.ncm_title, "晴天") == 0);

    /* Re-entering while already logged in lands directly on Player (not QR Login) */
    mp_shell_go_home(sh);
    mp_shell_open_app(sh, MP_ID_NETEASE, 0);
    assert(ns->tab == NCM_TAB_PLAYER);
    mp_shell_tick(sh, 1080, 30);

    /* Starting white noise pauses NetEase */
    mp_bg_noise_start(&sh->bg, 15u);
    assert(sh->bg.noise_playing && sh->bg.ncm_paused && !sh->bg.ncm_playing);

    /* Resuming NetEase pauses white noise */
    mp_bg_ncm_toggle(&sh->bg);
    assert(sh->bg.ncm_playing && !sh->bg.noise_playing);

    /* MCP status never leaks credentials */
    char reply[200];
    assert(ncm_mcp(&sh->ctx, ns, "status", 0, NULL, reply, sizeof(reply)));
    assert(strstr(reply, "\"logged_in\":true") != NULL && strstr(reply, "MUSIC_U") == NULL);

    /* Simulate album cover arrival -> copied into PSRAM & 128x128 circular cover + 2px black collar + tonearm render */
    uint16_t fake_cov[64];
    for (int i = 0; i < 64; ++i) fake_cov[i] = 0xF800u;
    mp_netease_net_sim_set_cover(fake_cov, 8, 8);
    mp_shell_tick(sh, 1100, 50);
    assert(ns->cover_px != NULL && ns->cover_w == 8 && ns->cover_h == 8);
    assert(ns->arm_t > 0.0f);

    uint16_t *fb_px = calloc(480u * 480u, sizeof(uint16_t));
    assert(fb_px != NULL);
    mp_canvas_t fb;
    mp_canvas_init(&fb, fb_px, 480, 480);
    ncm_render(&sh->ctx, ns, &fb);
    /* Circular cover blit at vinyl center, crisp 2px pure-black collar at R_COVER+1, vinyl ring outside, tonearm at pivot */
    assert(fb_px[NCM_VINYL_CY * 480 + NCM_VINYL_CX + 20] == 0xF800u);
    assert(fb_px[NCM_VINYL_CY * 480 + NCM_VINYL_CX + NCM_COVER_R + 1] == MP_C_BG);
    assert(fb_px[NCM_VINYL_CY * 480 + NCM_VINYL_CX + NCM_COVER_R + 18] != 0u);
    assert(fb_px[86 * 480 + 398] != 0u);
    /* Zero red glow blobs behind vinyl on pure #000000 OLED */
    assert(fb_px[NCM_VINYL_CY * 480 + (NCM_VINYL_CX - NCM_VINYL_R - 10)] == MP_C_BG);

    /* Toggle vinyl <-> 3-line synced lyrics stage via vinyl tap AND right chip */
    mp_input_evt_t tap_stage = {.type = MP_INP_TAP, .x = NCM_VINYL_CX, .y = NCM_VINYL_CY, .now_ms = 1200};
    mp_app_netease.on_input(&sh->ctx, ns, &tap_stage);
    assert(ns->full_lyrics);
    ncm_render(&sh->ctx, ns, &fb);
    assert(fb_px[82 * 480 + 240] != MP_C_BG);
    assert(fb_px[NCM_CHIP_Y * 480 + (NCM_CHIP_RX + NCM_CHIP_W / 2)] == MP_C_ORANGE);
    mp_input_evt_t tap_chip_r = {.type = MP_INP_TAP, .x = NCM_CHIP_RX + NCM_CHIP_W / 2, .y = NCM_CHIP_Y + 17, .now_ms = 1250};
    mp_app_netease.on_input(&sh->ctx, ns, &tap_chip_r);
    assert(!ns->full_lyrics);

    /* Top-right speaker toggles interactive Volume rail mode + drag updates store->volume_pct & ctx->set_volume + auto-expires */
    mp_input_evt_t tap_spk = {.type = MP_INP_TAP, .x = 436, .y = 38, .now_ms = 2000};
    mp_app_netease.on_input(&sh->ctx, ns, &tap_spk);
    assert(ns->vol_mode);
    ncm_render(&sh->ctx, ns, &fb);

    s_vol_cb_calls = 0;
    mp_input_evt_t dn_rail = {.type = MP_INP_DOWN, .x = NCM_VRAIL_TRACK_X0, .y = NCM_VRAIL_TRACK_CY, .now_ms = 2100};
    mp_input_evt_t mv_rail = {.type = MP_INP_MOVE, .x = 240, .y = NCM_VRAIL_TRACK_CY, .now_ms = 2120};
    mp_input_evt_t up_rail = {.type = MP_INP_UP,   .x = NCM_VRAIL_TRACK_X1, .y = NCM_VRAIL_TRACK_CY, .now_ms = 2140};
    mp_app_netease.on_input(&sh->ctx, ns, &dn_rail);
    assert(ns->vol_dragging);
    mp_app_netease.on_input(&sh->ctx, ns, &mv_rail);
    assert(st.volume_pct == 50u && s_vol_cb_calls >= 2 && s_vol_cb_val == 50u);
    mp_app_netease.on_input(&sh->ctx, ns, &up_rail);
    assert(!ns->vol_dragging && st.volume_pct == 100u && s_vol_cb_val == 100u);

    /* Auto-expires after 4.5s idle */
    mp_shell_tick(sh, 7000, 50);
    assert(!ns->vol_mode);

    /* Open Vibe Lists push page -> render playlists & tracks */
    mp_input_evt_t tap_lists = {.type = MP_INP_TAP, .x = 436, .y = NCM_TRANS_CY, .now_ms = 7100};
    mp_app_netease.on_input(&sh->ctx, ns, &tap_lists);
    assert(ns->tab == NCM_TAB_LIST && !ns->list_tracks);
    ncm_render(&sh->ctx, ns, &fb);
    mp_input_evt_t tap_pl0 = {.type = MP_INP_TAP, .x = 200, .y = NCM_LIST_CONTENT_Y + NCM_PL_START_Y + 20, .now_ms = 7200};
    mp_app_netease.on_input(&sh->ctx, ns, &tap_pl0);
    assert(ns->tab == NCM_TAB_LIST && ns->list_tracks);
    ncm_render(&sh->ctx, ns, &fb);

    /* Open Account view -> render logged-in profile */
    ns->tab = NCM_TAB_LOGIN;
    ncm_render(&sh->ctx, ns, &fb);

    /* Direct voice-transcript fast-path intercepts explicit song commands immediately
     * (prevents XiaoZhi cloud search_music hijacking) while keeping questions/negations on LLM */
    mp_shell_go_home(sh);
    mp_shell_on_voice_event(sh, 4, NULL, 7200);
    mp_shell_on_voice_event(sh, 7, "消愁是谁唱的", 7202);
    assert(sh->voice_overlay_open && sh->view == MP_SHELL_HOME);
    mp_shell_on_voice_event(sh, 7, "不要放晴天", 7204);
    assert(sh->voice_overlay_open && sh->view == MP_SHELL_HOME);
    mp_shell_on_voice_event(sh, 7, "播放白噪音", 7206);
    assert(sh->voice_overlay_open && sh->view == MP_SHELL_HOME);
    mp_shell_on_voice_event(sh, 7, "播放毛不易的消愁", 7208);
    assert(!sh->voice_overlay_open && sh->voice_cancelled && sh->active_app == MP_ID_NETEASE && ns->tab == NCM_TAB_PLAYER);
    mp_shell_on_voice_event(sh, 4, NULL, 7209);
    mp_shell_on_voice_event(sh, 7, "播放电台", 7210);
    assert(!sh->voice_overlay_open && sh->active_app == MP_ID_RADIO);

    /* Conversational voice turn keeps overlay open & executes MCP play_song/app_action cleanly */
    mp_shell_go_home(sh);
    mp_shell_on_voice_event(sh, 4, NULL, 7215);
    mp_shell_on_voice_event(sh, 7, "帮我放一首适合下雨天听的歌", 7220);
    mp_shell_on_voice_event(sh, 5, NULL, 7230);
    assert(sh->voice_overlay_open && !sh->system_covered);
    mp_mcp_cmd_t mcmd = {.tool = MP_MCP_TOOL_APP_ACTION, .app = "网易云音乐", .action = "search", .arg_str2 = "毛不易 消愁"};
    mp_mcp_reply_t mrep;
    mp_mcp_execute_on_owner(&sh->ctx, &mcmd, &mrep);
    assert(mrep.ok && strstr(mrep.json, "\"ok\":true") != NULL && sh->active_app == MP_ID_NETEASE && ns->tab == NCM_TAB_PLAYER);
    /* Pause is idempotent (calling twice never accidentally resumes) */
    mcmd = (mp_mcp_cmd_t){.tool = MP_MCP_TOOL_APP_ACTION, .app = "netease", .action = "pause"};
    mp_mcp_execute_on_owner(&sh->ctx, &mcmd, &mrep);
    assert(mrep.ok && strstr(mrep.json, "\"paused\":true") != NULL);
    mp_mcp_execute_on_owner(&sh->ctx, &mcmd, &mrep);
    assert(mrep.ok && strstr(mrep.json, "\"paused\":true") != NULL);
    mcmd = (mp_mcp_cmd_t){.tool = MP_MCP_TOOL_APP_ACTION, .app = "netease", .action = "unpause"};
    mp_mcp_execute_on_owner(&sh->ctx, &mcmd, &mrep);
    assert(mrep.ok && strstr(mrep.json, "\"paused\":false") != NULL);
    /* Direct XiaoZhi MCP radio play/stop from active voice turn */
    mcmd = (mp_mcp_cmd_t){.tool = MP_MCP_TOOL_APP_ACTION, .app = "收音机", .action = "play"};
    mp_mcp_execute_on_owner(&sh->ctx, &mcmd, &mrep);
    assert(mrep.ok && sh->active_app == MP_ID_RADIO);
    mcmd = (mp_mcp_cmd_t){.tool = MP_MCP_TOOL_APP_ACTION, .app = "radio", .action = "stop"};
    mp_mcp_execute_on_owner(&sh->ctx, &mcmd, &mrep);
    assert(mrep.ok);
    /* Top-level self.music.play_song MCP tool wins over XiaoZhi cloud search_music */
    mcmd = (mp_mcp_cmd_t){.tool = MP_MCP_TOOL_PLAY_MUSIC, .action = "play", .arg_str2 = "晴天"};
    mp_mcp_execute_on_owner(&sh->ctx, &mcmd, &mrep);
    assert(mrep.ok && strstr(mrep.json, "\"ok\":true") != NULL && sh->active_app == MP_ID_NETEASE);
    mp_shell_on_voice_event(sh, 6, NULL, 7250);
    mp_shell_on_voice_event(sh, 3, NULL, 7270);
    assert(mp_mcp_catalog_bytes() <= MP_MCP_CATALOG_BUDGET);

    /* Logout clears session & cover; direct XiaoZhi MCP play returns login_required and opens QR */
    mp_netease_net_logout();
    mp_shell_tick(sh, 7300, 50);
    assert(!ns->snap.logged_in && ns->cover_px == NULL);
    mcmd = (mp_mcp_cmd_t){.tool = MP_MCP_TOOL_APP_ACTION, .app = "音乐", .action = "play", .arg_str2 = "晴天"};
    mp_mcp_execute_on_owner(&sh->ctx, &mcmd, &mrep);
    assert(mrep.ok && strstr(mrep.json, "login_required") != NULL && ns->tab == NCM_TAB_LOGIN);
    mp_netease_net_sim_set_qr(MP_NCM_QR_WAIT_SCAN, "https://music.163.com/login?codekey=xyz789", "");
    mp_shell_tick(sh, 7350, 50);
    ncm_render(&sh->ctx, ns, &fb);
    /* Pure white 224x224 QR card top quiet-zone pixel */
    assert(fb_px[72 * 480 + 240] == MP_C_WHITE);

    /* Idle logged-out player renders #FF4C01 orange vinyl label, recessed chip, and 64x64 signature play ring */
    ns->tab = NCM_TAB_PLAYER;
    ncm_render(&sh->ctx, ns, &fb);
    assert(fb_px[NCM_VINYL_CY * 480 + NCM_VINYL_CX + 20] == MP_C_ORANGE);
    assert(fb_px[NCM_CHIP_Y * 480 + NCM_CHIP_LX + 40] == mp_blend565(NCM_C_VIBE_CARD, NCM_C_VIBE_LINE, 105u));
    assert(fb_px[(NCM_CHIP_Y + 6) * 480 + NCM_CHIP_LX + 10] == NCM_C_VIBE_CARD);
    assert(fb_px[(NCM_TRANS_CY - 24) * 480 + 240] == MP_C_ORANGE ||
           fb_px[(NCM_TRANS_CY - 23) * 480 + 240] == MP_C_ORANGE);

    /* Logged-out tap on Play routes directly to QR login */
    mp_input_evt_t tap_play_out = {.type = MP_INP_TAP, .x = 240, .y = NCM_TRANS_CY, .now_ms = 7380};
    mp_app_netease.on_input(&sh->ctx, ns, &tap_play_out);
    assert(ns->tab == NCM_TAB_LOGIN);
    ns->tab = NCM_TAB_PLAYER;

    /* Tapping bottom-left QR chip opens NCM_TAB_LOGIN */
    mp_input_evt_t tap_chip_l = {.type = MP_INP_TAP, .x = NCM_CHIP_LX + 40, .y = NCM_CHIP_Y + 17, .now_ms = 7400};
    mp_app_netease.on_input(&sh->ctx, ns, &tap_chip_l);
    assert(ns->tab == NCM_TAB_LOGIN);
    ns->tab = NCM_TAB_PLAYER;

    /* Pressed highlight cancels on drag-out without firing */
    mp_input_evt_t dn_play = {.type = MP_INP_DOWN, .x = 240, .y = NCM_TRANS_CY, .now_ms = 7500};
    mp_input_evt_t mv_out  = {.type = MP_INP_MOVE, .x = 120, .y = NCM_TRANS_CY, .now_ms = 7520};
    mp_input_evt_t up_out  = {.type = MP_INP_UP,   .x = 120, .y = NCM_TRANS_CY, .now_ms = 7540};
    mp_app_netease.on_input(&sh->ctx, ns, &dn_play);
    assert(ns->pressed_id == NCM_HIT_PLAY);
    mp_app_netease.on_input(&sh->ctx, ns, &mv_out);
    assert(ns->pressed_id == NCM_HIT_NONE);
    mp_app_netease.on_input(&sh->ctx, ns, &up_out);
    assert(ns->pressed_id == NCM_HIT_NONE);
    free(fb_px);

    /* Exit releases photorealistic assets cleanly (zero persistent RAM/PSRAM leak) */
    mp_shell_go_home(sh);
    assert(ns->assets.raw_buf == NULL && ns->cover_px == NULL);
    mp_shell_deinit(sh);
    free(sh);
    printf("test_netease PASS\n");
    return 0;
}
