// SPDX-License-Identifier: Apache-2.0
#include "app_private.h"
#include "mp_shell.h"

/* A settled conversation has a fixed 1.73x front camera. The moving chin
 * and both lip strips are within the central 96 x 64 pixels below the eyes,
 * including a margin for edge coverage. Re-key on any pose or light change. */
static void update_portrait(supercar_app_t *s)
{
    const car_state_t *c = &s->car;
    mp_scene_t *v = &s->scene;
    bool settled = c->robot && c->transform == 1.f && c->attention == 1.f &&
                   c->motion.move == ORBIT_IDLE && c->motion.wide == 0.f &&
                   v->image && !v->refining && !v->samples;
    if (settled && s->portrait.valid && s->portrait.voice == c->voice &&
        s->portrait.variant == c->variant && s->portrait.walk == c->walk &&
        s->portrait.camera.yaw == v->camera.yaw &&
        s->portrait.camera.pitch == v->camera.pitch &&
        s->portrait.camera.zoom == v->camera.zoom) {
        v->dirty = s->portrait.mouth != c->mouth;
        if (v->dirty) v->patch = (mp_rect_t){192, 88, 288, 152};
    }
    s->portrait.valid = settled;
    if (!settled) return;
    s->portrait.camera = v->camera;
    s->portrait.voice = c->voice;
    s->portrait.variant = c->variant;
    s->portrait.walk = c->walk;
    s->portrait.mouth = c->mouth;
}

void supercar_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb)
{
    static const char *const titles[] = {"Aero GT", "Spider", "Apex R"};
    static const char *const zh[] = {"双门 GT", "敞篷", "赛道"};
    static const char *const en[] = {"GT Coupe", "Roadster", "Track"};
    supercar_app_t *s = state;
    int active = s->car.variant;
    const char *hint = ctx->lang_en ? "Tap parts  ·  Double-tap to transform" :
                                     "点按车门、前盖或后备箱  ·  双击变形";
    const char *title = titles[active];
    if (s->car.robot) {
        if (ctx->owner) ctx->owner->voice_calibrating = supercar_waiting_for_quiet();
        title = ctx->lang_en ? "Orbit" : "星轨";
        hint = ctx->lang_en ? "Tap to talk  ·  Double-tap for car" : "点机甲呼叫小智  ·  双击变回跑车";
        if (s->car.attention > 0.f) hint = "";
        if (s->intro == INTRO_SPEAKING || s->intro == INTRO_DRAIN)
            hint = ctx->lang_en ? "Hi, I'm Orbit! What's on your mind?" : "你好呀！我是星轨。今天想聊点什么？";
    } else if (s->car.hood_open || s->car.trunk_open || s->car.door_open[0] || s->car.door_open[1]) {
        hint = ctx->lang_en ? "Tap again to close  ·  Hold for both doors" : "再点一次关闭  ·  长按开关双门";
    }
    update_portrait(s);
    int pressed = mp_scene_pressed_tab(&s->scene);
    mp_scene_controls_t controls = {.active = pressed < 0 ? active : pressed};
    for (int i=0; i<CAR_VARIANTS; ++i) controls.labels[i] = ctx->lang_en ? en[i] : zh[i];
    mp_scene_render(&s->scene, fb, state, car_model, title, hint, ctx->lang_en, &controls);
}
