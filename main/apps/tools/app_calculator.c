// SPDX-License-Identifier: Apache-2.0
/**
 * Page 3 Slot 3: Pocket Arithmetic Instrument (计算器 / Calc) — 1:1 2026-09-05
 * Pure-Black OLED Spec matching mosaico-ui `apps/calculator`
 * (`40-basic.png`, `41-scientific.png`, `42-split.png`, `43-history.png`,
 * `31-number-base.png`).
 *
 * Pure single-precision float + integer 480x480 RGB565 renderer (zero double,
 * zero %f, R60 corner safe, 100% pure #000000 OLED chassis, crisp 1px #2A2C30
 * hairlines, #FF4C01 orange accents/operators/CTAs, zero white cards, zero
 * gray keycap boxes):
 *  - Tab 0 (标准 / Basic): Icon-only top utility bar (<, 2x2 grid, sci expand,
 *    ( ), split bill, history clock-arc), pure-OLED right-aligned expression +
 *    giant white MP_FONT_DISP_48 result, 1px hairline, borderless 4x5 keypad
 *    with solid #FF4C01 rounded-rect '=' key.
 *  - Tab 1 (科学 / Sci): Same top bar (expand icon lit #FF4C01), shared pure-
 *    OLED display, inline 2nd + DEG/RAD + scrollable scientific strip (sin,
 *    cos, tan, ln, log, √x, π, x², 1/x, x! & 2nd inverses/exp/cbrt/abs/e),
 *    and borderless 4x5 numeric keypad directly beneath.
 *  - Tab 2 (分账 / Split): Pure-OLED receipt layout with orange <- header,
 *    hero white per-person amount & cent-exact remainder note, 3-column
 *    BILL/TIP/TOTAL strip, flat underlined 0/10/15/20% tip tabs, borderless
 *    1-12 people stepper, and full-width solid #FF4C01 CTA with bold black text.
 *  - Tab 3 (进制 / Base): Pure-OLED 32-bit integer converter with orange <-
 *    header + 2x2 grid action, flat underlined BIN/OCT/DEC/HEX tabs, active
 *    input readout + UNSIGNED/SIGNED toggle, 3 simultaneous other-base rows,
 *    and borderless 5x4 hex/dec keypad matching 31-number-base.png.
 *  - Tab 4 (历史 / Hist): Pure-OLED paper tape with orange <- header, count +
 *    two-step CLEAR -> CLEAR? action, 4px orange active left rail, tap-left to
 *    edit expression / tap-right to reuse result.
 */
#include "mp_flick.h"
#include "mp_apps_decl.h"
#include "mp_audio.h"
#include "mp_font.h"
#include "mp_icons.h"
#include "mp_theme.h"
#include "mp_ui.h"

#include <limits.h>
#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* -------------------------------------------------------------------------- */
/* Pure-Black OLED Instrument Palette & Geometry Tokens (480x480, R60 safe)   */
/* -------------------------------------------------------------------------- */

#define CALC_C_BG               MP_C_BG                 /* #000000 pure OLED */
#define CALC_C_DIVIDER          mp_rgb565(0x2A2C30u)    /* 1px crisp hairline */
#define CALC_C_EXPR             mp_rgb565(0xD4D6DCu)    /* upper expression */
#define CALC_C_PREVIEW          mp_rgb565(0xD8DAE0u)    /* live typing result */
#define CALC_C_MUTED            mp_rgb565(0x91919Bu)    /* metadata / labels */
#define CALC_C_HINT             mp_rgb565(0x5E6068u)    /* empty placeholder */
#define CALC_C_DIM_KEY          mp_rgb565(0x52545Cu)    /* disabled base key */
#define CALC_C_PRESS            mp_rgb565(0x1D1F24u)    /* tactile tap flash */
#define CALC_C_ERR              mp_rgb565(0xFF453Au)    /* readable OLED red */
#define CALC_C_DANGER_BG        mp_rgb565(0xB82018u)    /* CLEAR? confirm */
#define CALC_C_ORANGE_DIS       mp_rgb565(0x5E2108u)    /* disabled orange */

#define CALC_PI_F               3.14159265f
#define CALC_E_F                2.71828183f
#define CALC_DEG2RAD_F          0.0174532925f
#define CALC_RAD2DEG_F          57.2957795f
#define CALC_LN10_F             2.30258509f

#define CALC_EXPR_MAX           32u
#define CALC_EXPR_BUF           48u
#define CALC_INPUT_DIGITS       12u
#define CALC_HIST_MAX           12u
#define CALC_MAX_SPLIT_CENTS    999999LL                /* 9,999.99 */
#define CALC_DEFAULT_BILL_CENTS 0LL
#define CALC_COMMIT_FLASH_MS    180u
#define CALC_PRESS_FLASH_MS     100u
#define CALC_LIMIT_FLASH_MS     900u

/* Top icon-only utility bar (Basic & Scientific: y=16..56, R60 safe) */
#define CALC_TB_CY              36
#define CALC_TB_SLOT_COUNT      6

/* Standard borderless 4x5 keypad (x=16..464, y=160..450, 112x58 cells) */
#define CALC_PAD_X              16
#define CALC_PAD_COL_W          112
#define CALC_STD_PAD_Y          160
#define CALC_STD_ROW_H          58

/* Scientific strip (y=151..203) + compact 4x5 keypad (y=207..452, 112x49) */
#define CALC_SCI_STRIP_Y        151
#define CALC_SCI_STRIP_H        52
#define CALC_SCI_FN_X           126
#define CALC_SCI_FN_W           (5 * CALC_SCI_FN_CELL_W)
#define CALC_SCI_FN_CELL_W      66
#define CALC_SCI_FN_COUNT       10
#define CALC_SCI_PAD_Y          207
#define CALC_SCI_ROW_H          49

/* Number Base borderless 5x4 keypad (x=25..455, y=292..452, 86x40 cells) */
#define CALC_BASE_PAD_X         25
#define CALC_BASE_PAD_Y         292
#define CALC_BASE_COL_W         86
#define CALC_BASE_ROW_H         40

/* History paper-tape viewport (y=132..452, 84px rows) */
#define CALC_HIST_TOP           132
#define CALC_HIST_BOT           452
#define CALC_HIST_ROW_H         84

/* Pressed-key virtual indices */
#define CALC_KEY_TB_BASE        40                      /* 40..45 toolbar */
#define CALC_KEY_SCI_2ND        50
#define CALC_KEY_SCI_ANG        51
#define CALC_KEY_SCI_FN_BASE    60                      /* 60..69 sci strip */
#define CALC_KEY_SPLIT_TIP_BASE 70                      /* 70..73 tip tabs */
#define CALC_KEY_SPLIT_DEC      74
#define CALC_KEY_SPLIT_INC      75
#define CALC_KEY_SPLIT_CTA      76

typedef enum {
    CALC_TAB_STD = 0,
    CALC_TAB_SCI,
    CALC_TAB_SPLIT,
    CALC_TAB_BASE,
    CALC_TAB_HIST,
    CALC_TAB_MAX
} calc_tab_t;

typedef enum {
    CALC_STATUS_IDLE = 0,
    CALC_STATUS_TYPING,
    CALC_STATUS_READY,
    CALC_STATUS_ERR,
    CALC_STATUS_NOTICE
} calc_status_t;

typedef enum {
    CALC_ERR_NONE = 0,
    CALC_ERR_EMPTY,
    CALC_ERR_DIV_ZERO,
    CALC_ERR_OVERFLOW,
    CALC_ERR_INCOMPLETE,
    CALC_ERR_MISMATCH_PAREN,
    CALC_ERR_DOMAIN,
    CALC_ERR_SYNTAX
} calc_err_t;

typedef struct {
    char expr[CALC_EXPR_BUF];
    float result;
    char time_str[8];
    uint8_t angle_rad;
    uint8_t pad[3];
} calc_hist_entry_t;

typedef struct {
    bool initialized;
    uint8_t tab;                 /* 0=Std, 1=Sci, 2=Split, 3=Base, 4=Hist */

    /* Shared calculator state (Standard & Scientific) */
    char expr[CALC_EXPR_BUF];
    float result;
    calc_status_t status;
    calc_err_t err_code;
    bool just_evaluated;
    bool angle_rad;
    bool sci_second;
    char repeat_op;              /* '+', '-', '*', '/' or 0 */
    float repeat_operand;

    /* Scientific strip horizontal scroll */
    int16_t sci_scroll_x;
    bool sci_dragging;
    bool sci_moved;
    int16_t sci_drag_start_x;
    int16_t sci_drag_base_scroll;

    /* Visual tactile feedback timers */
    uint32_t commit_flash_until;
    uint32_t press_flash_until;
    int8_t pressed_key;
    int8_t held_key;
    uint8_t flash_tab;

    /* History tape (up to 12 entries, index 0 = newest) */
    calc_hist_entry_t hist[CALC_HIST_MAX];
    uint8_t hist_count;
    bool hist_clear_armed;
    mp_flick_t flick;
    int16_t hist_scroll_y;
    bool hist_dragging;
    bool hist_moved;
    int16_t hist_drag_start_y;
    int16_t hist_drag_base_scroll;

    /* Split Bill */
    int64_t split_bill_cents;
    bool split_too_large;
    uint8_t split_tip_idx;       /* 0=0%, 1=10%, 2=15%, 3=20% */
    uint8_t split_people;        /* 1..12 */

    /* Number Base (32-bit live converter) */
    uint32_t base_val;
    uint8_t base_radix;          /* 2, 8, 10, 16 */
    bool base_signed;
    bool base_neg_zero;          /* user pressed ± on 0 in signed DEC */
    uint32_t base_limit_until;
    uint32_t tab_switch_until;
} calc_state_t;

_Static_assert(sizeof(calc_state_t) <= MP_APP_STATE_ARENA_BYTES,
               "calc_state_t exceeds MP_APP_STATE_ARENA_BYTES");

/* -------------------------------------------------------------------------- */
/* Pure-Float Helpers & Zero-Double Number Formatting                         */
/* -------------------------------------------------------------------------- */

static bool calc_is_finite(float x)
{
    uint32_t bits = 0u;
    memcpy(&bits, &x, sizeof(bits));
    return (bits & 0x7F800000u) != 0x7F800000u;
}

static float calc_norm_zero(float x)
{
    return (x == 0.0f) ? 0.0f : x;
}

static void calc_insert_commas(const char *digits, char *out, size_t cap)
{
    size_t len = strlen(digits);
    size_t o = 0u;
    for (size_t i = 0u; i < len && o + 1u < cap; ++i) {
        size_t rem = len - i;
        if (i > 0u && (rem % 3u) == 0u && o + 2u < cap) {
            out[o++] = ',';
        }
        out[o++] = digits[i];
    }
    out[o] = '\0';
}

/* Format pure single-precision float without double promotion or %f. */
static void calc_format_num(float val, bool with_commas, char *out, size_t cap)
{
    if (!out || cap < 4u) return;
    if (!calc_is_finite(val)) {
        snprintf(out, cap, "ERR");
        return;
    }
    if (val == 0.0f) {
        snprintf(out, cap, "0");
        return;
    }

    bool neg = (val < 0.0f);
    float ax = neg ? -val : val;

    if (ax >= 1000000000.0f || ax < 0.0001f) {
        int exp10 = 0;
        float mant = ax;
        int guard = 0;
        while (mant >= 1000000.0f && guard++ < 32) { mant *= 0.000001f; exp10 += 6; }
        guard = 0;
        while (mant >= 10.0f      && guard++ < 32) { mant *= 0.1f;      exp10 += 1; }
        guard = 0;
        while (mant < 0.000001f   && guard++ < 32) { mant *= 1000000.0f; exp10 -= 6; }
        guard = 0;
        while (mant < 1.0f        && guard++ < 32) { mant *= 10.0f;     exp10 -= 1; }

        int64_t scaled = (int64_t)(mant * 100000.0f + 0.5f);
        if (scaled >= 1000000LL) {
            scaled = 100000LL;
            exp10 += 1;
        }
        int whole = (int)(scaled / 100000LL);
        int frac = (int)(scaled % 100000LL);
        char fbuf[32];
        snprintf(fbuf, sizeof(fbuf), "%05d", frac);
        int flen = 5;
        while (flen > 0 && fbuf[flen - 1] == '0') flen--;
        fbuf[flen] = '\0';

        if (flen > 0) {
            snprintf(out, cap, "%s%d.%.12se%s%d",
                     neg ? "-" : "", whole, fbuf, (exp10 >= 0) ? "+" : "", exp10);
        } else {
            snprintf(out, cap, "%s%de%s%d",
                     neg ? "-" : "", whole, (exp10 >= 0) ? "+" : "", exp10);
        }
        return;
    }

    int dec = 0;
    int64_t scale_i = 1LL;
    float scale_f = 1.0f;
    if      (ax < 1.0f)       { dec = 6; scale_i = 1000000LL; scale_f = 1000000.0f; }
    else if (ax < 10.0f)      { dec = 5; scale_i = 100000LL;  scale_f = 100000.0f; }
    else if (ax < 100.0f)     { dec = 4; scale_i = 10000LL;   scale_f = 10000.0f; }
    else if (ax < 1000.0f)    { dec = 3; scale_i = 1000LL;    scale_f = 1000.0f; }
    else if (ax < 100000.0f)  { dec = 2; scale_i = 100LL;     scale_f = 100.0f; }
    else if (ax < 1000000.0f) { dec = 1; scale_i = 10LL;      scale_f = 10.0f; }
    else                      { dec = 0; scale_i = 1LL;       scale_f = 1.0f; }

    int64_t scaled = (int64_t)(ax * scale_f + 0.5f);
    int64_t ipart = scaled / scale_i;
    int64_t fpart = scaled % scale_i;

    char raw_int[32];
    snprintf(raw_int, sizeof(raw_int), "%lld", (long long)ipart);

    char int_str[48];
    if (with_commas) {
        calc_insert_commas(raw_int, int_str, sizeof(int_str));
    } else {
        snprintf(int_str, sizeof(int_str), "%.28s", raw_int);
    }

    if (dec > 0 && fpart > 0LL) {
        char fbuf[32];
        snprintf(fbuf, sizeof(fbuf), "%0*lld", dec, (long long)fpart);
        int flen = (int)strlen(fbuf);
        while (flen > 0 && fbuf[flen - 1] == '0') flen--;
        fbuf[flen] = '\0';
        if (flen > 0) {
            snprintf(out, cap, "%s%.24s.%.12s", neg ? "-" : "", int_str, fbuf);
            return;
        }
    }
    if (ipart == 0LL && fpart == 0LL) neg = false;
    snprintf(out, cap, "%s%.24s", neg ? "-" : "", int_str);
}

static void calc_format_cents_digits(int64_t cents, char *out, size_t cap)
{
    if (cents < 0LL) cents = 0LL;
    int64_t whole = cents / 100LL;
    int frac = (int)(cents % 100LL);
    char raw_w[24];
    char fmt_w[32];
    snprintf(raw_w, sizeof(raw_w), "%lld", (long long)whole);
    calc_insert_commas(raw_w, fmt_w, sizeof(fmt_w));
    snprintf(out, cap, "%.20s.%02d", fmt_w, frac);
}

static void calc_format_money(int64_t cents, bool en, char *out, size_t cap)
{
    char num[32];
    calc_format_cents_digits(cents, num, sizeof(num));
    snprintf(out, cap, "%s%.24s", en ? "$" : "¥", num);
}

/* Format internal ASCII expression to compact UTF-8 ('*'->'×', '/'->'÷', 'pow10('->'10^('). */
static void calc_format_expr_display(const char *src, char *out, size_t cap)
{
    if (!src || !out || cap == 0u) return;
    size_t o = 0u;
    for (size_t i = 0u; src[i] != '\0'; ++i) {
        if (strncmp(src + i, "pow10(", 6u) == 0) {
            if (o + 5u >= cap) break;
            out[o++] = '1';
            out[o++] = '0';
            out[o++] = '^';
            out[o++] = '(';
            i += 5u;
        } else if (src[i] == '*') {
            if (o + 3u >= cap) break;
            out[o++] = '\xC3'; /* UTF-8 U+00D7 '×' */
            out[o++] = '\x97';
        } else if (src[i] == '/') {
            if (o + 3u >= cap) break;
            out[o++] = '\xC3'; /* UTF-8 U+00F7 '÷' */
            out[o++] = '\xB7';
        } else {
            if (o + 2u >= cap) break;
            out[o++] = src[i];
        }
    }
    out[o] = '\0';
}

static const char *calc_err_text(calc_err_t code, bool en)
{
    switch (code) {
    case CALC_ERR_DIV_ZERO:       return en ? "CAN'T DIVIDE BY ZERO" : "除数不能为零";
    case CALC_ERR_OVERFLOW:       return en ? "RESULT OVERFLOW"      : "结果溢出";
    case CALC_ERR_INCOMPLETE:
    case CALC_ERR_MISMATCH_PAREN: return en ? "INCOMPLETE EXPR"      : "表达式不完整";
    case CALC_ERR_DOMAIN:         return en ? "DOMAIN ERROR"         : "定义域错误";
    default:                      return en ? "CHECK EXPRESSION"     : "表达式无效";
    }
}

/* -------------------------------------------------------------------------- */
/* Recursive-Descent Expression Parser (Zero eval, Pure Single-Precision)     */
/* -------------------------------------------------------------------------- */

typedef struct {
    float val;
    bool is_percent;
    char repeat_op;
    float repeat_operand;
} calc_eval_val_t;

typedef struct {
    const char *src;
    size_t pos;
    bool allow_open_parens;
    bool angle_rad;
    int depth;
    calc_err_t err;
} calc_parser_t;

static bool is_digit_ch(char c) { return c >= '0' && c <= '9'; }
static bool is_alpha_ch(char c) { return c >= 'a' && c <= 'z'; }
static bool is_binop_ch(char c) { return c == '+' || c == '-' || c == '*' || c == '/'; }

static calc_eval_val_t parse_add(calc_parser_t *p);

