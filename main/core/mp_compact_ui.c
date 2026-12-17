// SPDX-License-Identifier: Apache-2.0
#include "mp_compact_ui.h"
#include "mp_icons.h"
#include "mp_theme.h"

enum {
    TITLE_X = 54, HEADER_CY = 28,
    TAB_INSET = 28, TAB_WIDTH = MP_LCD_W - 2 * TAB_INSET
};

bool mp_compact_hit_back(int x, int y)
{
    return y < MP_COMPACT_HEADER_H && mp_ui_hit_back(x, y);
}

bool mp_compact_hit_right(int x, int y)
{
    return y < MP_COMPACT_HEADER_H && mp_ui_hit_header_right(x, y);
}

int mp_compact_header_left(mp_canvas_t *fb, const char *title, int right_x, uint16_t ink)
{
    if (!fb) return 0;
    mp_icon_chevron_left(fb, 34, HEADER_CY, 18, ink);
    int room = mp_clampi(right_x - TITLE_X - 4, 0, MP_LCD_W - TITLE_X);
    mp_font_id_t font = mp_ui_label_font(title, room);
    mp_ui_label(fb, (mp_box_t){TITLE_X, HEADER_CY - MP_COMPACT_HEADER_H / 2, room, MP_COMPACT_HEADER_H},
                font, MP_ALIGN_LEFT, title, ink);
    return TITLE_X + mp_clampi(mp_font_measure(font, title), 0, room);
}

void mp_compact_header(mp_canvas_t *fb, const char *title,
                       const char *right_label, uint16_t right_color)
{
    if (!fb) return;
    const int y = HEADER_CY - MP_COMPACT_HEADER_H / 2;
    const int action_w = MP_LCD_W - MP_NAV_ACTION_X - MP_NAV_RIGHT_INSET;
    const bool action = right_label && *right_label;
    mp_icon_chevron_left(fb, 34, HEADER_CY, 18, MP_C_TEXT);
    mp_ui_header_title(fb, title, HEADER_CY, action);
    if (action) {
        mp_ui_label(fb, (mp_box_t){MP_NAV_ACTION_X, y, action_w, MP_COMPACT_HEADER_H},
                    MP_TYPE_CAPTION, MP_ALIGN_RIGHT, right_label, right_color);
    }
}

/* Use the same integer partitions for taps and labels, including odd counts. */
static int boundary(int index, int count)
{
    return TAB_INSET + TAB_WIDTH * index / count;
}

int mp_compact_tab_at(int x, int y, int count)
{
    if (count < 2 || count > 5 || y < MP_COMPACT_TAB_TOP || y >= MP_LCD_H ||
        x < TAB_INSET || x >= MP_LCD_W - TAB_INSET) return -1;
    for (int i = 0; i < count; ++i) {
        if (x < boundary(i + 1, count)) return i;
    }
    return -1;
}

void mp_compact_tabs_ink(mp_canvas_t *fb, const char *const *labels, int count, int active,
                         uint16_t ink, uint16_t dim, uint16_t accent)
{
    if (!fb || !labels || count < 2 || count > 5) return;
    /* The system home indicator occupies y=466..470 while touching. */
    mp_gfx_hline(fb, TAB_INSET, MP_COMPACT_TAB_Y, TAB_WIDTH, dim, 76);
    for (int i = 0; i < count; ++i) {
        int x = boundary(i, count);
        int w = boundary(i + 1, count) - x;
        if (i) mp_gfx_vline(fb, x, MP_COMPACT_TAB_Y + 6, 14, dim, 70);
        mp_ui_label(fb, (mp_box_t){x + 2, MP_COMPACT_TAB_Y, w - 4, 26},
                    MP_TYPE_CAPTION, MP_ALIGN_CENTER, labels[i], i == active ? ink : dim);
        if (i == active) {
            int bar_w = mp_clampi(w / 3, 28, 48);
            mp_gfx_fill_round_rect(fb, x + (w - bar_w) / 2, MP_COMPACT_TAB_Y + 25,
                                   bar_w, 3, 1, accent);
        }
    }
}

void mp_compact_tabs(mp_canvas_t *fb, const char *const *labels, int count, int active)
{
    mp_compact_tabs_ink(fb, labels, count, active, MP_C_TEXT, MP_C_TEXT_SEC, MP_C_ORANGE);
}
