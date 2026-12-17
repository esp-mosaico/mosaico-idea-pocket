// SPDX-License-Identifier: Apache-2.0
#include "app_private.h"
#include "mp_shell.h"
#include <assert.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

static mp_shell_t *shell;
static mp_canvas_t screen;
static cube_app_t *app;
static uint32_t now = 1000;

static void frame(uint32_t ms)
{
    now += ms;
    mp_shell_tick(shell, now, ms);
    mp_shell_render(shell, &screen);
    assert(app->scene.mesh && !mesh_overflowed(app->scene.mesh));
}

static void tap(int x, int y)
{
    mp_shell_pointer(shell, true, x, y, now);
    mp_shell_pointer(shell, false, x, y, now += 30);
    frame(33);
}

/* Project actual sticker centres so the tests exercise screen picking, ray
 * intersection, layer selection, gesture arbitration and scoring together. */
static void point(bool down, const float p[3])
{
    mesh_cam_t c;
    mesh_camera(app->scene.mesh, &c);
    float z = -c.sy * p[0] + c.cy * p[2];
    float scale = c.focal / (8.6f - c.sp * p[1] - c.cp * z);
    int x = STAGE_X + lroundf(c.cx + scale * (c.cy * p[0] + c.sy * p[2]));
    int y = STAGE_Y + lroundf(c.cy_scr - scale * (c.cp * p[1] - c.sp * z));
    mp_shell_pointer(shell, down, x, y, now);
}

static void twist(cube_move_t t, float distance, bool pinch)
{
    int face = t.axis == 2 ? 0 : 2;
    float p[3] = {0};
    p[face] = 1.252f;
    p[t.axis] = t.layer * .826f;
    point(true, p);
    assert(app->game.cube.held);
    p[3 - t.axis - face] += (t.axis == 0 ? -1 : 1) * t.sign * distance;
    now += 50;
    point(true, p);
    if (pinch) {
        assert(mp_shell_pinch(shell, MP_INP_PINCH_BEGIN, 65536, now));
        assert(!app->game.cube.held && !app->game.cube.settling);
        assert(mp_shell_pinch(shell, MP_INP_PINCH_UPDATE, 98304, now));
        assert(app->scene.camera.zoom == 1.5f);
        assert(mp_shell_pinch(shell, MP_INP_PINCH_UPDATE, 81920, now));
        assert(app->scene.camera.zoom == 1.25f);
        assert(mp_shell_pinch(shell, MP_INP_PINCH_END, 65536, now));
    }
    now += 80;
    point(false, p);
    frame(130);
}

static void solve(void)
{
    cube_game_t *g = &app->game;
    assert(g->phase == CUBE_READY && !cube_solved(&g->cube));
    uint32_t start = now;
    for (unsigned index = g->length; index; --index) {
        cube_move_t t = g->scramble[index - 1];
        t.sign *= -1;
        twist(t, .98f, false);
        if (index > 1) assert(g->phase == CUBE_RUNNING);
    }
    assert(g->phase == CUBE_WON && cube_solved(&g->cube));
    assert(g->steps == g->length && g->elapsed_ms == now - 130 - start);
    uint32_t score = g->elapsed_ms;
    frame(2710);
    assert(g->elapsed_ms == score && app->best_ms[g->level] == score);
}