static float eval_trig_deg(int kind, float deg, calc_err_t *err)
{
    float d = fmodf(deg, 360.0f);
    if (d > 180.0f) d -= 360.0f;
    if (d <= -180.0f) d += 360.0f;

    float ad = fabsf(d);
    if (kind == 0) { /* sin */
        if (ad < 1e-5f || fabsf(ad - 180.0f) < 1e-5f) return 0.0f;
        if (fabsf(d - 90.0f) < 1e-5f) return 1.0f;
        if (fabsf(d + 90.0f) < 1e-5f) return -1.0f;
        return sinf(d * CALC_DEG2RAD_F);
    }
    if (kind == 1) { /* cos */
        if (fabsf(ad - 90.0f) < 1e-5f) return 0.0f;
        if (ad < 1e-5f) return 1.0f;
        if (fabsf(ad - 180.0f) < 1e-5f) return -1.0f;
        return cosf(d * CALC_DEG2RAD_F);
    }
    /* tan */
    if (fabsf(ad - 90.0f) < 1e-4f) {
        *err = CALC_ERR_DOMAIN;
        return 0.0f;
    }
    if (ad < 1e-5f || fabsf(ad - 180.0f) < 1e-5f) return 0.0f;
    if (fabsf(d - 45.0f) < 1e-5f || fabsf(d + 135.0f) < 1e-5f) return 1.0f;
    if (fabsf(d + 45.0f) < 1e-5f || fabsf(d - 135.0f) < 1e-5f) return -1.0f;
    return tanf(d * CALC_DEG2RAD_F);
}

static float apply_sci_func(int fn_id, float arg, bool angle_rad, calc_err_t *err)
{
    if (!calc_is_finite(arg)) {
        *err = CALC_ERR_OVERFLOW;
        return 0.0f;
    }
    float r = 0.0f;
    switch (fn_id) {
    case 0: /* sin */
        r = angle_rad ? sinf(arg) : eval_trig_deg(0, arg, err);
        if (angle_rad && fabsf(r) < 1e-6f) r = 0.0f;
        break;
    case 1: /* cos */
        r = angle_rad ? cosf(arg) : eval_trig_deg(1, arg, err);
        if (angle_rad && fabsf(r) < 1e-6f) r = 0.0f;
        break;
    case 2: /* tan */
        if (angle_rad) {
            if (fabsf(cosf(arg)) < 1e-6f) {
                *err = CALC_ERR_DOMAIN;
                return 0.0f;
            }
            r = tanf(arg);
            if (fabsf(r) < 1e-6f) r = 0.0f;
        } else {
            r = eval_trig_deg(2, arg, err);
        }
        break;
    case 3: /* ln */
        if (!(arg > 0.0f)) { *err = CALC_ERR_DOMAIN; return 0.0f; }
        r = logf(arg);
        break;
    case 4: /* log10 */
        if (!(arg > 0.0f)) { *err = CALC_ERR_DOMAIN; return 0.0f; }
        r = log10f(arg);
        break;
    case 5: /* sqrt */
        if (arg < 0.0f) { *err = CALC_ERR_DOMAIN; return 0.0f; }
        r = sqrtf(arg);
        break;
    case 6: /* sq (x^2) */
        r = arg * arg;
        break;
    case 7: /* inv (1/x) */
        if (arg == 0.0f) { *err = CALC_ERR_DIV_ZERO; return 0.0f; }
        r = 1.0f / arg;
        break;
    case 8: /* asin */
        if (arg < -1.0f || arg > 1.0f) { *err = CALC_ERR_DOMAIN; return 0.0f; }
        r = asinf(arg);
        if (!angle_rad) r *= CALC_RAD2DEG_F;
        break;
    case 9: /* acos */
        if (arg < -1.0f || arg > 1.0f) { *err = CALC_ERR_DOMAIN; return 0.0f; }
        r = acosf(arg);
        if (!angle_rad) r *= CALC_RAD2DEG_F;
        break;
    case 10: /* atan */
        r = atanf(arg);
        if (!angle_rad) r *= CALC_RAD2DEG_F;
        break;
    case 11: /* exp (e^x) */
        if (arg > 69.0f) { *err = CALC_ERR_OVERFLOW; return 0.0f; }
        r = expf(arg);
        break;
    case 12: /* pow10 (10^x) */
        if (arg > 30.0f) { *err = CALC_ERR_OVERFLOW; return 0.0f; }
        if (arg < -36.0f) { r = 0.0f; break; }
        {
            int ni = (int)((arg >= 0.0f) ? (arg + 0.5f) : (arg - 0.5f));
            if (fabsf(arg - (float)ni) < 1e-6f && ni >= -30 && ni <= 30) {
                r = 1.0f;
                int steps = (ni >= 0) ? ni : -ni;
                for (int k = 0; k < steps; ++k) {
                    r = (ni >= 0) ? (r * 10.0f) : (r * 0.1f);
                }
                if (ni == 30) r = 1e30f;
            } else {
                r = expf(arg * CALC_LN10_F);
            }
        }
        break;
    case 13: /* cbrt */
        r = cbrtf(arg);
        break;
    case 14: /* abs */
        r = fabsf(arg);
        break;
    case 15: { /* fact (n!) */
        if (arg < 0.0f) { *err = CALC_ERR_DOMAIN; return 0.0f; }
        if (arg > 28.5f) { *err = CALC_ERR_OVERFLOW; return 0.0f; }
        int ni = (int)(arg + 0.5f);
        if (fabsf(arg - (float)ni) > 1e-4f) { *err = CALC_ERR_DOMAIN; return 0.0f; }
        r = 1.0f;
        for (int k = 2; k <= ni; ++k) r *= (float)k;
        break;
    }
    default:
        *err = CALC_ERR_SYNTAX;
        return 0.0f;
    }
    if (*err != CALC_ERR_NONE) return 0.0f;
    if (!calc_is_finite(r) || fabsf(r) > 1e30f) {
        *err = CALC_ERR_OVERFLOW;
        return 0.0f;
    }
    return calc_norm_zero(r);
}

static bool match_prefix(calc_parser_t *p, const char *lit)
{
    size_t n = strlen(lit);
    if (strncmp(p->src + p->pos, lit, n) == 0) {
        p->pos += n;
        return true;
    }
    return false;
}

static float parse_number_literal(calc_parser_t *p)
{
    size_t start = p->pos;
    float val = 0.0f;
    int dot_count = 0;
    float frac_scale = 0.1f;

    while (is_digit_ch(p->src[p->pos]) || p->src[p->pos] == '.') {
        char c = p->src[p->pos++];
        if (c == '.') {
            dot_count++;
            if (dot_count > 1) {
                p->err = CALC_ERR_SYNTAX;
                return 0.0f;
            }
        } else if (dot_count == 0) {
            val = val * 10.0f + (float)(c - '0');
        } else {
            val += (float)(c - '0') * frac_scale;
            frac_scale *= 0.1f;
        }
    }
    if (p->pos == start || (p->pos == start + 1u && p->src[start] == '.')) {
        p->err = CALC_ERR_SYNTAX;
        return 0.0f;
    }

    if (p->src[p->pos] == 'e' || p->src[p->pos] == 'E') {
        p->pos++;
        bool exp_neg = false;
        if (p->src[p->pos] == '+') {
            p->pos++;
        } else if (p->src[p->pos] == '-') {
            exp_neg = true;
            p->pos++;
        }
        size_t exp_start = p->pos;
        int exp_val = 0;
        while (is_digit_ch(p->src[p->pos])) {
            if (exp_val < 100) exp_val = exp_val * 10 + (p->src[p->pos] - '0');
            p->pos++;
        }
        if (p->pos == exp_start) {
            p->err = CALC_ERR_INCOMPLETE;
            return 0.0f;
        }
        if (exp_val > 36) {
            if (exp_neg) {
                val = 0.0f;
            } else {
                p->err = CALC_ERR_OVERFLOW;
                return 0.0f;
            }
        } else {
            float mult = exp_neg ? 0.1f : 10.0f;
            for (int k = 0; k < exp_val; ++k) val *= mult;
        }
    }

    if (!calc_is_finite(val) || fabsf(val) > 1e30f) {
        p->err = CALC_ERR_OVERFLOW;
        return 0.0f;
    }
    return calc_norm_zero(val);
}

static calc_eval_val_t parse_primary(calc_parser_t *p)
{
    calc_eval_val_t out = {0.0f, false, 0, 0.0f};
    if (p->err != CALC_ERR_NONE) return out;
    if (p->depth > 16) {
        p->err = CALC_ERR_OVERFLOW;
        return out;
    }

    char c = p->src[p->pos];
    if (c == '\0') {
        p->err = CALC_ERR_INCOMPLETE;
        return out;
    }

    if (c == '(') {
        p->pos++;
        p->depth++;
        calc_eval_val_t inner = parse_add(p);
        p->depth--;
        if (p->err != CALC_ERR_NONE) return out;
        if (p->src[p->pos] == ')') {
            p->pos++;
        } else if (p->src[p->pos] == '\0' && p->allow_open_parens) {
            /* Live preview allows unclosed trailing '(' */
        } else {
            p->err = CALC_ERR_MISMATCH_PAREN;
            return out;
        }
        out.val = inner.val;
        return out;
    }

    int fn_id = -1;
    if      (match_prefix(p, "pow10(")) fn_id = 12;
    else if (match_prefix(p, "sqrt("))  fn_id = 5;
    else if (match_prefix(p, "asin("))  fn_id = 8;
    else if (match_prefix(p, "acos("))  fn_id = 9;
    else if (match_prefix(p, "atan("))  fn_id = 10;
    else if (match_prefix(p, "cbrt("))  fn_id = 13;
    else if (match_prefix(p, "fact("))  fn_id = 15;
    else if (match_prefix(p, "sin("))   fn_id = 0;
    else if (match_prefix(p, "cos("))   fn_id = 1;
    else if (match_prefix(p, "tan("))   fn_id = 2;
    else if (match_prefix(p, "log("))   fn_id = 4;
    else if (match_prefix(p, "inv("))   fn_id = 7;
    else if (match_prefix(p, "exp("))   fn_id = 11;
    else if (match_prefix(p, "abs("))   fn_id = 14;
    else if (match_prefix(p, "ln("))    fn_id = 3;
    else if (match_prefix(p, "sq("))    fn_id = 6;

    if (fn_id >= 0) {
        p->depth++;
        calc_eval_val_t arg = parse_add(p);
        p->depth--;
        if (p->err != CALC_ERR_NONE) return out;
        if (p->src[p->pos] == ')') {
            p->pos++;
        } else if (p->src[p->pos] == '\0' && p->allow_open_parens) {
            /* Live preview allows unclosed function call */
        } else {
            p->err = CALC_ERR_MISMATCH_PAREN;
            return out;
        }
        out.val = apply_sci_func(fn_id, arg.val, p->angle_rad, &p->err);
        return out;
    }

    if (match_prefix(p, "pi")) {
        out.val = CALC_PI_F;
        return out;
    }
    if (c == 'e' && !is_alpha_ch(p->src[p->pos + 1u])) {
        p->pos++;
        out.val = CALC_E_F;
        return out;
    }

    if (is_digit_ch(c) || c == '.') {
        out.val = parse_number_literal(p);
        return out;
    }

    p->err = CALC_ERR_INCOMPLETE;
    return out;
}

static calc_eval_val_t parse_postfix(calc_parser_t *p)
{
    calc_eval_val_t v = parse_primary(p);
    while (p->err == CALC_ERR_NONE && p->src[p->pos] == '%') {
        p->pos++;
        v.val = calc_norm_zero(v.val * 0.01f);
        v.is_percent = true;
        v.repeat_op = 0;
    }
    return v;
}

static calc_eval_val_t parse_unary(calc_parser_t *p)
{
    if (p->err == CALC_ERR_NONE && p->src[p->pos] == '-') {
        p->pos++;
        p->depth++;
        calc_eval_val_t v = parse_unary(p);
        p->depth--;
        if (p->err == CALC_ERR_NONE) {
            v.val = calc_norm_zero(-v.val);
            v.repeat_op = 0;
        }
        return v;
    }
    return parse_postfix(p);
}

static calc_eval_val_t parse_mul(calc_parser_t *p)
{
    calc_eval_val_t left = parse_unary(p);
    while (p->err == CALC_ERR_NONE && (p->src[p->pos] == '*' || p->src[p->pos] == '/')) {
        char op = p->src[p->pos++];
        calc_eval_val_t right = parse_unary(p);
        if (p->err != CALC_ERR_NONE) return left;
        float res = 0.0f;
        if (op == '*') {
            res = left.val * right.val;
        } else {
            if (right.val == 0.0f) {
                p->err = CALC_ERR_DIV_ZERO;
                return left;
            }
            res = left.val / right.val;
        }
        if (!calc_is_finite(res) || fabsf(res) > 1e30f) {
            p->err = CALC_ERR_OVERFLOW;
            return left;
        }
        left.val = calc_norm_zero(res);
        left.is_percent = false;
        left.repeat_op = op;
        left.repeat_operand = right.val;
    }
    return left;
}

static calc_eval_val_t parse_add(calc_parser_t *p)
{
    calc_eval_val_t left = parse_mul(p);
    while (p->err == CALC_ERR_NONE && (p->src[p->pos] == '+' || p->src[p->pos] == '-')) {
        char op = p->src[p->pos++];
        calc_eval_val_t right = parse_mul(p);
        if (p->err != CALC_ERR_NONE) return left;
        float applied_r = right.is_percent ? (left.val * right.val) : right.val;
        float res = (op == '+') ? (left.val + applied_r) : (left.val - applied_r);
        if (!calc_is_finite(res) || fabsf(res) > 1e30f) {
            p->err = CALC_ERR_OVERFLOW;
            return left;
        }
        left.val = calc_norm_zero(res);
        left.is_percent = false;
        left.repeat_op = op;
        left.repeat_operand = applied_r;
    }
    return left;
}

static calc_err_t calc_eval_expr(const char *expr, bool allow_open_parens, bool angle_rad,
                                 calc_eval_val_t *out_val)
{
    calc_eval_val_t zero = {0.0f, false, 0, 0.0f};
    if (out_val) *out_val = zero;
    if (!expr || expr[0] == '\0') return CALC_ERR_EMPTY;

    calc_parser_t p = {
        .src = expr,
        .pos = 0u,
        .allow_open_parens = allow_open_parens,
        .angle_rad = angle_rad,
        .depth = 0,
        .err = CALC_ERR_NONE,
    };
    calc_eval_val_t v = parse_add(&p);
    if (p.err != CALC_ERR_NONE) return p.err;
    if (p.src[p.pos] != '\0') {
        return (p.src[p.pos] == ')') ? CALC_ERR_MISMATCH_PAREN : CALC_ERR_SYNTAX;
    }
    if (!calc_is_finite(v.val) || fabsf(v.val) > 1e30f) return CALC_ERR_OVERFLOW;
    if (out_val) *out_val = v;
    return CALC_ERR_NONE;
}

/* -------------------------------------------------------------------------- */
/* Expression Editing & History Tape Helpers                                  */
/* -------------------------------------------------------------------------- */

static bool expr_ends_with_const_e(const char *expr)
{
    size_t n = strlen(expr);
    if (n == 0u || expr[n - 1u] != 'e') return false;
    if (n == 1u) return true;
    char prev = expr[n - 2u];
    return !is_alpha_ch(prev) && !is_digit_ch(prev) && prev != '.';
}

static bool expr_ends_with_value(const char *expr)
{
    size_t n = strlen(expr);
    if (n == 0u) return false;
    char last = expr[n - 1u];
    return is_digit_ch(last) || last == ')' || last == '%' ||
           (n >= 2u && expr[n - 2u] == 'p' && last == 'i') ||
           expr_ends_with_const_e(expr);
}

static bool expr_find_last_number(const char *expr, size_t *out_start)
{
    size_t n = strlen(expr);
    if (n == 0u) return false;
    size_t i = n;
    bool has_digit = false;
    while (i > 0u && (is_digit_ch(expr[i - 1u]) || expr[i - 1u] == '.')) {
        if (is_digit_ch(expr[i - 1u])) has_digit = true;
        i--;
    }
    if (!has_digit) return false;
    *out_start = i;
    return true;
}

static size_t count_number_digits(const char *s)
{
    size_t count = 0u;
    bool leading = true;
    for (size_t i = 0u; s[i] != '\0' && (is_digit_ch(s[i]) || s[i] == '.'); ++i) {
        if (s[i] == '.') {
            leading = false;
            continue;
        }
        if (leading && s[i] == '0') continue;
        leading = false;
        count++;
    }
    return (count > 0u) ? count : 1u;
}

static bool expr_ends_with_sci_exp(const char *s, size_t len)
{
    return (len >= 2u && (s[len - 1u] == 'e' || s[len - 1u] == 'E') &&
            (is_digit_ch(s[len - 2u]) || s[len - 2u] == '.'));
}

static bool expr_ends_with_sci_exp_sign(const char *s, size_t len)
{
    return (len >= 3u && (s[len - 1u] == '+' || s[len - 1u] == '-') &&
            (s[len - 2u] == 'e' || s[len - 2u] == 'E') &&
            (is_digit_ch(s[len - 3u]) || s[len - 3u] == '.'));
}

static void count_parens(const char *expr, int *opens, int *closes)
{
    int o = 0, cl = 0;
    for (size_t i = 0u; expr[i] != '\0'; ++i) {
        if (expr[i] == '(') o++;
        else if (expr[i] == ')') cl++;
    }
    *opens = o;
    *closes = cl;
}

static void calc_update_preview(calc_state_t *st)
{
    st->just_evaluated = false;
    st->repeat_op = 0;
    if (st->expr[0] == '\0') {
        st->result = 0.0f;
        st->status = CALC_STATUS_IDLE;
        st->err_code = CALC_ERR_NONE;
        return;
    }
    calc_eval_val_t v;
    calc_err_t err = calc_eval_expr(st->expr, true, st->angle_rad, &v);
    if (err == CALC_ERR_NONE) {
        st->result = v.val;
        st->status = CALC_STATUS_READY;
        st->err_code = CALC_ERR_NONE;
    } else {
        st->status = CALC_STATUS_TYPING;
        st->err_code = CALC_ERR_NONE;
    }
}

static void calc_set_limit_notice(calc_state_t *st)
{
    st->status = CALC_STATUS_NOTICE;
    st->err_code = CALC_ERR_NONE;
    st->just_evaluated = false;
    st->repeat_op = 0;
}

static bool calc_try_set_expr(calc_state_t *st, const char *candidate)
{
    if (strlen(candidate) > CALC_EXPR_MAX) {
        calc_set_limit_notice(st);
        return false;
    }
    snprintf(st->expr, sizeof(st->expr), "%.*s", (int)CALC_EXPR_MAX, candidate);
    calc_update_preview(st);
    return true;
}

