// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "mesh.h"
#include "mp_app.h"

typedef struct {
    float yaw, pitch, zoom;
} mp_scene_camera_t;

typedef enum {
    SCENE_NONE, SCENE_DOWN, SCENE_MOVE, SCENE_UP, SCENE_HOLD, SCENE_CANCEL,
    SCENE_FIRST, SCENE_SECOND, SCENE_THIRD
} mp_scene_action_t;

typedef struct {
    const char *labels[3]; /* Static app-local strings. */
    mp_action_style_t styles[3];
    int active;
} mp_scene_controls_t;

typedef struct {
    mp_scene_camera_t camera;
    mesh_t *mesh;
    uint16_t *image;
    uint32_t *sum;
    float yaw0, pitch0, zoom0;
    int16_t sx, sy;
    int bounds[4];
    mp_rect_t patch; /* Optional stage-local damage, exclusive upper edges. */
    uint16_t idle_ms;
    uint8_t samples, pressed;
    bool car, dragging, pinching, moved, dirty, refining;
    struct {
        mp_scene_controls_t controls;
        char title[24], hint[112];
        float zoom;
        uint8_t pressed;
        bool header, footer, edges, fb_synced, fb_header, fb_footer;
    } ui;
#ifdef ESP_PLATFORM
    struct {
        uint32_t first_us, last_us, max_gap_us, frames;
        unsigned start_pct, min_pct, max_pct;
        bool pinch;
    } motion;
#endif
} mp_scene_t;

typedef void (*mp_scene_model_fn)(mesh_t *mesh, const void *state);
void mp_scene_open(mp_scene_t *s, bool car);
void mp_scene_close(mp_scene_t *s);
void mp_scene_reset_view(mp_scene_t *s);
void mp_scene_invalidate(mp_scene_t *s);
void mp_scene_tick(mp_scene_t *s, uint32_t ms);
void mp_scene_orbit(mp_scene_t *s, int x, int y);
mp_scene_action_t mp_scene_input(mp_scene_t *s, mp_ctx_t *ctx, const mp_input_evt_t *ev);
void mp_scene_render(mp_scene_t *s, mp_canvas_t *fb, const void *state, mp_scene_model_fn draw,
                     const char *title, const char *hint, bool en, const mp_scene_controls_t *controls);
int mp_scene_pressed_tab(const mp_scene_t *s);
mp_box_t mp_scene_tab_box(int index);
