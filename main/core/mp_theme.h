// SPDX-License-Identifier: Apache-2.0
/**
 * Official ESP-Mosaico visual design tokens forwarding to SDK `mosaico_theme.h`
 * (`components/mosaico_gfx`).
 */
#pragma once

#include "mosaico_theme.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Physical display geometry */
#define MP_LCD_W                MOSAICO_LCD_W
#define MP_LCD_H                MOSAICO_LCD_H
#define MP_RADIUS_SCREEN        MOSAICO_RADIUS_SCREEN
#define MP_RADIUS_PAGE          MOSAICO_RADIUS_PAGE
#define MP_RADIUS_CARD_L        MOSAICO_RADIUS_CARD_L
#define MP_RADIUS_CARD_S        MOSAICO_RADIUS_CARD_S
#define MP_RADIUS_BTN           MOSAICO_RADIUS_BTN
#define MP_RADIUS_ICON          MOSAICO_RADIUS_ICON
#define MP_RADIUS_PILL          MOSAICO_RADIUS_PILL

/* Layout geometry */
#define MP_STATUS_BAR_H         MOSAICO_STATUS_BAR_H
#define MP_NAV_BAR_H            MOSAICO_NAV_BAR_H
#define MP_NAV_BACK_W           MOSAICO_NAV_BACK_W
#define MP_NAV_ACTION_X         MOSAICO_NAV_ACTION_X
#define MP_NAV_RIGHT_INSET      MOSAICO_NAV_RIGHT_INSET
#define MP_TAB_BAR_X            MOSAICO_TAB_BAR_X
#define MP_TAB_BAR_Y            MOSAICO_TAB_BAR_Y
#define MP_TAB_BAR_W            MOSAICO_TAB_BAR_W
#define MP_TAB_BAR_H            MOSAICO_TAB_BAR_H
#define MP_ROW_H                MOSAICO_ROW_H
#define MP_TOUCH_MIN            MOSAICO_TOUCH_MIN
#define MP_SPACE_UNIT           MOSAICO_SPACE_UNIT
#define MP_INSET                MOSAICO_INSET
#define MP_MOTION_MS            MOSAICO_MOTION_MS
#define MP_TOAST_MS             MOSAICO_TOAST_MS
#define MP_TOUCH_DANGER_MIN     MOSAICO_TOUCH_DANGER_MIN
#define MP_TOUCH_GAP            MOSAICO_TOUCH_GAP

/* Interaction thresholds */
#define MP_GESTURE_EDGE_LEFT    MOSAICO_GESTURE_EDGE_LEFT
#define MP_GESTURE_EDGE_TOP     MOSAICO_GESTURE_EDGE_TOP
#define MP_GESTURE_EDGE_BOTTOM  MOSAICO_GESTURE_EDGE_BOTTOM
#define MP_GESTURE_AXIS_LOCK    MOSAICO_GESTURE_AXIS_LOCK
#define MP_GESTURE_COMMIT_PX    MOSAICO_GESTURE_COMMIT_PX
#define MP_GESTURE_SWIPE_MIN    MOSAICO_GESTURE_SWIPE_MIN
#define MP_GESTURE_COMMIT_VEL   MOSAICO_GESTURE_COMMIT_VEL
#define MP_KEY_HOLD_MS          MOSAICO_KEY_HOLD_MS
#define MP_KEY_DBL_WINDOW_MS    MOSAICO_KEY_DBL_WINDOW_MS

/* RGB888 palette tokens */
#define MP_RGB_SCREEN           MOSAICO_RGB_SCREEN
#define MP_RGB_PAGE             MOSAICO_RGB_PAGE
#define MP_RGB_GRAY7            MOSAICO_RGB_GRAY7
#define MP_RGB_GRAY6            MOSAICO_RGB_GRAY6
#define MP_RGB_HERO             MOSAICO_RGB_HERO
#define MP_RGB_CC_BG            MOSAICO_RGB_CC_BG
#define MP_RGB_GRAY5            MOSAICO_RGB_GRAY5
#define MP_RGB_GRAY4            MOSAICO_RGB_GRAY4
#define MP_RGB_GRAY3            MOSAICO_RGB_GRAY3
#define MP_RGB_GRAY2            MOSAICO_RGB_GRAY2
#define MP_RGB_GRAY1            MOSAICO_RGB_GRAY1
#define MP_RGB_GRAY0            MOSAICO_RGB_GRAY0
#define MP_RGB_WHITE            MOSAICO_RGB_WHITE