static void calc_push_history(mp_ctx_t *ctx, calc_state_t *st, const char *expr, float result)
{
    if (st->hist_count > 0u &&
        strcmp(st->hist[0].expr, expr) == 0 &&
        fabsf(st->hist[0].result - result) < 1e-6f) {
        return;
    }
    uint8_t move_n = (st->hist_count < CALC_HIST_MAX) ? st->hist_count : (CALC_HIST_MAX - 1u);
    if (move_n > 0u) {
        memmove(&st->hist[1], &st->hist[0], (size_t)move_n * sizeof(calc_hist_entry_t));
    }
    if (st->hist_count < CALC_HIST_MAX) st->hist_count++;

    snprintf(st->hist[0].expr, sizeof(st->hist[0].expr), "%.*s", (int)CALC_EXPR_MAX, expr);
    st->hist[0].result = result;
    st->hist[0].angle_rad = st->angle_rad ? 1u : 0u;
    if (ctx && ctx->sensors) {
        snprintf(st->hist[0].time_str, sizeof(st->hist[0].time_str), "%02u:%02u",
                 (unsigned)(ctx->sensors->hour % 24u),
                 (unsigned)(ctx->sensors->minute % 60u));
    } else {
        snprintf(st->hist[0].time_str, sizeof(st->hist[0].time_str), "--:--");
    }
    st->hist_scroll_y = 0;
}

static void calc_sync_split_bill(calc_state_t *st)
{
    if (st->status != CALC_STATUS_ERR && calc_is_finite(st->result) && st->result > 0.005f) {
        if (st->result > 9999.995f) {
            st->split_too_large = true;
            st->split_bill_cents = CALC_MAX_SPLIT_CENTS + 1LL;
        } else {
            st->split_too_large = false;
            st->split_bill_cents = (int64_t)(st->result * 100.0f + 0.5f);
            if (st->split_bill_cents > CALC_MAX_SPLIT_CENTS) {
                st->split_too_large = true;
            }
        }
    } else {
        st->split_too_large = false;
        st->split_bill_cents = CALC_DEFAULT_BILL_CENTS;
    }
}

static void calc_act_digit(calc_state_t *st, char digit)
{
    char buf[64];
    bool fresh = st->just_evaluated || st->status == CALC_STATUS_ERR;
    if (fresh) {
        st->result = 0.0f;
        buf[0] = '\0';
    } else {
        snprintf(buf, sizeof(buf), "%.36s", st->expr);
    }

    if (expr_ends_with_value(buf)) {
        size_t len = strlen(buf);
        char last = buf[len - 1u];
        if (last == ')' || last == '%' || last == 'i' || expr_ends_with_const_e(buf)) {
            if (len + 1u < sizeof(buf)) {
                buf[len++] = '*';
                buf[len] = '\0';
            }
        }
    }

    size_t num_start = 0u;
    if (expr_find_last_number(buf, &num_start)) {
        if (strcmp(buf + num_start, "0") == 0) {
            buf[num_start] = digit;
            buf[num_start + 1u] = '\0';
            calc_try_set_expr(st, buf);
            return;
        }
        if (count_number_digits(buf + num_start) >= CALC_INPUT_DIGITS) {
            calc_set_limit_notice(st);
            return;
        }
    }

    size_t len = strlen(buf);
    if (len + 1u >= sizeof(buf)) {
        calc_set_limit_notice(st);
        return;
    }
    buf[len] = digit;
    buf[len + 1u] = '\0';
    calc_try_set_expr(st, buf);
}

static void calc_act_decimal(calc_state_t *st)
{
    char buf[64];
    bool fresh = st->just_evaluated || st->status == CALC_STATUS_ERR;
    if (fresh) {
        st->result = 0.0f;
        snprintf(buf, sizeof(buf), "0.");
        calc_try_set_expr(st, buf);
        return;
    }

    snprintf(buf, sizeof(buf), "%.36s", st->expr);
    size_t len = strlen(buf);
    if (expr_ends_with_sci_exp(buf, len) || expr_ends_with_sci_exp_sign(buf, len)) return;
    if (len > 0u) {
        char last = buf[len - 1u];
        if (last == ')' || last == '%' || last == 'i' || expr_ends_with_const_e(buf)) {
            if (len + 4u < sizeof(buf)) {
                snprintf(buf + len, sizeof(buf) - len, "*0.");
                calc_try_set_expr(st, buf);
            } else {
                calc_set_limit_notice(st);
            }
            return;
        }
    }

    size_t num_start = 0u;
    if (expr_find_last_number(buf, &num_start)) {
        if (strchr(buf + num_start, '.') != NULL) return;
        if ((num_start >= 1u && (buf[num_start - 1u] == 'e' || buf[num_start - 1u] == 'E')) ||
            (num_start >= 2u && (buf[num_start - 2u] == 'e' || buf[num_start - 2u] == 'E'))) {
            return;
        }
        if (len + 1u < sizeof(buf)) {
            buf[len] = '.';
            buf[len + 1u] = '\0';
            calc_try_set_expr(st, buf);
        } else {
            calc_set_limit_notice(st);
        }
        return;
    }

    if (len + 4u < sizeof(buf)) {
        snprintf(buf + len, sizeof(buf) - len, "0.");
        calc_try_set_expr(st, buf);
    } else {
        calc_set_limit_notice(st);
    }
}

static void calc_act_operator(calc_state_t *st, char op)
{
    if (st->status == CALC_STATUS_ERR) return;
    char buf[64];
    if (st->just_evaluated && calc_is_finite(st->result)) {
        calc_format_num(st->result, false, buf, sizeof(buf));
    } else {
        snprintf(buf, sizeof(buf), "%.36s", st->expr);
    }

    size_t len = strlen(buf);
    if (expr_ends_with_sci_exp(buf, len)) {
        if (op != '+' && op != '-') return;
        if (len + 1u >= sizeof(buf)) { calc_set_limit_notice(st); return; }
        buf[len] = op;
        buf[len + 1u] = '\0';
        calc_try_set_expr(st, buf);
        return;
    }
    if (expr_ends_with_sci_exp_sign(buf, len)) {
        if (op == '+' || op == '-') {
            buf[len - 1u] = op;
            calc_try_set_expr(st, buf);
        }
        return;
    }
    if (len == 0u) {
        if (op != '-') return;
        buf[0] = '-';
        buf[1] = '\0';
    } else if (is_binop_ch(buf[len - 1u])) {
        if (len == 1u && buf[0] == '-') return;
        if (len >= 2u && buf[len - 1u] == '-' && buf[len - 2u] == '(') return;
        if (len >= 2u && buf[len - 1u] == '-' && is_binop_ch(buf[len - 2u])) {
            len--;
            buf[len] = '\0';
        }
        buf[len - 1u] = op;
    } else if (buf[len - 1u] == '(') {
        if (op != '-') return;
        if (len + 1u >= sizeof(buf)) { calc_set_limit_notice(st); return; }
        buf[len] = '-';
        buf[len + 1u] = '\0';
    } else {
        if (len + 1u >= sizeof(buf)) { calc_set_limit_notice(st); return; }
        buf[len] = op;
        buf[len + 1u] = '\0';
    }
    calc_try_set_expr(st, buf);
}

static void calc_act_percent(calc_state_t *st)
{
    if (st->status == CALC_STATUS_ERR) return;
    char buf[64];
    if (st->just_evaluated && calc_is_finite(st->result)) {
        calc_format_num(st->result, false, buf, sizeof(buf));
    } else {
        snprintf(buf, sizeof(buf), "%.36s", st->expr);
    }
    size_t len = strlen(buf);
    if (len == 0u) return;
    char last = buf[len - 1u];
    if (!is_digit_ch(last) && last != ')' && last != 'i' && !expr_ends_with_const_e(buf)) return;
    if (len + 1u >= sizeof(buf)) { calc_set_limit_notice(st); return; }
    buf[len] = '%';
    buf[len + 1u] = '\0';
    calc_try_set_expr(st, buf);
}

static bool find_trailing_operand_start(const char *src, size_t *out_start)
{
    size_t len = strlen(src);
    if (len == 0u) return false;

    size_t end = len;
    if (src[end - 1u] == '%') end--;
    if (end == 0u) return false;

    if (src[end - 1u] == ')') {
        int depth = 1;
        size_t i = end - 1u;
        while (i > 0u && depth > 0) {
            i--;
            if (src[i] == ')') depth++;
            else if (src[i] == '(') depth--;
        }
        if (depth != 0) return false;
        if (i >= 5u && strncmp(src + i - 5u, "pow10", 5u) == 0) {
            i -= 5u;
        } else {
            while (i > 0u && is_alpha_ch(src[i - 1u])) i--;
        }
        *out_start = i;
        return true;
    }

    if (end >= 2u && src[end - 2u] == 'p' && src[end - 1u] == 'i') {
        *out_start = end - 2u;
        return true;
    }
    if (src[end - 1u] == 'e' &&
        (end == 1u || (!is_alpha_ch(src[end - 2u]) && !is_digit_ch(src[end - 2u]) && src[end - 2u] != '.'))) {
        *out_start = end - 1u;
        return true;
    }

    size_t i = end;
    bool has_digit = false;
    while (i > 0u && (is_digit_ch(src[i - 1u]) || src[i - 1u] == '.')) {
        if (is_digit_ch(src[i - 1u])) has_digit = true;
        i--;
    }
    if (i >= 2u && (src[i - 1u] == '+' || src[i - 1u] == '-') &&
        (src[i - 2u] == 'e' || src[i - 2u] == 'E')) {
        i -= 2u;
        while (i > 0u && (is_digit_ch(src[i - 1u]) || src[i - 1u] == '.')) {
            if (is_digit_ch(src[i - 1u])) has_digit = true;
            i--;
        }
    } else if (i >= 1u && (src[i - 1u] == 'e' || src[i - 1u] == 'E')) {
        i--;
        while (i > 0u && (is_digit_ch(src[i - 1u]) || src[i - 1u] == '.')) {
            if (is_digit_ch(src[i - 1u])) has_digit = true;
            i--;
        }
    }
    if (!has_digit) return false;
    *out_start = i;
    return true;
}

static void calc_act_sign(calc_state_t *st)
{
    if (st->status == CALC_STATUS_ERR) return;
    if (st->just_evaluated && calc_is_finite(st->result)) {
        float neg_v = calc_norm_zero(-st->result);
        char buf[64];
        calc_format_num(neg_v, false, buf, sizeof(buf));
        st->result = neg_v;
        snprintf(st->expr, sizeof(st->expr), "%.*s", (int)CALC_EXPR_MAX, buf);
        st->just_evaluated = false;
        st->status = CALC_STATUS_READY;
        st->err_code = CALC_ERR_NONE;
        st->repeat_op = 0;
        return;
    }

    size_t start = 0u;
    if (!find_trailing_operand_start(st->expr, &start)) return;

    bool has_unary_minus = (start >= 1u && st->expr[start - 1u] == '-' &&
                            (start == 1u || is_binop_ch(st->expr[start - 2u]) || st->expr[start - 2u] == '('));
    char buf[96];
    if (has_unary_minus) {
        size_t prefix = start - 1u;
        if (prefix + 44u >= sizeof(buf)) return;
        memcpy(buf, st->expr, prefix);
        snprintf(buf + prefix, sizeof(buf) - prefix, "%.36s", st->expr + start);
    } else {
        if (start + 44u >= sizeof(buf)) return;
        memcpy(buf, st->expr, start);
        buf[start] = '-';
        snprintf(buf + start + 1u, sizeof(buf) - start - 1u, "%.36s", st->expr + start);
    }
    calc_try_set_expr(st, buf);
}

static void calc_act_backspace(calc_state_t *st)
{
    size_t len = strlen(st->expr);
    if (len == 0u) return;

    size_t drop = 1u;
    if      (len >= 6u && strcmp(st->expr + len - 6u, "pow10(") == 0) drop = 6u;
    else if (len >= 5u && (strcmp(st->expr + len - 5u, "sqrt(") == 0 ||
                           strcmp(st->expr + len - 5u, "asin(") == 0 ||
                           strcmp(st->expr + len - 5u, "acos(") == 0 ||
                           strcmp(st->expr + len - 5u, "atan(") == 0 ||
                           strcmp(st->expr + len - 5u, "cbrt(") == 0 ||
                           strcmp(st->expr + len - 5u, "fact(") == 0)) drop = 5u;
    else if (len >= 4u && (strcmp(st->expr + len - 4u, "sin(") == 0 ||
                           strcmp(st->expr + len - 4u, "cos(") == 0 ||
                           strcmp(st->expr + len - 4u, "tan(") == 0 ||
                           strcmp(st->expr + len - 4u, "log(") == 0 ||
                           strcmp(st->expr + len - 4u, "exp(") == 0 ||
                           strcmp(st->expr + len - 4u, "abs(") == 0 ||
                           strcmp(st->expr + len - 4u, "inv(") == 0)) drop = 4u;
    else if (len >= 3u && (strcmp(st->expr + len - 3u, "ln(") == 0 ||
                           strcmp(st->expr + len - 3u, "sq(") == 0)) drop = 3u;
    else if (len >= 2u && strcmp(st->expr + len - 2u, "pi") == 0) drop = 2u;

    st->expr[len - drop] = '\0';
    calc_update_preview(st);
}

static void calc_act_clear(calc_state_t *st)
{
    st->expr[0] = '\0';
    st->result = 0.0f;
    st->status = CALC_STATUS_IDLE;
    st->err_code = CALC_ERR_NONE;
    st->just_evaluated = false;
    st->repeat_op = 0;
    st->repeat_operand = 0.0f;
}

static void calc_act_paren_open(calc_state_t *st)
{
    char buf[64];
    bool fresh = st->just_evaluated || st->status == CALC_STATUS_ERR;
    if (fresh) {
        st->result = 0.0f;
        snprintf(buf, sizeof(buf), "(");
        calc_try_set_expr(st, buf);
        return;
    }
    snprintf(buf, sizeof(buf), "%.36s", st->expr);
    size_t len = strlen(buf);
    if (expr_ends_with_sci_exp(buf, len) || expr_ends_with_sci_exp_sign(buf, len)) return;
    if (expr_ends_with_value(buf)) {
        if (len + 2u >= sizeof(buf)) { calc_set_limit_notice(st); return; }
        buf[len++] = '*';
        buf[len++] = '(';
        buf[len] = '\0';
    } else if (len == 0u || is_binop_ch(buf[len - 1u]) || buf[len - 1u] == '(') {
        if (len + 1u >= sizeof(buf)) { calc_set_limit_notice(st); return; }
        buf[len++] = '(';
        buf[len] = '\0';
    } else {
        return;
    }
    calc_try_set_expr(st, buf);
}

static void calc_act_paren_close(calc_state_t *st)
{
    if (st->status == CALC_STATUS_ERR || st->just_evaluated) return;
    int opens = 0, closes = 0;
    count_parens(st->expr, &opens, &closes);
    if (opens <= closes || !expr_ends_with_value(st->expr)) return;

    char buf[64];
    snprintf(buf, sizeof(buf), "%.36s)", st->expr);
    calc_try_set_expr(st, buf);
}

static void calc_act_paren_smart(calc_state_t *st)
{
    if (st->status == CALC_STATUS_ERR || st->just_evaluated) {
        calc_act_paren_open(st);
        return;
    }
    int opens = 0, closes = 0;
    count_parens(st->expr, &opens, &closes);
    if (opens > closes && expr_ends_with_value(st->expr)) {
        calc_act_paren_close(st);
    } else {
        calc_act_paren_open(st);
    }
}

static void calc_act_const(calc_state_t *st, const char *sym)
{
    char buf[64];
    bool fresh = st->just_evaluated || st->status == CALC_STATUS_ERR || st->expr[0] == '\0';
    if (fresh) {
        st->result = 0.0f;
        snprintf(buf, sizeof(buf), "%.8s", sym);
        calc_try_set_expr(st, buf);
        return;
    }
    snprintf(buf, sizeof(buf), "%.36s", st->expr);
    size_t len = strlen(buf);
    if (expr_ends_with_sci_exp(buf, len) || expr_ends_with_sci_exp_sign(buf, len)) return;
    bool needs_mul = !(is_binop_ch(buf[len - 1u]) || buf[len - 1u] == '(');
    if (len + 12u >= sizeof(buf)) {
        calc_set_limit_notice(st);
        return;
    }
    snprintf(buf + len, sizeof(buf) - len, "%s%.8s", needs_mul ? "*" : "", sym);
    calc_try_set_expr(st, buf);
}

static void calc_act_sci_func(calc_state_t *st, const char *fn_name)
{
    char src[64];
    if (st->status == CALC_STATUS_ERR) {
        st->result = 0.0f;
        src[0] = '\0';
    } else if (st->just_evaluated && calc_is_finite(st->result)) {
        calc_format_num(st->result, false, src, sizeof(src));
    } else {
        snprintf(src, sizeof(src), "%.36s", st->expr);
    }

    size_t len = strlen(src);
    char buf[96];

    if (len == 0u || is_binop_ch(src[len - 1u]) || src[len - 1u] == '(') {
        snprintf(buf, sizeof(buf), "%.36s%.12s(", src, fn_name);
        calc_try_set_expr(st, buf);
        return;
    }

    size_t start = 0u;
    if (!find_trailing_operand_start(src, &start)) return;
    if (start >= 1u && src[start - 1u] == '-' &&
        (start == 1u || is_binop_ch(src[start - 2u]) || src[start - 2u] == '(')) {
        start--;
    }
    size_t fn_len = strlen(fn_name);
    if (len + fn_len + 2u > CALC_EXPR_MAX || start >= 40u) {
        calc_set_limit_notice(st);
        return;
    }
    memcpy(buf, src, start);
    snprintf(buf + start, sizeof(buf) - start, "%.12s(%.36s)", fn_name, src + start);
    if (!calc_try_set_expr(st, buf)) return;

    calc_eval_val_t check_v;
    calc_err_t check_err = calc_eval_expr(st->expr, false, st->angle_rad, &check_v);
    if (check_err == CALC_ERR_DOMAIN || check_err == CALC_ERR_DIV_ZERO || check_err == CALC_ERR_OVERFLOW) {
        st->status = CALC_STATUS_ERR;
        st->err_code = check_err;
    }
}

