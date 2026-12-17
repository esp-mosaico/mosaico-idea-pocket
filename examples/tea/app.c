// SPDX-License-Identifier: Apache-2.0
#include "app_private.h"

static tea_button_t hit(int x, int y)
{
    if (mp_ui_hit_header_right(x, y)) return TEA_RESET;
    for (tea_button_t key = TEA_GREEN; key <= TEA_MAIN; ++key)
        if (mp_box_hit(tea_buttons[key], x, y) && tea_enabled(key)) return key;
    return TEA_NONE;
}

static void input(mp_ctx_t *ctx, void *state, const mp_input_evt_t *event)
{
    tea_view_t *view = state;
    tea_button_t key = hit(event->x, event->y);
    switch (event->type) {
    case MP_INP_DOWN:
        view->pressed = key;
        break;
    case MP_INP_UP:
    case MP_INP_MOVE:
    case MP_INP_CANCEL:
        if (event->type != MP_INP_MOVE || key != view->pressed) view->pressed = TEA_NONE;
        break;
    case MP_INP_BOOT_CLICK:
        tea_apply(ctx, TEA_MAIN, event->now_ms);
        break;
    case MP_INP_DOUBLE_TAP:
        if (key == TEA_LESS || key == TEA_MORE) tea_apply(ctx, key, event->now_ms);
        break;
    case MP_INP_TAP:
        if (mp_ui_hit_back(event->x, event->y)) ctx->go_home(ctx);
        else tea_apply(ctx, key, event->now_ms);
        break;
    default: break;
    }
}

const mp_app_desc_t mp_app_tea = {
    MP_INFO_TEA,
    .state_size = sizeof(tea_view_t),
    .on_render = tea_render, .on_input = input,
    .on_mcp_cmd = tea_mcp,
};
