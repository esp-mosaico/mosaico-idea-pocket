// SPDX-License-Identifier: Apache-2.0
#include "app_private.h"
#include "mp_shell.h"
#include "mp_assets.h"
#include "mp_mcp_tools.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static mp_shell_t *shell;
static mp_canvas_t screen;
static supercar_app_t *app;
static uint32_t now = 1000;

static int voice_calls;
static bool request_voice(mp_ctx_t *ctx, const char *prompt)
{
    assert(ctx == &shell->ctx && !prompt && app->car.robot && app->car.transform == 1.f);
    assert(!shell->voice_cancelled);
    uint16_t level;
    assert(!mp_audio_clip_level(ctx->audio, &level));
    ++voice_calls;
    mp_shell_on_voice_event(shell, 4, NULL, now);
    return true;
}

static void render(void)
{
    mp_shell_render(shell, &screen);
    assert(app->scene.mesh && !mesh_overflowed(app->scene.mesh));
}

/* The cropped jaw update must match a fresh render, even after the outer
 * voice window, eyes, or camera have changed. Compare the whole display. */
static void check_portrait(void)
{
    assert(app->portrait.valid);
    size_t bytes = 480u * 480u * sizeof(*screen.pixels);
    uint16_t *snapshot = malloc(bytes);
    assert(snapshot);
    memcpy(snapshot, screen.pixels, bytes);
    app->portrait.valid = false;
    mp_scene_invalidate(&app->scene);
    render();
    assert(!memcmp(snapshot, screen.pixels, bytes));
    free(snapshot);
}

static void advance(unsigned ms)
{
    while (ms) {
        unsigned dt = ms < 50 ? ms : 50;
        static uint32_t audio_ms;
        int16_t frame[MP_AUDIO_FRAME_SAMPLES];
        audio_ms += dt;
        while (audio_ms >= 20) {
            mp_audio_render_frame(&shell->audio, frame, 1.f);
            audio_ms -= 20;
        }
        now += dt;
        mp_shell_tick(shell, now, dt);
        ms -= dt;
    }
    render();
}

static void tap(int x, int y)
{
    mp_shell_pointer(shell, true, x, y, now);
    mp_shell_pointer(shell, false, x, y, now += 25);
    advance(35);
}

static void part(car_part_t want, bool hold)
{
    /* Exercise actual triangle picking. The part positions change with the kit. */
    for (int y = 32; y < STAGE_H - 20; y += 2) {
        for (int x = 40; x < STAGE_W - 20; x += 2) {
            if (mesh_pick(app->scene.mesh, x, y) != want) continue;
            mp_shell_pointer(shell, true, x, y + STAGE_Y, now);
            assert(app->pressed == want);
            if (hold) advance(620);
            mp_shell_pointer(shell, false, x, y + STAGE_Y, now += 20);
            advance(1400);
            return;
        }
    }
    assert(!"car part not visible");
}

static uint32_t robot_context(void)
{
    mp_mcp_reply_t r;
    mp_mcp_cmd_t query = {.tool=MP_MCP_TOOL_LIST_APPS, .app="current"};
    mp_mcp_execute_on_owner(&shell->ctx,&query,&r);
    assert(r.ok && r.context_id && strstr(r.json,"\"app\":\"supercar\""));
    assert(strstr(r.json,"\"robot\":{\"name\":\"星轨\"") && strstr(r.json,"\"name_en\":\"Orbit\""));
    assert(strstr(r.json,"wave_left") && strstr(r.json,"kick_right") && strstr(r.json,"turn_left"));
    uint32_t context = r.context_id;
    query = (mp_mcp_cmd_t){.tool=MP_MCP_TOOL_GET_STATUS};
    mp_mcp_execute_on_owner(&shell->ctx,&query,&r);
    assert(r.ok && strstr(r.json,"\"name_en\":\"Orbit\"") && strstr(r.json,"\"form\":\"robot\""));
    assert(strlen(r.json)<sizeof(r.json)-1 && r.json[strlen(r.json)-1]=='}');
    return context;
}

