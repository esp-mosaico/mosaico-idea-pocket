// SPDX-License-Identifier: Apache-2.0
/**
 * Official ESP-Mosaico visual design tokens (projected from mosaico-ui
 * design-contract/tokens.json & device-contract.js).
 */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Physical display geometry */
#define MP_LCD_W                480
#define MP_LCD_H                480
#define MP_RADIUS_SCREEN        60
#define MP_RADIUS_PAGE          40
#define MP_RADIUS_CARD_L        24
#define MP_RADIUS_CARD_S        16
#define MP_RADIUS_BTN           12
#define MP_RADIUS_ICON          8
#define MP_RADIUS_PILL          999

/* Layout geometry (mosaico-ui shell & system specs) */
#define MP_STATUS_BAR_H         48
#define MP_NAV_BAR_H            64
#define MP_NAV_BACK_W           96
#define MP_NAV_ACTION_X         340
#define MP_NAV_RIGHT_INSET      32
#define MP_TAB_BAR_X            20
#define MP_TAB_BAR_Y            394
#define MP_TAB_BAR_W            440
#define MP_TAB_BAR_H            66
#define MP_ROW_H                100
#define MP_TOUCH_MIN            88
#define MP_SPACE_UNIT           4
#define MP_INSET                20
#define MP_MOTION_MS            190u
#define MP_TOAST_MS             1700u
#define MP_TOUCH_DANGER_MIN     96
#define MP_TOUCH_GAP            12

/* Interaction thresholds (mosaico-ui interaction-contract.js) */
#define MP_GESTURE_EDGE_LEFT    60
#define MP_GESTURE_EDGE_TOP     56
#define MP_GESTURE_EDGE_BOTTOM  32
#define MP_GESTURE_AXIS_LOCK    8
#define MP_GESTURE_COMMIT_PX    110
#define MP_GESTURE_SWIPE_MIN    60
#define MP_GESTURE_COMMIT_VEL   0.45f
#define MP_KEY_HOLD_MS          600u
#define MP_KEY_DBL_WINDOW_MS    320u

/* RGB888 palette tokens (tokens.json) */
#define MP_RGB_SCREEN           0x000000u
#define MP_RGB_PAGE             0x0D0D0Du
#define MP_RGB_GRAY7            0x0D0D0Du
#define MP_RGB_GRAY6            0x181819u
#define MP_RGB_HERO             0x242425u
#define MP_RGB_CC_BG            0x272727u
#define MP_RGB_GRAY5            0x3B3C3Du
#define MP_RGB_GRAY4            0x909295u
#define MP_RGB_GRAY3            0xB4B6BAu
#define MP_RGB_GRAY2            0xE1E4E9u
#define MP_RGB_GRAY1            0xEDEFF2u
#define MP_RGB_GRAY0            0xF9FAFBu
#define MP_RGB_WHITE            0xFFFFFFu

#define MP_RGB_TEXT_PRIMARY     0xFCFCFFu
#define MP_RGB_TEXT_SECONDARY   0x91919Bu
#define MP_RGB_TEXT_TERTIARY    0xD6D6DEu

#define MP_RGB_ORANGE           0xFF4C01u /* --btn-default */
#define MP_RGB_ORANGE_ACTIVE    0xE64501u /* --btn-active */
#define MP_RGB_ORANGE_DISABLED  0x892C07u /* --btn-disabled */
#define MP_RGB_BRAND_RED        0xE8362Du
#define MP_RGB_STOP             0xB10000u

#define MP_RGB_OK               0x63C270u
#define MP_RGB_WARN             0xFDA711u
#define MP_RGB_ERR              0xFF0000u

/* Classic analog watch face ivory/steel tokens (watch-faces.css) */
#define MP_RGB_CLASSIC_DIAL     0xE8E8E3u
#define MP_RGB_CLASSIC_INK      0x202124u
#define MP_RGB_ORANGE_DIAL      0x161618u
#define MP_RGB_ORANGE_CREAM     0xF4F1E8u

static inline uint16_t mp_rgb565(uint32_t rgb888)
{
    return (uint16_t)(((rgb888 >> 8) & 0xF800u) |
                      ((rgb888 >> 5) & 0x07E0u) |
                      ((rgb888 >> 3) & 0x001Fu));
}

static inline uint32_t mp_rgb888_from_565(uint16_t p)
{
    uint32_t r = ((uint32_t)p >> 11) & 0x1Fu;
    uint32_t g = ((uint32_t)p >> 5) & 0x3Fu;
    uint32_t b = (uint32_t)p & 0x1Fu;
    return (((r << 3) | (r >> 2)) << 16) |
           (((g << 2) | (g >> 4)) << 8) |
           ((b << 3) | (b >> 2));
}

static inline uint16_t mp_rgb565_rgb(uint8_t r, uint8_t g, uint8_t b)
{
    return (uint16_t)((((uint16_t)r & 0xF8u) << 8) |
                      (((uint16_t)g & 0xFCu) << 3) |
                      ((uint16_t)b >> 3));
}

/* Constant expressions also work in static component initializers. */
#define MP_COLOR565(c) ((((c) >> 8) & 0xF800u) | (((c) >> 5) & 0x07E0u) | (((c) >> 3) & 31u))
#define MP_C_BG           MP_COLOR565(MP_RGB_SCREEN)
#define MP_C_PAGE         MP_COLOR565(MP_RGB_PAGE)
#define MP_C_CARD         MP_COLOR565(MP_RGB_GRAY6)
#define MP_C_HERO         MP_COLOR565(MP_RGB_HERO)
#define MP_C_CC_BG        MP_COLOR565(MP_RGB_CC_BG)
#define MP_C_GRAY5        MP_COLOR565(MP_RGB_GRAY5)
#define MP_C_GRAY4        MP_COLOR565(MP_RGB_GRAY4)
#define MP_C_GRAY3        MP_COLOR565(MP_RGB_GRAY3)
#define MP_C_GRAY2        MP_COLOR565(MP_RGB_GRAY2)
#define MP_C_LIGHT        MP_COLOR565(MP_RGB_GRAY1)
#define MP_C_WHITE        MP_COLOR565(MP_RGB_WHITE)
#define MP_C_TEXT         MP_COLOR565(MP_RGB_TEXT_PRIMARY)
#define MP_C_TEXT_SEC     MP_COLOR565(MP_RGB_TEXT_SECONDARY)
#define MP_C_TEXT_TER     MP_COLOR565(MP_RGB_TEXT_TERTIARY)
#define MP_C_ORANGE       MP_COLOR565(MP_RGB_ORANGE)
#define MP_C_ORANGE_ACT   MP_COLOR565(MP_RGB_ORANGE_ACTIVE)
#define MP_C_ORANGE_DIS   MP_COLOR565(MP_RGB_ORANGE_DISABLED)
#define MP_C_OK           MP_COLOR565(MP_RGB_OK)
#define MP_C_WARN         MP_COLOR565(MP_RGB_WARN)
#define MP_C_ERR          MP_COLOR565(MP_RGB_ERR)
#define MP_C_STOP         MP_COLOR565(MP_RGB_STOP)

#define MP_TYPE_CAPTION MP_FONT_SM
#define MP_TYPE_LABEL   MP_FONT_BODY
#define MP_TYPE_TITLE   MP_FONT_LG
#define MP_TYPE_VALUE   MP_FONT_DISP_48
#define MP_TYPE_HERO    MP_FONT_DISP_80

#ifdef __cplusplus
}
#endif