#define MP_RGB_TEXT_PRIMARY     MOSAICO_RGB_TEXT_PRIMARY
#define MP_RGB_TEXT_SECONDARY   MOSAICO_RGB_TEXT_SECONDARY
#define MP_RGB_TEXT_TERTIARY    MOSAICO_RGB_TEXT_TERTIARY

#define MP_RGB_ORANGE           MOSAICO_RGB_ORANGE
#define MP_RGB_ORANGE_ACTIVE    MOSAICO_RGB_ORANGE_ACTIVE
#define MP_RGB_ORANGE_DISABLED  MOSAICO_RGB_ORANGE_DISABLED
#define MP_RGB_BRAND_RED        MOSAICO_RGB_BRAND_RED
#define MP_RGB_STOP             MOSAICO_RGB_STOP

#define MP_RGB_OK               MOSAICO_RGB_OK
#define MP_RGB_WARN             MOSAICO_RGB_WARN
#define MP_RGB_ERR              MOSAICO_RGB_ERR

#define MP_RGB_CLASSIC_DIAL     MOSAICO_RGB_CLASSIC_DIAL
#define MP_RGB_CLASSIC_INK      MOSAICO_RGB_CLASSIC_INK
#define MP_RGB_ORANGE_DIAL      MOSAICO_RGB_ORANGE_DIAL
#define MP_RGB_ORANGE_CREAM     MOSAICO_RGB_ORANGE_CREAM

static inline uint16_t mp_rgb565(uint32_t rgb888) { return mosaico_rgb565(rgb888); }
static inline uint32_t mp_rgb888_from_565(uint16_t p) { return mosaico_rgb888_from_565(p); }
static inline uint16_t mp_rgb565_rgb(uint8_t r, uint8_t g, uint8_t b)
{
    return mosaico_rgb565_rgb(r, g, b);
}

#define MP_COLOR565(c)          MOSAICO_COLOR565(c)
#define MP_C_BG                 MOSAICO_C_BG
#define MP_C_PAGE               MOSAICO_C_PAGE
#define MP_C_CARD               MOSAICO_C_CARD
#define MP_C_HERO               MOSAICO_C_HERO
#define MP_C_CC_BG              MOSAICO_C_CC_BG
#define MP_C_GRAY5              MOSAICO_C_GRAY5
#define MP_C_GRAY4              MOSAICO_C_GRAY4
#define MP_C_GRAY3              MOSAICO_C_GRAY3
#define MP_C_GRAY2              MOSAICO_C_GRAY2
#define MP_C_LIGHT              MOSAICO_C_LIGHT
#define MP_C_WHITE              MOSAICO_C_WHITE
#define MP_C_TEXT               MOSAICO_C_TEXT
#define MP_C_TEXT_SEC           MOSAICO_C_TEXT_SEC
#define MP_C_TEXT_TER           MOSAICO_C_TEXT_TER
#define MP_C_ORANGE             MOSAICO_C_ORANGE
#define MP_C_ORANGE_ACT         MOSAICO_C_ORANGE_ACT
#define MP_C_ORANGE_DIS         MOSAICO_C_ORANGE_DIS
#define MP_C_OK                 MOSAICO_C_OK
#define MP_C_WARN               MOSAICO_C_WARN
#define MP_C_ERR                MOSAICO_C_ERR
#define MP_C_STOP               MOSAICO_C_STOP
#define MP_C_DANGER_TEXT        MOSAICO_C_DANGER_TEXT
#define MP_C_ACCENT_LOW         MOSAICO_C_ACCENT_LOW
#define MP_C_OK_LOW             MOSAICO_C_OK_LOW

#define MP_BORDER_CARD_A        MOSAICO_BORDER_CARD_A
#define MP_BORDER_FLOAT_A       MOSAICO_BORDER_FLOAT_A

#define MP_TYPE_CAPTION         MP_FONT_SM
#define MP_TYPE_LABEL           MP_FONT_BODY
#define MP_TYPE_TITLE           MP_FONT_LG
#define MP_TYPE_VALUE           MP_FONT_DISP_48
#define MP_TYPE_HERO            MP_FONT_DISP_80

#ifdef __cplusplus
}
#endif
