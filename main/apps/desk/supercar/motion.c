// SPDX-License-Identifier: Apache-2.0
#include "app_private.h"
#include "mp_mcp_tools.h"
#include <stdio.h>
#include <string.h>

#ifdef ESP_PLATFORM
#ifndef LOG_LOCAL_LEVEL
#define LOG_LOCAL_LEVEL ESP_LOG_INFO
#endif
#include "esp_log.h"
#endif

static const char *const moves[ORBIT_MOVE_COUNT] = {
    "idle", "wave_left", "wave_right", "raise_left", "raise_right", "arms_up",
    "kick_left", "kick_right", "turn_left", "turn_right", "nod", "shake_head"
};

static void start_pose(supercar_app_t *s, orbit_move_t move)
{
    s->car.motion.move = move;
    s->car.motion.elapsed = s->car.motion.amount = 0.f;
    s->portrait.valid = false;
    s->pending = s->pressed = CAR_NONE;
    mp_scene_invalidate(&s->scene);
}

/* Some voice services answer a simple imperative without calling a tool.
 * Match a complete phrase in the current turn, never a substring of a story,
 * question or negation. This fallback is limited to transient poses. */
void orbit_spoken_pose(supercar_app_t *s, const char *text)
{
    static const struct { const char *phrase; orbit_move_t move; } commands[] = {
        {"挥挥左手",WAVE_LEFT},{"挥左手",WAVE_LEFT},{"waveyourlefthand",WAVE_LEFT},
        {"挥挥右手",WAVE_RIGHT},{"挥右手",WAVE_RIGHT},{"waveyourrighthand",WAVE_RIGHT},
        {"挥手",WAVE_RIGHT},{"挥挥手",WAVE_RIGHT},{"wave",WAVE_RIGHT},
        {"举左手",RAISE_LEFT},{"举起左手",RAISE_LEFT},{"raiseyourlefthand",RAISE_LEFT},
        {"举右手",RAISE_RIGHT},{"举起右手",RAISE_RIGHT},{"raiseyourrighthand",RAISE_RIGHT},
        {"举起双手",ARMS_UP},{"双手举起来",ARMS_UP},{"raisebothhands",ARMS_UP},
        {"踢左腿",KICK_LEFT},{"踢左脚",KICK_LEFT},{"kickwithyourleftleg",KICK_LEFT},
        {"踢右腿",KICK_RIGHT},{"踢右脚",KICK_RIGHT},{"kickwithyourrightleg",KICK_RIGHT},
        {"向左转头",TURN_LEFT},{"往左转头",TURN_LEFT},{"向左看",TURN_LEFT},{"turnyourheadleft",TURN_LEFT},
        {"向右转头",TURN_RIGHT},{"往右转头",TURN_RIGHT},{"向右看",TURN_RIGHT},{"turnyourheadright",TURN_RIGHT},
        {"点头",NOD},{"点点头",NOD},{"nod",NOD},
        {"摇头",SHAKE_HEAD},{"摇摇头",SHAKE_HEAD},{"shakeyourhead",SHAKE_HEAD}
    };
    if (!s->car.robot || s->car.transform != 1.f || !text) return;
    char buf[64];
    size_t n = 0;
    for (const char *p = text; *p;) {
        if (!strncmp(p,"，",3) || !strncmp(p,"。",3) || !strncmp(p,"！",3)) { p += 3; continue; }
        unsigned char c = (unsigned char)*p++;
        if (c == ' ' || c == ',' || c == '.' || c == '!') continue;
        if (n >= sizeof(buf)-1) return;
        buf[n++] = c >= 'A' && c <= 'Z' ? c + ('a'-'A') : c;
    }
    buf[n] = 0;
    const char *p = buf;
    if (!strncmp(p,"星轨",6)) p += 6;
    else if (!strncmp(p,"orbit",5)) p += 5;
    if (!strncmp(p,"请",3)) p += 3;
    else if (!strncmp(p,"please",6)) p += 6;
    for (size_t i = 0; i < sizeof(commands)/sizeof(commands[0]); ++i) {
        if (strcmp(p,commands[i].phrase)) continue;
        start_pose(s,commands[i].move);
#ifdef ESP_PLATFORM
        ESP_LOGI("mp_perf", "model=supercar action=%s source=voice context=%lu",
                 moves[commands[i].move], (unsigned long)mp_mcp_context_id());
#endif
        return;
    }
}

