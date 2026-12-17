// SPDX-License-Identifier: Apache-2.0
    mp_gfx_fill_vgrad_round_rect(fb, 0, 0, 480, 480, 0, MP_RGB_HERO, MP_RGB_SCREEN);
    for (int i = 0; i < 48; ++i) {
        float a = i * 2.39996f + s->value * 0.18f;
        float r = 76 + i * 4;
        mp_gfx_fill_circle(fb, 240 + r*mp_sinf(a), 204 - r*mp_cosf(a), 4 + i%8,
                           i%5 ? MP_C_GRAY4 : MP_C_ORANGE, 100);
    }
    mp_ui_label(fb, (mp_box_t){32,122,416,152}, MP_TYPE_HERO, MP_ALIGN_CENTER, value, MP_C_TEXT);
