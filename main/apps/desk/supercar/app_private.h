// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "mp_components.h"
#include "scene3d/scene.h"

#define ROBOT_WHEEL_TRANSFER .83f

typedef enum { CAR_GT, CAR_SPIDER, CAR_TRACK, CAR_VARIANTS } car_variant_t;
typedef enum {
    ORBIT_IDLE, WAVE_LEFT, WAVE_RIGHT, RAISE_LEFT, RAISE_RIGHT, ARMS_UP,
    KICK_LEFT, KICK_RIGHT, TURN_LEFT, TURN_RIGHT, NOD, SHAKE_HEAD, ORBIT_MOVE_COUNT
} orbit_move_t;
typedef struct {
    orbit_move_t move;
    float elapsed, amount, facing, wide;
    bool stand;
} orbit_motion_t;
typedef struct {
    car_pose_t pose;
    float door_travel[2], spoiler_travel, hood_travel, trunk_travel, welcome_time;
    bool door_open[2], spoiler_up, hood_open, trunk_open, lights, welcome_open;
    car_variant_t variant;
    bool robot;
    float transform, walk, attention, mouth;
    uint8_t voice;
    orbit_motion_t motion;
} car_state_t;

typedef struct car_cache car_cache_t;
typedef enum { INTRO_IDLE, INTRO_QUEUED, INTRO_SPEAKING, INTRO_DRAIN, INTRO_LISTEN } intro_t;
typedef struct {
    mp_scene_t scene;
    car_state_t car;
    car_cache_t *cache;
    car_part_t pressed, pending;
    uint32_t tap_ms;
    int16_t tap_x, tap_y;
    bool held, awaiting_pose;
    intro_t intro;
    uint32_t intro_ms;
    uint16_t open_frames, mouth_changes;
    struct {
        mp_scene_camera_t camera;
        float walk, mouth;
        car_variant_t variant;
        uint8_t voice;
        bool valid;
    } portrait;
} supercar_app_t;

car_cache_t *car_cache_create(void);
void supercar_greet(supercar_app_t *s, mp_ctx_t *ctx);
void supercar_voice_reset(supercar_app_t *s, mp_ctx_t *ctx);
void supercar_voice_tick(supercar_app_t *s, mp_ctx_t *ctx, float dt);
bool supercar_waiting_for_quiet(void);
void supercar_set_robot(supercar_app_t *s, mp_ctx_t *ctx, bool robot);
void orbit_motion_tick(orbit_motion_t *motion, float dt);
void orbit_spoken_pose(supercar_app_t *s, const char *text);
bool supercar_action(mp_ctx_t *ctx, void *state, const char *action, int32_t value,
                     const char *option, char *reply, size_t cap);
void supercar_measure_speech(const int16_t *pcm, size_t count, uint32_t ms);
void robot_model(mesh_t *mesh, const car_state_t *car);
void car_model(mesh_t *mesh, const void *state);
void supercar_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb);