static void calc_act_equals(mp_ctx_t *ctx, calc_state_t *st)
{
    if (!st || st->expr[0] == '\0') return;

    char eval_buf[96];
    if (st->just_evaluated && st->repeat_op != 0 && calc_is_finite(st->result)) {
        char lhs[48], rhs[48];
        calc_format_num(st->result, false, lhs, sizeof(lhs));
        calc_format_num(st->repeat_operand, false, rhs, sizeof(rhs));
        if (st->repeat_operand < 0.0f) {
            snprintf(eval_buf, sizeof(eval_buf), "%.24s%c(%.24s)", lhs, st->repeat_op, rhs);
        } else {
            snprintf(eval_buf, sizeof(eval_buf), "%.24s%c%.24s", lhs, st->repeat_op, rhs);
        }
        if (strlen(eval_buf) > CALC_EXPR_MAX) {
            calc_set_limit_notice(st);
            return;
        }
    } else {
        snprintf(eval_buf, sizeof(eval_buf), "%.36s", st->expr);
    }

    calc_eval_val_t v;
    calc_err_t err = calc_eval_expr(eval_buf, false, st->angle_rad, &v);
    if (err != CALC_ERR_NONE) {
        st->status = CALC_STATUS_ERR;
        st->err_code = err;
        st->just_evaluated = false;
        st->repeat_op = 0;
        if (ctx) {
            mp_audio_sfx(ctx->audio, MP_SFX_ERROR);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
        }
        return;
    }

    snprintf(st->expr, sizeof(st->expr), "%.*s", (int)CALC_EXPR_MAX, eval_buf);
    st->result = v.val;
    st->status = CALC_STATUS_READY;
    st->err_code = CALC_ERR_NONE;
    st->just_evaluated = true;
    st->repeat_op = v.repeat_op;
    st->repeat_operand = v.repeat_operand;
    st->commit_flash_until = ctx ? (ctx->now_ms + CALC_COMMIT_FLASH_MS) : 0u;

    calc_push_history(ctx, st, eval_buf, v.val);
    if (ctx) {
        mp_audio_sfx(ctx->audio, MP_SFX_CLICK);
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
    }
}

/* -------------------------------------------------------------------------- */
/* Number Base (32-bit Integer) Engine                                        */
/* -------------------------------------------------------------------------- */

static void calc_format_bin_raw(uint32_t v, char *out, size_t cap)
{
    if (!out || cap < 2u) return;
    if (v == 0u) {
        out[0] = '0';
        out[1] = '\0';
        return;
    }
    char tmp[36];
    int len = 0;
    uint32_t cur = v;
    while (cur > 0u && len < 32) {
        tmp[len++] = (char)('0' + (cur & 1u));
        cur >>= 1;
    }
    size_t o = 0u;
    for (int i = len - 1; i >= 0 && o + 1u < cap; --i) {
        out[o++] = tmp[i];
    }
    out[o] = '\0';
}

static bool base_digit_enabled(uint8_t radix, int digit)
{
    return digit >= 0 && digit < (int)radix;
}

static void calc_base_key(mp_ctx_t *ctx, calc_state_t *st, int action_code)
{
    if (!st) return;
    /* action_code: 0..15 = hex digit, 16 = backspace, 17 = clear, 18 = sign */
    if (action_code == 17) {
        st->base_val = 0u;
        st->base_neg_zero = false;
        st->base_limit_until = 0u;
        if (ctx) {
            mp_audio_sfx(ctx->audio, MP_SFX_TAP);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        }
        return;
    }
    if (action_code == 16) {
        if (st->base_radix == 10u && st->base_signed) {
            if (st->base_val == 0u) {
                st->base_neg_zero = false;
            } else {
                int32_t sv = (int32_t)st->base_val;
                sv /= 10;
                st->base_val = (uint32_t)sv;
                st->base_neg_zero = false;
            }
        } else {
            st->base_val /= (uint32_t)st->base_radix;
        }
        if (ctx) {
            mp_audio_sfx(ctx->audio, MP_SFX_TAP);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        }
        return;
    }
    if (action_code == 18) {
        if (!(st->base_radix == 10u && st->base_signed)) return;
        int32_t sv = (int32_t)st->base_val;
        if (sv == INT32_MIN) {
            st->base_limit_until = ctx ? (ctx->now_ms + CALC_LIMIT_FLASH_MS) : 0u;
            if (ctx) {
                mp_audio_sfx(ctx->audio, MP_SFX_ERROR);
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
            }
            return;
        }
        if (sv == 0) {
            st->base_neg_zero = !st->base_neg_zero;
        } else {
            st->base_val = (uint32_t)(-sv);
            st->base_neg_zero = false;
        }
        if (ctx) {
            mp_audio_sfx(ctx->audio, MP_SFX_TAP);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        }
        return;
    }

    if (!base_digit_enabled(st->base_radix, action_code)) return;

    if (st->base_radix == 10u && st->base_signed) {
        int32_t sv = (int32_t)st->base_val;
        int64_t next = 0LL;
        if (sv < 0 || (sv == 0 && st->base_neg_zero)) {
            next = (int64_t)sv * 10LL - (int64_t)action_code;
        } else {
            next = (int64_t)sv * 10LL + (int64_t)action_code;
        }
        if (next < (int64_t)INT32_MIN || next > (int64_t)INT32_MAX) {
            st->base_limit_until = ctx ? (ctx->now_ms + CALC_LIMIT_FLASH_MS) : 0u;
            if (ctx) {
                mp_audio_sfx(ctx->audio, MP_SFX_ERROR);
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
            }
            return;
        }
        st->base_val = (uint32_t)(int32_t)next;
        if (next != 0LL) st->base_neg_zero = false;
    } else {
        uint64_t next = (uint64_t)st->base_val * (uint64_t)st->base_radix + (uint64_t)action_code;
        if (next > 0xFFFFFFFFULL) {
            st->base_limit_until = ctx ? (ctx->now_ms + CALC_LIMIT_FLASH_MS) : 0u;
            if (ctx) {
                mp_audio_sfx(ctx->audio, MP_SFX_ERROR);
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
            }
            return;
        }
        st->base_val = (uint32_t)next;
    }
    if (ctx) {
        mp_audio_sfx(ctx->audio, MP_SFX_TAP);
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
    }
}

/* -------------------------------------------------------------------------- */
/* Crisp Procedural Anti-Aliased Vector Icons (2026-09-05 Pure OLED Spec)     */
/* -------------------------------------------------------------------------- */

static void draw_icon_back_arrow(mp_canvas_t *fb, int cx, int cy, uint16_t col)
{
    /* Bold orange '<-' arrow matching 42-split.png, 43-history.png, 31-number-base.png */
    float fx = (float)cx;
    float fy = (float)cy;
    mp_gfx_line(fb, fx - 12.5f, fy, fx + 13.5f, fy, 3.2f, col, 255);
    mp_gfx_line(fb, fx - 12.5f, fy, fx - 1.0f,  fy - 11.0f, 3.2f, col, 255);
    mp_gfx_line(fb, fx - 12.5f, fy, fx - 1.0f,  fy + 11.0f, 3.2f, col, 255);
}

static void draw_icon_top_chevron(mp_canvas_t *fb, int cx, int cy, uint16_t col)
{
    float fx = (float)cx;
    float fy = (float)cy;
    mp_gfx_line(fb, fx + 3.5f, fy - 7.5f, fx - 4.0f, fy,        2.0f, col, 255);
    mp_gfx_line(fb, fx - 4.0f, fy,        fx + 3.5f, fy + 7.5f, 2.0f, col, 255);
}

static void draw_icon_grid2x2(mp_canvas_t *fb, int cx, int cy, uint16_t col)
{
    /* 2x2 outlined squares matching 40-basic.png & 31-number-base.png */
    mp_gfx_stroke_round_rect(fb, cx - 10, cy - 10, 9, 9, 1, 1, col, 255);
    mp_gfx_stroke_round_rect(fb, cx + 1,  cy - 10, 9, 9, 1, 1, col, 255);
    mp_gfx_stroke_round_rect(fb, cx - 10, cy + 1,  9, 9, 1, 1, col, 255);
    mp_gfx_stroke_round_rect(fb, cx + 1,  cy + 1,  9, 9, 1, 1, col, 255);
}

static void draw_icon_sci_expand(mp_canvas_t *fb, int cx, int cy, uint16_t col)
{
    /* 4-corner diagonal expand/scientific icon matching 40-basic.png & 41-scientific.png */
    float fx = (float)cx;
    float fy = (float)cy;
    float d = 9.0f;
    float a = 4.6f;
    float in = 3.8f;

    /* Top-left */
    mp_gfx_line(fb, fx - d, fy - d, fx - d + a, fy - d,     1.9f, col, 255);
    mp_gfx_line(fb, fx - d, fy - d, fx - d,     fy - d + a, 1.9f, col, 255);
    mp_gfx_line(fb, fx - d, fy - d, fx - in,    fy - in,    1.9f, col, 255);
    /* Top-right */
    mp_gfx_line(fb, fx + d, fy - d, fx + d - a, fy - d,     1.9f, col, 255);
    mp_gfx_line(fb, fx + d, fy - d, fx + d,     fy - d + a, 1.9f, col, 255);
    mp_gfx_line(fb, fx + d, fy - d, fx + in,    fy - in,    1.9f, col, 255);
    /* Bottom-left */
    mp_gfx_line(fb, fx - d, fy + d, fx - d + a, fy + d,     1.9f, col, 255);
    mp_gfx_line(fb, fx - d, fy + d, fx - d,     fy + d - a, 1.9f, col, 255);
    mp_gfx_line(fb, fx - d, fy + d, fx - in,    fy + in,    1.9f, col, 255);
    /* Bottom-right */
    mp_gfx_line(fb, fx + d, fy + d, fx + d - a, fy + d,     1.9f, col, 255);
    mp_gfx_line(fb, fx + d, fy + d, fx + d,     fy + d - a, 1.9f, col, 255);
    mp_gfx_line(fb, fx + d, fy + d, fx + in,    fy + in,    1.9f, col, 255);
}

static void draw_icon_parens(mp_canvas_t *fb, int cx, int cy, uint16_t col)
{
    int lh = mp_font_line_height(MP_FONT_LG);
    int w_open = mp_font_measure(MP_FONT_LG, "(");
    int ty = cy - lh / 2 - 1;
    mp_font_draw(fb, MP_FONT_LG, cx - w_open - 4, ty, "(", col, 255);
    mp_font_draw(fb, MP_FONT_LG, cx + 4,          ty, ")", col, 255);
}

static void draw_icon_split_bill(mp_canvas_t *fb, int cx, int cy, uint16_t col)
{
    /* Crisp receipt-with-division-sign icon (20x22, semantic split-bill) */
    float fx = (float)cx;
    float fy = (float)cy;
    mp_gfx_line(fb, fx - 7.5f, fy - 10.0f, fx + 7.5f, fy - 10.0f, 1.8f, col, 255);
    mp_gfx_line(fb, fx - 7.5f, fy - 10.0f, fx - 7.5f, fy + 10.0f, 1.8f, col, 255);
    mp_gfx_line(fb, fx + 7.5f, fy - 10.0f, fx + 7.5f, fy + 10.0f, 1.8f, col, 255);
    mp_gfx_line(fb, fx - 7.5f, fy + 10.0f, fx - 2.5f, fy + 7.5f,  1.8f, col, 255);
    mp_gfx_line(fb, fx - 2.5f, fy + 7.5f,  fx + 2.5f, fy + 10.0f, 1.8f, col, 255);
    mp_gfx_line(fb, fx + 2.5f, fy + 10.0f, fx + 7.5f, fy + 7.5f,  1.8f, col, 255);
    /* Division glyph inside receipt */
    mp_gfx_line(fb, fx - 4.0f, fy - 1.0f, fx + 4.0f, fy - 1.0f, 1.8f, col, 255);
    mp_gfx_fill_circle(fb, fx, fy - 5.0f, 1.4f, col, 255);
    mp_gfx_fill_circle(fb, fx, fy + 3.0f, 1.4f, col, 255);
}

static void draw_icon_history_clock(mp_canvas_t *fb, int cx, int cy, uint16_t col)
{
    /* Counter-clockwise clock-arc icon matching 40-basic.png & 41-scientific.png */
    float fx = (float)cx;
    float fy = (float)cy;
    mp_gfx_arc(fb, fx, fy, 9.5f, 1.9f, 295.0f, 290.0f, col, 255);
    /* Counter-clockwise arrowhead at ~10 o'clock (fx - 8.6, fy - 4.0) */
    mp_gfx_line(fb, fx - 8.6f, fy - 4.0f, fx - 8.8f, fy - 9.0f, 1.8f, col, 255);
    mp_gfx_line(fb, fx - 8.6f, fy - 4.0f, fx - 3.8f, fy - 4.2f, 1.8f, col, 255);
    /* Clock hands */
    mp_gfx_line(fb, fx, fy - 5.2f, fx,        fy + 0.4f, 1.8f, col, 255);
    mp_gfx_line(fb, fx, fy + 0.4f, fx + 4.4f, fy + 2.4f, 1.8f, col, 255);
}

static void draw_icon_backspace(mp_canvas_t *fb, int cx, int cy, uint16_t col)
{
    /* Outlined orange pentagon tag with internal X matching 40-basic.png */
    float fx = (float)cx;
    float fy = (float)cy;
    mp_gfx_line(fb, fx - 14.5f, fy,        fx - 6.0f, fy - 9.5f, 2.2f, col, 255);
    mp_gfx_line(fb, fx - 6.0f,  fy - 9.5f, fx + 13.5f, fy - 9.5f, 2.2f, col, 255);
    mp_gfx_line(fb, fx + 13.5f, fy - 9.5f, fx + 13.5f, fy + 9.5f, 2.2f, col, 255);
    mp_gfx_line(fb, fx + 13.5f, fy + 9.5f, fx - 6.0f, fy + 9.5f, 2.2f, col, 255);
    mp_gfx_line(fb, fx - 6.0f,  fy + 9.5f, fx - 14.5f, fy,       2.2f, col, 255);
    mp_gfx_line(fb, fx - 0.8f,  fy - 4.4f, fx + 8.0f, fy + 4.4f, 2.2f, col, 255);
    mp_gfx_line(fb, fx + 8.0f,  fy - 4.4f, fx - 0.8f, fy + 4.4f, 2.2f, col, 255);
}

static void draw_icon_circle_del(mp_canvas_t *fb, int cx, int cy, uint16_t col)
{
    /* Crisp white circled X matching 31-number-base.png */
    float fx = (float)cx;
    float fy = (float)cy;
    mp_gfx_stroke_circle(fb, fx, fy, 13.5f, 1.7f, col, 255);
    mp_gfx_line(fb, fx - 4.8f, fy - 4.8f, fx + 4.8f, fy + 4.8f, 1.9f, col, 255);
    mp_gfx_line(fb, fx + 4.8f, fy - 4.8f, fx - 4.8f, fy + 4.8f, 1.9f, col, 255);
}

static void draw_icon_op(mp_canvas_t *fb, int cx, int cy, char op, float sc, uint16_t col)
{
    float fx = (float)cx;
    float fy = (float)cy;
    float th = 2.7f * sc;
    if (th < 2.0f) th = 2.0f;

    if (op == '+') {
        mp_gfx_line(fb, fx - 9.0f * sc, fy, fx + 9.0f * sc, fy, th, col, 255);
        mp_gfx_line(fb, fx, fy - 9.0f * sc, fx, fy + 9.0f * sc, th, col, 255);
    } else if (op == '-') {
        mp_gfx_line(fb, fx - 9.0f * sc, fy, fx + 9.0f * sc, fy, th, col, 255);
    } else if (op == '*') {
        float d = 6.8f * sc;
        mp_gfx_line(fb, fx - d, fy - d, fx + d, fy + d, th, col, 255);
        mp_gfx_line(fb, fx + d, fy - d, fx - d, fy + d, th, col, 255);
    } else if (op == '/') {
        mp_gfx_line(fb, fx - 9.0f * sc, fy, fx + 9.0f * sc, fy, th, col, 255);
        mp_gfx_fill_circle(fb, fx, fy - 7.0f * sc, 2.2f * sc, col, 255);
        mp_gfx_fill_circle(fb, fx, fy + 7.0f * sc, 2.2f * sc, col, 255);
    } else if (op == '=') {
        float dy = 4.2f * sc;
        mp_gfx_line(fb, fx - 9.5f * sc, fy - dy, fx + 9.5f * sc, fy - dy, 3.0f * sc, col, 255);
        mp_gfx_line(fb, fx - 9.5f * sc, fy + dy, fx + 9.5f * sc, fy + dy, 3.0f * sc, col, 255);
    } else if (op == 's') { /* ± */
        float w = 6.4f * sc;
        float t = 2.3f * sc;
        mp_gfx_line(fb, fx - w, fy - 4.2f * sc, fx + w, fy - 4.2f * sc, t, col, 255);
        mp_gfx_line(fb, fx, fy - 4.2f * sc - w * 0.85f, fx, fy - 4.2f * sc + w * 0.85f, t, col, 255);
        mp_gfx_line(fb, fx - w, fy + 6.8f * sc, fx + w, fy + 6.8f * sc, t, col, 255);
    }
}

