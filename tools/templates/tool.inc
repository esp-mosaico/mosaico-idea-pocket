// SPDX-License-Identifier: Apache-2.0
    mp_ui_label(fb, (mp_box_t){32,92,416,44}, MP_TYPE_LABEL, MP_ALIGN_CENTER,
                en ? "Count" : "计数", MP_C_TEXT_TER);
    mp_ui_label(fb, (mp_box_t){32,144,416,148}, MP_TYPE_HERO, MP_ALIGN_CENTER, value, MP_C_TEXT);
