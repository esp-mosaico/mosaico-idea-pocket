// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "mp_ui.h"
void mp_review_begin(const char *name);
void mp_review_action(mp_box_t b, const char *label, mp_action_style_t style);
void mp_review_glyph(uint32_t cp);
void mp_review_text(mp_font_id_t font, int width, const char *label);