static void draw_sci_strip_label(mp_canvas_t *fb, int idx, bool second, int x, int cy, int w, uint16_t col)
{
    int cx = x + w / 2;
    int lh_body = mp_font_line_height(MP_FONT_BODY);
    int lh_sm = mp_font_line_height(MP_FONT_SM);

    if (!second) {
        switch (idx) {
        case 0: mp_font_draw_aligned(fb, MP_FONT_BODY, x, cy - lh_body / 2, w, MP_ALIGN_CENTER, "sin", col, 255); return;
        case 1: mp_font_draw_aligned(fb, MP_FONT_BODY, x, cy - lh_body / 2, w, MP_ALIGN_CENTER, "cos", col, 255); return;
        case 2: mp_font_draw_aligned(fb, MP_FONT_BODY, x, cy - lh_body / 2, w, MP_ALIGN_CENTER, "tan", col, 255); return;
        case 3: mp_font_draw_aligned(fb, MP_FONT_BODY, x, cy - lh_body / 2, w, MP_ALIGN_CENTER, "ln",  col, 255); return;
        case 4: mp_font_draw_aligned(fb, MP_FONT_BODY, x, cy - lh_body / 2, w, MP_ALIGN_CENTER, "log", col, 255); return;
        case 5: { /* √x */
            float fx = (float)cx;
            float fy = (float)cy;
            mp_gfx_line(fb, fx - 14.0f, fy + 1.0f, fx - 11.0f, fy + 1.0f, 1.9f, col, 255);
            mp_gfx_line(fb, fx - 11.0f, fy + 1.0f, fx - 7.5f,  fy + 8.0f, 1.9f, col, 255);
            mp_gfx_line(fb, fx - 7.5f,  fy + 8.0f, fx - 3.0f,  fy - 8.0f, 1.9f, col, 255);
            mp_gfx_line(fb, fx - 3.0f,  fy - 8.0f, fx + 13.0f, fy - 8.0f, 1.9f, col, 255);
            mp_font_draw(fb, MP_FONT_SM, cx + 1, cy - lh_sm / 2 + 2, "x", col, 255);
            return;
        }
        case 6: { /* π */
            float fx = (float)cx;
            float fy = (float)cy;
            mp_gfx_line(fb, fx - 7.5f, fy - 5.5f, fx + 8.0f, fy - 5.5f, 2.0f, col, 255);
            mp_gfx_line(fb, fx - 8.8f, fy - 3.8f, fx - 7.5f, fy - 5.5f, 1.8f, col, 255);
            mp_gfx_line(fb, fx - 3.0f, fy - 5.5f, fx - 4.0f, fy + 7.2f, 2.0f, col, 255);
            mp_gfx_line(fb, fx + 3.2f, fy - 5.5f, fx + 3.2f, fy + 6.5f, 2.0f, col, 255);
            mp_gfx_line(fb, fx + 3.2f, fy + 6.5f, fx + 6.2f, fy + 6.8f, 1.8f, col, 255);
            return;
        }
        case 7: /* x² */
            mp_font_draw(fb, MP_FONT_BODY, cx - 10, cy - lh_body / 2 + 1, "x", col, 255);
            mp_font_draw(fb, MP_FONT_SM,   cx + 3,  cy - lh_sm / 2 - 5,   "2", col, 255);
            return;
        case 8:
            mp_font_draw_aligned(fb, MP_FONT_BODY, x, cy - lh_body / 2, w, MP_ALIGN_CENTER, "1/x", col, 255);
            return;
        case 9:
            mp_font_draw_aligned(fb, MP_FONT_BODY, x, cy - lh_body / 2, w, MP_ALIGN_CENTER, "x!", col, 255);
            return;
        default: return;
        }
    }

    /* 2nd function mode */
    switch (idx) {
    case 0: mp_font_draw_aligned(fb, MP_FONT_SM,   x, cy - lh_sm / 2,   w, MP_ALIGN_CENTER, "asin", col, 255); return;
    case 1: mp_font_draw_aligned(fb, MP_FONT_SM,   x, cy - lh_sm / 2,   w, MP_ALIGN_CENTER, "acos", col, 255); return;
    case 2: mp_font_draw_aligned(fb, MP_FONT_SM,   x, cy - lh_sm / 2,   w, MP_ALIGN_CENTER, "atan", col, 255); return;
    case 3: /* e^x */
        mp_font_draw(fb, MP_FONT_BODY, cx - 10, cy - lh_body / 2 + 1, "e", col, 255);
        mp_font_draw(fb, MP_FONT_SM,   cx + 4,  cy - lh_sm / 2 - 5,   "x", col, 255);
        return;
    case 4: /* 10^x */
        mp_font_draw(fb, MP_FONT_SM, cx - 16, cy - lh_sm / 2 + 2, "10", col, 255);
        mp_font_draw(fb, MP_FONT_SM, cx + 6,  cy - lh_sm / 2 - 5, "x",  col, 255);
        return;
    case 5: { /* ∛x */
        float fx = (float)cx;
        float fy = (float)cy;
        mp_font_draw(fb, MP_FONT_SM, cx - 19, cy - lh_sm / 2 - 6, "3", col, 255);
        mp_gfx_line(fb, fx - 10.0f, fy + 1.0f, fx - 6.5f, fy + 8.0f, 1.8f, col, 255);
        mp_gfx_line(fb, fx - 6.5f,  fy + 8.0f, fx - 2.0f, fy - 8.0f, 1.8f, col, 255);
        mp_gfx_line(fb, fx - 2.0f,  fy - 8.0f, fx + 13.0f, fy - 8.0f, 1.8f, col, 255);
        mp_font_draw(fb, MP_FONT_SM, cx + 1, cy - lh_sm / 2 + 2, "x", col, 255);
        return;
    }
    case 6: mp_font_draw_aligned(fb, MP_FONT_BODY, x, cy - lh_body / 2, w, MP_ALIGN_CENTER, "e",   col, 255); return;
    case 7: mp_font_draw_aligned(fb, MP_FONT_BODY, x, cy - lh_body / 2, w, MP_ALIGN_CENTER, "|x|", col, 255); return;
    case 8: mp_font_draw_aligned(fb, MP_FONT_BODY, x, cy - lh_body / 2, w, MP_ALIGN_CENTER, "1/x", col, 255); return;
    case 9: mp_font_draw_aligned(fb, MP_FONT_BODY, x, cy - lh_body / 2, w, MP_ALIGN_CENTER, "x!",  col, 255); return;
    default: return;
    }
}

/* -------------------------------------------------------------------------- */
/* Shared Pure-OLED Chrome & Display Render Helpers                           */
/* -------------------------------------------------------------------------- */

static bool key_is_pressed(const mp_ctx_t *ctx, const calc_state_t *st, uint8_t tab, int idx)
{
    if (!st || st->flash_tab != tab) return false;
    if (st->held_key == idx) return true;
    return ctx && (st->pressed_key == idx) && (ctx->now_ms < st->press_flash_until);
}

static void draw_expr_line_right(mp_canvas_t *fb, mp_font_id_t fid, int x, int y,
                                 int max_w, const char *utf8, uint16_t col)
{
    int tw = mp_font_measure(fid, utf8);
    mp_rect_t saved = fb->clip;
    mp_canvas_set_clip(fb, x, y - 4, max_w, mp_font_line_height(fid) + 8);
    int dx = x + max_w - tw;
    mp_font_draw(fb, fid, dx, y, utf8, col, 255);
    fb->clip = saved;
    if (tw > max_w) {
        mp_gfx_fill_rect_a(fb, x, y, 22, mp_font_line_height(fid), CALC_C_BG, 230);
        mp_font_draw(fb, MP_FONT_SM, x, y + 3, "…", CALC_C_MUTED, 240);
    }
}

static void draw_result_autoscaled(mp_canvas_t *fb, int x, int y_bottom, int max_w,
                                   const char *text, uint16_t col)
{
    mp_font_id_t fid = MP_FONT_DISP_48;
    if (mp_font_measure(MP_FONT_DISP_48, text) > max_w) {
        fid = MP_FONT_LG;
        if (mp_font_measure(MP_FONT_LG, text) > max_w) {
            fid = MP_FONT_BODY;
        }
    }
    int lh = mp_font_line_height(fid);
    mp_font_draw_aligned(fb, fid, x, y_bottom - lh, max_w, MP_ALIGN_RIGHT, text, col, 255);
}

/* Compact top icon-only utility bar for Basic & Scientific (y=16..56, R60 safe) */
static const int k_tb_cx[CALC_TB_SLOT_COUNT] = { 32, 80, 130, 182, 234, 286 };

static void render_calc_toolbar(const mp_ctx_t *ctx, const calc_state_t *st, mp_canvas_t *fb)
{
    int opens = 0, closes = 0;
    count_parens(st->expr, &opens, &closes);
    bool paren_open = (opens > closes);
    bool sci_on = (st->tab == CALC_TAB_SCI);

    for (int i = 0; i < CALC_TB_SLOT_COUNT; ++i) {
        int cx = k_tb_cx[i];
        bool pr = key_is_pressed(ctx, st, st->tab, CALC_KEY_TB_BASE + i);
        if (pr) {
            mp_gfx_fill_round_rect(fb, cx - 22, CALC_TB_CY - 22, 44, 44, 10, CALC_C_PRESS);
        }
        switch (i) {
        case 0:
            draw_icon_top_chevron(fb, cx, CALC_TB_CY, pr ? MP_C_WHITE : CALC_C_MUTED);
            break;
        case 1:
            draw_icon_grid2x2(fb, cx, CALC_TB_CY, MP_C_WHITE);
            break;
        case 2:
            draw_icon_sci_expand(fb, cx, CALC_TB_CY, sci_on ? MP_C_ORANGE : MP_C_WHITE);
            break;
        case 3:
            draw_icon_parens(fb, cx, CALC_TB_CY, (paren_open || pr) ? MP_C_ORANGE : MP_C_WHITE);
            break;
        case 4:
            draw_icon_split_bill(fb, cx, CALC_TB_CY, MP_C_WHITE);
            break;
        case 5:
            draw_icon_history_clock(fb, cx, CALC_TB_CY, MP_C_WHITE);
            break;
        default:
            break;
        }
    }
}

/* Shared sub-screen header: bold orange <- + centered Archivo Extended title */
static void render_sub_header(mp_canvas_t *fb, const char *title, const char *subtitle,
                              bool show_right_grid)
{
    int title_cy = subtitle ? 30 : 44;
    draw_icon_back_arrow(fb, 48, 44, MP_C_ORANGE);

    int lh_t = mp_font_line_height(MP_TYPE_LABEL);
    mp_font_draw_aligned(fb, MP_TYPE_LABEL, 84, title_cy - lh_t / 2, 312,
                         MP_ALIGN_CENTER, title, MP_C_WHITE, 255);
    if (subtitle && subtitle[0] != '\0') {
        mp_font_draw_aligned(fb, MP_FONT_SM, 84, 50, 312,
                             MP_ALIGN_CENTER, subtitle, CALC_C_MUTED, 255);
    }
    if (show_right_grid) {
        draw_icon_grid2x2(fb, 434, 42, MP_C_ORANGE);
    }
}

/* Shared pure-OLED right-aligned expression + giant white result display */
static void render_oled_display(const mp_ctx_t *ctx, const calc_state_t *st,
                                mp_canvas_t *fb, int divider_y)
{
    bool en = ctx ? ctx->lang_en : false;

    /* Upper expression line (y=62, crisp #D4D6DC right-aligned) */
    if (st->expr[0] != '\0') {
        char disp_expr[112];
        calc_format_expr_display(st->expr, disp_expr, sizeof(disp_expr));
        draw_expr_line_right(fb, MP_FONT_BODY, 24, 62, 432, disp_expr, CALC_C_EXPR);
    } else if (st->hist_count > 0u) {
        char hx[112], hr[48], line[168];
        calc_format_expr_display(st->hist[0].expr, hx, sizeof(hx));
        calc_format_num(st->hist[0].result, true, hr, sizeof(hr));
        snprintf(line, sizeof(line), "%.72s = %.32s", hx, hr);
        draw_expr_line_right(fb, MP_FONT_SM, 24, 66, 432, line, CALC_C_HINT);
    } else {
        mp_font_draw_aligned(fb, MP_FONT_SM, 24, 66, 432, MP_ALIGN_RIGHT,
                             en ? "READY" : "请输入算式", CALC_C_HINT, 255);
    }

    /* Lower hero result line (y_bottom = divider_y - 6, pure white MP_FONT_DISP_48) */
    int res_bot = divider_y - 6;
    if (st->status == CALC_STATUS_ERR) {
        const char *msg = calc_err_text(st->err_code, en);
        int lh = mp_font_line_height(MP_FONT_BODY);
        mp_font_draw_aligned(fb, MP_FONT_BODY, 24, res_bot - lh - 6, 432,
                             MP_ALIGN_RIGHT, msg, CALC_C_ERR, 255);
    } else if (st->status == CALC_STATUS_NOTICE) {
        const char *msg = en ? "INPUT LIMIT REACHED" : "已达输入上限";
        int lh = mp_font_line_height(MP_FONT_BODY);
        mp_font_draw_aligned(fb, MP_FONT_BODY, 24, res_bot - lh - 6, 432,
                             MP_ALIGN_RIGHT, msg, MP_C_ORANGE, 255);
    } else {
        char res_str[48];
        calc_format_num(st->result, true, res_str, sizeof(res_str));
        uint16_t rcol = (st->just_evaluated || st->status == CALC_STATUS_IDLE)
                        ? MP_C_WHITE : CALC_C_PREVIEW;
        draw_result_autoscaled(fb, 24, res_bot, 432, res_str, rcol);
    }

    /* Single crisp 1px horizontal divider hairline (flashes orange briefly on '=' commit) */
    bool committed_flash = ctx && (ctx->now_ms < st->commit_flash_until && st->status == CALC_STATUS_READY);
    mp_gfx_hline(fb, 20, divider_y, 440, committed_flash ? MP_C_ORANGE : CALC_C_DIVIDER, 255);
}

/* Shared borderless 4x5 floating high-contrast keypad (40-basic.png & 41-scientific.png) */
static void render_keypad_4x5(const mp_ctx_t *ctx, const calc_state_t *st,
                              mp_canvas_t *fb, int pad_y, int row_h)
{
    static const char *const k_lbl[20] = {
        "AC", "",  "%", "/",
        "7",  "8", "9", "*",
        "4",  "5", "6", "-",
        "1",  "2", "3", "+",
        "s",  "0", ".", "="
    };
    int lh_lg = mp_font_line_height(MP_FONT_LG);
    float op_sc = (row_h >= 54) ? 1.15f : 1.05f;
    int eq_h = (row_h >= 54) ? 48 : 43;

    for (int idx = 0; idx < 20; ++idx) {
        int col = idx % 4;
        int row = idx / 4;
        int kx = CALC_PAD_X + col * CALC_PAD_COL_W;
        int ky = pad_y + row * row_h;
        int cx = kx + CALC_PAD_COL_W / 2;
        int cy = ky + row_h / 2;

        bool is_eq = (idx == 19);
        bool is_op = (col == 3 && !is_eq);
        bool pressed = key_is_pressed(ctx, st, st->tab, idx);

        if (is_eq) {
            /* ONE iconic solid #FF4C01 orange rounded-rect '=' key (102x48/43, r=14) */
            mp_gfx_fill_round_rect(fb, kx + 5, cy - eq_h / 2, 102, eq_h, 14,
                                   pressed ? MP_C_ORANGE_ACT : MP_C_ORANGE);
            draw_icon_op(fb, cx, cy, '=', op_sc * 1.08f, MP_C_WHITE);
            continue;
        }

        /* ZERO permanent button boxes; subtle #1D1F24 rounded highlight ONLY when pressed */
        if (pressed) {
            mp_gfx_fill_round_rect(fb, kx + 6, ky + 3, CALC_PAD_COL_W - 12, row_h - 6,
                                   12, CALC_C_PRESS);
        }

        if (idx == 0) {
            const char *clr = (st->expr[0] != '\0' && !st->just_evaluated) ? "C" : "AC";
            mp_font_draw_aligned(fb, MP_FONT_LG, kx, cy - lh_lg / 2, CALC_PAD_COL_W,
                                 MP_ALIGN_CENTER, clr, MP_C_ORANGE, 255);
        } else if (idx == 1) {
            draw_icon_backspace(fb, cx, cy, MP_C_ORANGE);
        } else if (idx == 2) {
            mp_font_draw_aligned(fb, MP_FONT_LG, kx, cy - lh_lg / 2, CALC_PAD_COL_W,
                                 MP_ALIGN_CENTER, "%", MP_C_ORANGE, 255);
        } else if (idx == 16) {
            draw_icon_op(fb, cx, cy, 's', op_sc * 0.94f, MP_C_ORANGE);
        } else if (is_op) {
            draw_icon_op(fb, cx, cy, k_lbl[idx][0], op_sc, MP_C_ORANGE);
        } else {
            mp_font_draw_aligned(fb, MP_FONT_LG, kx, cy - lh_lg / 2, CALC_PAD_COL_W,
                                 MP_ALIGN_CENTER, k_lbl[idx], MP_C_WHITE, 255);
        }
    }
}

/* -------------------------------------------------------------------------- */
/* Render: Tab 0 (Standard Basic — 1:1 40-basic.png)                          */
/* -------------------------------------------------------------------------- */

static void render_standard(const mp_ctx_t *ctx, const calc_state_t *st, mp_canvas_t *fb)
{
    render_calc_toolbar(ctx, st, fb);
    render_oled_display(ctx, st, fb, 152);
    render_keypad_4x5(ctx, st, fb, CALC_STD_PAD_Y, CALC_STD_ROW_H);
}

/* -------------------------------------------------------------------------- */
/* Render: Tab 1 (Scientific — 1:1 41-scientific.png)                         */
/* -------------------------------------------------------------------------- */

static int sci_max_scroll(void)
{
    int content_w = CALC_SCI_FN_COUNT * CALC_SCI_FN_CELL_W;
    return (content_w > CALC_SCI_FN_W) ? (content_w - CALC_SCI_FN_W) : 0;
}

