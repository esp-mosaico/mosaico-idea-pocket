// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "mp_app.h"

/* The UI owner submits frames, renders previews and consumes results. */
bool mp_photo_save_pending(void);
bool mp_photo_save_full(void);
/* Borrowed only until the next UI tick. */
const uint16_t *mp_photo_save_preview(int *w, int *h, bool *mirror);
bool mp_photo_save_start(mp_ctx_t *ctx, const uint16_t *pixels, int w, int h,
                         bool mirror, bool sentry);
bool mp_photo_save_tick(mp_ctx_t *ctx);
void mp_photo_save_drain(void);