static void command(uint32_t context, const char *name, bool allowed)
{
    mp_mcp_cmd_t cmd = {.tool=MP_MCP_TOOL_APP_ACTION,.app="supercar",.context_id=context};
    snprintf(cmd.action,sizeof(cmd.action),"%s",name);
    mp_mcp_reply_t r;
    mp_mcp_execute_on_owner(&shell->ctx,&cmd,&r);
    assert(r.ok==allowed);
    if (allowed) assert(strstr(r.json,"\"name_en\":\"Orbit\""));
}

static void test_motion(void)
{
    const char *const actions[] = {"wave_left","wave_right","raise_left","raise_right","arms_up",
        "kick_left","kick_right","turn_left","turn_right","nod","shake_head"};
    car_state_t *c=&app->car;
    uint32_t context=robot_context();
    int calls=voice_calls;
    command(0,"wave_left",false);
    command(context,"bad_action",false);
    mp_shell_on_voice_event(shell,4,NULL,now);
    advance(550);
    float walk=c->walk;
    for (unsigned i=0; i<sizeof(actions)/sizeof(actions[0]); ++i) {
        command(context,actions[i],true);
        advance(850);
        assert(c->motion.move==(orbit_move_t)(i+1) && c->motion.amount==1.f);
        assert(!app->portrait.valid && c->walk==walk);
        assert((c->motion.wide==1.f)==(i<7));
        advance(820);
        advance(1300);
        assert(!c->motion.move && !c->motion.wide && c->walk==walk);
        check_portrait();
    }
    /* Follow-up commands use final user speech only. Replaying a matching
     * MCP response should keep the original motion clock. */
    mp_shell_on_voice_event(shell,6,NULL,now);
    advance(150);
    mp_shell_on_voice_event(shell,4,NULL,now);
    advance(150);
    mp_shell_on_voice_event(shell,7,"星轨，挥挥右手！",now);
    mp_shell_on_voice_event(shell,5,NULL,now);
    advance(150);
    assert(c->motion.move==ORBIT_IDLE);
    mp_shell_on_voice_event(shell,6,NULL,now);
    advance(550);
    assert(c->motion.move==WAVE_RIGHT && c->walk==walk);
    float elapsed = c->motion.elapsed;
    command(context,"wave_right",true);
    assert(c->motion.elapsed==elapsed);
    advance(2400);
    mp_shell_on_voice_event(shell,4,NULL,now);
    advance(150);
    mp_shell_on_voice_event(shell,7,"Orbit, please turn your head left.",now);
    mp_shell_on_voice_event(shell,6,NULL,now);
    advance(550);
    assert(c->motion.move==TURN_LEFT && c->walk==walk);
    advance(2400);
    mp_shell_on_voice_event(shell,4,NULL,now);
    advance(150);
    mp_shell_on_voice_event(shell,7,"请不要挥挥右手",now);
    mp_shell_on_voice_event(shell,8,"挥挥右手",now);
    mp_shell_on_voice_event(shell,6,NULL,now);
    advance(300);
    assert(c->motion.move==ORBIT_IDLE);
    mp_shell_on_voice_event(shell,4,NULL,now);
    advance(150);
    mp_shell_on_voice_event(shell,7,"向左转头",now);
    command(context,"nod",true);
    mp_shell_on_voice_event(shell,6,NULL,now);
    advance(250);
    assert(c->motion.move==NOD && c->walk==walk);
    advance(2600);
    command(context,"stand",true);
    mp_shell_on_voice_event(shell,3,NULL,now);
    advance(3200);
    assert(!c->attention && c->walk==walk);
    command(context,"walk",true);
    advance(650);
    assert(!c->motion.stand && c->walk!=walk);
    command(context,"wave_right",true);
    advance(650);
    mp_shell_go_home(shell);
    command(context,"nod",false);
    mp_shell_resume_app(shell,MP_ID_SUPERCAR);
    advance(750);
    assert(c->robot && !c->motion.move && !c->attention && !c->mouth);
    uint32_t fresh=robot_context();
    assert(fresh!=context);
    command(context,"wave_right",false);
    command(fresh,"nod",true);
    command(fresh,"car",true);
    advance(2000);
    assert(!c->robot && !c->motion.move && !c->transform);
    command(fresh,"kick_right",false);
    mp_shell_go_home(shell);
    mp_mcp_reply_t r;
    mp_mcp_cmd_t open={.tool=MP_MCP_TOOL_OPEN_APP,.arg_str="星轨"};
    mp_mcp_execute_on_owner(&shell->ctx,&open,&r);
    assert(r.ok && strstr(r.json,"\"form\":\"robot\""));
    advance(2500);
    assert(c->robot && c->transform==1.f && voice_calls==calls);
    command(robot_context(),"kick_right",true);
    advance(980);
    assert(c->motion.move==KICK_RIGHT);
}

