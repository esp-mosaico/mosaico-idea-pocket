// SPDX-License-Identifier: Apache-2.0
#include "app_private.h"

static void tea_tile(mp_canvas_t *fb, unsigned kind, bool en, bool selected, bool pressed)
{
    const uint16_t colors[] = {MP_C_OK, MP_C_WARN, MP_C_ORANGE};
    mp_box_t b = tea_buttons[TEA_GREEN + kind];
    uint16_t ink = selected ? colors[kind] : MP_C_TEXT_SEC;
    mp_gfx_fill_round_rect(fb, b.x, b.y, b.w, b.h, MP_RADIUS_CARD_L,
                           pressed ? MP_C_GRAY5 : selected ? MP_C_HERO : MP_C_CARD);
    if (selected) mp_gfx_stroke_round_rect(fb, b.x, b.y, b.w, b.h,
                                           MP_RADIUS_CARD_L, 2, ink, 255);
    int x = b.x + b.w / 2, y = b.y + 25;
    /* Paired leaves with tapered ends. */
    for (int i = 0; i <= 16; ++i) {
        float f = i / 16.f;
        float r = mp_sinf(f * 3.14159265f) * 5.5f + .8f;
        mp_gfx_fill_circle(fb, x + 17*f, y + 7 - 17*f, r, ink, 255);
        mp_gfx_fill_circle(fb, x - 14*f, y + 7 - 12*f, r * .82f, ink, 190);
    }
    mp_ui_label(fb, (mp_box_t){b.x,b.y+36,b.w,44}, MP_TYPE_LABEL, MP_ALIGN_CENTER,
                tea_name(kind, en), selected ? MP_C_TEXT : MP_C_TEXT_TER);
}

static void draw_time(mp_canvas_t *fb, unsigned seconds, uint16_t ink)
{
    const int left[] = {114,172,250,308};
    const unsigned digits[] = {seconds / 600, seconds / 60 % 10, seconds % 60 / 10, seconds % 10};
    for (int i = 0; i < 4; ++i) {
        char digit[] = {(char)('0' + digits[i]), 0};
        mp_font_draw_aligned(fb, MP_TYPE_HERO, left[i]-4, 188, 66,
                             MP_ALIGN_CENTER, digit, ink, 255);
    }
    mp_gfx_fill_circle(fb, 240, 219, 4, ink, 255);
    mp_gfx_fill_circle(fb, 240, 245, 4, ink, 255);
}

void tea_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb)
{
    static const char *const actions[][2] = {
        {"开始泡茶","Start brewing"}, {"暂停","Pause"}, {"继续","Resume"}, {"再泡一次","Brew again"}
    };
    static const char *const hints[][2] = {
        {"每次调整 15 秒","Adjust in 15 s steps"}, {"泡茶中","Brewing"},
        {"已暂停","Paused"}, {"茶泡好了","Tea is ready"}
    };
    const tea_view_t *view = state;
    const tea_timer_t *t = tea_timer();
    bool en = ctx->lang_en;
    const mp_app_desc_t *app = mp_app_get(MP_ID_TEA);
    mp_canvas_clear(fb, MP_C_BG);
    mp_ui_header(fb, en ? app->name_en : app->name_zh, true, en ? "Reset" : "重置");
    for (unsigned i = 0; i < TEA_KINDS; ++i)
        tea_tile(fb, i, en, t->kind == i, view->pressed == TEA_GREEN + i);
    for (tea_button_t key = TEA_LESS; key <= TEA_MORE; ++key) {
        mp_ui_action(fb, tea_buttons[key], key == TEA_LESS ? "-" : "+",
                     tea_enabled(key) ? MP_ACTION_SECONDARY : MP_ACTION_DISABLED, view->pressed == key);
    }
    uint16_t ink = t->phase == TEA_READY ? MP_C_OK : MP_C_TEXT;
    draw_time(fb, (t->remaining_ms + 999u) / 1000u, ink);
    mp_ui_label(fb, (mp_box_t){20,282,440,32}, MP_TYPE_LABEL, MP_ALIGN_CENTER,
                hints[t->phase][en], t->phase == TEA_READY ? MP_C_OK : MP_C_TEXT_TER);
    if (t->phase != TEA_IDLE)
        mp_ui_progress(fb, (mp_box_t){40,324,400,8},
                       (1000u*t->seconds - t->remaining_ms) / (10u*t->seconds), MP_C_OK);
    mp_ui_action(fb, tea_buttons[TEA_MAIN], actions[t->phase][en],
                 MP_ACTION_PRIMARY, view->pressed == TEA_MAIN);
}