void supercar_set_robot(supercar_app_t *s, mp_ctx_t *ctx, bool robot)
{
    car_state_t *c = &s->car;
    if (c->robot == robot) return;
    supercar_voice_reset(s, ctx);
    s->portrait.valid = false;
    s->pending = s->pressed = CAR_NONE;
    c->motion = (orbit_motion_t){0};
    c->robot = robot;
    c->welcome_time = -1.f;
    c->pose.welcome = 0.f;
    if (robot) c->walk = 0.f;
    c->door_open[0] = c->door_open[1] = c->hood_open = c->trunk_open = c->spoiler_up = false;
    mp_scene_invalidate(&s->scene);
    mp_mcp_context_changed();
}

static float ease(float t)
{
    if (t <= 0.f) return 0.f;
    if (t >= 1.f) return 1.f;
    return t*t*(3.f-2.f*t);
}

/* Use elapsed time so the pose has the same timing under speech load.
 * Plant both feet and reframe before moving, then settle before walking. */
void orbit_motion_tick(orbit_motion_t *m, float dt)
{
    bool active = m->move != ORBIT_IDLE;
    if (active) {
        m->elapsed += dt;
        float t = m->elapsed;
        m->amount = ease((t-.32f)/.45f) * ease((2.37f-t)/.45f);
        if (t >= 2.37f) {
            m->move = ORBIT_IDLE;
            m->elapsed = m->amount = 0.f;
            active = false;
        }
    }
    float step = dt / .35f;
    m->facing = mp_clampf(m->facing + (m->stand || active ? step : -step), 0.f, 1.f);
    m->wide = mp_clampf(m->wide + (active && m->move <= KICK_RIGHT ? step : -step), 0.f, 1.f);
}

bool supercar_action(mp_ctx_t *ctx, void *state, const char *action, int32_t value,
                     const char *option, char *reply, size_t cap)
{
    (void)value;
    (void)option;
    supercar_app_t *s = state;
    if (!s || !action || !s->scene.mesh) return false;
    car_state_t *c = &s->car;
    if (strcmp(action, "status") != 0) {
        bool car = !strcmp(action,"car"), stand = !strcmp(action,"stand"), walk = !strcmp(action,"walk");
        bool transform = !strcmp(action,"transform");
        orbit_move_t move = ORBIT_IDLE;
        if (!car && !stand && !walk && !transform) {
            for (int i = 1; i < ORBIT_MOVE_COUNT; ++i) {
                if (!strcmp(action,moves[i])) { move = (orbit_move_t)i; break; }
            }
            if (move == ORBIT_IDLE) return false;
        }
        supercar_set_robot(s,ctx,!car);
        s->awaiting_pose = false;
        s->pending = CAR_NONE;
        if (walk || stand) c->motion.stand = stand;
        /* A matching delayed tool response must not restart an ongoing pose. */
        if (!transform && (move == ORBIT_IDLE || move != c->motion.move)) start_pose(s,move);
#ifdef ESP_PLATFORM
        ESP_LOGI("mp_perf", "model=supercar action=%s source=mcp context=%lu",
                 action, (unsigned long)mp_mcp_context_id());
#endif
    }
    const char *motion = c->motion.move ? moves[c->motion.move] :
        !c->robot ? "parked" : c->transform < 1.f ? "transform" :
        c->motion.stand || c->attention ? "stand" : "walk";
    int n = snprintf(reply,cap,
        "{\"name\":\"星轨\",\"name_en\":\"Orbit\",\"form\":\"%s\",\"motion\":\"%s\","
        "\"after_chat\":\"%s\",\"context_id\":%lu}",
        c->robot ? "robot" : "car", motion, !c->robot ? "parked" : c->motion.stand ? "stand" : "walk",
        (unsigned long)mp_mcp_context_id());
    return n >= 0 && (size_t)n < cap;
}
