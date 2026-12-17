// SPDX-License-Identifier: Apache-2.0
    mp_ui_row(fb, (mp_box_t){20,100,440,96}, en ? "Total" : "累计", value, true);
    mp_ui_row(fb, (mp_box_t){20,208,440,96}, en ? "Storage" : "存储",
              en ? "On device" : "本机", false);