int main(void)
{
    mp_store_t st;
    mp_store_defaults(&st);
    shell = calloc(1, sizeof(*shell));
    assert(shell && mp_shell_init(shell, &st, NULL));
    mp_canvas_init(&screen, calloc(480 * 480, sizeof(uint16_t)), 480, 480);
    mp_app_id_t id;
    assert(mp_app_resolve_alias("打开跑车", &id, NULL) && id == MP_ID_SUPERCAR);
    assert(mp_app_resolve_alias("Orbit", &id, NULL) && id == MP_ID_SUPERCAR);
    assert(mp_layout_find(&st, id) >= 0);
    assert(mp_layout_remove(&st, id) && mp_layout_restore(&st, id));
    unsigned row = 0;
    while (row < mp_layout_count(&st, false) && mp_layout_nth(&st, row, false) != id) ++row;
    assert(row < mp_layout_count(&st, false));
    mp_shell_open_desktop(shell, 0);
    st.desktop_list_mode = 1;
    mp_desktop_scroll(shell, -(int)row * 96);
    mp_shell_render(shell, &screen);
    mp_desktop_tap(shell, 200, 112 + (int)row * 96 - shell->desktop_list_scroll);
    assert(shell->active_app == id);
    /* A stray TAP without a prior DOWN must not match the top-left back area (0, 0). */
    {
        mp_input_evt_t stray = {.type = MP_INP_TAP, .x = 10, .y = 10, .now_ms = now};
        shell->active_desc->on_input(&shell->ctx, shell->app_arena, &stray);
        assert(shell->view == MP_SHELL_APP && shell->active_app == id);
    }
    app = (supercar_app_t *)shell->app_arena;
    assert(app->cache);
    car_state_t *c = &app->car;
    mp_scene_t *v = &app->scene;
    shell->ctx.trigger_xiaozhi = request_voice;
    shell->sensors.voice_status = 3;
    uint32_t zh_len, en_len, zh_len2;
    const uint8_t *zh = mp_assets_orbit_hello(false, &zh_len);
    const uint8_t *en = mp_assets_orbit_hello(true, &en_len);
    assert(zh && en && zh_len && en_len && en != zh);
    assert(mp_assets_orbit_hello(false, &zh_len2) == zh && zh_len2 == zh_len);
    assert(zh_len != en_len || memcmp(zh, en, 2u * zh_len));
    unsigned roof_pixels[CAR_VARIANTS] = {0};
    for (int i = 0; i < CAR_VARIANTS; ++i) {
        tap(90 + i * 150, 424);
        assert(c->variant == (car_variant_t)i && c->pose.lamp == 1.f);
        for (int y = 38; y < 124; y += 3)
            for (int x = 45; x < 390; x += 3)
                roof_pixels[i] += mesh_pick(v->mesh, x, y) != CAR_NONE;
        part(CAR_HOOD, false);
        assert(c->pose.hood == 1 && c->lights);
        part(CAR_HOOD, false);
        assert(c->pose.hood == 0);
        part(CAR_LAMP, false);
        assert(c->pose.lamp == 0);
        part(CAR_DOOR_NEAR, false);
        assert(c->pose.door[0] == 1.f && c->pose.door[1] == 0);
        part(CAR_BODY, true);
        assert(c->pose.door[0] == 1.f && c->pose.door[1] == 1.f && c->pose.lamp == 1.f);
        part(CAR_BODY, true);
        assert(c->pose.door[0] == 0 && c->pose.door[1] == 0);
        mp_shell_pointer(shell, true, 200, 185, now);
        mp_shell_pointer(shell, false, 336, 155, now += 50);
        advance(33);
        assert(v->camera.yaw > 0.f);
        part(CAR_TRUNK, false);
        assert(c->pose.trunk == 1 && c->pose.spoiler == 0);
        part(CAR_TRUNK, false);
        assert(c->pose.trunk == 0);
        part(CAR_SPOILER, false);
        assert(c->pose.spoiler == 1.f);
        tap(351, 32);
        tap(225, 214);
        tap(225, 214);
        assert(c->robot && !app->pending);
        for (unsigned j=0; j<35; j++) advance(100);
        assert(c->transform == 1 && c->walk > 0 && voice_calls == i);
        float last = c->walk;
        advance(200);
        assert(c->walk > last);
        /* Change the language without reloading the app or its assets. */
        st.lang_en = i == CAR_SPIDER;
        part(CAR_BODY, false);
        assert(voice_calls == i && c->attention == 1 && c->voice == 11 && app->intro == INTRO_SPEAKING);
        const uint8_t *end = st.lang_en ? en + 2u * en_len : zh + 2u * zh_len;
        assert(shell->audio.clip_pcm && shell->audio.clip_remaining);
        assert(shell->audio.clip_pcm + 2u * shell->audio.clip_remaining == end);
        last = c->walk;
        int moving = 0, quiet = 0;
        for (int j = 0; j < 46; ++j) {
            advance(75);
            assert(c->walk == last);
            if (j % 7 == 1) check_portrait();
            if (c->mouth > .2f) ++moving;
            if (c->mouth == 0) ++quiet;
        }
        assert(moving > 6 && quiet && voice_calls == i+1);
        advance(120);
        assert(c->voice == 4 && !c->mouth && c->walk == last);
        mp_shell_on_voice_event(shell, 5, NULL, now);
        advance(400);
        assert(!c->mouth && c->walk == last && c->attention == 1);
        mp_shell_on_voice_event(shell, 6, NULL, now);
        int16_t data[160];
        for (unsigned j=0; j<160; j++) data[j] = (j%8 < 4) ? -2710 : 2710;
        supercar_measure_speech(data,160,now);
        advance(80);
        assert(c->mouth > .8f && c->walk == last);
        check_portrait();
        advance(180);
        assert(!c->mouth && c->walk == last);
        check_portrait();
        if (i == CAR_SPIDER) {
            mp_voice_end(shell);
        } else {
            mp_shell_on_voice_event(shell, 4, NULL, now);
            supercar_measure_speech(data,160,now);
            advance(100);
            assert(c->voice == 4 && !c->mouth && c->walk == last);
            mp_shell_on_voice_event(shell,6,NULL,now);
            supercar_measure_speech(data,160,now);
            advance(80);
            assert(c->mouth > .8f && c->walk == last);
            mp_shell_on_voice_event(shell,4,NULL,now);
            advance(180);
            assert(!c->mouth && c->walk==last && voice_calls==i+1);
            /* Diagnostic ERROR (9) during an active turn keeps Orbit attending until READY/OFFLINE. */
            assert(shell->voice_overlay_open && shell->sensors.voice_status == 4 && c->attention == 1.f);
            mp_shell_on_voice_event(shell, 9, "transient", now);
            advance(400);
            assert(shell->voice_overlay_open && shell->sensors.voice_status == 4 && c->attention == 1.f);
            mp_shell_on_voice_event(shell, 3, NULL, now);
            advance(2100);
        }
        advance(600);
        assert(!c->attention && c->walk != last && voice_calls == i+1);
        /* A single tap cancelled by a pinch must not launch voice. */
        int x = 0, y = 0;
        for (int row = 110; row < 228 && !x; row += 4)
            for (int col = 135; col < 346; col += 4)
                if (mesh_pick(v->mesh, col, row) == CAR_BODY) {
                    x = col;
                    y = row + STAGE_Y;
                    break;
                }
        assert(x);
        tap(x,y);
        assert(app->pending);
        assert(mp_shell_pinch(shell, MP_INP_PINCH_BEGIN, 65536, now));
        assert(mp_shell_pinch(shell, MP_INP_PINCH_END, 65536, now));
        assert(!app->pending);
        /* Freeze the walk for a deterministic pair of contacts. */
        tap(x,y);
        tap(x,y);
        assert(!c->robot && !app->pending);
        advance(2300);
        assert(!c->transform && voice_calls == i+1);
        if (i == CAR_TRACK) {
            mp_shell_pointer(shell, true, 200, 185, now);
            mp_shell_pointer(shell, false, 336, 155, now += 50);
            advance(33);
            part(CAR_SPOILER, false);
            tap(351,32);
        }
    }
    assert(roof_pixels[CAR_SPIDER] < roof_pixels[CAR_GT]);
    assert(roof_pixels[CAR_TRACK] > roof_pixels[CAR_GT]);
    for (int i = 0; i < 15; ++i) advance(33);
    assert(v->samples == 8);
    mp_shell_pointer(shell, true, 169, 206, now);
    assert(mp_shell_pinch(shell, MP_INP_PINCH_BEGIN, 65536, now));
    assert(mp_shell_pinch(shell, MP_INP_PINCH_UPDATE, 4 * 65536, now));
    assert(v->camera.zoom == SCENE_MAX_ZOOM);
    advance(720);
    assert(c->pose.door[0] == 0 && c->lights && app->pressed == CAR_NONE);
    assert(mp_shell_pinch(shell, MP_INP_PINCH_END, 65536, now));
    for (int i = 0; i < 18; ++i) {
        v->camera.yaw = i * .36f;
        v->camera.pitch = i & 1 ? .08f : 1.18f;
        mp_scene_invalidate(v);
        render();
    }
    assert(mp_shell_pinch(shell, MP_INP_PINCH_BEGIN, 65536, now));
    assert(mp_shell_pinch(shell, MP_INP_PINCH_UPDATE, 8192, now));
    assert(v->camera.zoom == SCENE_MIN_ZOOM);
    mp_shell_set_cc(shell, true);
    assert(!shell->touch.pinching);
    assert(!mp_shell_pinch(shell, MP_INP_PINCH_UPDATE, 65536, now));
    assert(!mp_shell_pinch(shell, MP_INP_PINCH_BEGIN, 65536, now));
    mp_shell_set_cc(shell, false);
    mp_shell_go_home(shell);
    mp_shell_resume_app(shell, id);
    assert(c->variant == CAR_TRACK && v->camera.zoom == SCENE_MIN_ZOOM && c->spoiler_up);
    render();
    tap(416, 35);
    assert(v->camera.zoom > SCENE_MIN_ZOOM);
    tap(350, 35);
    assert(v->camera.zoom == 1.f);
    /* Never leave a pending microphone request when exiting during a clip. */
    tap(225, 214);
    tap(225, 214);
    advance(3500);
    assert(c->robot && c->transform == 1.f);
    st.muted = 1;
    part(CAR_BODY, false);
    assert(app->intro == INTRO_DRAIN && !c->mouth && voice_calls == CAR_VARIANTS);
    advance(950);
    assert(c->voice == 4 && voice_calls == CAR_VARIANTS + 1);
    mp_voice_end(shell);
    mp_shell_on_voice_event(shell, 3, NULL, now);
    advance(2300);
    st.muted = 0;
    part(CAR_BODY, false);
    uint16_t level;
    assert(app->intro == INTRO_SPEAKING && mp_audio_clip_level(&shell->audio, &level));
    mp_shell_go_home(shell);
    assert(!mp_audio_clip_level(&shell->audio, &level));
    mp_shell_resume_app(shell, id);
    advance(5500);
    assert(!c->attention && !c->mouth && voice_calls == CAR_VARIANTS + 1);
    test_motion();
    mp_shell_deinit(shell);
    mp_assets_deinit();
    free(screen.pixels);
    free(shell);
}