static void render_scientific(const mp_ctx_t *ctx, const calc_state_t *st, mp_canvas_t *fb)
{
    render_calc_toolbar(ctx, st, fb);
    render_oled_display(ctx, st, fb, 150);

    int sy = CALC_SCI_STRIP_Y;
    int sh = CALC_SCI_STRIP_H;
    int cy = sy + sh / 2;
    int lh_sm = mp_font_line_height(MP_FONT_SM);

    /* Left fixed switches: '2nd' (x=20..72) and 'DEG'/'RAD' (x=72..124) */
    bool pr_2nd = key_is_pressed(ctx, st, CALC_TAB_SCI, CALC_KEY_SCI_2ND);
    bool pr_ang = key_is_pressed(ctx, st, CALC_TAB_SCI, CALC_KEY_SCI_ANG);
    if (st->sci_second || pr_2nd) {
        mp_gfx_fill_round_rect(fb, 22, sy + 8, 48, sh - 16, 8, CALC_C_PRESS);
    }
    mp_font_draw_aligned(fb, MP_FONT_SM, 20, cy - lh_sm / 2, 52, MP_ALIGN_CENTER,
                         "2nd", MP_C_ORANGE, 255);

    if (st->angle_rad || pr_ang) {
        mp_gfx_fill_round_rect(fb, 74, sy + 8, 48, sh - 16, 8, CALC_C_PRESS);
    }
    mp_font_draw_aligned(fb, MP_FONT_SM, 72, cy - lh_sm / 2, 52, MP_ALIGN_CENTER,
                         st->angle_rad ? "RAD" : "DEG", MP_C_ORANGE, 255);

    /* Crisp 1px vertical separator between switches and function strip */
    mp_gfx_vline(fb, 125, sy + 1, sh - 2, CALC_C_DIVIDER, 255);

    /* Scrollable scientific function strip (five full cells: sin, cos, tan, ln, log...) */
    mp_rect_t saved = fb->clip;
    mp_canvas_set_clip(fb, CALC_SCI_FN_X, sy, CALC_SCI_FN_W, sh);
    for (int i = 0; i < CALC_SCI_FN_COUNT; ++i) {
        int fx = CALC_SCI_FN_X + i * CALC_SCI_FN_CELL_W - (int)st->sci_scroll_x;
        if (fx + CALC_SCI_FN_CELL_W <= CALC_SCI_FN_X || fx >= CALC_SCI_FN_X + CALC_SCI_FN_W) {
            continue;
        }
        bool pr = key_is_pressed(ctx, st, CALC_TAB_SCI, CALC_KEY_SCI_FN_BASE + i);
        if (pr) {
            mp_gfx_fill_round_rect(fb, fx + 3, sy + 6, CALC_SCI_FN_CELL_W - 6, sh - 12,
                                   8, CALC_C_PRESS);
        }
        draw_sci_strip_label(fb, i, st->sci_second, fx, cy, CALC_SCI_FN_CELL_W, MP_C_WHITE);
    }
    fb->clip = saved;

    /* Crisp 1px bottom hairline beneath scientific strip + subtle orange scroll indicator */
    mp_gfx_hline(fb, 20, sy + sh, 440, CALC_C_DIVIDER, 255);
    int max_sc = sci_max_scroll();
    if (max_sc > 0) {
        int track_w = CALC_SCI_FN_W - 12;
        int thumb_w = (track_w * CALC_SCI_FN_W) / (CALC_SCI_FN_COUNT * CALC_SCI_FN_CELL_W);
        int thumb_x = CALC_SCI_FN_X + 6 + ((int)st->sci_scroll_x * (track_w - thumb_w)) / max_sc;
        mp_gfx_hline(fb, thumb_x, sy + sh, thumb_w, MP_C_ORANGE, 140);
    }

    /* Compact 4x5 borderless numeric keypad directly below (y=207..452) */
    render_keypad_4x5(ctx, st, fb, CALC_SCI_PAD_Y, CALC_SCI_ROW_H);
}

/* -------------------------------------------------------------------------- */
/* Render: Tab 2 (Split Bill / 分账 — 1:1 42-split.png)                       */
/* -------------------------------------------------------------------------- */

static void render_split(const mp_ctx_t *ctx, const calc_state_t *st, mp_canvas_t *fb)
{
    static const int k_tips[4] = {0, 10, 15, 20};
    bool en = ctx ? ctx->lang_en : false;
    int tip_pct = k_tips[st->split_tip_idx % 4u];
    int people = mp_clampi((int)st->split_people, 1, 12);

    bool too_large = st->split_too_large;
    int64_t bill_c = too_large ? 0LL : st->split_bill_cents;
    int64_t tip_c = (bill_c * (int64_t)tip_pct + 50LL) / 100LL;
    int64_t total_c = bill_c + tip_c;
    int64_t lower_each_c = total_c / (int64_t)people;
    int higher_people = (int)(total_c % (int64_t)people);
    int64_t each_c = lower_each_c + ((higher_people > 0) ? 1LL : 0LL);
    int lower_people = (higher_people > 0) ? (people - higher_people) : 0;

    /* Pure-OLED Header: bold orange <- + centered SPLIT BILL */
    render_sub_header(fb, en ? "SPLIT BILL" : "分账", NULL, false);

    /* Hero Per-Person Section on pure #000000 (y=80..182, ZERO white card) */
    mp_font_draw(fb, MP_FONT_SM, 24, 82,
                 too_large ? (en ? "SPLIT UNAVAILABLE" : "无法分账")
                           : (en ? "PER PERSON" : "每人应付"),
                 MP_C_WHITE, 255);

    if (too_large) {
        mp_font_draw(fb, MP_FONT_LG, 24, 112,
                     en ? "BILL TOO LARGE" : "账单超出上限", CALC_C_ERR, 255);
        mp_font_draw(fb, MP_FONT_SM, 24, 156,
                     en ? "MAX $9,999.99" : "单笔分账上限 ¥9,999.99", CALC_C_MUTED, 255);
    } else {
        char each_str[48];
        calc_format_money(each_c, en, each_str, sizeof(each_str));
        mp_font_id_t efid = (mp_font_measure(MP_FONT_DISP_48, each_str) <= 432)
                            ? MP_FONT_DISP_48 : MP_FONT_LG;
        mp_font_draw(fb, efid, 24, 104, each_str, MP_C_WHITE, 255);

        char note[96];
        if (lower_people > 0) {
            char low_str[48];
            calc_format_money(lower_each_c, en, low_str, sizeof(low_str));
            if (en) {
                snprintf(note, sizeof(note), "%d %s %.24s",
                         lower_people, (lower_people == 1) ? "PAYS" : "PAY", low_str);
            } else {
                snprintf(note, sizeof(note), "另 %d 人付 %.24s", lower_people, low_str);
            }
            mp_font_draw(fb, MP_FONT_SM, 24, 158, note, CALC_C_MUTED, 255);
        } else {
            mp_font_draw(fb, MP_FONT_SM, 24, 158,
                         en ? "EXACT EVEN SPLIT" : "已精确均分 · 无尾差", CALC_C_MUTED, 255);
        }
    }

    mp_gfx_hline(fb, 24, 182, 432, CALC_C_DIVIDER, 255);

    /* 3-Column Monochrome Totals Strip (y=186..250) */
    char s_bill[48], s_tip[48], s_tot[48];
    if (too_large) {
        snprintf(s_bill, sizeof(s_bill), "%s", en ? "OVER" : "超限");
        snprintf(s_tip,  sizeof(s_tip),  "—");
        snprintf(s_tot,  sizeof(s_tot),  "—");
    } else {
        calc_format_money(bill_c, en, s_bill, sizeof(s_bill));
        calc_format_money(tip_c,  en, s_tip,  sizeof(s_tip));
        calc_format_money(total_c, en, s_tot, sizeof(s_tot));
    }

    mp_font_draw_aligned(fb, MP_FONT_SM,   24,  192, 144, MP_ALIGN_LEFT,   en ? "BILL"  : "账单", CALC_C_MUTED, 255);
    mp_font_draw_aligned(fb, MP_FONT_BODY, 24,  217, 148, MP_ALIGN_LEFT,   s_bill, MP_C_WHITE, 255);

    mp_font_draw_aligned(fb, MP_FONT_SM,   168, 192, 144, MP_ALIGN_CENTER, en ? "TIP"   : "小费", CALC_C_MUTED, 255);
    mp_font_draw_aligned(fb, MP_FONT_BODY, 166, 217, 148, MP_ALIGN_CENTER, s_tip, MP_C_WHITE, 255);

    mp_font_draw_aligned(fb, MP_FONT_SM,   312, 192, 144, MP_ALIGN_RIGHT,  en ? "TOTAL" : "总计", CALC_C_MUTED, 255);
    mp_font_draw_aligned(fb, MP_FONT_BODY, 308, 217, 148, MP_ALIGN_RIGHT,  s_tot, MP_C_WHITE, 255);

    mp_gfx_hline(fb, 24, 252, 432, CALC_C_DIVIDER, 255);

    /* Flat Borderless Tip Rate Selector (y=254..310, 4 cols x 108px, 3px orange underline) */
    int lh_body = mp_font_line_height(MP_FONT_BODY);
    for (int i = 0; i < 4; ++i) {
        int px = 24 + i * 108;
        bool sel = (st->split_tip_idx == (uint8_t)i);
        bool pr = key_is_pressed(ctx, st, CALC_TAB_SPLIT, CALC_KEY_SPLIT_TIP_BASE + i);
        if (pr) {
            mp_gfx_fill_round_rect(fb, px + 4, 258, 100, 44, 8, CALC_C_PRESS);
        }
        char tlbl[16];
        snprintf(tlbl, sizeof(tlbl), "%d%%", k_tips[i]);
        mp_font_draw_aligned(fb, MP_FONT_BODY, px, 254 + (54 - lh_body) / 2, 108, MP_ALIGN_CENTER,
                             tlbl, sel ? MP_C_ORANGE : MP_C_WHITE, 255);
        if (sel) {
            mp_gfx_fill_rect(fb, px, 307, 108, 3, MP_C_ORANGE);
        }
    }

    mp_gfx_hline(fb, 24, 310, 432, CALC_C_DIVIDER, 255);

    /* Borderless People Stepper (y=312..382, matching 42-split.png) */
    bool dec_dis = (people <= 1);
    bool inc_dis = (people >= 12);
    bool dec_pr = !dec_dis && key_is_pressed(ctx, st, CALC_TAB_SPLIT, CALC_KEY_SPLIT_DEC);
    bool inc_pr = !inc_dis && key_is_pressed(ctx, st, CALC_TAB_SPLIT, CALC_KEY_SPLIT_INC);

    if (dec_pr) mp_gfx_fill_round_rect(fb, 24, 322, 92, 52, 10, CALC_C_PRESS);
    draw_icon_op(fb, 70, 348, '-', 1.18f, dec_dis ? CALC_C_ORANGE_DIS : MP_C_ORANGE);

    if (inc_pr) mp_gfx_fill_round_rect(fb, 364, 322, 92, 52, 10, CALC_C_PRESS);
    draw_icon_op(fb, 410, 348, '+', 1.18f, inc_dis ? CALC_C_ORANGE_DIS : MP_C_ORANGE);

    char ppl_num[16];
    snprintf(ppl_num, sizeof(ppl_num), "%d", people);
    const char *ppl_unit = en ? ((people == 1) ? "PERSON" : "PEOPLE") : "人分摊";
    int nw = mp_font_measure(MP_FONT_LG, ppl_num);
    int uw = mp_font_measure(MP_FONT_SM, ppl_unit);
    int sx = 240 - (nw + 10 + uw) / 2;
    mp_font_draw(fb, MP_FONT_LG, sx, 331, ppl_num, MP_C_WHITE, 255);
    mp_font_draw(fb, MP_FONT_SM, sx + nw + 10, 341, ppl_unit, CALC_C_MUTED, 255);

    /* Full-Width Solid #FF4C01 CTA with Bold Black Ink (x=24..456, y=384..448, r=14) */
    bool cta_pr = key_is_pressed(ctx, st, CALC_TAB_SPLIT, CALC_KEY_SPLIT_CTA);
    mp_gfx_fill_round_rect(fb, 24, 384, 432, 64, 14, cta_pr ? MP_C_ORANGE_ACT : MP_C_ORANGE);

    char cta_left[64];
    if (too_large) {
        snprintf(cta_left, sizeof(cta_left), "%s", en ? "BILL OVER LIMIT" : "账单超限");
    } else {
        snprintf(cta_left, sizeof(cta_left), "%s · %.24s", en ? "BILL" : "账单", s_bill);
    }
    int cta_ty = 384 + (64 - lh_body) / 2;
    mp_font_draw_aligned(fb, MP_FONT_BODY, 48, cta_ty, 232, MP_ALIGN_LEFT,
                         cta_left, CALC_C_BG, 255);
    mp_font_draw_aligned(fb, MP_FONT_BODY, 280, cta_ty, 152, MP_ALIGN_RIGHT,
                         en ? "EDIT BILL" : "编辑账单", CALC_C_BG, 255);
}

/* -------------------------------------------------------------------------- */
/* Render: Tab 3 (Number Base 32-bit Converter — 1:1 31-number-base.png)      */
/* -------------------------------------------------------------------------- */

static const uint8_t k_base_radices[4] = { 2u, 8u, 10u, 16u };
static const char *const k_base_names[4] = { "BIN", "OCT", "DEC", "HEX" };

typedef struct {
    int col;
    int row;
    int code;       /* 0..15 digit, 16=DEL, 17=AC, 18=SIGN */
    const char *lbl;
} base_key_t;

/* Exact 5x4 borderless keypad matching 31-number-base.png (bottom-right empty for R60) */
static const base_key_t k_base_keys[19] = {
    {0, 0, 17, "AC"}, {1, 0, 16, ""},  {2, 0, 18, "s"}, {3, 0, 0,  "0"}, {4, 0, 1,  "1"},
    {0, 1, 2,  "2"},  {1, 1, 3,  "3"}, {2, 1, 10, "A"}, {3, 1, 4,  "4"}, {4, 1, 5,  "5"},
    {0, 2, 6,  "6"},  {1, 2, 11, "B"}, {2, 2, 7,  "7"}, {3, 2, 8,  "8"}, {4, 2, 9,  "9"},
    {0, 3, 12, "C"},  {1, 3, 13, "D"}, {2, 3, 14, "E"}, {3, 3, 15, "F"},
};

static void calc_format_base_val(const calc_state_t *st, uint8_t radix, char *out, size_t cap)
{
    if (radix == 2u) {
        calc_format_bin_raw(st->base_val, out, cap);
    } else if (radix == 8u) {
        snprintf(out, cap, "%lo", (unsigned long)st->base_val);
    } else if (radix == 16u) {
        snprintf(out, cap, "%lX", (unsigned long)st->base_val);
    } else if (st->base_signed) {
        if (st->base_val == 0u && st->base_neg_zero) {
            snprintf(out, cap, "-0");
        } else {
            snprintf(out, cap, "%ld", (long)(int32_t)st->base_val);
        }
    } else {
        snprintf(out, cap, "%lu", (unsigned long)st->base_val);
    }
}

static void render_base(const mp_ctx_t *ctx, const calc_state_t *st, mp_canvas_t *fb)
{
    bool en = ctx ? ctx->lang_en : false;
    int lh_sm = mp_font_line_height(MP_FONT_SM);
    int lh_body = mp_font_line_height(MP_FONT_BODY);

    /* Pure-OLED Header: orange <- + NUMBER BASE / 32-BIT INTEGER + right orange 2x2 grid */
    render_sub_header(fb, en ? "NUMBER BASE" : "进制",
                      en ? "32-BIT INTEGER" : "32 位进制", true);

    /* Flat Underlined Base Selector Tabs: BIN  OCT  DEC  HEX (y=82..124) */
    for (int i = 0; i < 4; ++i) {
        int tx = 24 + i * 108;
        bool active = (st->base_radix == k_base_radices[i]);
        mp_font_draw_aligned(fb, MP_FONT_SM, tx, 92, 108, MP_ALIGN_CENTER,
                             k_base_names[i], active ? MP_C_ORANGE : CALC_C_MUTED, 255);
        if (active) {
            mp_gfx_fill_rect(fb, tx, 121, 108, 3, MP_C_ORANGE);
        }
    }
    mp_gfx_hline(fb, 24, 124, 432, CALC_C_DIVIDER, 255);

    /* Active Base Readout (left) + UNSIGNED / SIGNED toggle (top-right, y=126..188) */
    const char *sgn_lbl = st->base_signed ? (en ? "SIGNED" : "有符号")
                                          : (en ? "UNSIGNED" : "无符号");
    mp_font_draw_aligned(fb, MP_FONT_SM, 316, 130, 140, MP_ALIGN_RIGHT,
                         sgn_lbl, MP_C_ORANGE, 255);

    if (ctx && ctx->now_ms < st->base_limit_until) {
        mp_font_draw(fb, MP_FONT_SM, 24, 130,
                     en ? "32-BIT LIMIT" : "已达 32 位上限", CALC_C_ERR, 255);
    }

    char active_val[48];
    calc_format_base_val(st, st->base_radix, active_val, sizeof(active_val));
    size_t alen = strlen(active_val);
    if (st->base_radix == 2u && alen > 16u) {
        /* Clean 2-line split so full 32-bit binary never clips */
        char hi[24], lo[24];
        size_t hi_n = alen - 16u;
        if (hi_n > 16u) hi_n = 16u;
        memcpy(hi, active_val, hi_n);
        hi[hi_n] = '\0';
        snprintf(lo, sizeof(lo), "%.16s", active_val + hi_n);
        mp_font_draw(fb, MP_FONT_BODY, 24, 132, hi, MP_C_WHITE, 255);
        mp_font_draw(fb, MP_FONT_BODY, 24, 158, lo, MP_C_WHITE, 255);
    } else {
        mp_font_id_t afid = (mp_font_measure(MP_FONT_LG, active_val) <= 300)
                            ? MP_FONT_LG : MP_FONT_BODY;
        int alh = mp_font_line_height(afid);
        mp_font_draw(fb, afid, 24, 184 - alh, active_val, MP_C_WHITE, 255);
    }

    mp_gfx_hline(fb, 24, 188, 432, CALC_C_DIVIDER, 255);

    /* 3 Simultaneous Other-Base Readout Rows (y=190..286, 32px each, matching 31-number-base.png) */
    int row_i = 0;
    for (int i = 0; i < 4; ++i) {
        if (k_base_radices[i] == st->base_radix) continue;
        int ry = 190 + row_i * 32;
        char vbuf[48];
        calc_format_base_val(st, k_base_radices[i], vbuf, sizeof(vbuf));
        mp_font_draw(fb, MP_FONT_SM, 24, ry + (32 - lh_sm) / 2,
                     k_base_names[i], CALC_C_MUTED, 255);
        mp_font_id_t vfid = (mp_font_measure(MP_FONT_BODY, vbuf) <= 368)
                            ? MP_FONT_BODY : MP_FONT_SM;
        int vlh = mp_font_line_height(vfid);
        mp_font_draw_aligned(fb, vfid, 84, ry + (32 - vlh) / 2, 372, MP_ALIGN_RIGHT,
                             vbuf, MP_C_WHITE, 255);
        row_i++;
    }
    mp_gfx_hline(fb, 24, 287, 432, CALC_C_DIVIDER, 255);

    /* Borderless 5x4 Hex/Dec Keypad (y=292..452, ZERO gray boxes) */
    for (int i = 0; i < 19; ++i) {
        const base_key_t *bk = &k_base_keys[i];
        int kx = CALC_BASE_PAD_X + bk->col * CALC_BASE_COL_W;
        int ky = CALC_BASE_PAD_Y + bk->row * CALC_BASE_ROW_H;
        int cx = kx + CALC_BASE_COL_W / 2;
        int cy = ky + CALC_BASE_ROW_H / 2;

        bool is_ac = (bk->code == 17);
        bool is_del = (bk->code == 16);
        bool is_sign = (bk->code == 18);
        bool enabled = true;
        if (bk->code < 16) enabled = base_digit_enabled(st->base_radix, bk->code);
        else if (is_sign) enabled = (st->base_radix == 10u && st->base_signed);

        bool pressed = enabled && key_is_pressed(ctx, st, CALC_TAB_BASE, i);
        if (pressed) {
            mp_gfx_fill_round_rect(fb, kx + 4, ky + 2, CALC_BASE_COL_W - 8, CALC_BASE_ROW_H - 4,
                                   10, CALC_C_PRESS);
        }

        if (is_ac) {
            mp_font_draw_aligned(fb, MP_FONT_BODY, kx, cy - lh_body / 2, CALC_BASE_COL_W,
                                 MP_ALIGN_CENTER, "AC", MP_C_ORANGE, 255);
        } else if (is_del) {
            draw_icon_circle_del(fb, cx, cy, MP_C_WHITE);
        } else if (is_sign) {
            draw_icon_op(fb, cx, cy, 's', 0.84f, enabled ? MP_C_ORANGE : CALC_C_ORANGE_DIS);
        } else {
            mp_font_draw_aligned(fb, MP_FONT_BODY, kx, cy - lh_body / 2, CALC_BASE_COL_W,
                                 MP_ALIGN_CENTER, bk->lbl,
                                 enabled ? MP_C_WHITE : CALC_C_DIM_KEY, 255);
        }
    }
}

