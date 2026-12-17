// SPDX-License-Identifier: Apache-2.0
    mp_gfx_fill_circle(fb, 240, 196, 116, MP_C_HERO, 255);
    mp_gfx_fill_circle(fb, 240, 196, 109, MP_C_BG, 255);
    float a = (s->value % 60) * 0.10471976f;
    mp_gfx_fill_circle(fb, 240 + 112*mp_sinf(a), 196 - 112*mp_cosf(a), 9, MP_C_ORANGE, 255);
    mp_ui_label(fb, (mp_box_t){126,142,228,108}, MP_TYPE_HERO, MP_ALIGN_CENTER, value, MP_C_TEXT);
