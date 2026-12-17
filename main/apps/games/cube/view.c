// SPDX-License-Identifier: Apache-2.0
#include "app_private.h"
#include "mp_theme.h"
#include <stdio.h>

static void model(mesh_t *mesh, const void *state)
{
    const cube_app_t *s = state;
    cube_model(mesh, &s->game.cube);
}

static void duration(char buf[16], uint32_t ms)
{
    unsigned seconds = ms / 1000;
    if (seconds >= 3600)
        snprintf(buf, 16, "%u:%02u:%02u", seconds / 3600, seconds / 60 % 60, seconds % 60);
    else
        snprintf(buf, 16, "%02u:%02u.%02u", seconds / 60, seconds % 60, (unsigned)(ms / 10 % 100));
}

void cube_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb)
{
    cube_app_t *s = state;
    cube_game_t *g = &s->game;
    bool en = ctx->lang_en;
    bool choose = g->phase == CUBE_HOME || g->phase == CUBE_WON;
    bool lesson = g->level == CUBE_ONE || g->level == CUBE_THREE;
    char clock[16], best[16], status[96];
    duration(clock, g->elapsed_ms);
    duration(best, g->level == CUBE_FREE ? 0 : s->best_ms[g->level]);
    const char *title = clock, *hint = status;
    switch (g->phase) {
    case CUBE_HOME:
        title = en ? "Cube" : "魔方";
        hint = en ? "Drag tiles to turn  ·  Drag outside to orbit" : "拖动色块转层  ·  拖动空白旋转  ·  双指缩放";
        break;
    case CUBE_READY:
        if (s->best_ms[g->level])
            snprintf(status, sizeof(status), en ? "Best %s   ·   Turn to start" : "最佳 %s   ·   首次转层开始计时", best);
        else hint = en ? "Look around  ·  First turn starts the timer" : "先观察魔方  ·  首次转层开始计时";
        break;
    case CUBE_RUNNING:
        snprintf(status, sizeof(status), en ? "%u moves   ·   %s" : "%u 步   ·   %s", (unsigned)g->steps,
                 g->assisted ? (en ? "Assisted" : "已使用撤销") :
                 lesson ? (en ? "Practice" : "还原练习") :
                 g->level == CUBE_FREE ? (en ? "Free play" : "自由练习") : (en ? "Challenge" : "计时挑战"));
        break;
    case CUBE_WON:
        snprintf(status, sizeof(status), !en ? "已复原  ·  %u 步%s" :
                 g->steps == 1 ? "Solved in %u move%s" : "Solved in %u moves%s", (unsigned)g->steps,
                 g->record ? (en ? "  ·  New best!" : "  ·  新纪录！") :
                 g->assisted ? (en ? "  ·  Assisted" : "  ·  已用撤销") : "");
        break;
    case CUBE_DEMO: {
        static const char *const faces[] = {"右面", "顶面", "正面"};
        static const char *const sides[] = {"Right", "Up", "Front"};
        /* The inverse of a positive scramble is clockwise viewed from outside. */
        unsigned i = g->demo_left == g->length ? g->length - 1 : g->demo_left;
        cube_move_t t = g->scramble[i];
        bool cw = t.sign > 0;
        title = en ? "Demo" : "慢速演示";
        snprintf(status, sizeof(status), "%u / %u   ·   %c%s   ·   %s%s", g->length - i, g->length,
                 "RUF"[t.axis], cw ? "" : "'", en ? sides[t.axis] : faces[t.axis],
                 en ? (cw ? " clockwise" : " counterclockwise") : (cw ? "顺时针转 90°" : "逆时针转 90°"));
        break;
    }
    case CUBE_SHOWN:
        title = en ? "Demo" : "慢速演示";
        hint = en ? "Tap Retry to try the same scramble" : "点「重练」试试刚才的题";
        break;
    }
    mp_scene_controls_t controls = {0};
    const char **labels = controls.labels;
    if (choose) {
        labels[0] = en ? "Shuffle" : "打乱挑战";
        labels[1] = en ? "1 turn" : "1 步练习";
        labels[2] = en ? "3 turns" : "3 步练习";
    } else {
        labels[0] = g->level == CUBE_FREE ? (en ? "Shuffle" : "打乱") : (en ? "Retry" : "重练");
        labels[1] = lesson ? (en ? "Demo" : "演示") : (en ? "Undo" : "撤销");
        labels[2] = en ? "Reset" : "复原";
    }
    for (int i = 0; i < 3; ++i) {
        mp_action_style_t style = i == 0 && (choose || g->phase == CUBE_SHOWN) ? MP_ACTION_PRIMARY : MP_ACTION_SECONDARY;
        if ((i == 1 && !choose && !lesson && !g->history_count) || !s->scene.mesh)
            style = MP_ACTION_DISABLED;
        controls.styles[i] = style;
    }
    mp_scene_render(&s->scene, fb, state, model, title, hint, en, &controls);
}
