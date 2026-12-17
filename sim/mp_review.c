// SPDX-License-Identifier: Apache-2.0
/* Host instrumentation. No dependency on this unit in device builds. */
#include "mp_review.h"
#include "mp_theme.h"
#include <stdio.h>

static const char *screen;
static mp_box_t controls[64];
static int count;

void mp_review_begin(const char *name)
{
    screen = name;
    count = 0;
}

void mp_review_glyph(uint32_t cp)
{
    if (screen && cp >= 32) printf("UI: %s missing glyph U+%04X\n", screen, (unsigned)cp);
}

void mp_review_text(mp_font_id_t font, int width, const char *label)
{
    if (screen && label && mp_font_measure(font, label) > width)
        printf("UI: %s text %d > %dpx: %.64s\n", screen, mp_font_measure(font, label), width, label);
}

static bool outside(int x, int y)
{
    int dx = x - mp_clampi(x, MP_RADIUS_SCREEN, MP_LCD_W - MP_RADIUS_SCREEN);
    int dy = y - mp_clampi(y, MP_RADIUS_SCREEN, MP_LCD_H - MP_RADIUS_SCREEN);
    return dx*dx + dy*dy > MP_RADIUS_SCREEN*MP_RADIUS_SCREEN;
}

void mp_review_action(mp_box_t b, const char *label, mp_action_style_t style)
{
    if (!screen) return;
    int l = b.x, r = l + b.w, t = b.y, bottom = t + b.h;
    if (l < 0 || t < 0 || r > MP_LCD_W || bottom > MP_LCD_H || b.w <= 0 || b.h <= 0 ||
        outside(l, t + b.h/2) || outside(r, t + b.h/2) || outside(l + b.w/2, bottom))
        printf("UI: %s unsafe action at %d,%d %s\n", screen, l, t, label);
    if (t + b.h/2 < MP_GESTURE_EDGE_TOP || t + b.h/2 >= MP_LCD_H - MP_GESTURE_EDGE_BOTTOM)
        printf("UI: %s action center in system edge %s\n", screen, label);
    if (style == MP_ACTION_DANGER && (b.w < MP_TOUCH_DANGER_MIN || b.h < MP_TOUCH_DANGER_MIN))
        printf("UI: %s small destructive action %s\n", screen, label);
    for (int i = 0; i < count; ++i) {
        mp_box_t a = controls[i];
        if (l < a.x + a.w && a.x < r && t < a.y + a.h && a.y < bottom)
            printf("UI: %s overlapping action %s\n", screen, label);
    }
    if (count < 64) controls[count++] = b;
}