int main(void)
{
    mp_store_t st;
    mp_store_defaults(&st);
    shell = calloc(1, sizeof(*shell));
    assert(shell && mp_shell_init(shell, &st, NULL));
    mp_canvas_init(&screen, calloc(480 * 480, sizeof(uint16_t)), 480, 480);
    mp_app_id_t id;
    assert(mp_app_resolve_alias("打开魔方", &id, NULL) && id == MP_ID_CUBE);
    assert(mp_layout_find(&st, id) >= 0);
    assert(mp_layout_remove(&st, id) && mp_layout_restore(&st, id));
    assert(!mp_shell_pinch(shell, MP_INP_PINCH_BEGIN, 65536, now));
    unsigned row = 0;
    while (row < mp_layout_count(&st, false) && mp_layout_nth(&st, row, false) != id) ++row;
    assert(row < mp_layout_count(&st, false));
    mp_shell_open_desktop(shell, 0);
    st.desktop_list_mode = 1;
    mp_desktop_scroll(shell, -(int)row * 96);
    mp_shell_render(shell, &screen);
    mp_desktop_tap(shell, 200, 112 + (int)row * 96 - shell->desktop_list_scroll);
    assert(shell->active_app == id);
    app = (cube_app_t *)shell->app_arena;
    cube_game_t *g = &app->game;
    for (int i = 0; i < 15; ++i) frame(33);
    assert(cube_solved(&g->cube) && app->scene.samples == 8);
    tap(240, 426);
    assert(g->length == 1);
    cube_state_t initial = g->cube;
    twist(g->scramble[0], .11f, false);
    twist(g->scramble[0], 1.f, true);
    assert(!memcmp(initial.stickers, g->cube.stickers, sizeof(initial.stickers)));
    assert(g->phase == CUBE_READY && !g->steps && !g->elapsed_ms);
    tap(350, 35);
    assert(app->scene.camera.zoom == 1.f);
    solve();
    assert(g->record && app->best_ms[CUBE_ONE] == 130);

    tap(390, 426);
    assert(g->length == 3);
    initial = g->cube;
    tap(417, 35);
    assert(app->scene.camera.zoom > 1.f);
    tap(240, 426);
    assert(g->phase == CUBE_DEMO && app->scene.camera.zoom == 1.f);
    for (int i = 0; i < 37; ++i) frame(100);
    assert(g->phase == CUBE_SHOWN && cube_solved(&g->cube) && !app->best_ms[CUBE_THREE]);
    tap(90, 426);
    assert(!memcmp(initial.stickers, g->cube.stickers, sizeof(initial.stickers)));
    solve();

    tap(90, 426);
    assert(g->length == 24);
    twist(g->scramble[0], .98f, false);
    assert(g->steps == 1 && g->phase == CUBE_RUNNING);
    frame(5250);
    assert(g->elapsed_ms == 5510);
    mp_shell_on_ai_click(shell, now);
    frame(15200);
    assert(shell->app_paused && g->elapsed_ms == 5510);
    mp_shell_on_ai_click(shell, now);
    frame(70);
    assert(!shell->app_paused && g->elapsed_ms == 5580);
    mp_shell_go_home(shell);
    mp_shell_tick(shell, now += 34000, 34000);
    mp_shell_resume_app(shell, id);
    assert(shell->active_app == id && g->steps == 1 && app->scene.mesh);
    assert(shell->app_paused);
    mp_shell_on_ai_click(shell, now);
    frame(33);
    assert(g->elapsed_ms == 5613);
    tap(240, 426);
    assert(g->assisted && !g->history_count);
    tap(90, 426);
    solve();
    mp_shell_go_home(shell);
    mp_shell_open_app(shell, id, 0);
    assert(app->best_ms[CUBE_ONE] && app->best_ms[CUBE_THREE] && app->best_ms[CUBE_CHALLENGE]);
    for (int i = -1; i <= 1; ++i) cube_turn(&g->cube, 0, i, 1, false);
    assert(cube_solved(&g->cube));
    /* Rotating middle slices expose extra rounded surfaces at grazing angles. */
    for (int i = 0; i < 24; ++i) {
        app->scene.camera = (mp_scene_camera_t){i * .43f, (i % 7 - 3) * .47f,
                                               i % 2 ? SCENE_MAX_ZOOM : SCENE_MIN_ZOOM};
        cube_turn(&g->cube, i % 3, 0, i % 2 ? 1 : -1, true);
        frame(24);
        frame(100);
    }
    mp_shell_deinit(shell);
    free(screen.pixels);
    free(shell);
}