/* -------------------------------------------------------------------------- */
/* Render: Tab 4 (History Paper Tape / 历史 — 1:1 43-history.png)             */
/* -------------------------------------------------------------------------- */

static int hist_max_scroll(const calc_state_t *st)
{
    int content_h = (int)st->hist_count * CALC_HIST_ROW_H;
    int view_h = CALC_HIST_BOT - CALC_HIST_TOP;
    return (content_h > view_h) ? (content_h - view_h) : 0;
}

static void render_history(const mp_ctx_t *ctx, const calc_state_t *st, mp_canvas_t *fb)
{
    bool en = ctx ? ctx->lang_en : false;
    int lh_sm = mp_font_line_height(MP_FONT_SM);

    /* Pure-OLED Header: bold orange <- + centered HISTORY */
    render_sub_header(fb, en ? "HISTORY" : "历史", NULL, false);

    /* Sub-header: count (left) + flat orange CLEAR / CLEAR? (right, y=88..130) */
    char cnt_str[40];
    if (en) {
        snprintf(cnt_str, sizeof(cnt_str), "%u %s", (unsigned)st->hist_count,
                 (st->hist_count == 1u) ? "RESULT" : "RESULTS");
    } else {
        snprintf(cnt_str, sizeof(cnt_str), "%u 条记录", (unsigned)st->hist_count);
    }
    mp_font_draw(fb, MP_FONT_SM, 24, 98, cnt_str, CALC_C_MUTED, 255);

    if (st->hist_count > 0u) {
        if (st->hist_clear_armed) {
            const char *clbl = en ? "CLEAR?" : "确认清空?";
            int bw = 112;
            int bx = 456 - bw;
            mp_gfx_fill_round_rect(fb, bx, 91, bw, 32, 8, CALC_C_DANGER_BG);
            mp_font_draw_aligned(fb, MP_FONT_SM, bx, 91 + (32 - lh_sm) / 2, bw,
                                 MP_ALIGN_CENTER, clbl, MP_C_WHITE, 255);
        } else {
            mp_font_draw_aligned(fb, MP_FONT_SM, 340, 98, 116, MP_ALIGN_RIGHT,
                                 en ? "CLEAR" : "清空", MP_C_ORANGE, 255);
        }
    }

    mp_gfx_hline(fb, 24, 130, 432, CALC_C_DIVIDER, 255);

    if (st->hist_count == 0u) {
        mp_font_draw_aligned(fb, MP_FONT_BODY, 24, 232, 432, MP_ALIGN_CENTER,
                             en ? "NO CALCULATIONS YET" : "暂无计算记录", MP_C_WHITE, 255);
        mp_font_draw_aligned(fb, MP_FONT_SM, 24, 268, 432, MP_ALIGN_CENTER,
                             en ? "Results appear here after tapping =" : "按 = 计算后自动记入纸带",
                             CALC_C_MUTED, 255);
        return;
    }

    mp_rect_t saved = fb->clip;
    mp_canvas_set_clip(fb, 16, CALC_HIST_TOP, 448, CALC_HIST_BOT - CALC_HIST_TOP);

    for (uint8_t i = 0u; i < st->hist_count; ++i) {
        int ry = CALC_HIST_TOP + (int)i * CALC_HIST_ROW_H - (int)st->hist_scroll_y;
        if (ry + CALC_HIST_ROW_H < CALC_HIST_TOP || ry > CALC_HIST_BOT) continue;

        const calc_hist_entry_t *e = &st->hist[i];
        bool row_pr = key_is_pressed(ctx, st, CALC_TAB_HIST, (int)i);
        if (row_pr) {
            mp_gfx_fill_round_rect(fb, 20, ry + 3, 440, CALC_HIST_ROW_H - 6, 8, CALC_C_PRESS);
        }

        /* Signature 4px #FF4C01 orange left rail on newest row (matching 43-history.png) */
        if (i == 0u) {
            mp_gfx_fill_rect(fb, 24, ry + 18, 4, CALC_HIST_ROW_H - 36, MP_C_ORANGE);
        }

        char meta[32];
        if (e->angle_rad) {
            snprintf(meta, sizeof(meta), "%.8s · RAD", e->time_str);
        } else {
            snprintf(meta, sizeof(meta), "%.8s", e->time_str);
        }
        mp_font_draw(fb, MP_FONT_SM, 36, ry + 16, meta, CALC_C_MUTED, 255);

        char expr_disp[112];
        calc_format_expr_display(e->expr, expr_disp, sizeof(expr_disp));
        mp_font_draw_aligned(fb, MP_FONT_BODY, 36, ry + 43, 232, MP_ALIGN_LEFT,
                             expr_disp, MP_C_WHITE, 255);

        char res_num[48], res_lbl[64];
        calc_format_num(e->result, true, res_num, sizeof(res_num));
        snprintf(res_lbl, sizeof(res_lbl), "= %.32s", res_num);
        mp_font_id_t rfid = MP_FONT_LG;
        if (mp_font_measure(MP_FONT_LG, res_lbl) > 184) {
            rfid = mp_ui_label_font(res_lbl, 184);
        }
        int rlh = mp_font_line_height(rfid);
        mp_font_draw_aligned(fb, rfid, 272, ry + (CALC_HIST_ROW_H - rlh) / 2, 184,
                             MP_ALIGN_RIGHT, res_lbl, MP_C_WHITE, 255);

        mp_gfx_hline(fb, 24, ry + CALC_HIST_ROW_H - 1, 432, CALC_C_DIVIDER, 255);
    }

    fb->clip = saved;

    int max_sc = hist_max_scroll(st);
    if (max_sc > 0) {
        int track_h = CALC_HIST_BOT - CALC_HIST_TOP - 16;
        int content_h = (int)st->hist_count * CALC_HIST_ROW_H;
        int thumb_h = mp_clampi((track_h * (CALC_HIST_BOT - CALC_HIST_TOP)) / content_h, 28, track_h);
        int thumb_y = CALC_HIST_TOP + 8 + ((int)st->hist_scroll_y * (track_h - thumb_h)) / max_sc;
        mp_gfx_fill_round_rect(fb, 464, thumb_y, 3, thumb_h, 1, MP_C_GRAY5);
    }
}

/* -------------------------------------------------------------------------- */
/* Input Handling (Borderless Keys, Sci Strip Scroll, Split, Base, History)   */
/* -------------------------------------------------------------------------- */

static int hit_toolbar_slot(int x, int y)
{
    if (y < 0 || y >= 62 || x < 0 || x > 316) return -1;
    if (x < 56) return 0;
    int best = -1;
    int best_d = 28;
    for (int i = 0; i < CALC_TB_SLOT_COUNT; ++i) {
        int d = x - k_tb_cx[i];
        if (d < 0) d = -d;
        if (d < best_d) {
            best_d = d;
            best = i;
        }
    }
    return best;
}

static int hit_keypad_4x5(int x, int y, int pad_y, int row_h)
{
    if (x < CALC_PAD_X - 4 || x >= CALC_PAD_X + 4 * CALC_PAD_COL_W + 4) return -1;
    if (y < pad_y - 3 || y >= pad_y + 5 * row_h + 6) return -1;
    int dx = (x > CALC_PAD_X) ? (x - CALC_PAD_X) : 0;
    int dy = (y > pad_y) ? (y - pad_y) : 0;
    int col = mp_clampi(dx / CALC_PAD_COL_W, 0, 3);
    int row = mp_clampi(dy / row_h, 0, 4);
    return row * 4 + col;
}

static int hit_base_key(int x, int y, int *out_action_code)
{
    if (x < CALC_BASE_PAD_X - 4 || x >= CALC_BASE_PAD_X + 5 * CALC_BASE_COL_W + 4) return -1;
    if (y < CALC_BASE_PAD_Y - 3 || y >= CALC_BASE_PAD_Y + 4 * CALC_BASE_ROW_H + 6) return -1;
    int dx = (x > CALC_BASE_PAD_X) ? (x - CALC_BASE_PAD_X) : 0;
    int dy = (y > CALC_BASE_PAD_Y) ? (y - CALC_BASE_PAD_Y) : 0;
    int col = mp_clampi(dx / CALC_BASE_COL_W, 0, 4);
    int row = mp_clampi(dy / CALC_BASE_ROW_H, 0, 3);

    for (int i = 0; i < 19; ++i) {
        if (k_base_keys[i].row == row && k_base_keys[i].col == col) {
            if (out_action_code) *out_action_code = k_base_keys[i].code;
            return i;
        }
    }
    return -1;
}

static void flash_key(mp_ctx_t *ctx, calc_state_t *st, uint8_t tab, int key_idx)
{
    if (!st) return;
    st->flash_tab = tab;
    st->pressed_key = (int8_t)key_idx;
    st->press_flash_until = ctx ? (ctx->now_ms + CALC_PRESS_FLASH_MS) : 0u;
}

static void handle_calc_key(mp_ctx_t *ctx, calc_state_t *st, int idx)
{
    flash_key(ctx, st, st->tab, idx);
    if (idx == 19) {
        calc_act_equals(ctx, st);
        return;
    }
    mp_audio_sfx(ctx->audio, MP_SFX_TAP);
    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);

    switch (idx) {
    case 0:  calc_act_clear(st); break;
    case 1:  calc_act_backspace(st); break;
    case 2:  calc_act_percent(st); break;
    case 3:  calc_act_operator(st, '/'); break;
    case 4:  calc_act_digit(st, '7'); break;
    case 5:  calc_act_digit(st, '8'); break;
    case 6:  calc_act_digit(st, '9'); break;
    case 7:  calc_act_operator(st, '*'); break;
    case 8:  calc_act_digit(st, '4'); break;
    case 9:  calc_act_digit(st, '5'); break;
    case 10: calc_act_digit(st, '6'); break;
    case 11: calc_act_operator(st, '-'); break;
    case 12: calc_act_digit(st, '1'); break;
    case 13: calc_act_digit(st, '2'); break;
    case 14: calc_act_digit(st, '3'); break;
    case 15: calc_act_operator(st, '+'); break;
    case 16: calc_act_sign(st); break;
    case 17: calc_act_digit(st, '0'); break;
    case 18: calc_act_decimal(st); break;
    default: break;
    }
}

static void handle_sci_strip_idx(mp_ctx_t *ctx, calc_state_t *st, int fn_idx)
{
    if (fn_idx < 0 || fn_idx >= CALC_SCI_FN_COUNT) return;
    flash_key(ctx, st, CALC_TAB_SCI, CALC_KEY_SCI_FN_BASE + fn_idx);
    mp_audio_sfx(ctx->audio, MP_SFX_TAP);
    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);

    if (!st->sci_second) {
        switch (fn_idx) {
        case 0: calc_act_sci_func(st, "sin");  break;
        case 1: calc_act_sci_func(st, "cos");  break;
        case 2: calc_act_sci_func(st, "tan");  break;
        case 3: calc_act_sci_func(st, "ln");   break;
        case 4: calc_act_sci_func(st, "log");  break;
        case 5: calc_act_sci_func(st, "sqrt"); break;
        case 6: calc_act_const(st, "pi");      break;
        case 7: calc_act_sci_func(st, "sq");   break;
        case 8: calc_act_sci_func(st, "inv");  break;
        case 9: calc_act_sci_func(st, "fact"); break;
        default: break;
        }
    } else {
        switch (fn_idx) {
        case 0: calc_act_sci_func(st, "asin");  break;
        case 1: calc_act_sci_func(st, "acos");  break;
        case 2: calc_act_sci_func(st, "atan");  break;
        case 3: calc_act_sci_func(st, "exp");   break;
        case 4: calc_act_sci_func(st, "pow10"); break;
        case 5: calc_act_sci_func(st, "cbrt");  break;
        case 6: calc_act_const(st, "e");        break;
        case 7: calc_act_sci_func(st, "abs");   break;
        case 8: calc_act_sci_func(st, "inv");   break;
        case 9: calc_act_sci_func(st, "fact");  break;
        default: break;
        }
    }
}

static void calc_return_bill_to_std(mp_ctx_t *ctx, calc_state_t *st)
{
    if (!st) return;
    if (!st->split_too_large && st->split_bill_cents > 0LL) {
        float bill_f = (float)st->split_bill_cents * 0.01f;
        calc_format_num(bill_f, false, st->expr, sizeof(st->expr));
        st->result = bill_f;
        st->status = CALC_STATUS_READY;
        st->err_code = CALC_ERR_NONE;
        st->just_evaluated = true;
        st->repeat_op = 0;
    }
    st->tab = CALC_TAB_STD;
    st->tab_switch_until = ctx ? (ctx->now_ms + 360u) : 0u;
    if (ctx) {
        mp_audio_sfx(ctx->audio, MP_SFX_CLICK);
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
    }
}

static void calc_recall_history(mp_ctx_t *ctx, calc_state_t *st, uint8_t idx, bool edit_expr)
{
    if (!st || idx >= st->hist_count) return;
    const calc_hist_entry_t *e = &st->hist[idx];
    st->angle_rad = (e->angle_rad != 0u);
    if (edit_expr) {
        snprintf(st->expr, sizeof(st->expr), "%.*s", (int)CALC_EXPR_MAX, e->expr);
        calc_update_preview(st);
    } else {
        calc_format_num(e->result, false, st->expr, sizeof(st->expr));
        st->result = e->result;
        st->status = CALC_STATUS_READY;
        st->err_code = CALC_ERR_NONE;
        st->just_evaluated = true;
        st->repeat_op = 0;
    }
    st->hist_clear_armed = false;
    st->tab = CALC_TAB_STD;
    st->tab_switch_until = ctx ? (ctx->now_ms + 360u) : 0u;
    if (ctx) {
        mp_audio_sfx(ctx->audio, MP_SFX_CLICK);
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
    }
}

static void calc_switch_tab(mp_ctx_t *ctx, calc_state_t *st, uint8_t next_tab)
{
    if (!st || next_tab >= CALC_TAB_MAX || next_tab == st->tab) return;
    st->hist_clear_armed = false;
    st->held_key = -1;
    st->pressed_key = -1;
    st->sci_dragging = false;
    st->hist_dragging = false;
    st->tab = next_tab;
    st->tab_switch_until = ctx ? (ctx->now_ms + 360u) : 0u;
    if (next_tab == CALC_TAB_SPLIT) {
        calc_sync_split_bill(st);
    } else if (next_tab == CALC_TAB_HIST) {
        int mx = hist_max_scroll(st);
        if (st->hist_scroll_y > mx) st->hist_scroll_y = (int16_t)mx;
    }
    if (ctx) {
        mp_audio_sfx(ctx->audio, MP_SFX_SWITCH);
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
    }
}

