// SPDX-License-Identifier: Apache-2.0
/* Compact navigation for instruments and full-height canvases. */
#pragma once

#include "mp_ui.h"

#ifdef __cplusplus
extern "C" {
#endif

enum {
    MP_COMPACT_HEADER_H = 48,
    MP_COMPACT_TAB_TOP = 432,
    MP_COMPACT_TAB_Y = 438
};

void mp_compact_header(mp_canvas_t *fb, const char *title,
                       const char *right_label, uint16_t right_color);
/* Leave room for app-specific readouts starting at right_x. Returns the title end. */
int mp_compact_header_left(mp_canvas_t *fb, const char *title, int right_x, uint16_t ink);
bool mp_compact_hit_back(int x, int y);
bool mp_compact_hit_right(int x, int y);

/* Two to five segments. Send taps only, leaving edge swipes with the shell. */
void mp_compact_tabs(mp_canvas_t *fb, const char *const *labels, int count, int active);
int mp_compact_tab_at(int x, int y, int count);

/* For light backgrounds and colored instrument displays. */
void mp_compact_tabs_ink(mp_canvas_t *fb, const char *const *labels, int count, int active,
                         uint16_t ink, uint16_t dim, uint16_t accent);

#ifdef __cplusplus
}
#endif
