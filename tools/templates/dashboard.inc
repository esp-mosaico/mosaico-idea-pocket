// SPDX-License-Identifier: Apache-2.0
    mp_ui_label(fb, (mp_box_t){32,76,416,48}, MP_TYPE_LABEL, MP_ALIGN_LEFT,
                en ? "Total" : "累计", MP_C_TEXT_TER);
    mp_ui_label(fb, (mp_box_t){32,122,416,112}, MP_TYPE_HERO, MP_ALIGN_LEFT, value, MP_C_TEXT);
    mp_ui_progress(fb, (mp_box_t){32,246,416,12}, s->value % 100, MP_C_ORANGE);
    mp_ui_label(fb, (mp_box_t){32,270,416,40}, MP_TYPE_CAPTION, MP_ALIGN_LEFT,
                en ? "Progress to next 100" : "距离下一个整百", MP_C_TEXT_SEC);