static void calc_handle_tap(mp_ctx_t *ctx, calc_state_t *st, int x, int y)
{
    /* Modes 0 & 1 share the compact icon-only top utility bar */
    if (st->tab == CALC_TAB_STD || st->tab == CALC_TAB_SCI) {
        int slot = hit_toolbar_slot(x, y);
        if (slot >= 0) {
            flash_key(ctx, st, st->tab, CALC_KEY_TB_BASE + slot);
            switch (slot) {
            case 0:
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                if (st->tab == CALC_TAB_SCI) {
                    calc_switch_tab(ctx, st, CALC_TAB_STD);
                } else if (ctx->go_home) {
                    ctx->go_home(ctx);
                }
                return;
            case 1:
                calc_switch_tab(ctx, st, CALC_TAB_BASE);
                return;
            case 2:
                calc_switch_tab(ctx, st, (st->tab == CALC_TAB_SCI) ? CALC_TAB_STD : CALC_TAB_SCI);
                return;
            case 3:
                calc_act_paren_smart(st);
                mp_audio_sfx(ctx->audio, MP_SFX_TAP);
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                return;
            case 4:
                calc_switch_tab(ctx, st, CALC_TAB_SPLIT);
                return;
            case 5:
                calc_switch_tab(ctx, st, CALC_TAB_HIST);
                return;
            default:
                break;
            }
        }

        if (st->tab == CALC_TAB_STD) {
            int k = hit_keypad_4x5(x, y, CALC_STD_PAD_Y, CALC_STD_ROW_H);
            if (k >= 0) handle_calc_key(ctx, st, k);
            return;
        }

        /* Scientific strip switches & function buttons (y=150..204) */
        if (y >= CALC_SCI_STRIP_Y - 2 && y <= CALC_SCI_STRIP_Y + CALC_SCI_STRIP_H + 2) {
            if (x >= 16 && x < 72) {
                flash_key(ctx, st, CALC_TAB_SCI, CALC_KEY_SCI_2ND);
                st->sci_second = !st->sci_second;
                mp_audio_sfx(ctx->audio, MP_SFX_SWITCH);
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                return;
            }
            if (x >= 72 && x < 125) {
                flash_key(ctx, st, CALC_TAB_SCI, CALC_KEY_SCI_ANG);
                st->angle_rad = !st->angle_rad;
                if (st->expr[0] != '\0') calc_update_preview(st);
                mp_audio_sfx(ctx->audio, MP_SFX_SWITCH);
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                return;
            }
            if (x >= CALC_SCI_FN_X && x < CALC_SCI_FN_X + CALC_SCI_FN_W && !st->sci_moved) {
                int fn_idx = (x - CALC_SCI_FN_X + (int)st->sci_scroll_x) / CALC_SCI_FN_CELL_W;
                if (fn_idx >= 0 && fn_idx < CALC_SCI_FN_COUNT) {
                    handle_sci_strip_idx(ctx, st, fn_idx);
                }
                return;
            }
        }

        int k = hit_keypad_4x5(x, y, CALC_SCI_PAD_Y, CALC_SCI_ROW_H);
        if (k >= 0) handle_calc_key(ctx, st, k);
        return;
    }

    /* Sub-screens (Split, Base, History): top-left orange '<-' returns to Basic */
    if (x < 92 && y < 82) {
        calc_switch_tab(ctx, st, CALC_TAB_STD);
        return;
    }

    if (st->tab == CALC_TAB_SPLIT) {
        /* Tip percentage tabs (y=252..312, 4 cols x 108px) */
        if (y >= 250 && y <= 312 && x >= 20 && x <= 460) {
            int dx = (x > 24) ? (x - 24) : 0;
            int idx = mp_clampi(dx / 108, 0, 3);
            st->split_tip_idx = (uint8_t)idx;
            flash_key(ctx, st, CALC_TAB_SPLIT, CALC_KEY_SPLIT_TIP_BASE + idx);
            mp_audio_sfx(ctx->audio, MP_SFX_TAP);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            return;
        }
        /* People stepper '-' / '+' (y=312..382) */
        if (mp_ui_hit_rect(x, y, 16, 312, 112, 70)) {
            if (st->split_people > 1u) {
                st->split_people--;
                flash_key(ctx, st, CALC_TAB_SPLIT, CALC_KEY_SPLIT_DEC);
                mp_audio_sfx(ctx->audio, MP_SFX_TAP);
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            }
            return;
        }
        if (mp_ui_hit_rect(x, y, 352, 312, 112, 70)) {
            if (st->split_people < 12u) {
                st->split_people++;
                flash_key(ctx, st, CALC_TAB_SPLIT, CALC_KEY_SPLIT_INC);
                mp_audio_sfx(ctx->audio, MP_SFX_TAP);
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            }
            return;
        }
        /* Bottom solid orange CTA button */
        if (mp_ui_hit_rect(x, y, 20, 382, 440, 70)) {
            flash_key(ctx, st, CALC_TAB_SPLIT, CALC_KEY_SPLIT_CTA);
            calc_return_bill_to_std(ctx, st);
        }
        return;
    }

    if (st->tab == CALC_TAB_BASE) {
        /* Top-right 2x2 grid icon returns to Basic */
        if (x >= 390 && y < 82) {
            calc_switch_tab(ctx, st, CALC_TAB_STD);
            return;
        }
        /* Flat base selector tabs: BIN OCT DEC HEX (y=80..126) */
        if (y >= 80 && y <= 126 && x >= 20 && x <= 460) {
            int dx = (x > 24) ? (x - 24) : 0;
            int bi = mp_clampi(dx / 108, 0, 3);
            st->base_radix = k_base_radices[bi];
            st->base_neg_zero = false;
            mp_audio_sfx(ctx->audio, MP_SFX_SWITCH);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            return;
        }
        /* UNSIGNED / SIGNED toggle (x=312..468, y=126..188) */
        if (mp_ui_hit_rect(x, y, 312, 126, 156, 62)) {
            st->base_signed = !st->base_signed;
            st->base_neg_zero = false;
            mp_audio_sfx(ctx->audio, MP_SFX_SWITCH);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            return;
        }
        /* Tapping any of the 3 other-base rows switches directly to that base */
        if (y >= 190 && y < 286 && x >= 20 && x <= 460) {
            int target_row = (y - 190) / 32;
            int row_i = 0;
            for (int i = 0; i < 4; ++i) {
                if (k_base_radices[i] == st->base_radix) continue;
                if (row_i == target_row) {
                    st->base_radix = k_base_radices[i];
                    st->base_neg_zero = false;
                    mp_audio_sfx(ctx->audio, MP_SFX_SWITCH);
                    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                    return;
                }
                row_i++;
            }
            return;
        }
        /* 5x4 Base Keypad */
        int act = 0;
        int k = hit_base_key(x, y, &act);
        if (k >= 0) {
            flash_key(ctx, st, CALC_TAB_BASE, k);
            calc_base_key(ctx, st, act);
        }
        return;
    }

    if (st->tab == CALC_TAB_HIST) {
        /* Two-step CLEAR -> CLEAR? (x=330..464, y=82..130) */
        if (st->hist_count > 0u && mp_ui_hit_rect(x, y, 330, 82, 134, 48)) {
            if (!st->hist_clear_armed) {
                st->hist_clear_armed = true;
                mp_audio_sfx(ctx->audio, MP_SFX_TAP);
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            } else {
                st->hist_count = 0u;
                st->hist_clear_armed = false;
                st->hist_scroll_y = 0;
                mp_audio_sfx(ctx->audio, MP_SFX_CLICK);
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
            }
            return;
        }

        if (st->hist_clear_armed) {
            st->hist_clear_armed = false;
        }

        if (!st->hist_moved && st->hist_count > 0u &&
            y >= CALC_HIST_TOP && y < CALC_HIST_BOT && x >= 20 && x < 460) {
            int row = (y - CALC_HIST_TOP + (int)st->hist_scroll_y) / CALC_HIST_ROW_H;
            if (row >= 0 && row < (int)st->hist_count) {
                flash_key(ctx, st, CALC_TAB_HIST, row);
                /* Tap left expression to edit; tap right '= result' to reuse value */
                bool edit_expr = (x < 272);
                calc_recall_history(ctx, st, (uint8_t)row, edit_expr);
            }
        }
    }
}

/* -------------------------------------------------------------------------- */
/* App Lifecycle Callbacks                                                    */
/* -------------------------------------------------------------------------- */

static void calc_seed_defaults(calc_state_t *st)
{
    memset(st, 0, sizeof(*st));
    st->initialized = true;
    st->held_key = -1;
    st->pressed_key = -1;

    /* Start with an empty tape. Only committed calculations belong in history. */
    st->status = CALC_STATUS_IDLE;
    st->split_bill_cents = CALC_DEFAULT_BILL_CENTS;
    st->split_tip_idx = 2u;
    st->split_people = 4u;
    st->base_radix = 10u;
    st->base_signed = false;
}

static void calc_enter(mp_ctx_t *ctx, void *state, uint8_t tab)
{
    calc_state_t *st = (calc_state_t *)state;
    if (!st) return;
    if (!st->initialized) {
        calc_seed_defaults(st);
    }

    uint8_t start_tab = (tab < CALC_TAB_MAX) ? tab : 0u;
    if (ctx && tab == 0u && ctx->initial_tab < CALC_TAB_MAX) {
        start_tab = ctx->initial_tab;
    }
    st->tab = start_tab;
    st->hist_clear_armed = false;
    st->held_key = -1;
    st->pressed_key = -1;
    st->sci_dragging = false;
    st->sci_moved = false;
    st->hist_dragging = false;
    st->hist_moved = false;
    st->tab_switch_until = 0u;
    if (st->tab == CALC_TAB_SPLIT) {
        calc_sync_split_bill(st);
    }
}

static void calc_exit(mp_ctx_t *ctx, void *state)
{
    (void)ctx;
    calc_state_t *st = (calc_state_t *)state;
    if (!st) return;
    st->hist_clear_armed = false;
    st->held_key = -1;
    st->pressed_key = -1;
    st->press_flash_until = 0u;
    st->commit_flash_until = 0u;
    st->base_limit_until = 0u;
    st->sci_dragging = false;
    st->sci_moved = false;
    st->hist_dragging = false;
    st->hist_moved = false;
}

static void calc_tick(mp_ctx_t *ctx, void *state, uint32_t dt_ms)
{
    calc_state_t *st = (calc_state_t *)state;
    if (!st) return;
    if (st->tab == CALC_TAB_HIST) mp_flick_tick(&st->flick, &st->hist_scroll_y, dt_ms);
    else if (st->tab == CALC_TAB_SCI) mp_flick_tick(&st->flick, &st->sci_scroll_x, dt_ms);
    if (st->pressed_key >= 0 && st->held_key < 0 &&
        (!ctx || ctx->now_ms >= st->press_flash_until)) {
        st->pressed_key = -1;
    }
}

static void calc_input(mp_ctx_t *ctx, void *state, const mp_input_evt_t *ev)
{
    calc_state_t *st = (calc_state_t *)state;
    if (!ctx || !st || !ev) return;

    if (ev->type == MP_INP_DOWN || ev->type == MP_INP_BOOT_CLICK)
        mp_flick_begin(&st->flick, ev->now_ms);

    if (ev->type == MP_INP_BOOT_CLICK) {
        if (st->tab == CALC_TAB_STD || st->tab == CALC_TAB_SCI) {
            flash_key(ctx, st, st->tab, 19);
            calc_act_equals(ctx, st);
        } else if (st->tab == CALC_TAB_SPLIT) {
            calc_return_bill_to_std(ctx, st);
        } else if (st->tab == CALC_TAB_BASE) {
            st->base_signed = !st->base_signed;
            st->base_neg_zero = false;
            mp_audio_sfx(ctx->audio, MP_SFX_SWITCH);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        } else if (st->tab == CALC_TAB_HIST) {
            if (st->hist_count > 0u) {
                calc_recall_history(ctx, st, 0u, false);
            } else {
                mp_audio_sfx(ctx->audio, MP_SFX_TAP);
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                if (ctx->toast) ctx->toast(ctx, ctx->lang_en ? "No history" : "暂无历史");
            }
        }
        return;
    }

    if (ev->type == MP_INP_DOWN) {
        st->held_key = -1;
        st->sci_dragging = false;
        st->sci_moved = false;
        st->hist_dragging = false;
        st->hist_moved = false;

        if (st->tab == CALC_TAB_STD || st->tab == CALC_TAB_SCI) {
            int slot = hit_toolbar_slot(ev->x, ev->y);
            if (slot >= 0) {
                st->flash_tab = st->tab;
                st->held_key = (int8_t)(CALC_KEY_TB_BASE + slot);
                return;
            }
        }
        if (st->tab == CALC_TAB_STD) {
            int k = hit_keypad_4x5(ev->x, ev->y, CALC_STD_PAD_Y, CALC_STD_ROW_H);
            if (k >= 0) { st->flash_tab = CALC_TAB_STD; st->held_key = (int8_t)k; }
        } else if (st->tab == CALC_TAB_SCI) {
            if (ev->y >= CALC_SCI_STRIP_Y - 2 && ev->y <= CALC_SCI_STRIP_Y + CALC_SCI_STRIP_H + 2 &&
                ev->x >= CALC_SCI_FN_X && ev->x < CALC_SCI_FN_X + CALC_SCI_FN_W) {
                st->sci_dragging = true;
                st->sci_drag_start_x = ev->x;
                st->sci_drag_base_scroll = st->sci_scroll_x;
                int fn_idx = (ev->x - CALC_SCI_FN_X + (int)st->sci_scroll_x) / CALC_SCI_FN_CELL_W;
                if (fn_idx >= 0 && fn_idx < CALC_SCI_FN_COUNT) {
                    st->flash_tab = CALC_TAB_SCI;
                    st->held_key = (int8_t)(CALC_KEY_SCI_FN_BASE + fn_idx);
                }
            } else {
                int k = hit_keypad_4x5(ev->x, ev->y, CALC_SCI_PAD_Y, CALC_SCI_ROW_H);
                if (k >= 0) { st->flash_tab = CALC_TAB_SCI; st->held_key = (int8_t)k; }
            }
        } else if (st->tab == CALC_TAB_BASE) {
            int act = 0;
            int k = hit_base_key(ev->x, ev->y, &act);
            if (k >= 0) { st->flash_tab = CALC_TAB_BASE; st->held_key = (int8_t)k; }
        } else if (st->tab == CALC_TAB_HIST && ev->y >= CALC_HIST_TOP && ev->y < CALC_HIST_BOT) {
            st->hist_dragging = true;
            st->hist_drag_start_y = ev->y;
            st->hist_drag_base_scroll = st->hist_scroll_y;
        }
        return;
    }

    if (ev->type == MP_INP_MOVE) {
        if (st->tab == CALC_TAB_SCI && st->sci_dragging) {
            int delta = (int)st->sci_drag_start_x - (int)ev->x;
            if (delta > 8 || delta < -8) {
                st->sci_moved = true;
                st->held_key = -1;
            }
            mp_flick_move(&st->flick, &st->sci_scroll_x, st->sci_drag_base_scroll + delta, sci_max_scroll(), ev->now_ms);
        } else if (st->tab == CALC_TAB_HIST && st->hist_dragging) {
            int delta = (int)st->hist_drag_start_y - (int)ev->y;
            if (delta > 8 || delta < -8) {
                st->hist_moved = true;
            }
            mp_flick_move(&st->flick, &st->hist_scroll_y, st->hist_drag_base_scroll + delta, hist_max_scroll(st), ev->now_ms);
        }
        return;
    }

    if (ev->type == MP_INP_UP) {
        st->held_key = -1;
        st->sci_dragging = false;
        st->hist_dragging = false;
        return;
    }

    if ((st->sci_moved && (ev->type == MP_INP_SWIPE_LEFT || ev->type == MP_INP_SWIPE_RIGHT)) ||
        (st->hist_moved && (ev->type == MP_INP_SWIPE_UP || ev->type == MP_INP_SWIPE_DOWN))) {
        mp_flick_release(&st->flick, ev->now_ms);
        return;
    }

    /* Accept both TAP and DOUBLE_TAP so rapid digit entry (100, 99, ==) never drops keys,
     * while shielding 360ms after a tab switch from accidental bounce taps on the new screen */
    if (ev->type == MP_INP_TAP ||
        (ev->type == MP_INP_DOUBLE_TAP && ctx->now_ms >= st->tab_switch_until)) {
        calc_handle_tap(ctx, st, ev->x, ev->y);
        st->sci_moved = false;
        st->hist_moved = false;
    }
}

static bool calc_back(mp_ctx_t *ctx, void *state)
{
    calc_state_t *st = (calc_state_t *)state;
    if (!st) return false;
    st->hist_clear_armed = false;
    if (st->tab != CALC_TAB_STD) {
        st->tab = CALC_TAB_STD;
        st->tab_switch_until = ctx ? (ctx->now_ms + 360u) : 0u;
        if (ctx) {
            mp_audio_sfx(ctx->audio, MP_SFX_SWITCH);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        }
        return true;
    }
    return false;
}

static void calc_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb)
{
    const calc_state_t *st = (const calc_state_t *)state;
    if (!st || !fb) return;
    mp_canvas_clear(fb, CALC_C_BG);

    switch (st->tab) {
    case CALC_TAB_STD:   render_standard(ctx, st, fb);   break;
    case CALC_TAB_SCI:   render_scientific(ctx, st, fb); break;
    case CALC_TAB_SPLIT: render_split(ctx, st, fb);      break;
    case CALC_TAB_BASE:  render_base(ctx, st, fb);       break;
    case CALC_TAB_HIST:  render_history(ctx, st, fb);    break;
    default:             render_standard(ctx, st, fb);   break;
    }

}

static void calc_json_escape(const char *src, char *dst, size_t cap)
{
    if (!dst || cap == 0u) return;
    size_t w = 0u;
    if (src) {
        for (size_t i = 0u; src[i] != '\0' && w + 2u < cap; ++i) {
            unsigned char c = (unsigned char)src[i];
            if (c == '"' || c == '\\') {
                if (w + 3u >= cap) break;
                dst[w++] = '\\';
                dst[w++] = (char)c;
            } else if (c >= 0x20u) {
                dst[w++] = (char)c;
            }
        }
    }
    dst[w] = '\0';
}

static bool calc_mcp_cmd(mp_ctx_t *ctx, void *state, const char *action,
                         int32_t p1, const char *p2, char *reply, size_t cap)
{
    calc_state_t *st = (calc_state_t *)state;
    if (!st || !action || !reply || cap == 0u) return false;
    if (strcmp(action, "tab") == 0) {
        uint8_t t = (p1 >= 0 && p1 < CALC_TAB_MAX) ? (uint8_t)p1 : 0u;
        calc_switch_tab(ctx, st, t);
        snprintf(reply, cap, "{\"tab\":%u}", (unsigned)st->tab);
        return true;
    }
    if (strcmp(action, "eval") == 0 && p2 && p2[0] != '\0') {
        if (strlen(p2) <= CALC_EXPR_MAX) {
            snprintf(st->expr, sizeof(st->expr), "%.*s", (int)CALC_EXPR_MAX, p2);
            st->just_evaluated = false;
            calc_act_equals(ctx, st);
            char res_s[48], esc_expr[96], esc_res[64];
            calc_format_num(st->result, false, res_s, sizeof(res_s));
            calc_json_escape(st->expr, esc_expr, sizeof(esc_expr));
            calc_json_escape(res_s, esc_res, sizeof(esc_res));
            snprintf(reply, cap, "{\"expr\":\"%.48s\",\"result\":\"%.32s\",\"ok\":%s}",
                     esc_expr, esc_res, (st->status == CALC_STATUS_READY) ? "true" : "false");
            return true;
        }
    }
    return false;
}

static void save_session(void *dst, const void *state)
{
    calc_state_t *v = dst;
    memcpy(dst, state, sizeof(calc_state_t));
    v->flick = (mp_flick_t){0};
    v->pressed_key = v->held_key = -1;
    v->sci_dragging = v->hist_dragging = false;
    v->press_flash_until = 0;
}

static void restore_session(void *state, const void *src)
{
    memcpy(state, src, sizeof(calc_state_t));
}

const mp_app_desc_t mp_app_remote = {
    .id = MP_APP_REMOTE,
    .slug = "calc",
    .name_zh = "计算器",
    .name_en = "Calc",
    .icon = MP_ICO_REMOTE,
    .page = 2,
    .slot = 2,
    .flags = 0,
    .save_session = save_session,
    .restore_session = restore_session,
    .state_size = sizeof(calc_state_t),
    .on_enter = calc_enter,
    .on_exit = calc_exit,
    .on_input = calc_input,
    .on_tick = calc_tick,
    .on_render = calc_render,
    .on_back = calc_back,
    .on_mcp_cmd = calc_mcp_cmd,
};
