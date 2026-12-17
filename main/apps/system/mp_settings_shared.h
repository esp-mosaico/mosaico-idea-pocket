// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "mp_shell.h"

int mp_shared_height(const mp_ctx_t *ctx);
void mp_shared_open(mp_ctx_t *ctx, mp_settings_ui_t *ui, uint8_t page);
void mp_shared_tick(mp_ctx_t *ctx, mp_settings_ui_t *ui);
bool mp_shared_back(mp_ctx_t *ctx, mp_settings_ui_t *ui);
void mp_shared_render(mp_ctx_t *ctx, const mp_settings_ui_t *ui, mp_canvas_t *fb);
void mp_shared_tap(mp_ctx_t *ctx, mp_settings_ui_t *ui, int x, int y);
bool mp_shared_submit(mp_ctx_t *ctx, mp_settings_ui_t *ui, mp_vibe_op_t op, const char *value);
