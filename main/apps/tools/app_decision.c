// SPDX-License-Identifier: Apache-2.0
/**
 * Page 3 Slot 5: Little Decision (小决定) — HTML-faithful port of mosaico-ui
 * `src/screens/decision/` & `src/styles/screens/decision.css`.
 *
 * Pure single-precision float + RGB565 SDF/AA canvas renderer (480x480),
 * running identically on PC Simulator and ESP32-S31 (RV32IMAFC / esp-gsp):
 *  - Mode 0 (选一个): 8-color SDF anti-aliased wheel rotor, brushed dark metal
 *    bezel + 24 index dots + 12-o'clock crimson pointer, glossy crimson `开始`
 *    hub with Nothing dotted ring & settled result hub, counter-rotated wedge
 *    labels, quartic spin with detent haptics, and full 20-choice Option Editor.
 *  - Mode 1 (抛硬币): Rose-champagne-gold 3D sun/moon coin with milled rim,
 *    16 sculpted rays (8 faceted primary + 8 fine secondary), 12-o'clock ruby,
 *    obsidian pearl, horizontal-axis 3D flip with extruded reeded edge & bounce,
 *    heads `+1` + 6 gold coin scatter, and 5 Chinese yes/no scenarios.
 *  - Mode 2 (抽个数): Brushed-metal concentric dial with 36 ticks, crimson
 *    top-right progress arc + glowing indicator dot, inner recessed glass &
 *    clipped 3x3 grid, mechanical reel digits with neighbor preview, tappable
 *    range pill, and full Numeric Keypad Range Editor (-9999..9999).
 *  - Mode 3 (抽个人): Dual concentric idle rings with crimson arc, central
 *    dotted live status ring with rotating selection sweep, multi-layer glowing
 *    amber participant rings, and pulsing crimson `就是你` winner halo.
 */
#include "mp_apps_decl.h"
#include "mp_audio.h"
#include "mp_font.h"
#include "mp_icons.h"
#include "mp_store.h"
#include "mp_theme.h"
#include "mp_ui.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* --- Exact HTML / mosaico-ui Decision Palette Tokens --- */
#define DEC_RGB_BG          0x000000u
#define DEC_RGB_FG          0xFCFCFFu
#define DEC_RGB_ACCENT      0xE8362Du
#define DEC_RGB_SECONDARY   0x91919Bu
#define DEC_RGB_TERTIARY    0xD6D6DEu
#define DEC_RGB_LINE        0x3B3C3Du
#define DEC_RGB_NAV_BORDER  0x181819u
#define DEC_RGB_RAISED      0x121315u
#define DEC_RGB_SELECTED    0x18191Cu
#define DEC_RGB_WARN        0xFDA711u

#define DEC_C_BG            mp_rgb565(DEC_RGB_BG)
#define DEC_C_FG            mp_rgb565(DEC_RGB_FG)
#define DEC_C_ACCENT        mp_rgb565(DEC_RGB_ACCENT)
#define DEC_C_SECONDARY     mp_rgb565(DEC_RGB_SECONDARY)
#define DEC_C_TERTIARY      mp_rgb565(DEC_RGB_TERTIARY)
#define DEC_C_LINE          mp_rgb565(DEC_RGB_LINE)
#define DEC_C_RAISED        mp_rgb565(DEC_RGB_RAISED)
#define DEC_C_SELECTED      mp_rgb565(DEC_RGB_SELECTED)
#define DEC_C_WARN          mp_rgb565(DEC_RGB_WARN)

#define DEC_PI              3.14159265f
#define DEC_TWO_PI          6.28318531f
#define DEC_DEG2RAD         0.0174532925f

#define DEC_SCENARIOS       6u
#define DEC_CATALOG_MAX     20u
#define DEC_VISIBLE_OPT     8u
#define DEC_TOUCH_MAX       8u
#define DEC_RANGE_MAX_LEN   15u

#define DEC_WHEEL_SPIN_MS   1400u
#define DEC_NUM_ROLL_MS     760u
#define DEC_COIN_TOSS_MS    1260u
#define DEC_COIN_REVEAL_MS  240u
#define DEC_TOUCH_PICK_MS   900u

#define DEC_NAV_Y           404
#define DEC_NAV_H           76
#define DEC_NAV_COL_W       120

typedef enum {
    DEC_MODE_WHEEL = 0,
    DEC_MODE_COIN,
    DEC_MODE_NUMBER,
    DEC_MODE_TOUCH,
    DEC_MODE_COUNT
} dec_mode_t;

typedef enum {
    DEC_COIN_IDLE = 0,
    DEC_COIN_TOSS,
    DEC_COIN_REVEAL
} dec_coin_phase_t;

typedef enum {
    DEC_TOUCH_IDLE = 0,
    DEC_TOUCH_WAITING,
    DEC_TOUCH_SELECTING,
    DEC_TOUCH_RESULT
} dec_touch_phase_t;

typedef enum {
    DEC_EDITOR_NONE = 0,
    DEC_EDITOR_WHEEL,
    DEC_EDITOR_RANGE
} dec_editor_t;

typedef struct {
    int16_t x;
    int16_t y;
    bool active;
} dec_touch_pt_t;

typedef struct {
    uint32_t rng;
    uint32_t anim_ms;
    dec_mode_t mode;
    uint8_t scenario_by_mode[DEC_MODE_COUNT];
    uint8_t scenario_index;

    /* Wheel */
    float wheel_rotation;
    float wheel_spin_from;
    float wheel_spin_to;
    uint16_t wheel_spin_elapsed;
    uint8_t wheel_option_count;
    uint8_t wheel_selection_index;
    bool wheel_spinning;
    bool wheel_revealed;
    uint32_t wheel_masks[DEC_SCENARIOS];

    /* Number */
    int32_t number_min;
    int32_t number_max;
    int32_t number_value;
    int32_t number_pending;
    int32_t number_display;
    uint16_t number_roll_elapsed;
    bool number_rolling;
    bool number_revealed;

    /* Coin */
    dec_coin_phase_t coin_phase;
    bool coin_heads;
    bool coin_start_heads;
    bool coin_pending_heads;
    bool coin_revealed;
    uint16_t coin_elapsed;
    uint16_t coin_reveal_elapsed;

    /* Touch */
    dec_touch_phase_t touch_phase;
    dec_touch_pt_t touches[DEC_TOUCH_MAX];
    uint8_t touch_count;
    int8_t touch_winner;
    uint16_t touch_pick_elapsed;

    /* Editors */
    dec_editor_t editor;
    uint32_t wheel_draft_mask;
    uint8_t wheel_editor_offset;
    uint8_t range_field; /* 0=min, 1=max */
    bool range_replace;
    char range_min_text[DEC_RANGE_MAX_LEN + 1u];
    char range_max_text[DEC_RANGE_MAX_LEN + 1u];
    char editor_error[64];

    uint32_t ui_switch_until;

    char title[40];
    char result[32];
    char hint[48];
#ifndef MP_UI_INSPECT
    bool rend_wheel_valid;
    uint8_t rend_scenario;
    uint8_t rend_opt_count;
    uint8_t rend_sel;
    bool rend_revealed;
    bool rend_en;
    uint32_t rend_mask;
    float rend_rot;
    char rend_title[40];
    char rend_result[32];
    char rend_hint[48];
#endif
} decision_state_t;

_Static_assert(sizeof(decision_state_t) <= MP_APP_STATE_ARENA_BYTES,
               "decision_state_t exceeds MP_APP_STATE_ARENA_BYTES");

/* --- Catalogs mirrored verbatim from mosaico-ui decision/app.js & input-model.js --- */
static const char *const k_wheel_titles[DEC_SCENARIOS] = {
    "今天吃什么？", "今天玩什么？", "周末去哪？", "现在做什么？",
    "我的转盘", "这道题选什么？"
};
static const char *const k_wheel_titles_en[DEC_SCENARIOS] = {
    "What to eat?", "What to do?", "Weekend?", "Next move?",
    "My Wheel", "Pick A-D?"
};

static const char *const k_wheel_catalog[DEC_SCENARIOS][DEC_CATALOG_MAX] = {
    {"火锅", "面条", "轻食", "烧烤", "汉堡", "披萨", "咖啡", "随便",
     "米饭", "饺子", "寿司", "家常菜", "炒饭", "米线", "麻辣烫", "盖饭",
     "馄饨", "粥", "牛排", "炸鸡"},
    {"看电影", "打游戏", "桌游", "唱歌", "逛街", "运动", "散步", "宅在家",
     "听音乐", "读书", "看展", "露营", "骑行", "爬山", "拍照", "野餐",
     "拼图", "打球", "逛夜市", "下午茶"},
    {"公园", "商场", "影院", "郊外", "书店", "展览", "露营", "宅家",
     "运动场", "咖啡馆", "朋友家", "图书馆", "游乐园", "动物园", "博物馆",
     "海边", "湖边", "老街", "夜市", "植物园"},
    {"工作", "学习", "运动", "收拾", "休息", "喝水", "散步", "发呆",
     "读书", "听歌", "做饭", "看电影", "洗衣服", "整理照片", "拉伸", "画画",
     "写日记", "学外语", "联系朋友", "洗个澡"},
    {"选项 1", "选项 2", "选项 3", "选项 4", "选项 5", "选项 6",
     "选项 7", "选项 8", "选项 9", "选项 10", "选项 11", "选项 12",
     "选项 13", "选项 14", "选项 15", "选项 16", "选项 17", "选项 18",
     "选项 19", "选项 20"},
    {"A", "B", "C", "D"},
};

static const char *const k_wheel_catalog_en[DEC_SCENARIOS][DEC_CATALOG_MAX] = {
    {"Hotpot", "Noodles", "Salad", "BBQ", "Burger", "Pizza", "Coffee", "Any",
     "Rice", "Dumpling", "Sushi", "Home", "Fried", "Pho", "Spicy", "Bowl",
     "Wonton", "Congee", "Steak", "Chicken"},
    {"Movie", "Gaming", "Board", "Karaoke", "Shop", "Workout", "Walk", "Chill",
     "Music", "Read", "Exhibit", "Camp", "Cycle", "Hike", "Photo", "Picnic",
     "Puzzle", "Sports", "Market", "Tea"},
    {"Park", "Mall", "Cinema", "Outdoors", "Bookshop", "Gallery", "Camp", "Home",
     "Gym", "Cafe", "Friend", "Library", "Arcade", "Zoo", "Museum",
     "Beach", "Lake", "Old Town", "Market", "Garden"},
    {"Work", "Study", "Workout", "Tidy Up", "Rest", "Water", "Walk", "Zone Out",
     "Read", "Music", "Cook", "Movie", "Laundry", "Photos", "Stretch", "Draw",
     "Journal", "Lang", "Call Pal", "Shower"},
    {"Opt 1", "Opt 2", "Opt 3", "Opt 4", "Opt 5", "Opt 6",
     "Opt 7", "Opt 8", "Opt 9", "Opt 10", "Opt 11", "Opt 12",
     "Opt 13", "Opt 14", "Opt 15", "Opt 16", "Opt 17", "Opt 18",
     "Opt 19", "Opt 20"},
    {"A", "B", "C", "D"},
};

static const uint8_t k_wheel_cat_cnt[DEC_SCENARIOS] = {20u, 20u, 20u, 20u, 20u, 4u};
static const uint8_t k_wheel_def_cnt[DEC_SCENARIOS] = {8u, 8u, 8u, 8u, 8u, 4u};

static const char *const k_coin_titles[5] = {
    "买还是不买？", "去还是不去？", "要不要点外卖？", "今晚要不要运动？", "对还是错？"
};
static const char *const k_coin_titles_en[5] = {
    "Buy or skip?", "Go or stay?", "Order food?", "Work out?", "True or false?"
};
static const char *const k_coin_choices[5][2] = {
    {"买", "不买"}, {"去", "不去"}, {"点", "不点"}, {"运动", "不运动"}, {"对", "错"}
};
static const char *const k_coin_choices_en[5][2] = {
    {"BUY", "SKIP"}, {"GO", "STAY"}, {"ORDER", "SKIP"}, {"TRAIN", "REST"}, {"YES", "NO"}
};
static const char *const k_num_titles[5] = {
    "抽个幸运号", "掷个骰子", "分成几组？", "休息几分钟？", "玩几轮？"
};
static const char *const k_num_titles_en[5] = {
    "Lucky Number", "Roll a Die", "Team Count", "Break (min)", "How Many?"
};
static const int32_t k_num_presets[5][3] = {
    {1, 100, 42}, {1, 6, 6}, {2, 8, 4}, {5, 60, 15}, {1, 20, 3}
};
static const char *const k_touch_titles[5] = {
    "这顿谁请？", "谁先开始？", "外卖谁去拿？", "谁来收拾？", "谁接受挑战？"
};
static const char *const k_touch_titles_en[5] = {
    "Who pays?", "Who starts?", "Pickup duty?", "Cleanup?", "Who dares?"
};

/* --- Pure single-precision float helpers (zero double, zero libm traps) --- */
static inline bool dec_is_finite(float x)
{
    uint32_t bits = 0u;
    memcpy(&bits, &x, sizeof(bits));
    return (bits & 0x7F800000u) != 0x7F800000u;
}

static inline float dec_fabsf(float x)
{
    return x < 0.0f ? -x : x;
}

static inline float dec_minf(float a, float b)
{
    return a < b ? a : b;
}

static inline float dec_maxf(float a, float b)
{
    return a > b ? a : b;
}

static inline float dec_wrapf(float x, float period)
{
    if (!dec_is_finite(x) || !dec_is_finite(period) || !(period > 0.0f)) return 0.0f;
    float r = fmodf(x, period);
    if (r < 0.0f) r += period;
    if (r >= period) r -= period;
    return r;
}

static inline int dec_iroundf(float x)
{
    return (x >= 0.0f) ? (int)(x + 0.5f) : (int)(x - 0.5f);
}

static inline float dec_lerpf(float a, float b, float t)
{
    return a + (b - a) * t;
}

/* 2x2 ordered Bayer dither offset in [-2.0, +2.0] eliminates RGB565 banding */
static inline float dec_bayer2x2(int x, int y)
{
    static const float k_b[4] = {-1.5f, 0.5f, 1.5f, -0.5f};
    return k_b[((y & 1) << 1) | (x & 1)];
}

static inline uint16_t dec_pack_rgb_f(float r, float g, float b, float dither)
{
    int ri = mp_clampi((int)(r + dither + 0.5f), 0, 255);
    int gi = mp_clampi((int)(g + dither + 0.5f), 0, 255);
    int bi = mp_clampi((int)(b + dither + 0.5f), 0, 255);
    return mp_rgb565_rgb((uint8_t)ri, (uint8_t)gi, (uint8_t)bi);
}

static inline uint16_t dec_lerp_rgb_dither(uint32_t a, uint32_t b, float t, float dither)
{
    t = mp_clampf(t, 0.0f, 1.0f);
    float ra = (float)((a >> 16) & 0xFFu);
    float ga = (float)((a >> 8) & 0xFFu);
    float ba = (float)(a & 0xFFu);
    float rb = (float)((b >> 16) & 0xFFu);
    float gb = (float)((b >> 8) & 0xFFu);
    float bb = (float)(b & 0xFFu);
    return dec_pack_rgb_f(ra + (rb - ra) * t, ga + (gb - ga) * t, ba + (bb - ba) * t, dither);
}

/* --- PRNG & Option Mask Helpers --- */
static uint32_t dec_rng(decision_state_t *st)
{
    st->rng = st->rng * 1664525u + 1013904223u;
    return st->rng;
}

static float dec_rng_unit(decision_state_t *st)
{
    return (float)(dec_rng(st) & 0xFFFFFFu) / (float)0x1000000u;
}

static uint8_t popcount32(uint32_t mask)
{
    uint8_t n = 0;
    while (mask) {
        n += (uint8_t)(mask & 1u);
        mask >>= 1u;
    }
    return n;
}

static uint32_t default_mask(uint8_t sc)
{
    return (1u << k_wheel_def_cnt[sc % DEC_SCENARIOS]) - 1u;
}

static const char *wheel_opt_label(const decision_state_t *st, uint8_t ordinal, bool en)
{
    uint8_t sc = st->scenario_index % DEC_SCENARIOS;
    uint32_t mask = st->wheel_masks[sc];
    uint8_t seen = 0;
    for (uint8_t i = 0; i < k_wheel_cat_cnt[sc]; ++i) {
        if ((mask & (1u << i)) == 0u) continue;
        if (seen == ordinal) {
            return (en ? k_wheel_catalog_en : k_wheel_catalog)[sc][i];
        }
        seen++;
    }
    return "";
}

static uint8_t wheel_index_for_rot(float rot, uint8_t count)
{
    if (count == 0u) return 0u;
    float norm = dec_wrapf(rot, 360.0f);
    float step = 360.0f / (float)count;
    int idx = dec_iroundf(-norm / step) % (int)count;
    if (idx < 0) idx += (int)count;
    return (uint8_t)idx;
}

static uint8_t digit_count_i32(int32_t v)
{
    uint32_t a = (v < 0) ? (0u - (uint32_t)v) : (uint32_t)v;
    if (a >= 1000u) return 4u;
    if (a >= 100u) return 3u;
    if (a >= 10u) return 2u;
    return 1u;
}

static uint32_t number_span_u32(const decision_state_t *st)
{
    int64_t span = (int64_t)st->number_max - (int64_t)st->number_min + 1LL;
    if (span < 1LL) return 1u;
    if (span > 0xFFFFFFFFLL) return 0xFFFFFFFFu;
    return (uint32_t)span;
}

static void format_number_idle(decision_state_t *st)
{
    uint8_t dmin = digit_count_i32(st->number_min);
    uint8_t dmax = digit_count_i32(st->number_max);
    uint8_t slots = dmin > dmax ? dmin : dmax;
    if (slots <= 1u) snprintf(st->result, sizeof(st->result), "?");
    else if (slots == 2u) snprintf(st->result, sizeof(st->result), "?  ?");
    else snprintf(st->result, sizeof(st->result), "?  ?  ?");
}

static void sync_scenario(decision_state_t *st, bool en)
{
    st->scenario_index = st->scenario_by_mode[st->mode];
    if (st->mode == DEC_MODE_WHEEL) {
        uint8_t sc = st->scenario_index % DEC_SCENARIOS;
        snprintf(st->title, sizeof(st->title), "%s",
                 en ? k_wheel_titles_en[sc] : k_wheel_titles[sc]);
        uint32_t m = st->wheel_masks[sc];
        if (popcount32(m) < 2u) {
            m = default_mask(sc);
            st->wheel_masks[sc] = m;
        }
        st->wheel_option_count = popcount32(m);
        st->wheel_rotation = 0.0f;
        st->wheel_spinning = false;
        st->wheel_revealed = false;
        st->wheel_selection_index = 0u;
        st->result[0] = '\0';
        snprintf(st->hint, sizeof(st->hint), "%s", en ? "Swipe topic" : "左右滑换题");
    } else if (st->mode == DEC_MODE_COIN) {
        uint8_t sc = st->scenario_index % 5u;
        snprintf(st->title, sizeof(st->title), "%s",
                 en ? k_coin_titles_en[sc] : k_coin_titles[sc]);
        st->coin_phase = DEC_COIN_IDLE;
        st->coin_revealed = false;
        st->coin_elapsed = 0u;
        st->coin_reveal_elapsed = 0u;
        st->coin_heads = true;
        st->coin_start_heads = true;
        st->result[0] = '\0';
        snprintf(st->hint, sizeof(st->hint), "%s", en ? "Tap · Flick · Shake" : "轻触 · 上甩 · 摇一摇");
    } else if (st->mode == DEC_MODE_NUMBER) {
        uint8_t sc = st->scenario_index % 5u;
        snprintf(st->title, sizeof(st->title), "%s",
                 en ? k_num_titles_en[sc] : k_num_titles[sc]);
        st->number_min = k_num_presets[sc][0];
        st->number_max = k_num_presets[sc][1];
        st->number_value = k_num_presets[sc][2];
        st->number_display = st->number_value;
        st->number_rolling = false;
        st->number_revealed = false;
        st->number_roll_elapsed = 0u;
        format_number_idle(st);
        snprintf(st->hint, sizeof(st->hint), "%s", en ? "Tap to draw" : "轻触抽取");
    } else {
        uint8_t sc = st->scenario_index % 5u;
        snprintf(st->title, sizeof(st->title), "%s",
                 en ? k_touch_titles_en[sc] : k_touch_titles[sc]);
        st->touch_phase = DEC_TOUCH_IDLE;
        st->touch_count = 0u;
        st->touch_winner = -1;
        st->touch_pick_elapsed = 0u;
        memset(st->touches, 0, sizeof(st->touches));
        snprintf(st->result, sizeof(st->result), "2+");
        snprintf(st->hint, sizeof(st->hint), "%s", en ? "Tap anywhere" : "每人点按一处");
    }
}

static void dec_activate(mp_ctx_t *ctx, decision_state_t *st)
{
    if (!st || st->editor != DEC_EDITOR_NONE) return;
    bool en = ctx ? ctx->lang_en : false;
    if (st->mode == DEC_MODE_WHEEL) {
        if (st->wheel_spinning || st->wheel_option_count < 2u) return;
        float step = 360.0f / (float)st->wheel_option_count;
        float dir = dec_rng_unit(st) < 0.5f ? -1.0f : 1.0f;
        float extra = 2.75f + dec_rng_unit(st) * 1.75f;
        float rough = st->wheel_rotation + dir * extra * 360.0f;
        st->wheel_spin_from = st->wheel_rotation;
        st->wheel_spin_to = (float)dec_iroundf(rough / step) * step;
        st->wheel_spin_elapsed = 0u;
        st->wheel_spinning = true;
        st->wheel_revealed = false;
        st->result[0] = '\0';
        snprintf(st->hint, sizeof(st->hint), "%s", en ? "Spinning..." : "正在抽选...");
        if (ctx) {
            mp_audio_sfx(ctx->audio, MP_SFX_CLICK);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
        }
    } else if (st->mode == DEC_MODE_COIN) {
        if (st->coin_phase == DEC_COIN_TOSS) return;
        st->coin_start_heads = st->coin_heads;
        st->coin_pending_heads = (dec_rng(st) & 1u) == 0u;
        st->coin_phase = DEC_COIN_TOSS;
        st->coin_revealed = false;
        st->coin_elapsed = 0u;
        st->coin_reveal_elapsed = 0u;
        st->result[0] = '\0';
        snprintf(st->hint, sizeof(st->hint), "%s", en ? "Tossing..." : "正在抛起...");
        if (ctx) {
            mp_audio_sfx(ctx->audio, MP_SFX_COIN);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
        }
    } else if (st->mode == DEC_MODE_NUMBER) {
        if (st->number_rolling) return;
        uint32_t span = number_span_u32(st);
        st->number_pending = (int32_t)((int64_t)st->number_min + (int64_t)(dec_rng(st) % span));
        if (span > 1u && st->number_pending == st->number_value) {
            st->number_pending = (st->number_pending == st->number_max)
                               ? st->number_min : (st->number_pending + 1);
        }
        st->number_rolling = true;
        st->number_revealed = false;
        st->number_roll_elapsed = 0u;
        st->number_display = (int32_t)((int64_t)st->number_min + (int64_t)(dec_rng(st) % span));
        snprintf(st->result, sizeof(st->result), "%ld", (long)st->number_display);
        snprintf(st->hint, sizeof(st->hint), "%s", en ? "Drawing..." : "正在抽取...");
        if (ctx) {
            mp_audio_sfx(ctx->audio, MP_SFX_CLICK);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
        }
    } else if (st->mode == DEC_MODE_TOUCH && st->touch_phase == DEC_TOUCH_RESULT) {
        sync_scenario(st, en);
        if (ctx) {
            mp_audio_sfx(ctx->audio, MP_SFX_SWITCH);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        }
    }
}

static void dec_next_scenario(mp_ctx_t *ctx, decision_state_t *st, int dir)
{
    if (!st || st->editor != DEC_EDITOR_NONE || st->wheel_spinning ||
        st->number_rolling || st->coin_phase == DEC_COIN_TOSS) return;
    int cnt = (st->mode == DEC_MODE_WHEEL) ? (int)DEC_SCENARIOS : 5;
    int nxt = ((int)st->scenario_by_mode[st->mode] + (dir > 0 ? 1 : -1) + cnt) % cnt;
    st->scenario_by_mode[st->mode] = (uint8_t)nxt;
    sync_scenario(st, ctx ? ctx->lang_en : false);
    if (ctx) {
        mp_audio_sfx(ctx->audio, MP_SFX_TAP);
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
    }
}

static void dec_set_mode(mp_ctx_t *ctx, decision_state_t *st, dec_mode_t m)
{
    if (!st || m >= DEC_MODE_COUNT || st->editor != DEC_EDITOR_NONE) return;
    if (st->wheel_spinning || st->number_rolling || st->coin_phase == DEC_COIN_TOSS) return;
    if (st->mode == m) return;
    st->mode = m;
    st->ui_switch_until = ctx ? (ctx->now_ms + 360u) : 0u;
    sync_scenario(st, ctx ? ctx->lang_en : false);
    if (ctx) {
        mp_audio_sfx(ctx->audio, MP_SFX_SWITCH);
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
    }
}

/* --- Shared Vector Chrome Helpers --- */
static void draw_dotted_circle(mp_canvas_t *fb, float cx, float cy, float r,
                               int count, float dot_r, uint16_t col, uint8_t alpha)
{
    if (count <= 0 || alpha == 0u) return;
    float step = DEC_TWO_PI / (float)count;
    for (int i = 0; i < count; ++i) {
        float a = (float)i * step - DEC_PI * 0.5f;
        mp_gfx_fill_circle(fb, cx + mp_cosf(a) * r, cy + mp_sinf(a) * r, dot_r, col, alpha);
    }
}

static void draw_pencil_icon(mp_canvas_t *fb, float cx, float cy, float sz, uint16_t col)
{
    /* Diagonal Tabler pencil matching range-edit.svg in home-exact.png */
    float s = sz / 20.0f;
    /* Barrel */
    mp_gfx_line(fb, cx - 5.2f * s, cy + 5.2f * s, cx + 4.4f * s, cy - 4.4f * s, 2.0f * s, col, 255);
    mp_gfx_line(fb, cx - 1.4f * s, cy + 8.6f * s, cx + 8.0f * s, cy - 0.8f * s, 2.0f * s, col, 255);
    /* Top cap */
    mp_gfx_line(fb, cx + 4.4f * s, cy - 4.4f * s, cx + 8.0f * s, cy - 0.8f * s, 2.0f * s, col, 255);
    /* Collar bar near eraser */
    mp_gfx_line(fb, cx + 2.0f * s, cy - 2.0f * s, cx + 5.6f * s, cy + 1.6f * s, 1.8f * s, col, 255);
    /* Sharp nib at bottom-left */
    mp_gfx_line(fb, cx - 5.2f * s, cy + 5.2f * s, cx - 7.8f * s, cy + 8.8f * s, 1.9f * s, col, 255);
    mp_gfx_line(fb, cx - 1.4f * s, cy + 8.6f * s, cx - 7.8f * s, cy + 8.8f * s, 1.9f * s, col, 255);
}

static void draw_swipe_cue(mp_canvas_t *fb, float cx, float cy, uint16_t col)
{
    /* Horizontal double-arrow swipe cue matching wheel-swipe in home-exact.png */
    mp_gfx_line(fb, cx - 22.0f, cy - 7.0f, cx + 22.0f, cy - 7.0f, 1.6f, col, 220);
    mp_gfx_line(fb, cx - 22.0f, cy - 7.0f, cx - 17.5f, cy - 11.0f, 1.6f, col, 220);
    mp_gfx_line(fb, cx - 22.0f, cy - 7.0f, cx - 17.5f, cy - 3.0f, 1.6f, col, 220);
    mp_gfx_line(fb, cx + 22.0f, cy - 7.0f, cx + 17.5f, cy - 11.0f, 1.6f, col, 220);
    mp_gfx_line(fb, cx + 22.0f, cy - 7.0f, cx + 17.5f, cy - 3.0f, 1.6f, col, 220);
    /* Minimal finger/hand pointer underneath */
    mp_gfx_line(fb, cx, cy - 2.0f, cx, cy + 9.0f, 2.0f, col, 210);
    mp_gfx_arc(fb, cx + 1.0f, cy + 8.0f, 6.0f, 1.6f, 80.0f, 200.0f, col, 200);
    mp_gfx_line(fb, cx + 4.0f, cy + 2.0f, cx + 4.0f, cy + 7.5f, 1.6f, col, 185);
}

static void draw_checkmark(mp_canvas_t *fb, float cx, float cy, float r, uint16_t col)
{
    mp_gfx_line(fb, cx - r * 0.45f, cy + r * 0.05f, cx - r * 0.10f, cy + r * 0.42f, 2.2f, col, 255);
    mp_gfx_line(fb, cx - r * 0.10f, cy + r * 0.42f, cx + r * 0.50f, cy - r * 0.38f, 2.2f, col, 255);
}

static void draw_filled_ellipse_aa(mp_canvas_t *fb, float cx, float cy,
                                   float rx, float ry, uint16_t col, uint8_t alpha)
{
    if (rx <= 0.5f || ry <= 0.5f || alpha == 0u) return;
    int x0 = mp_clampi(mp_ifloorf(cx - rx - 1.5f), fb->clip.x0, fb->clip.x1);
    int y0 = mp_clampi(mp_ifloorf(cy - ry - 1.5f), fb->clip.y0, fb->clip.y1);
    int x1 = mp_clampi(mp_iceilf(cx + rx + 1.5f), fb->clip.x0, fb->clip.x1);
    int y1 = mp_clampi(mp_iceilf(cy + ry + 1.5f), fb->clip.y0, fb->clip.y1);
    if (x0 >= x1 || y0 >= y1) return;

    float inv_rx = 1.0f / rx;
    float inv_ry = 1.0f / ry;
    float edge_scale = dec_minf(rx, ry);

    for (int py = y0; py < y1; ++py) {
        float ny = ((float)py + 0.5f - cy) * inv_ry;
        float ny2 = ny * ny;
        if (ny2 > 1.25f) continue;
        uint16_t *row = fb->pixels + py * fb->width;
        for (int px = x0; px < x1; ++px) {
            float nx = ((float)px + 0.5f - cx) * inv_rx;
            float d2 = nx * nx + ny2;
            if (d2 > 1.25f) continue;
            float r = mp_sqrtf(d2);
            float cov = mp_clampf((1.0f - r) * edge_scale + 0.5f, 0.0f, 1.0f);
            if (cov > 0.01f) {
                uint8_t a = (uint8_t)(cov * (float)alpha);
                row[px] = (a >= 255u) ? col : mp_blend565(row[px], col, a);
            }
        }
    }
    mp_canvas_mark_dirty(fb, x0, y0, x1 - x0, y1 - y0);
}

/* --- Mode 0: Wheel Renderer (SDF AA 8-color rotor + brushed bezel + glossy hub) --- */
static uint32_t sector_rgb(uint8_t count, uint8_t idx)
{
    static const uint32_t k_cols[8] = {
        0xE8362Du, 0xF4651Au, 0xFDA711u, 0x70B348u,
        0x1AA8AAu, 0x2475D1u, 0x6639B5u, 0xC43089u,
    };
    if (count == 2u) return k_cols[idx == 0u ? 0u : 5u];
    if (count == 3u) {
        static const uint8_t m3[3] = {0u, 2u, 5u};
        return k_cols[m3[idx % 3u]];
    }
    return k_cols[idx % 8u];
}

static inline float dec_fast_atan2f(float y, float x)
{
    if (x == 0.0f && y == 0.0f) return 0.0f;
    float ax = x < 0.0f ? -x : x;
    float ay = y < 0.0f ? -y : y;
    float mn = ax < ay ? ax : ay;
    float mx = ax > ay ? ax : ay;
    float a = mn / mx;
    float s = a * a;
    float r = ((-0.0464964749f * s + 0.15931422f) * s - 0.327622764f) * s * a + a;
    if (ay > ax) r = 1.57079633f - r;
    if (x < 0.0f) r = DEC_PI - r;
    if (y < 0.0f) r = -r;
    return r;
}

static void render_wheel_rotor(mp_canvas_t *fb, const decision_state_t *st, int cx, int cy, bool en)
{
    const float r_bezel_out = 141.0f;
    const float r_out = 127.0f;
    const float r_hub = 47.0f;
    const float angle_off = st->wheel_rotation * DEC_DEG2RAD;
    const uint8_t count = st->wheel_option_count >= 2u ? st->wheel_option_count : 2u;
    const float step = DEC_TWO_PI / (float)count;
    const float inv_step = 1.0f / step;
    const float angle_base = dec_wrapf(DEC_PI * 0.5f + step * 0.5f - angle_off, DEC_TWO_PI);
    const bool revealed = st->wheel_revealed && !st->wheel_spinning;

    float sec_r[8], sec_g[8], sec_b[8];
    for (uint8_t i = 0u; i < count && i < 8u; ++i) {
        uint32_t rgb = sector_rgb(count, i);
        sec_r[i] = (float)((rgb >> 16) & 0xFFu);
        sec_g[i] = (float)((rgb >> 8) & 0xFFu);
        sec_b[i] = (float)(rgb & 0xFFu);
    }

    /* Single-pass per-pixel SDF anti-aliased metallic bezel + 8-color rotor */
    int x0 = mp_clampi(cx - 143, fb->clip.x0, fb->clip.x1);
    int y0 = mp_clampi(cy - 143, fb->clip.y0, fb->clip.y1);
    int x1 = mp_clampi(cx + 144, fb->clip.x0, fb->clip.x1);
    int y1 = mp_clampi(cy + 144, fb->clip.y0, fb->clip.y1);

    const float r_max2 = (r_bezel_out + 1.2f) * (r_bezel_out + 1.2f);
    const float r_min2 = (r_hub - 2.0f) * (r_hub - 2.0f);
    const float inv_bezel_out = 1.0f / r_bezel_out;
    const float inv_2_7 = 1.0f / 2.7f;
    const float inv_1_15 = 1.0f / 1.15f;
    const float inv_1_2 = 1.0f / 1.2f;
    const float inv_ring = 1.0f / (r_out - r_hub);
    const float inv_out_dir = 0.06f / r_out;
    const uint16_t groove = mp_rgb565_rgb(0x06, 0x07, 0x09);
    const float fcx = (float)cx;
    const float fcy = (float)cy;

    for (int py = y0; py < y1; ++py) {
        float dy = (float)py + 0.5f - fcy;
        float dy2 = dy * dy;
        if (dy2 > r_max2) continue;
        float half_out = mp_sqrtf(r_max2 - dy2);
        int rx0 = mp_clampi(mp_ifloorf(fcx - half_out) - 1, x0, x1);
        int rx1 = mp_clampi(mp_iceilf(fcx + half_out) + 1, rx0, x1);
        int hx0 = rx1, hx1 = rx1;
        if (dy2 < r_min2) {
            float half_in = mp_sqrtf(r_min2 - dy2);
            hx0 = mp_clampi(mp_iceilf(fcx - half_in) + 1, rx0, rx1);
            hx1 = mp_clampi(mp_ifloorf(fcx + half_in) - 1, hx0, rx1);
        }
        uint16_t *row = fb->pixels + py * fb->width;
        const float dith_row[2] = {dec_bayer2x2(0, py), dec_bayer2x2(1, py)};
        const float dy_bez = -dy * 0.72f;
        const float dy_hi = -dy * 0.45f;

        for (int px = rx0; px < rx1; ++px) {
            if (px == hx0) { px = hx1 - 1; continue; }
            float dx = (float)px + 0.5f - fcx;
            float r2 = dx * dx + dy2;
            if (r2 > r_max2 || r2 < r_min2) continue;
            float r = mp_sqrtf(r2);
            float dith = dith_row[px & 1];

            if (r >= r_out - 0.5f) {
                /* Sleek brushed dark metal bezel ring with AA outer & inner transitions */
                float cov_out = mp_clampf(r_bezel_out + 0.5f - r, 0.0f, 1.0f);
                if (cov_out <= 0.01f) continue;

                float ndotl = (-dx * 0.55f + dy_bez) * inv_bezel_out;
                /* Subtle machined bevel at outer perimeter + recessed channel */
                float rim_hi = mp_clampf(1.0f - dec_fabsf(r - (r_bezel_out - 1.1f)) * 0.85f, 0.0f, 1.0f);
                float base_l = 16.0f + ndotl * 10.0f + rim_hi * (22.0f + ndotl * 16.0f);
                /* Darken recess immediately adjacent to colored rotor */
                if (r < r_out + 2.2f) {
                    float t_rec = mp_clampf((r - (r_out - 0.5f)) * inv_2_7, 0.0f, 1.0f);
                    base_l *= t_rec;
                }
                uint16_t bez = dec_pack_rgb_f(base_l * 0.96f, base_l * 0.99f, base_l * 1.08f, dith);
                if (r < r_out + 0.8f) {
                    row[px] = bez;
                } else {
                    row[px] = (cov_out >= 0.99f) ? bez : mp_blend565(row[px], bez, (uint8_t)(cov_out * 255.0f));
                }
                continue;
            }

            /* Inside colored rotor annulus [r_hub .. r_out] (no per-pixel fmodf) */
            float norm = dec_fast_atan2f(dy, dx) + angle_base;
            if (norm < 0.0f) norm += DEC_TWO_PI;
            if (norm >= DEC_TWO_PI) norm -= DEC_TWO_PI;
            uint8_t sec = (uint8_t)(norm * inv_step);
            if (sec >= count) sec = (uint8_t)(count - 1u);

            float within = norm - (float)sec * step;
            float d_edge = within < (step - within) ? within : (step - within);
            float edge_px = d_edge * r;

            /* Subpixel AA radial spoke divider + inner/outer dark groove */
            float cov_spoke = mp_clampf((edge_px - 1.05f) * inv_1_15, 0.0f, 1.0f);
            float cov_r_out = mp_clampf((r_out - 1.4f - r) * inv_1_2, 0.0f, 1.0f);
            float cov_r_in  = mp_clampf((r - (r_hub + 1.2f)) * inv_1_2, 0.0f, 1.0f);
            float cov_wedge = cov_spoke * cov_r_out * cov_r_in;

            float cr = sec_r[sec & 7u];
            float cg = sec_g[sec & 7u];
            float cb = sec_b[sec & 7u];

            /* Subtle enamel depth gradient: luminous mid-annulus, gentle edge vignette */
            float rn = (r - r_hub) * inv_ring; /* 0..1 */
            float rn2 = 2.0f * rn - 1.0f;
            float vig = 0.90f + 0.14f * (1.0f - rn2 * rn2);
            float dir_hi = (-dx * 0.35f + dy_hi) * inv_out_dir;
            float shade = vig + dir_hi;

            if (revealed) {
                if (sec != st->wheel_selection_index) {
                    shade *= 0.38f;
                } else {
                    /* Winning sector crisp white inner highlight frame */
                    float win_outer = dec_fabsf(r - (r_out - 3.6f));
                    float win_inner = dec_fabsf(r - (r_hub + 3.6f));
                    float win_side  = dec_fabsf(edge_px - 3.4f);
                    bool in_win_span = (r <= r_out - 2.6f && r >= r_hub + 2.6f && edge_px >= 2.4f);
                    float d_hl = dec_minf(win_side, dec_minf(win_outer, win_inner));
                    if (in_win_span && d_hl < 1.35f) {
                        float hl = mp_clampf(1.35f - d_hl, 0.0f, 1.0f) * 0.82f;
                        cr = dec_lerpf(cr * shade, 255.0f, hl);
                        cg = dec_lerpf(cg * shade, 255.0f, hl);
                        cb = dec_lerpf(cb * shade, 255.0f, hl);
                        shade = 1.0f;
                    } else {
                        shade *= 1.06f;
                    }
                }
            }

            uint16_t wcol = dec_pack_rgb_f(cr * shade, cg * shade, cb * shade, dith);
            if (cov_wedge >= 0.99f) {
                row[px] = wcol;
            } else if (cov_wedge <= 0.01f) {
                row[px] = groove;
            } else {
                row[px] = mp_blend565(groove, wcol, (uint8_t)(cov_wedge * 255.0f));
            }
        }
    }
    mp_canvas_mark_dirty(fb, x0, y0, x1 - x0, y1 - y0);

    /* 24 crisp AA Nothing-style perimeter index dots on the dark bezel */
    for (int i = 0; i < 24; ++i) {
        if (i == 0) continue; /* 12-o'clock occupied by crimson pointer */
        float a = (float)i * (DEC_TWO_PI / 24.0f) - DEC_PI * 0.5f;
        float px = fcx + mp_cosf(a) * 134.0f;
        float py = fcy + mp_sinf(a) * 134.0f;
        bool cardinal = (i % 6 == 0);
        mp_gfx_fill_circle(fb, px, py, cardinal ? 2.4f : 1.35f,
                           cardinal ? DEC_C_FG : mp_rgb565_rgb(0x88, 0x8A, 0x92),
                           cardinal ? 250 : 215);
    }

    /* Counter-rotated crisp wedge labels */
    float lbl_r = (count <= 3u) ? 84.0f : ((count <= 5u) ? 88.0f : 91.0f);
    float deg_step = 360.0f / (float)count;
    for (uint8_t i = 0; i < count; ++i) {
        const char *opt = wheel_opt_label(st, i, en);
        bool is_win = revealed && (i == st->wheel_selection_index);
        float a = (-90.0f + (float)i * deg_step + st->wheel_rotation) * DEC_DEG2RAD;
        float r_use = is_win ? (lbl_r + 3.0f) : lbl_r;
        int lx = dec_iroundf(fcx + mp_cosf(a) * r_use);
        int ly = dec_iroundf(fcy + mp_sinf(a) * r_use);

        bool is_letter = (opt[0] >= 'A' && opt[0] <= 'D' && opt[1] == '\0');
        mp_font_id_t fid = MP_FONT_SM;
        if (is_letter) {
            fid = MP_FONT_LG;
        } else if (count <= 4u && mp_font_measure(MP_FONT_BODY, opt) <= 78) {
            fid = MP_FONT_BODY;
        }
        int lh = mp_font_line_height(fid);
        uint8_t la = (!revealed || is_win) ? 255u : 115u;
        uint8_t sa = (!revealed || is_win) ? 185u : 80u;
        bool dark_ink = (0.299f * sec_r[i & 7u] + 0.587f * sec_g[i & 7u] + 0.114f * sec_b[i & 7u]) > 158.0f &&
                        (!revealed || is_win);
        uint16_t ink = dark_ink ? mp_rgb565_rgb(0x14, 0x15, 0x18) : DEC_C_FG;
        if (!dark_ink) {
            mp_font_draw_aligned(fb, fid, lx - 44, ly - lh / 2 + 1, 88, MP_ALIGN_CENTER, opt, DEC_C_BG, sa);
        }
        mp_font_draw_aligned(fb, fid, lx - 44, ly - lh / 2, 88, MP_ALIGN_CENTER, opt, ink, la);
    }

    /* 12-o'clock crimson pointer + subtle drop shadow */
    float py_top = fcy - 147.0f;
    float py_tip = fcy - 117.0f;
    mp_gfx_fill_circle(fb, fcx, fcy - 129.0f, 8.5f, DEC_C_BG, 165);
    mp_gfx_fill_tri(fb, fcx, py_tip + 2.0f, fcx - 7.5f, fcy - 134.0f, fcx + 7.5f, fcy - 134.0f, DEC_C_BG, 165);
    mp_gfx_fill_round_rect(fb, cx - 4, (int)py_top, 8, 16, 4, DEC_C_ACCENT);
    mp_gfx_fill_tri(fb, fcx, py_tip, fcx - 6.5f, fcy - 134.0f, fcx + 6.5f, fcy - 134.0f, DEC_C_ACCENT, 255);
    /* Smooth AA slopes on pointer triangle */
    mp_gfx_line(fb, fcx - 6.0f, fcy - 134.0f, fcx, py_tip, 1.5f, DEC_C_ACCENT, 255);
    mp_gfx_line(fb, fcx + 6.0f, fcy - 134.0f, fcx, py_tip, 1.5f, DEC_C_ACCENT, 255);
    mp_gfx_fill_circle(fb, fcx, fcy - 141.0f, 1.5f, mp_rgb565_rgb(0xFF, 0xA8, 0xA2), 190);

    /* Center hub: idle glossy crimson `开始` | spinning progress | settled result medallion */
    if (revealed && st->result[0]) {
        float hr = (count <= 3u) ? 44.0f : 52.0f;
        mp_gfx_fill_circle(fb, fcx, fcy, hr + 5.0f, DEC_C_BG, 245);
        mp_gfx_fill_circle(fb, fcx, fcy, hr, DEC_C_RAISED, 255);
        mp_gfx_stroke_circle(fb, fcx, fcy, hr, 2.2f, DEC_C_ACCENT, 255);
        mp_gfx_stroke_circle(fb, fcx, fcy, hr - 4.0f, 1.0f, mp_rgb565_rgb(0x2A, 0x2C, 0x32), 160);

        int max_w = (int)(hr * 1.80f);
        mp_font_draw_aligned(fb, MP_FONT_SM, cx - max_w / 2, cy - (count <= 3u ? 26 : 30),
                             max_w, MP_ALIGN_CENTER, en ? "PICKED" : "抽中了", DEC_C_SECONDARY, 255);
        mp_font_id_t rf = (mp_font_measure(MP_FONT_LG, st->result) <= max_w - 6 && count > 3u)
                        ? MP_FONT_LG
                        : mp_ui_label_font(st->result, max_w - 4);
        int rlh = mp_font_line_height(rf);
        mp_font_draw_aligned(fb, rf, cx - max_w / 2, cy + 8 - rlh / 2,
                             max_w, MP_ALIGN_CENTER, st->result, DEC_C_FG, 255);
    } else if (st->wheel_spinning) {
        mp_gfx_fill_circle(fb, fcx, fcy, 46.5f, DEC_C_BG, 255);
        mp_gfx_fill_circle(fb, fcx, fcy, 40.5f, DEC_C_ACCENT, 255);
        mp_gfx_stroke_circle(fb, fcx, fcy, 40.5f, 2.0f, DEC_C_FG, 240);
        float spin_a = dec_wrapf((float)st->anim_ms * 0.45f, 360.0f);
        mp_gfx_arc(fb, fcx, fcy, 34.5f, 2.2f, spin_a, 110.0f, DEC_C_FG, 210);
        int lh = mp_font_line_height(MP_FONT_SM);
        mp_font_draw_aligned(fb, MP_FONT_SM, cx - 36, cy - lh / 2, 72, MP_ALIGN_CENTER,
                             en ? "SPINNING" : "抽选中", DEC_C_FG, 255);
    } else {
        /* Glossy crimson `开始` hub with Nothing dotted inner ring (home-exact.png) */
        mp_gfx_fill_circle(fb, fcx, fcy, 46.5f, DEC_C_BG, 255);
        int hx0 = mp_clampi(cx - 44, fb->clip.x0, fb->clip.x1);
        int hy0 = mp_clampi(cy - 44, fb->clip.y0, fb->clip.y1);
        int hx1 = mp_clampi(cx + 45, fb->clip.x0, fb->clip.x1);
        int hy1 = mp_clampi(cy + 45, fb->clip.y0, fb->clip.y1);
        const float hr = 42.5f;
        for (int py = hy0; py < hy1; ++py) {
            float dy = (float)py + 0.5f - fcy;
            uint16_t *row = fb->pixels + py * fb->width;
            for (int px = hx0; px < hx1; ++px) {
                float dx = (float)px + 0.5f - fcx;
                float r2 = dx * dx + dy * dy;
                if (r2 > (hr + 1.0f) * (hr + 1.0f)) continue;
                float r = mp_sqrtf(r2);
                float cov = mp_clampf(hr + 0.5f - r, 0.0f, 1.0f);
                if (cov <= 0.01f) continue;
                /* Soft glossy top-left sheen */
                float gdx = (dx + 12.0f) / hr;
                float gdy = (dy + 14.0f) / hr;
                float gloss = mp_clampf(1.0f - mp_sqrtf(gdx * gdx + gdy * gdy) * 0.72f, 0.0f, 1.0f);
                float rim_dark = mp_clampf((r / hr - 0.72f) / 0.28f, 0.0f, 1.0f);
                float cr = 212.0f + gloss * 40.0f - rim_dark * 26.0f;
                float cg = 34.0f  + gloss * 36.0f - rim_dark * 12.0f;
                float cb = 28.0f  + gloss * 28.0f - rim_dark * 10.0f;
                uint16_t hc = dec_pack_rgb_f(cr, cg, cb, dec_bayer2x2(px, py));
                row[px] = (cov >= 0.99f) ? hc : mp_blend565(row[px], hc, (uint8_t)(cov * 255.0f));
            }
        }
        mp_canvas_mark_dirty(fb, hx0, hy0, hx1 - hx0, hy1 - hy0);
        draw_dotted_circle(fb, fcx, fcy, 36.5f, 36, 1.05f, mp_rgb565_rgb(0xFF, 0xD8, 0xD6), 190);
        int lh = mp_font_line_height(MP_FONT_BODY);
        const char *go_lbl = en ? "SPIN" : "开始";
        mp_font_draw_aligned(fb, MP_FONT_BODY, cx - 36, cy - lh / 2 + 1, 72, MP_ALIGN_CENTER, go_lbl, DEC_C_BG, 95);
        mp_font_draw_aligned(fb, MP_FONT_BODY, cx - 36, cy - lh / 2, 72, MP_ALIGN_CENTER, go_lbl, DEC_C_FG, 255);
    }
}

/* --- Mode 1: Champagne-Gold 3D Sun / Moon Coin Renderer (coin-exact-top.png) --- */
static void coin_toss_kinematics(float t, bool same_side, float *out_lift_y,
                                 float *out_angle_deg, float *out_scale)
{
    /* Mirrors decision.css @keyframes decision-coin-toss (press -> rise -> apex -> bounce) */
    float total_deg = same_side ? 1080.0f : 900.0f;
    float lift = 0.0f;
    float ang = 0.0f;
    float sc = 1.0f;

    if (t < 0.08f) {
        float u = t / 0.08f;
        lift = 4.0f * u;
        ang = 22.0f * u;
        sc = 1.0f + 0.015f * u;
    } else if (t < 0.40f) {
        float u = (t - 0.08f) / 0.32f;
        float e = 1.0f - (1.0f - u) * (1.0f - u);
        lift = 4.0f - 38.0f * e;
        ang = dec_lerpf(22.0f, total_deg * 0.52f, u);
        sc = dec_lerpf(1.015f, 0.92f, e);
    } else if (t < 0.78f) {
        float u = (t - 0.40f) / 0.38f;
        float e = u * u;
        lift = -34.0f + 36.0f * e;
        ang = dec_lerpf(total_deg * 0.52f, total_deg, u);
        sc = dec_lerpf(0.92f, 1.02f, e);
    } else if (t < 0.91f) {
        float u = (t - 0.78f) / 0.13f;
        lift = 2.0f - 10.0f * mp_sinf(u * DEC_PI);
        ang = total_deg + mp_sinf(u * DEC_PI) * 14.0f;
        sc = 1.0f + 0.015f * mp_cosf(u * DEC_PI);
    } else {
        float u = (t - 0.91f) / 0.09f;
        lift = -3.0f * mp_sinf(u * DEC_PI);
        ang = total_deg - mp_sinf(u * DEC_PI) * 5.0f;
        sc = 1.0f;
    }
    *out_lift_y = lift;
    *out_angle_deg = ang;
    *out_scale = sc;
}

static void render_coin_3d(mp_canvas_t *fb, const decision_state_t *st, int cx, int cy)
{
    float lift_y = 0.0f;
    float flip_deg = 0.0f;
    float sc = 1.0f;
    bool show_heads = st->coin_heads;

    if (st->coin_phase == DEC_COIN_TOSS) {
        float t = mp_clampf((float)st->coin_elapsed / (float)DEC_COIN_TOSS_MS, 0.0f, 1.0f);
        bool same_side = (st->coin_pending_heads == st->coin_start_heads);
        coin_toss_kinematics(t, same_side, &lift_y, &flip_deg, &sc);
        float c = mp_cosf(flip_deg * DEC_DEG2RAD);
        show_heads = (c >= 0.0f) ? st->coin_start_heads : !st->coin_start_heads;
    } else if (st->coin_phase == DEC_COIN_REVEAL) {
        float p = mp_clampf((float)st->coin_reveal_elapsed / (float)DEC_COIN_REVEAL_MS, 0.0f, 1.0f);
        sc = 0.96f + 0.055f * mp_sinf(p * DEC_PI * 0.72f) + 0.04f * p;
        if (p > 0.7f) sc = dec_lerpf(1.015f, 1.0f, (p - 0.7f) / 0.3f);
    }

    float cos_a = mp_cosf(flip_deg * DEC_DEG2RAD);
    float sin_a = mp_sinf(flip_deg * DEC_DEG2RAD);
    float scale_y = dec_fabsf(cos_a);
    float fcx = (float)cx;
    float fcy = (float)cy + lift_y;
    float rx = 108.0f * sc;
    float ry = rx * dec_maxf(scale_y, 0.045f);

    /* Soft elliptical ground shadow + warm champagne rim reflection */
    float sh_factor = mp_clampf(1.0f + lift_y * 0.011f, 0.56f, 1.08f);
    float sh_rx = 84.0f * sh_factor;
    float sh_ry = 8.0f * sh_factor;
    uint8_t sh_a = (uint8_t)mp_clampi((int)(120.0f * sh_factor), 32, 145);
    draw_filled_ellipse_aa(fb, fcx, (float)(cy + 120), sh_rx + 10.0f, sh_ry + 3.0f,
                           mp_rgb565_rgb(0x16, 0x10, 0x08), (uint8_t)(sh_a / 2u));
    draw_filled_ellipse_aa(fb, fcx, (float)(cy + 120), sh_rx, sh_ry,
                           mp_rgb565_rgb(0x28, 0x1D, 0x0E), sh_a);
    /* Subtle golden ground reflection hairline (matches coin-exact-top.png) */
    mp_gfx_hline(fb, (int)(fcx - sh_rx * 0.75f), cy + 120, (int)(sh_rx * 1.5f),
                 mp_rgb565_rgb(0x5A, 0x42, 0x1E), (uint8_t)(sh_a * 2u / 3u));

    /* 3D extruded metallic reeded sidewall when tilted during horizontal-axis flip */
    float edge_off = sin_a * 13.0f * sc;
    if (dec_fabsf(edge_off) > 0.8f) {
        int steps = mp_clampi((int)dec_fabsf(edge_off) + 1, 2, 14);
        for (int s = steps; s >= 1; --s) {
            float frac = (float)s / (float)steps;
            float ey = fcy + edge_off * frac;
            uint32_t side_rgb = show_heads
                ? ((s & 1) ? 0xA87236u : 0x7A4C1Eu)
                : ((s & 1) ? 0x848A94u : 0x5C606Au);
            draw_filled_ellipse_aa(fb, fcx, ey, rx, ry, mp_rgb565(side_rgb), 255);
        }
    }

    /* Per-pixel metallic champagne-gold / moon-silver coin face shader */
    int x0 = mp_clampi(mp_ifloorf(fcx - rx - 1.5f), fb->clip.x0, fb->clip.x1);
    int y0 = mp_clampi(mp_ifloorf(fcy - ry - 1.5f), fb->clip.y0, fb->clip.y1);
    int x1 = mp_clampi(mp_iceilf(fcx + rx + 1.5f), fb->clip.x0, fb->clip.x1);
    int y1 = mp_clampi(mp_iceilf(fcy + ry + 1.5f), fb->clip.y0, fb->clip.y1);
    if (x0 >= x1 || y0 >= y1) return;

    const float inv_rx = 1.0f / rx;
    const float inv_ry = 1.0f / ry;
    const float edge_px_scale = dec_minf(rx, ry);
    /* Heads = rose-champagne gold; Tails = brushed warm moon-silver gold */
    const uint32_t col_shadow = show_heads ? 0x623612u : 0x40444Eu;
    const uint32_t col_mid    = show_heads ? 0xDC9F5Eu : 0xC2C5CCu;
    const uint32_t col_hi     = show_heads ? 0xFFEBC2u : 0xF6F8FCu;

    for (int py = y0; py < y1; ++py) {
        float ny = ((float)py + 0.5f - fcy) * inv_ry;
        float ny2 = ny * ny;
        if (ny2 > 1.12f) continue;
        uint16_t *row = fb->pixels + py * fb->width;
        float sy_face = ny; /* Both faces remain upright on X-axis flip */

        for (int px = x0; px < x1; ++px) {
            float nx = ((float)px + 0.5f - fcx) * inv_rx;
            float r2 = nx * nx + ny2;
            if (r2 > 1.12f) continue;
            float r = mp_sqrtf(r2);
            float cov = mp_clampf((1.0f - r) * edge_px_scale + 0.5f, 0.0f, 1.0f);
            if (cov <= 0.01f) continue;

            float dith = dec_bayer2x2(px, py);
            /* Directional studio lighting from upper-left */
            float ndotl = -nx * 0.56f - ny * 0.72f;
            float light = 0.52f + ndotl * 0.22f;

            /* Subtle hammered satin micro-texture on the flat coin field */
            uint32_t h = ((uint32_t)px * 73856093u) ^ ((uint32_t)py * 19349663u);
            float grain = ((float)(h & 31u) * (1.0f / 31.0f) - 0.5f) * 0.055f;

            bool is_gem = false;
            uint16_t gem_col = 0u;

            if (r >= 0.945f) {
                /* Milled / reeded outer rim */
                float ang = mp_atan2f(sy_face, nx);
                float reed = mp_sinf(ang * 72.0f);
                light = 0.56f + ndotl * 0.30f + reed * 0.16f;
            } else if (r >= 0.892f) {
                /* Recessed machined inner bezel bevel */
                float t_bevel = (r - 0.892f) / 0.053f;
                float ridge = mp_sinf(t_bevel * DEC_PI);
                light = 0.44f + ndotl * 0.36f + ridge * 0.22f;
                if (t_bevel < 0.25f) light -= 0.18f * (1.0f - ndotl * 0.6f);
            } else {
                /* Field interior */
                float rad_glow = mp_clampf(1.0f - ((nx + 0.25f) * (nx + 0.25f) + (ny + 0.30f) * (ny + 0.30f)) * 0.65f, 0.0f, 1.0f);
                light = 0.46f + ndotl * 0.20f + rad_glow * 0.18f + grain;

                if (scale_y > 0.18f) {
                    /* 12-o'clock Crimson Ruby Gem (present on both faces) */
                    float rdx = nx;
                    float rdy = sy_face + 0.825f;
                    float rd = mp_sqrtf(rdx * rdx + rdy * rdy);
                    if (rd < 0.088f) {
                        if (rd < 0.064f) {
                            /* Glossy crimson ruby dome */
                            float gnx = rdx / 0.064f;
                            float gny = rdy / 0.064f;
                            float spec = mp_clampf(1.0f - mp_sqrtf((gnx + 0.38f) * (gnx + 0.38f) + (gny + 0.40f) * (gny + 0.40f)) * 1.45f, 0.0f, 1.0f);
                            float rr = 148.0f + (-gnx * 0.4f - gny * 0.6f) * 65.0f + spec * 115.0f;
                            float rg = 18.0f  + spec * 185.0f;
                            float rb = 16.0f  + spec * 175.0f;
                            gem_col = dec_pack_rgb_f(rr, rg, rb, dith);
                            is_gem = true;
                        } else {
                            /* Gold ruby bezel socket */
                            float bnd = (-rdx * 0.6f - rdy * 0.7f) / 0.088f;
                            light = 0.38f + bnd * 0.34f;
                        }
                    } else if (show_heads) {
                        /* HEADS: Sculpted 8 faceted primary rays + 8 delicate secondary rays + sun dome + obsidian pearl */
                        float ang = dec_wrapf(mp_atan2f(sy_face, nx) + DEC_PI * 0.5f, DEC_TWO_PI);

                        /* 8 dramatic faceted primary sun rays */
                        const float s8 = DEC_TWO_PI / 8.0f;
                        float in8 = dec_wrapf(ang + s8 * 0.5f, s8) - s8 * 0.5f;
                        float abs8 = dec_fabsf(in8);
                        float ray_tip = (ang < 0.35f || ang > DEC_TWO_PI - 0.35f) ? 0.745f : 0.825f;
                        if (r >= 0.27f && r <= ray_tip) {
                            float u = (r - 0.27f) / (ray_tip - 0.27f);
                            float hw = (1.0f - u) * 0.165f + 0.008f;
                            if (abs8 < hw) {
                                float edge_aa = mp_clampf((hw - abs8) * r * 68.0f, 0.0f, 1.0f);
                                float facet = (in8 < 0.0f) ? 0.28f : -0.22f;
                                /* Ridge specular along spine of each ray */
                                float ridge = mp_clampf(1.0f - (abs8 / hw) * 2.2f, 0.0f, 1.0f) * 0.14f;
                                light = dec_lerpf(light, 0.54f + ndotl * 0.20f + facet + ridge, edge_aa);
                            } else if (in8 > 0.0f && in8 < hw + 0.045f) {
                                /* Subtle cast shadow to lower-right of each ray */
                                float sh_t = 1.0f - (in8 - hw) / 0.045f;
                                light -= 0.14f * sh_t;
                            }
                        }

                        /* 8 subtle interleaved secondary sun rays (16 total!) */
                        float in8b = dec_wrapf(ang, s8) - s8 * 0.5f;
                        float abs8b = dec_fabsf(in8b);
                        if (r >= 0.33f && r <= 0.62f) {
                            float u = (r - 0.33f) / 0.29f;
                            float hw = (1.0f - u) * 0.042f + 0.004f;
                            if (abs8b < hw) {
                                float ea = mp_clampf((hw - abs8b) * r * 68.0f, 0.0f, 1.0f);
                                float f2 = (in8b < 0.0f) ? 0.12f : -0.10f;
                                light = dec_lerpf(light, light + f2, ea * 0.75f);
                            }
                        }

                        /* Raised central sun medallion dome */
                        if (r < 0.365f) {
                            if (r < 0.325f) {
                                float dnx = nx / 0.325f;
                                float dny = sy_face / 0.325f;
                                float dr2 = dnx * dnx + dny * dny;
                                float dome_z = mp_sqrtf(dec_maxf(0.0f, 1.0f - dr2 * 0.78f));
                                float dome_l = (-dnx * 0.45f - dny * 0.55f + dome_z * 0.72f);
                                float rim_t = mp_clampf((0.325f - r) * 48.0f, 0.0f, 1.0f);
                                light = dec_lerpf(0.24f, 0.28f + dome_l * 0.56f, rim_t);
                            } else {
                                /* Recessed dark shadow groove around sun disc */
                                float gr = (r - 0.325f) / 0.040f;
                                light = dec_lerpf(0.20f, light, gr);
                            }
                        }

                        /* Lower-right Black Obsidian Pearl (~4:30 o'clock, matching coin-exact-top.png) */
                        float pdx = nx - 0.365f;
                        float pdy = sy_face - 0.395f;
                        float pd = mp_sqrtf(pdx * pdx + pdy * pdy);
                        if (pd < 0.118f) {
                            if (pd < 0.092f) {
                                float pnx = pdx / 0.092f;
                                float pny = pdy / 0.092f;
                                float spec1 = mp_clampf(1.0f - mp_sqrtf((pnx + 0.38f) * (pnx + 0.38f) + (pny + 0.42f) * (pny + 0.42f)) * 1.55f, 0.0f, 1.0f);
                                float rim_ref = mp_clampf((pd / 0.092f - 0.72f) / 0.28f, 0.0f, 1.0f) * mp_clampf(pnx * 0.5f + pny * 0.5f + 0.3f, 0.0f, 1.0f);
                                float pr = 10.0f + spec1 * 235.0f + rim_ref * 62.0f;
                                float pg = 11.0f + spec1 * 235.0f + rim_ref * 50.0f;
                                float pb = 14.0f + spec1 * 240.0f + rim_ref * 36.0f;
                                gem_col = dec_pack_rgb_f(pr, pg, pb, dith);
                                is_gem = true;
                            } else {
                                /* Raised champagne-gold bezel collar around pearl */
                                float pnd = (-pdx * 0.6f - pdy * 0.7f) / 0.118f;
                                light = 0.52f + pnd * 0.36f;
                            }
                        }
                    } else {
                        /* TAILS: Sculpted 3D crescent moon + 4 diamond star sparkles */
                        float d_outer = mp_sqrtf((nx + 0.04f) * (nx + 0.04f) + (sy_face - 0.02f) * (sy_face - 0.02f)) - 0.46f;
                        float d_cut   = 0.40f - mp_sqrtf((nx - 0.18f) * (nx - 0.18f) + (sy_face + 0.08f) * (sy_face + 0.08f));
                        float d_moon  = dec_maxf(d_outer, d_cut);
                        if (d_moon < 0.028f) {
                            if (d_moon < 0.0f) {
                                float mcov = mp_clampf(-d_moon * 46.0f, 0.0f, 1.0f);
                                float ml = 0.74f + (-nx * 0.42f - sy_face * 0.52f) * 0.26f;
                                light = dec_lerpf(0.28f, ml, mcov);
                            } else {
                                float sh_m = 1.0f - d_moon / 0.028f;
                                light -= 0.18f * sh_m;
                            }
                        }
                        /* 4 crisp 4-point star sparkles on moon sky */
                        static const float k_stars[4][3] = {
                            { 0.30f, -0.26f, 0.095f},
                            { 0.46f,  0.04f, 0.072f},
                            { 0.22f,  0.34f, 0.068f},
                            {-0.38f, -0.44f, 0.056f},
                        };
                        for (int s = 0; s < 4; ++s) {
                            float sdx = dec_fabsf(nx - k_stars[s][0]);
                            float sdy = dec_fabsf(sy_face - k_stars[s][1]);
                            float sz = k_stars[s][2];
                            if (sdx < sz && sdy < sz) {
                                float star_d = (sdx + sdy) * 0.65f + mp_sqrtf(sdx * sdy) * 1.45f;
                                if (star_d < sz * 0.75f) {
                                    float st_cov = mp_clampf((sz * 0.75f - star_d) * 45.0f, 0.0f, 1.0f);
                                    light = dec_lerpf(light, 0.96f, st_cov);
                                }
                            }
                        }
                    }
                }
            }

            uint16_t px_col;
            if (is_gem) {
                px_col = gem_col;
            } else {
                light = mp_clampf(light, 0.0f, 1.0f);
                if (light < 0.5f) {
                    px_col = dec_lerp_rgb_dither(col_shadow, col_mid, light * 2.0f, dith);
                } else {
                    px_col = dec_lerp_rgb_dither(col_mid, col_hi, (light - 0.5f) * 2.0f, dith);
                }
            }
            row[px] = (cov >= 0.99f) ? px_col : mp_blend565(row[px], px_col, (uint8_t)(cov * 255.0f));
        }
    }
    mp_canvas_mark_dirty(fb, x0, y0, x1 - x0, y1 - y0);

    /* Heads-only reveal celebration: "+1" badge + 6 outward-scattering mini gold coins */
    if (st->coin_phase == DEC_COIN_REVEAL && st->coin_heads) {
        float p = mp_clampf((float)st->coin_reveal_elapsed / (float)DEC_COIN_REVEAL_MS, 0.0f, 1.0f);
        float ease = 1.0f - (1.0f - p) * (1.0f - p);
        uint8_t pa = (uint8_t)(mp_sinf(p * DEC_PI) * 235.0f);
        static const float k_parts[6][2] = {
            {-132.0f,  74.0f}, {-102.0f,  38.0f}, {-96.0f, 82.0f},
            { 146.0f, -68.0f}, { 128.0f, -32.0f}, {136.0f, -4.0f},
        };
        for (int i = 0; i < 6; ++i) {
            float mx = fcx + k_parts[i][0] * ease;
            float my = (float)cy + k_parts[i][1] * ease;
            float mr = (i % 2 == 0) ? 7.5f : 9.0f;
            mp_gfx_fill_circle(fb, mx, my, mr, mp_rgb565(0xE8B878u), pa);
            mp_gfx_stroke_circle(fb, mx, my, mr, 1.2f, mp_rgb565(0xFFE6B6u), pa);
        }
    }
    if (st->coin_revealed && st->coin_heads) {
        float bp = (st->coin_phase == DEC_COIN_REVEAL)
                 ? mp_clampf((float)st->coin_reveal_elapsed / (float)DEC_COIN_REVEAL_MS, 0.0f, 1.0f)
                 : 1.0f;
        int by = cy - 6 + (int)((1.0f - bp) * 8.0f);
        mp_font_draw(fb, MP_FONT_BODY, 376, by, "+1", DEC_C_ACCENT, (uint8_t)(bp * 255.0f));
    }
}

/* --- Mode 2: Brushed-Metal Concentric Number Dial Renderer --- */
static void render_number_dial(mp_canvas_t *fb, const decision_state_t *st, int cx, int cy)
{
    const float r_out = 128.0f;
    const float r_bezel_in = 104.0f;
    const float fcx = (float)cx;
    const float fcy = (float)cy;

    int x0 = mp_clampi(cx - 130, fb->clip.x0, fb->clip.x1);
    int y0 = mp_clampi(cy - 130, fb->clip.y0, fb->clip.y1);
    int x1 = mp_clampi(cx + 131, fb->clip.x0, fb->clip.x1);
    int y1 = mp_clampi(cy + 131, fb->clip.y0, fb->clip.y1);
    const float r_max2 = (r_out + 1.2f) * (r_out + 1.2f);
    const float roll_boost = st->number_rolling ? 1.15f : 1.0f;

    /* Per-pixel brushed-metal bezel + recessed dark glass interior + clipped 3x3 grid */
    for (int py = y0; py < y1; ++py) {
        float dy = (float)py + 0.5f - fcy;
        float dy2 = dy * dy;
        if (dy2 > r_max2) continue;
        uint16_t *row = fb->pixels + py * fb->width;
        float ady = dec_fabsf(dy);

        for (int px = x0; px < x1; ++px) {
            float dx = (float)px + 0.5f - fcx;
            float r2 = dx * dx + dy2;
            if (r2 > r_max2) continue;
            float r = mp_sqrtf(r2);
            float cov = mp_clampf(r_out + 0.5f - r, 0.0f, 1.0f);
            if (cov <= 0.01f) continue;

            float dith = dec_bayer2x2(px, py);
            float ndotl = (-dx * 0.52f - dy * 0.74f) / r_out;
            float base = 0.0f;

            if (r >= r_bezel_in) {
                /* Brushed titanium concentric bezel with micro-grooves + chamfered rims */
                float groove = mp_sinf(r * 2.1f) * 2.4f;
                float outer_hi = mp_clampf(1.0f - dec_fabsf(r - (r_out - 1.2f)) * 0.85f, 0.0f, 1.0f);
                float inner_hi = mp_clampf(1.0f - dec_fabsf(r - (r_bezel_in + 1.2f)) * 0.85f, 0.0f, 1.0f);
                base = (24.0f + ndotl * 13.0f + groove + outer_hi * (28.0f + ndotl * 16.0f)
                      + inner_hi * (12.0f - ndotl * 10.0f)) * roll_boost;
            } else {
                /* Recessed glass interior with subtle vertical dome lighting */
                float rn = r / r_bezel_in;
                float top_sheen = mp_clampf(1.0f - ((dx * dx) / 10000.0f + ((dy + 34.0f) * (dy + 34.0f)) / 7200.0f), 0.0f, 1.0f);
                base = 8.0f + (1.0f - rn * rn) * 9.0f + top_sheen * 11.0f;

                /* Subtle recessed inner chapter hairline at r=95 */
                float ring_in = mp_clampf(1.0f - dec_fabsf(r - 95.0f) * 1.1f, 0.0f, 1.0f);
                base += ring_in * 10.0f;

                /* Horizontal mechanical lock-band (y = cy - 35 .. cy + 35) clipped inside r < 94 */
                if (r < 94.0f) {
                    float edge_fade = mp_clampf((94.0f - r) / 14.0f, 0.0f, 1.0f);
                    if (ady < 35.0f) {
                        base += (4.5f + (1.0f - ady / 35.0f) * 3.0f) * edge_fade;
                    }
                    /* Crisp 3x3 precision grid lines smoothly clipped inside glass circle */
                    float h_line = mp_clampf(1.0f - dec_fabsf(ady - 35.0f) * 1.15f, 0.0f, 1.0f);
                    float v_line = mp_clampf(1.0f - dec_fabsf(dec_fabsf(dx) - 34.0f) * 1.15f, 0.0f, 1.0f);
                    float grid_a = dec_maxf(h_line, v_line * (ady < 78.0f ? (1.0f - ady / 84.0f) : 0.0f));
                    base += grid_a * 22.0f * edge_fade;
                }
            }

            uint16_t col = dec_pack_rgb_f(base * 0.96f, base * 0.99f, base * 1.06f, dith);
            row[px] = (cov >= 0.99f) ? col : mp_blend565(row[px], col, (uint8_t)(cov * 255.0f));
        }
    }
    mp_canvas_mark_dirty(fb, x0, y0, x1 - x0, y1 - y0);

    /* 36 precision outer ticks on brushed bezel */
    for (int i = 0; i < 36; ++i) {
        float a = (float)i * (DEC_TWO_PI / 36.0f) - DEC_PI * 0.5f;
        bool major = (i % 3 == 0);
        float r0 = major ? 110.0f : 115.0f;
        float r1 = 123.0f;
        float ca = mp_cosf(a), sa = mp_sinf(a);
        mp_gfx_line(fb, fcx + ca * r0, fcy + sa * r0, fcx + ca * r1, fcy + sa * r1,
                    major ? 2.0f : 1.15f,
                    major ? mp_rgb565_rgb(0x9E, 0xA0, 0xAA) : mp_rgb565_rgb(0x52, 0x55, 0x5E),
                    major ? 225 : 185);
    }

    /* Vibrant crimson top-right progress arc + multi-layer glowing indicator dot */
    float start_deg = st->number_rolling ? dec_wrapf((float)st->number_roll_elapsed * 0.58f, 360.0f) : 10.0f;
    float sweep_deg = st->number_rolling ? 106.0f : 82.0f;
    mp_gfx_arc(fb, fcx, fcy, 116.5f, 8.0f, start_deg, sweep_deg, DEC_C_ACCENT, 42);
    mp_gfx_arc(fb, fcx, fcy, 116.5f, 4.0f, start_deg, sweep_deg, DEC_C_ACCENT, 255);

    float dot_a = (start_deg + sweep_deg - 90.0f) * DEC_DEG2RAD;
    float dtx = fcx + mp_cosf(dot_a) * 116.5f;
    float dty = fcy + mp_sinf(dot_a) * 116.5f;
    mp_gfx_fill_circle(fb, dtx, dty, 10.5f, DEC_C_ACCENT, 40);
    mp_gfx_fill_circle(fb, dtx, dty, 7.0f, DEC_C_ACCENT, 95);
    mp_gfx_fill_circle(fb, dtx, dty, 4.4f, DEC_C_ACCENT, 255);
    mp_gfx_fill_circle(fb, dtx, dty, 1.8f, mp_rgb565_rgb(0xFF, 0xB8, 0xB2), 230);

    /* Mechanical reel center value + subtle neighbor digits above/below */
    if (!st->number_rolling && !st->number_revealed) {
        int lh = mp_font_line_height(MP_FONT_DISP_48);
        mp_font_draw_aligned(fb, MP_FONT_DISP_48, cx - 94, cy - lh / 2, 188,
                             MP_ALIGN_CENTER, st->result, mp_rgb565_rgb(0xA4, 0xA6, 0xB0), 255);
    } else {
        size_t slen = strlen(st->result);
        mp_font_id_t vf = (slen <= 3u) ? MP_FONT_DISP_80 : MP_FONT_DISP_48;
        int lh = mp_font_line_height(vf);
        int jitter = st->number_rolling ? (int)(mp_sinf((float)st->number_roll_elapsed * 0.085f) * 3.5f) : 0;

        /* Dimmed mechanical reel neighbor numbers above & below inside glass well */
        int32_t cur = st->number_rolling ? st->number_display : st->number_value;
        int64_t span = (int64_t)st->number_max - (int64_t)st->number_min + 1LL;
        if (span > 1LL) {
            int32_t prev_v = (cur > st->number_min) ? (cur - 1) : st->number_max;
            int32_t next_v = (cur < st->number_max) ? (cur + 1) : st->number_min;
            char pbuf[24], nbuf[24];
            snprintf(pbuf, sizeof(pbuf), "%ld", (long)prev_v);
            snprintf(nbuf, sizeof(nbuf), "%ld", (long)next_v);
            int nlh = mp_font_line_height(MP_FONT_BODY);
            uint16_t ncol = mp_rgb565_rgb(0x66, 0x68, 0x72);
            mp_font_draw_aligned(fb, MP_FONT_BODY, cx - 72, cy - 62 - nlh / 2 + jitter, 144,
                                 MP_ALIGN_CENTER, pbuf, ncol, 145);
            mp_font_draw_aligned(fb, MP_FONT_BODY, cx - 72, cy + 62 - nlh / 2 + jitter, 144,
                                 MP_ALIGN_CENTER, nbuf, ncol, 145);
        }

        uint16_t vc = st->number_revealed ? DEC_C_FG
                    : (((st->number_roll_elapsed / 90u) & 1u) ? DEC_C_FG : DEC_C_ACCENT);
        mp_font_draw_aligned(fb, vf, cx - 96, cy - lh / 2 + jitter, 192,
                             MP_ALIGN_CENTER, st->result, vc, 255);
    }
}

/* --- Mode 3: Touch (`抽个人`) Renderer --- */
static void render_touch_stage(mp_canvas_t *fb, const decision_state_t *st, bool en)
{
    mp_font_draw_aligned(fb, MP_FONT_SM, 24, 58, 432, MP_ALIGN_CENTER,
                         en ? "2+ players tap screen" : "两人以上依次点按屏幕",
                         DEC_C_SECONDARY, 255);

    if (st->touch_phase == DEC_TOUCH_IDLE) {
        float cx = 240.0f, cy = 236.0f;
        mp_gfx_fill_circle(fb, cx, cy, 114.0f, mp_rgb565_rgb(0x07, 0x08, 0x0A), 255);
        mp_gfx_stroke_circle(fb, cx, cy, 114.0f, 1.4f, DEC_C_LINE, 150);
        mp_gfx_stroke_circle(fb, cx, cy, 102.0f, 2.0f, DEC_C_LINE, 180);

        /* Signature crimson top-right arc with soft glow dot */
        float arc_a = 38.0f + mp_sinf((float)st->anim_ms * 0.0018f) * 6.0f;
        mp_gfx_arc(fb, cx, cy, 102.0f, 6.0f, arc_a, 86.0f, DEC_C_ACCENT, 45);
        mp_gfx_arc(fb, cx, cy, 102.0f, 3.2f, arc_a, 86.0f, DEC_C_ACCENT, 255);
        float tip_rad = (arc_a + 86.0f - 90.0f) * DEC_DEG2RAD;
        mp_gfx_fill_circle(fb, cx + mp_cosf(tip_rad) * 102.0f, cy + mp_sinf(tip_rad) * 102.0f,
                           3.5f, DEC_C_ACCENT, 255);

        int lh48 = mp_font_line_height(MP_FONT_DISP_48);
        mp_font_draw_aligned(fb, MP_FONT_DISP_48, 0, (int)cy - lh48 / 2 - 12, MP_LCD_W,
                             MP_ALIGN_CENTER, "2+", DEC_C_FG, 255);
        mp_font_draw_aligned(fb, MP_FONT_SM, 0, (int)cy + 28, MP_LCD_W,
                             MP_ALIGN_CENTER, st->hint, DEC_C_TERTIARY, 255);
        return;
    }

    /* Central live status ring (drawn behind participant rings so winner pops on top) */
    {
        float scx = 240.0f, scy = 224.0f, sr = 52.0f;
        mp_gfx_fill_circle(fb, scx, scy, sr, mp_rgb565_rgb(0x0B, 0x0C, 0x0E), 220);
        uint16_t ring_col = (st->touch_phase == DEC_TOUCH_WAITING) ? DEC_C_WARN : DEC_C_ACCENT;
        draw_dotted_circle(fb, scx, scy, sr, 28, 1.6f, ring_col, 230);

        if (st->touch_phase == DEC_TOUCH_SELECTING) {
            float prog = mp_clampf((float)st->touch_pick_elapsed / (float)DEC_TOUCH_PICK_MS, 0.0f, 1.0f);
            float sweep = 36.0f + prog * 324.0f;
            float start = -45.0f + prog * 180.0f;
            mp_gfx_arc(fb, scx, scy, sr, 3.2f, start, sweep, DEC_C_ACCENT, 255);
        }

        const char *top_txt = st->result;
        const char *sub_txt = (st->touch_phase == DEC_TOUCH_WAITING) ? (en ? "Tap more" : "继续点按")
                            : (st->touch_phase == DEC_TOUCH_SELECTING ? (en ? "Picking" : "正在选")
                                                                     : (en ? "Tap reset" : "点按重置"));
        uint16_t sub_col = (st->touch_phase == DEC_TOUCH_SELECTING) ? DEC_C_ACCENT
                         : (st->touch_phase == DEC_TOUCH_WAITING ? DEC_C_WARN : DEC_C_SECONDARY);
        mp_font_draw_aligned(fb, MP_FONT_BODY, (int)scx - 46, (int)scy - 22, 92,
                             MP_ALIGN_CENTER, top_txt, DEC_C_FG, 255);
        mp_font_draw_aligned(fb, MP_FONT_SM, (int)scx - 46, (int)scy + 6, 92,
                             MP_ALIGN_CENTER, sub_txt, sub_col, 255);
    }

    /* Pass 1: Glowing multi-layer amber #FDA711 participant rings */
    for (uint8_t i = 0; i < st->touch_count; ++i) {
        if (!st->touches[i].active) continue;
        bool win = (st->touch_phase == DEC_TOUCH_RESULT && st->touch_winner == (int8_t)i);
        if (win) continue; /* Winner drawn on top in Pass 2 */

        float px = (float)st->touches[i].x;
        float py = (float)st->touches[i].y;
        float dim = (st->touch_phase == DEC_TOUCH_RESULT) ? 0.32f : 1.0f;
        float pulse = (st->touch_phase == DEC_TOUCH_SELECTING)
                    ? (mp_sinf((float)st->anim_ms * 0.010f + (float)i * 1.15f) * 2.5f) : 0.0f;

        mp_gfx_fill_circle(fb, px, py, 44.0f + pulse, DEC_C_WARN, (uint8_t)(30.0f * dim));
        mp_gfx_fill_circle(fb, px, py, 36.0f + pulse * 0.5f, DEC_C_WARN, (uint8_t)(52.0f * dim));
        draw_dotted_circle(fb, px, py, 38.0f, 24, 1.75f, DEC_C_WARN, (uint8_t)(235.0f * dim));
        mp_gfx_fill_circle(fb, px, py, 27.0f, DEC_C_WARN, (uint8_t)(165.0f * dim));
        mp_gfx_stroke_circle(fb, px, py, 27.0f, 2.0f, mp_rgb565_rgb(0xFF, 0xCC, 0x55), (uint8_t)(245.0f * dim));

        char tag[16];
        snprintf(tag, sizeof(tag), "#%u", (unsigned)(i + 1u));
        int lh = mp_font_line_height(MP_FONT_SM);
        mp_font_draw_aligned(fb, MP_FONT_SM, (int)px - 26, (int)py - lh / 2, 52,
                             MP_ALIGN_CENTER, tag, DEC_C_FG, (uint8_t)(255.0f * dim));
    }

    /* Pass 2: Pulsing crimson #E8362D winner halo ("就是你") */
    if (st->touch_phase == DEC_TOUCH_RESULT && st->touch_winner >= 0 &&
        (uint8_t)st->touch_winner < st->touch_count && st->touches[st->touch_winner].active) {
        float px = (float)st->touches[st->touch_winner].x;
        float py = (float)st->touches[st->touch_winner].y;
        float p = 0.5f + 0.5f * mp_sinf((float)st->anim_ms * 0.008f);

        mp_gfx_fill_circle(fb, px, py, 60.0f + p * 8.0f, DEC_C_ACCENT, 34);
        mp_gfx_fill_circle(fb, px, py, 53.0f + p * 4.0f, DEC_C_ACCENT, 76);
        draw_dotted_circle(fb, px, py, 50.0f, 30, 2.0f, DEC_C_ACCENT, 255);
        mp_gfx_stroke_circle(fb, px, py, 40.5f, 3.2f, DEC_C_FG, 255);
        mp_gfx_fill_circle(fb, px, py, 37.0f, DEC_C_ACCENT, 255);
        mp_gfx_stroke_circle(fb, px, py, 33.0f, 1.2f, mp_rgb565_rgb(0xFF, 0x90, 0x88), 150);

        int lh = mp_font_line_height(MP_FONT_SM);
        const char *win_lbl = en ? "YOU!" : "就是你";
        mp_font_draw_aligned(fb, MP_FONT_SM, (int)px - 36, (int)py - lh / 2 + 1, 72,
                             MP_ALIGN_CENTER, win_lbl, DEC_C_BG, 140);
        mp_font_draw_aligned(fb, MP_FONT_SM, (int)px - 36, (int)py - lh / 2, 72,
                             MP_ALIGN_CENTER, win_lbl, DEC_C_FG, 255);
    }

    mp_font_draw_aligned(fb, MP_FONT_SM, 24, 374, 432, MP_ALIGN_CENTER, st->hint,
                         st->touch_phase == DEC_TOUCH_RESULT ? DEC_C_ACCENT : DEC_C_SECONDARY, 255);
}

/* --- Bottom 4-Tab Nav Rail (exact HTML proportions & vector icons from navigation.js) --- */
static void draw_nav_icon(mp_canvas_t *fb, int idx, float cx, float cy, uint16_t col)
{
    if (idx == 0) {
        /* Wheel icon: spoked circle + center hub + 12-o'clock solid pointer */
        float wy = cy + 2.0f;
        mp_gfx_stroke_circle(fb, cx, wy, 12.0f, 1.9f, col, 255);
        for (int s = 0; s < 6; ++s) {
            float a = (float)s * (DEC_TWO_PI / 6.0f) - DEC_PI * 0.5f;
            mp_gfx_line(fb, cx + mp_cosf(a) * 3.8f, wy + mp_sinf(a) * 3.8f,
                        cx + mp_cosf(a) * 11.6f, wy + mp_sinf(a) * 11.6f, 1.6f, col, 245);
        }
        mp_gfx_stroke_circle(fb, cx, wy, 3.6f, 1.7f, col, 255);
        mp_gfx_fill_tri(fb, cx - 3.6f, cy - 13.5f, cx + 3.6f, cy - 13.5f, cx, cy - 8.5f, col, 255);
    } else if (idx == 1) {
        /* Coin icon: coin disc + center ring + 4 cardinal glints + toss motion arc */
        float ccx = cx - 1.5f, ccy = cy + 2.5f;
        mp_gfx_stroke_circle(fb, ccx, ccy, 10.5f, 1.9f, col, 255);
        mp_gfx_stroke_circle(fb, ccx, ccy, 2.8f, 1.6f, col, 255);
        mp_gfx_fill_circle(fb, ccx, ccy - 6.2f, 1.1f, col, 235);
        mp_gfx_fill_circle(fb, ccx, ccy + 6.2f, 1.1f, col, 235);
        mp_gfx_fill_circle(fb, ccx - 6.2f, ccy, 1.1f, col, 235);
        mp_gfx_fill_circle(fb, ccx + 6.2f, ccy, 1.1f, col, 235);
        mp_gfx_arc(fb, ccx + 1.0f, ccy + 0.5f, 15.0f, 1.7f, -26.0f, 92.0f, col, 240);
        /* Arrowhead at end of flip arc */
        mp_gfx_line(fb, ccx + 14.5f, ccy - 4.0f, ccx + 11.0f, ccy - 7.5f, 1.6f, col, 240);
        mp_gfx_line(fb, ccx + 14.5f, ccy - 4.0f, ccx + 17.5f, ccy - 8.5f, 1.6f, col, 240);
    } else if (idx == 2) {
        /* Number icon: stacked rounded cards + crisp "7" */
        mp_gfx_line(fb, cx - 12.0f, cy - 11.0f, cx + 3.0f, cy - 11.0f, 1.8f, col, 215);
        mp_gfx_line(fb, cx - 12.0f, cy - 11.0f, cx - 12.0f, cy + 5.0f, 1.8f, col, 215);
        mp_gfx_stroke_round_rect(fb, (int)cx - 8, (int)cy - 7, 21, 22, 4, 2, col, 255);
        /* Crisp vector "7" inside card */
        mp_gfx_line(fb, cx - 2.0f, cy - 1.0f, cx + 6.5f, cy - 1.0f, 1.9f, col, 255);
        mp_gfx_line(fb, cx + 6.5f, cy - 1.0f, cx + 1.0f, cy + 9.0f, 1.9f, col, 255);
    } else {
        /* Touch / People icon: primary person + secondary companion */
        mp_gfx_stroke_circle(fb, cx - 3.5f, cy - 6.0f, 4.4f, 1.85f, col, 255);
        mp_gfx_arc(fb, cx - 3.5f, cy + 12.0f, 9.5f, 1.85f, -72.0f, 144.0f, col, 255);
        mp_gfx_arc(fb, cx + 7.5f, cy - 5.5f, 4.0f, 1.7f, -20.0f, 190.0f, col, 220);
        mp_gfx_arc(fb, cx + 8.5f, cy + 12.0f, 7.5f, 1.7f, -15.0f, 88.0f, col, 220);
    }
}

static void render_nav_rail(mp_canvas_t *fb, dec_mode_t mode, bool en)
{
    static const char *const k_lbl[4] = {"选一个", "抛硬币", "抽个数", "抽个人"};
    static const char *const k_lbl_en[4] = {"Wheel", "Coin", "Number", "Touch"};
    mp_gfx_fill_rect(fb, 0, DEC_NAV_Y, MP_LCD_W, DEC_NAV_H, DEC_C_BG);
    mp_gfx_hline(fb, 0, DEC_NAV_Y, MP_LCD_W, mp_rgb565_rgb(0x1E, 0x1F, 0x22), 255);

    for (int i = 0; i < 4; ++i) {
        int col_x = i * DEC_NAV_COL_W;
        int cx = col_x + DEC_NAV_COL_W / 2;
        bool act = ((dec_mode_t)i == mode);
        uint16_t ico_col = act ? DEC_C_ACCENT : DEC_C_SECONDARY;
        uint16_t txt_col = act ? DEC_C_FG : DEC_C_SECONDARY;

        if (act) {
            mp_gfx_fill_round_rect(fb, cx - 14, DEC_NAV_Y, 28, 3, 1, DEC_C_ACCENT);
        }
        draw_nav_icon(fb, i, (float)cx, (float)(DEC_NAV_Y + 25), ico_col);
        mp_font_draw_aligned(fb, MP_FONT_SM, col_x, DEC_NAV_Y + 47, DEC_NAV_COL_W,
                             MP_ALIGN_CENTER, en ? k_lbl_en[i] : k_lbl[i], txt_col, 255);
    }
}

/* --- Full 20-Choice Wheel Option Editor & Numeric Keypad Range Editor --- */
static void render_wheel_editor(mp_canvas_t *fb, const decision_state_t *st, bool en)
{
    uint8_t sc = st->scenario_index % DEC_SCENARIOS;
    uint8_t total = k_wheel_cat_cnt[sc];
    mp_canvas_clear(fb, DEC_C_BG);

    /* Header: back circle + centered title + page button */
    mp_gfx_fill_circle(fb, 34.0f, 34.0f, 19.0f, DEC_C_SELECTED, 255);
    mp_gfx_stroke_circle(fb, 34.0f, 34.0f, 19.0f, 1.0f, mp_rgb565_rgb(0x2C, 0x2E, 0x34), 220);
    mp_icon_chevron_left(fb, 33, 34, 15, DEC_C_FG);

    mp_font_draw_aligned(fb, MP_FONT_BODY, 84, 14, 312, MP_ALIGN_CENTER,
                         en ? "Wheel Options" : "选择转盘选项", DEC_C_FG, 255);
    mp_font_draw_aligned(fb, MP_FONT_SM, 84, 44, 312, MP_ALIGN_CENTER, st->title, DEC_C_SECONDARY, 255);

    if (total > DEC_VISIBLE_OPT) {
        uint8_t page = (uint8_t)(st->wheel_editor_offset / 8u) + 1u;
        uint8_t pages = (uint8_t)((total + 7u) / 8u);
        char pg[32];
        snprintf(pg, sizeof(pg), en ? "Page %u/%u" : "翻页 %u/%u",
                 (unsigned)(page % 10u), (unsigned)(pages % 10u));
        mp_gfx_fill_round_rect(fb, 368, 16, 94, 36, 18, DEC_C_SELECTED);
        mp_gfx_stroke_round_rect(fb, 368, 16, 94, 36, 18, 1, DEC_C_LINE, 255);
        mp_font_draw_aligned(fb, MP_FONT_SM, 368, 25, 94, MP_ALIGN_CENTER, pg, DEC_C_TERTIARY, 255);
    }

    /* 2x4 choice grid */
    for (uint8_t i = 0; i < DEC_VISIBLE_OPT; ++i) {
        uint8_t idx = (uint8_t)(st->wheel_editor_offset + i);
        if (idx >= total) break;
        bool sel = (st->wheel_draft_mask & (1u << idx)) != 0u;
        int col = (int)(i % 2u);
        int row = (int)(i / 2u);
        int bx = 24 + col * 216;
        int by = 78 + row * 69;

        uint16_t bg = sel ? mp_rgb565_rgb(0x24, 0x10, 0x10) : DEC_C_RAISED;
        uint16_t bd = sel ? DEC_C_ACCENT : DEC_C_LINE;
        mp_gfx_fill_round_rect(fb, bx, by, 206, 60, 14, bg);
        mp_gfx_stroke_round_rect(fb, bx, by, 206, 60, 14, sel ? 2 : 1, bd, 255);

        int lh = mp_font_line_height(MP_FONT_BODY);
        mp_font_draw_aligned(fb, MP_FONT_BODY, bx + 16, by + (60 - lh) / 2, 148,
                             MP_ALIGN_LEFT,
                             (en ? k_wheel_catalog_en : k_wheel_catalog)[sc][idx],
                             DEC_C_FG, 255);

        float cx = (float)(bx + 182);
        float cy = (float)(by + 30);
        if (sel) {
            mp_gfx_fill_circle(fb, cx, cy, 11.0f, DEC_C_ACCENT, 255);
            draw_checkmark(fb, cx, cy, 9.5f, DEC_C_FG);
        } else {
            mp_gfx_stroke_circle(fb, cx, cy, 10.5f, 1.5f, DEC_C_LINE, 255);
        }
    }

    /* Vertical scroll indicator rail when >8 options */
    if (total > DEC_VISIBLE_OPT) {
        int track_y = 82, track_h = 260;
        mp_gfx_fill_round_rect(fb, 458, track_y, 4, track_h, 2, mp_rgb565_rgb(0x22, 0x24, 0x28));
        int max_off = (int)(total - DEC_VISIBLE_OPT);
        int thumb_h = (track_h * (int)DEC_VISIBLE_OPT) / (int)total;
        if (thumb_h < 36) thumb_h = 36;
        int thumb_y = track_y + ((track_h - thumb_h) * (int)st->wheel_editor_offset) / max_off;
        mp_gfx_fill_round_rect(fb, 458, thumb_y, 4, thumb_h, 2, DEC_C_SECONDARY);
    }

    /* Live count / validation status */
    char stat[80];
    uint8_t max_sel = total < 8u ? total : 8u;
    if (st->editor_error[0]) {
        snprintf(stat, sizeof(stat), "%s", st->editor_error);
    } else if (en) {
        snprintf(stat, sizeof(stat), "Selected %u / %u · %u total",
                 (unsigned)popcount32(st->wheel_draft_mask), (unsigned)max_sel, (unsigned)total);
    } else {
        snprintf(stat, sizeof(stat), "已选 %u / %u 项 · 共 %u 个备选",
                 (unsigned)popcount32(st->wheel_draft_mask), (unsigned)max_sel, (unsigned)total);
    }
    mp_font_draw_aligned(fb, MP_FONT_SM, 24, 366, 432, MP_ALIGN_CENTER, stat,
                         st->editor_error[0] ? DEC_C_ACCENT : DEC_C_SECONDARY, 255);

    /* 3-button action bar matching decision.css: 取消 | 恢复默认 | 完成 */
    mp_gfx_fill_round_rect(fb, 24, 402, 136, 54, 14, DEC_C_RAISED);
    mp_gfx_stroke_round_rect(fb, 24, 402, 136, 54, 14, 1, DEC_C_LINE, 255);
    mp_font_draw_aligned(fb, MP_FONT_BODY, 24, 417, 136, MP_ALIGN_CENTER,
                         en ? "Cancel" : "取消", DEC_C_TERTIARY, 255);

    mp_gfx_fill_round_rect(fb, 172, 402, 136, 54, 14, DEC_C_SELECTED);
    mp_gfx_stroke_round_rect(fb, 172, 402, 136, 54, 14, 1, DEC_C_LINE, 255);
    mp_font_draw_aligned(fb, MP_FONT_BODY, 172, 417, 136, MP_ALIGN_CENTER,
                         en ? "Default" : "恢复默认", DEC_C_FG, 255);

    mp_gfx_fill_round_rect(fb, 320, 402, 136, 54, 14, DEC_C_ACCENT);
    mp_font_draw_aligned(fb, MP_FONT_BODY, 320, 417, 136, MP_ALIGN_CENTER,
                         en ? "Done" : "完成", DEC_C_FG, 255);
}

static void render_range_editor(mp_canvas_t *fb, const decision_state_t *st, bool en)
{
    mp_canvas_clear(fb, DEC_C_BG);

    /* Header */
    mp_gfx_fill_circle(fb, 34.0f, 34.0f, 19.0f, DEC_C_SELECTED, 255);
    mp_gfx_stroke_circle(fb, 34.0f, 34.0f, 19.0f, 1.0f, mp_rgb565_rgb(0x2C, 0x2E, 0x34), 220);
    mp_icon_chevron_left(fb, 33, 34, 15, DEC_C_FG);
    mp_font_draw_aligned(fb, MP_FONT_BODY, 84, 21, 312, MP_ALIGN_CENTER,
                         en ? "Number Range" : "设置数字范围", DEC_C_FG, 255);

    /* Min & Max interactive fields */
    for (int f = 0; f < 2; ++f) {
        int fx = (f == 0) ? 24 : 248;
        bool act = (st->range_field == (uint8_t)f);
        uint16_t bg = act ? mp_rgb565_rgb(0x24, 0x10, 0x10) : DEC_C_RAISED;
        mp_gfx_fill_round_rect(fb, fx, 72, 208, 62, 14, bg);
        mp_gfx_stroke_round_rect(fb, fx, 72, 208, 62, 14, act ? 2 : 1, act ? DEC_C_ACCENT : DEC_C_LINE, 255);
        mp_font_draw(fb, MP_FONT_SM, fx + 14, 78,
                     f == 0 ? (en ? "Min" : "最小值") : (en ? "Max" : "最大值"),
                     DEC_C_SECONDARY, 255);
        const char *val = (f == 0) ? st->range_min_text : st->range_max_text;
        mp_font_draw_aligned(fb, MP_FONT_LG, fx + 72, 92, 124, MP_ALIGN_RIGHT,
                             val[0] ? val : "—", DEC_C_FG, 255);
    }

    mp_font_draw_aligned(fb, MP_FONT_SM, 24, 142, 432, MP_ALIGN_CENTER,
                         st->editor_error[0] ? st->editor_error
                                             : (en ? "Select field, max 4 digits" : "点选数值后输入，最多 4 位"),
                         st->editor_error[0] ? DEC_C_ACCENT : DEC_C_SECONDARY, 255);

    /* 3x4 numeric keypad */
    static const char *const k_keys[12] = {
        "1", "2", "3", "4", "5", "6", "7", "8", "9", "±", "0", "删"
    };
    for (int i = 0; i < 12; ++i) {
        int r = i / 3, c = i % 3;
        int kx = 24 + c * 148;
        int ky = 168 + r * 57;
        bool special = (i == 9 || i == 11);
        mp_gfx_fill_round_rect(fb, kx, ky, 136, 49, 12, special ? DEC_C_SELECTED : DEC_C_RAISED);
        mp_gfx_stroke_round_rect(fb, kx, ky, 136, 49, 12, 1, DEC_C_LINE, 210);
        int lh = mp_font_line_height(MP_FONT_BODY);
        const char *klbl = (i == 11 && en) ? "DEL" : k_keys[i];
        mp_font_draw_aligned(fb, MP_FONT_BODY, kx, ky + (49 - lh) / 2, 136,
                             MP_ALIGN_CENTER, klbl, special ? DEC_C_TERTIARY : DEC_C_FG, 255);
    }

    /* Bottom action buttons */
    mp_gfx_fill_round_rect(fb, 24, 404, 208, 52, 14, DEC_C_RAISED);
    mp_gfx_stroke_round_rect(fb, 24, 404, 208, 52, 14, 1, DEC_C_LINE, 255);
    mp_font_draw_aligned(fb, MP_FONT_BODY, 24, 418, 208, MP_ALIGN_CENTER,
                         en ? "Cancel" : "取消", DEC_C_TERTIARY, 255);

    mp_gfx_fill_round_rect(fb, 248, 404, 208, 52, 14, DEC_C_ACCENT);
    mp_font_draw_aligned(fb, MP_FONT_BODY, 248, 418, 208, MP_ALIGN_CENTER,
                         en ? "Done" : "完成", DEC_C_FG, 255);
}

/* --- App Lifecycle --- */
static void lk_enter(mp_ctx_t *ctx, void *state, uint8_t tab)
{
    decision_state_t *st = (decision_state_t *)state;
    if (!st) return;
    memset(st, 0, sizeof(*st));
    uint32_t now_ms = ctx ? ctx->now_ms : 0u;
    st->rng = (now_ms ^ 20260913u) | 1u;
    uint8_t start_mode = (tab < DEC_MODE_COUNT) ? tab : 0u;
    if (ctx && tab == 0u && ctx->initial_tab < DEC_MODE_COUNT) {
        start_mode = ctx->initial_tab;
    }
    st->mode = (dec_mode_t)start_mode;
    st->scenario_by_mode[DEC_MODE_WHEEL] = 1u; /* "今天玩什么？" canonical default */
    for (uint8_t i = 0; i < DEC_SCENARIOS; ++i) {
        st->wheel_masks[i] = default_mask(i);
    }
    sync_scenario(st, ctx ? ctx->lang_en : false);
}

static void lk_exit(mp_ctx_t *ctx, void *state)
{
    decision_state_t *st = (decision_state_t *)state;
    if (st) {
        st->wheel_spinning = false;
        st->number_rolling = false;
        st->coin_phase = DEC_COIN_IDLE;
        if (st->touch_phase == DEC_TOUCH_SELECTING) {
            st->touch_phase = DEC_TOUCH_WAITING;
        }
        st->editor = DEC_EDITOR_NONE;
        st->editor_error[0] = '\0';
    }
    if (ctx && ctx->haptic_pwm) ctx->haptic_pwm(ctx, 0u);
}

static void lk_tick(mp_ctx_t *ctx, void *state, uint32_t dt_ms)
{
    decision_state_t *st = (decision_state_t *)state;
    if (!st || dt_ms == 0u) return;
    if (dt_ms > 200u) dt_ms = 200u;
    bool en = ctx ? ctx->lang_en : false;

    st->anim_ms = (st->anim_ms + dt_ms) % 600000u;

    if (st->wheel_spinning) {
        uint32_t el = (uint32_t)st->wheel_spin_elapsed + dt_ms;
        st->wheel_spin_elapsed = (uint16_t)(el > DEC_WHEEL_SPIN_MS ? DEC_WHEEL_SPIN_MS : el);
        float t = (float)st->wheel_spin_elapsed / (float)DEC_WHEEL_SPIN_MS;
        float u = 1.0f - t;
        float u2 = u * u;
        float eased = 1.0f - u2 * u2;
        float prev_rot = st->wheel_rotation;
        st->wheel_rotation = st->wheel_spin_from + (st->wheel_spin_to - st->wheel_spin_from) * eased;
        if (wheel_index_for_rot(st->wheel_rotation, st->wheel_option_count) !=
            wheel_index_for_rot(prev_rot, st->wheel_option_count)) {
            if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        }
        if (st->wheel_spin_elapsed >= DEC_WHEEL_SPIN_MS) {
            st->wheel_rotation = dec_wrapf(st->wheel_spin_to, 360.0f);
            st->wheel_spinning = false;
            st->wheel_revealed = true;
            st->wheel_selection_index = wheel_index_for_rot(st->wheel_rotation, st->wheel_option_count);
            snprintf(st->result, sizeof(st->result), "%s",
                     wheel_opt_label(st, st->wheel_selection_index, en));
            snprintf(st->hint, sizeof(st->hint), "%s", en ? "Tap wheel to spin" : "轻触转盘继续抽");
            if (ctx) {
                mp_audio_sfx(ctx->audio, MP_SFX_SUCCESS);
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
            }
        }
    }

    if (st->number_rolling) {
        uint32_t prev = st->number_roll_elapsed;
        uint32_t el = prev + dt_ms;
        st->number_roll_elapsed = (uint16_t)(el > DEC_NUM_ROLL_MS ? DEC_NUM_ROLL_MS : el);
        if ((st->number_roll_elapsed / 60u) != (prev / 60u)) {
            uint32_t span = number_span_u32(st);
            st->number_display = (int32_t)((int64_t)st->number_min + (int64_t)(dec_rng(st) % span));
            snprintf(st->result, sizeof(st->result), "%ld", (long)st->number_display);
            if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        }
        if (st->number_roll_elapsed >= DEC_NUM_ROLL_MS) {
            st->number_rolling = false;
            st->number_revealed = true;
            st->number_value = st->number_pending;
            st->number_display = st->number_value;
            snprintf(st->result, sizeof(st->result), "%ld", (long)st->number_value);
            snprintf(st->hint, sizeof(st->hint), "%s", en ? "Picked · Tap again" : "抽到了 · 轻触再抽");
            if (ctx) {
                mp_audio_sfx(ctx->audio, MP_SFX_SUCCESS);
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
            }
        }
    }

    if (st->coin_phase == DEC_COIN_TOSS) {
        uint32_t el = (uint32_t)st->coin_elapsed + dt_ms;
        st->coin_elapsed = (uint16_t)(el > DEC_COIN_TOSS_MS ? DEC_COIN_TOSS_MS : el);
        if (st->coin_elapsed >= DEC_COIN_TOSS_MS) {
            st->coin_heads = st->coin_pending_heads;
            st->coin_phase = DEC_COIN_REVEAL;
            st->coin_reveal_elapsed = 0u;
            st->coin_revealed = true;
            snprintf(st->result, sizeof(st->result), "%s",
                     (en ? k_coin_choices_en : k_coin_choices)[st->scenario_index % 5u][st->coin_heads ? 0 : 1]);
            snprintf(st->hint, sizeof(st->hint), "%s", en ? "Tap to flip again" : "轻触再抛");
            if (ctx) {
                mp_audio_sfx(ctx->audio, MP_SFX_SUCCESS);
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
            }
        }
    } else if (st->coin_phase == DEC_COIN_REVEAL) {
        uint32_t el = (uint32_t)st->coin_reveal_elapsed + dt_ms;
        st->coin_reveal_elapsed = (uint16_t)(el > DEC_COIN_REVEAL_MS ? DEC_COIN_REVEAL_MS : el);
        if (st->coin_reveal_elapsed >= DEC_COIN_REVEAL_MS) {
            st->coin_phase = DEC_COIN_IDLE;
        }
    }

    if (st->touch_phase == DEC_TOUCH_SELECTING) {
        uint32_t el = (uint32_t)st->touch_pick_elapsed + dt_ms;
        st->touch_pick_elapsed = (uint16_t)(el > DEC_TOUCH_PICK_MS ? DEC_TOUCH_PICK_MS : el);
        if (st->touch_pick_elapsed >= DEC_TOUCH_PICK_MS && st->touch_count >= 2u) {
            st->touch_winner = (int8_t)(dec_rng(st) % (uint32_t)st->touch_count);
            st->touch_phase = DEC_TOUCH_RESULT;
            snprintf(st->result, sizeof(st->result), "%s", en ? "PICKED" : "选好了");
            snprintf(st->hint, sizeof(st->hint), "%s", en ? "Tap screen to reset" : "轻触屏幕再来一轮");
            if (ctx) {
                mp_audio_sfx(ctx->audio, MP_SFX_SUCCESS);
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
            }
        }
    }
}

static void open_wheel_editor(mp_ctx_t *ctx, decision_state_t *st)
{
    st->editor = DEC_EDITOR_WHEEL;
    st->ui_switch_until = ctx ? (ctx->now_ms + 360u) : 0u;
    st->wheel_draft_mask = st->wheel_masks[st->scenario_index % DEC_SCENARIOS];
    st->wheel_editor_offset = 0u;
    st->editor_error[0] = '\0';
    if (ctx) {
        mp_audio_sfx(ctx->audio, MP_SFX_SWITCH);
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
    }
}

static void open_range_editor(mp_ctx_t *ctx, decision_state_t *st)
{
    st->editor = DEC_EDITOR_RANGE;
    st->ui_switch_until = ctx ? (ctx->now_ms + 360u) : 0u;
    st->range_field = 0u;
    st->range_replace = true;
    int mn = mp_clampi((int)st->number_min, -9999, 9999);
    int mx = mp_clampi((int)st->number_max, -9999, 9999);
    snprintf(st->range_min_text, sizeof(st->range_min_text), "%d", mn);
    snprintf(st->range_max_text, sizeof(st->range_max_text), "%d", mx);
    st->editor_error[0] = '\0';
    if (ctx) {
        mp_audio_sfx(ctx->audio, MP_SFX_SWITCH);
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
    }
}

static void wheel_editor_page(mp_ctx_t *ctx, decision_state_t *st, int dir)
{
    uint8_t sc = st->scenario_index % DEC_SCENARIOS;
    uint8_t total = k_wheel_cat_cnt[sc];
    if (total <= DEC_VISIBLE_OPT) return;
    int max_off = (int)(total - DEC_VISIBLE_OPT);
    int cur = (int)st->wheel_editor_offset;
    if (dir > 0) {
        cur = (cur + 8 <= max_off) ? (cur + 8) : ((cur < max_off) ? max_off : 0);
    } else {
        cur = (cur >= 8) ? (cur - 8) : ((cur > 0) ? 0 : max_off);
    }
    st->wheel_editor_offset = (uint8_t)cur;
    if (ctx) {
        mp_audio_sfx(ctx->audio, MP_SFX_TAP);
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
    }
}

static void handle_editor_tap(mp_ctx_t *ctx, decision_state_t *st, int x, int y)
{
    bool en = ctx ? ctx->lang_en : false;
    if (mp_ui_hit_rect(x, y, 0, 0, 72, 68)) {
        st->editor = DEC_EDITOR_NONE;
        st->ui_switch_until = ctx ? (ctx->now_ms + 360u) : 0u;
        st->editor_error[0] = '\0';
        if (ctx) {
            mp_audio_sfx(ctx->audio, MP_SFX_SWITCH);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        }
        return;
    }

    if (st->editor == DEC_EDITOR_WHEEL) {
        uint8_t sc = st->scenario_index % DEC_SCENARIOS;
        uint8_t total = k_wheel_cat_cnt[sc];
        if (mp_ui_hit_rect(x, y, 356, 0, 124, 68) && total > DEC_VISIBLE_OPT) {
            wheel_editor_page(ctx, st, 1);
            return;
        }
        /* 2x4 option cards */
        for (uint8_t i = 0; i < DEC_VISIBLE_OPT; ++i) {
            int bx = 24 + (int)(i % 2u) * 216;
            int by = 78 + (int)(i / 2u) * 69;
            if (mp_ui_hit_rect(x, y, bx, by, 206, 60)) {
                uint8_t idx = (uint8_t)(st->wheel_editor_offset + i);
                if (idx >= total) return;
                uint32_t bit = 1u << idx;
                uint8_t cnt = popcount32(st->wheel_draft_mask);
                if (st->wheel_draft_mask & bit) {
                    if (cnt <= 2u) {
                        snprintf(st->editor_error, sizeof(st->editor_error), "%s",
                                 en ? "Keep at least 2 options" : "至少保留 2 个选项");
                        if (ctx) mp_audio_sfx(ctx->audio, MP_SFX_ERROR);
                        return;
                    }
                    st->wheel_draft_mask &= ~bit;
                } else {
                    if (cnt >= 8u) {
                        snprintf(st->editor_error, sizeof(st->editor_error), "%s",
                                 en ? "Max 8 selected, uncheck one" : "最多选 8 个，请先取消一个");
                        if (ctx) mp_audio_sfx(ctx->audio, MP_SFX_ERROR);
                        return;
                    }
                    st->wheel_draft_mask |= bit;
                }
                st->editor_error[0] = '\0';
                if (ctx) {
                    mp_audio_sfx(ctx->audio, MP_SFX_TAP);
                    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                }
                return;
            }
        }
        /* Bottom buttons: 取消 | 恢复默认 | 完成 */
        if (mp_ui_hit_rect(x, y, 20, 396, 144, 66)) {
            st->editor = DEC_EDITOR_NONE;
            st->ui_switch_until = ctx ? (ctx->now_ms + 360u) : 0u;
            st->editor_error[0] = '\0';
            if (ctx) {
                mp_audio_sfx(ctx->audio, MP_SFX_SWITCH);
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            }
        } else if (mp_ui_hit_rect(x, y, 168, 396, 144, 66)) {
            st->wheel_draft_mask = default_mask(sc);
            st->editor_error[0] = '\0';
            if (ctx) {
                mp_audio_sfx(ctx->audio, MP_SFX_TAP);
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            }
        } else if (mp_ui_hit_rect(x, y, 316, 396, 144, 66)) {
            st->wheel_masks[sc] = st->wheel_draft_mask;
            st->editor = DEC_EDITOR_NONE;
            st->ui_switch_until = ctx ? (ctx->now_ms + 360u) : 0u;
            sync_scenario(st, en);
            if (ctx) {
                mp_audio_sfx(ctx->audio, MP_SFX_CLICK);
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
            }
        }
        return;
    }

    /* Range editor */
    if (mp_ui_hit_rect(x, y, 24, 70, 208, 66)) {
        st->range_field = 0u;
        st->range_replace = true;
        if (ctx) {
            mp_audio_sfx(ctx->audio, MP_SFX_TAP);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        }
        return;
    }
    if (mp_ui_hit_rect(x, y, 248, 70, 208, 66)) {
        st->range_field = 1u;
        st->range_replace = true;
        if (ctx) {
            mp_audio_sfx(ctx->audio, MP_SFX_TAP);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        }
        return;
    }
    for (int i = 0; i < 12; ++i) {
        int r = i / 3, c = i % 3;
        if (mp_ui_hit_rect(x, y, 24 + c * 148, 168 + r * 57, 136, 49)) {
            char *val = (st->range_field == 1u) ? st->range_max_text : st->range_min_text;
            int key = (i < 9) ? (i + 1) : ((i == 9) ? -1 : ((i == 10) ? 0 : -2));
            if (key == -1) {
                if (val[0] == '-') {
                    memmove(val, val + 1, strlen(val));
                } else if (strlen(val) + 1u < sizeof(st->range_min_text)) {
                    memmove(val + 1, val, strlen(val) + 1u);
                    val[0] = '-';
                }
                st->range_replace = false;
            } else if (key == -2) {
                size_t len = strlen(val);
                if (st->range_replace) val[0] = '\0';
                else if (len > 0u) val[len - 1u] = '\0';
                st->range_replace = false;
            } else {
                if (st->range_replace) val[0] = '\0';
                bool neg = (val[0] == '-');
                char *digits = neg ? (val + 1) : val;
                if (strcmp(digits, "0") == 0) digits[0] = '\0';
                size_t dlen = strlen(digits);
                if (dlen < 4u) {
                    digits[dlen] = (char)('0' + key);
                    digits[dlen + 1u] = '\0';
                    st->editor_error[0] = '\0';
                    if (ctx) mp_audio_sfx(ctx->audio, MP_SFX_TAP);
                } else {
                    snprintf(st->editor_error, sizeof(st->editor_error), "%s",
                             en ? "Max 4 digits" : "最多输入 4 位");
                    if (ctx) mp_audio_sfx(ctx->audio, MP_SFX_ERROR);
                }
                st->range_replace = false;
                if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                return;
            }
            st->editor_error[0] = '\0';
            if (ctx) {
                mp_audio_sfx(ctx->audio, MP_SFX_TAP);
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            }
            return;
        }
    }
    if (mp_ui_hit_rect(x, y, 24, 400, 208, 60)) {
        st->editor = DEC_EDITOR_NONE;
        st->ui_switch_until = ctx ? (ctx->now_ms + 360u) : 0u;
        st->editor_error[0] = '\0';
        if (ctx) {
            mp_audio_sfx(ctx->audio, MP_SFX_SWITCH);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        }
        return;
    }
    if (mp_ui_hit_rect(x, y, 248, 400, 208, 60)) {
        char *e1 = NULL, *e2 = NULL;
        long mn = strtol(st->range_min_text, &e1, 10);
        long mx = strtol(st->range_max_text, &e2, 10);
        if (!st->range_min_text[0] || !st->range_max_text[0] ||
            strcmp(st->range_min_text, "-") == 0 || strcmp(st->range_max_text, "-") == 0 ||
            (e1 && *e1) || (e2 && *e2)) {
            snprintf(st->editor_error, sizeof(st->editor_error), "%s",
                     en ? "Enter both numbers" : "请补全两个数值");
            if (ctx) mp_audio_sfx(ctx->audio, MP_SFX_ERROR);
            return;
        }
        if (mn < -9999L || mx > 9999L || mn > 9999L || mx < -9999L) {
            snprintf(st->editor_error, sizeof(st->editor_error), "%s",
                     en ? "Range: -9999 to 9999" : "范围为 -9999 至 9999");
            if (ctx) mp_audio_sfx(ctx->audio, MP_SFX_ERROR);
            return;
        }
        if (mn > mx) {
            snprintf(st->editor_error, sizeof(st->editor_error), "%s",
                     en ? "Min cannot exceed Max" : "最小值不能大于最大值");
            if (ctx) mp_audio_sfx(ctx->audio, MP_SFX_ERROR);
            return;
        }
        st->number_min = (int32_t)mn;
        st->number_max = (int32_t)mx;
        st->number_revealed = false;
        st->number_rolling = false;
        format_number_idle(st);
        snprintf(st->hint, sizeof(st->hint), "%s", en ? "Tap to draw" : "轻触抽取");
        st->editor = DEC_EDITOR_NONE;
        st->ui_switch_until = ctx ? (ctx->now_ms + 360u) : 0u;
        st->editor_error[0] = '\0';
        if (ctx) {
            mp_audio_sfx(ctx->audio, MP_SFX_CLICK);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
        }
    }
}

static void lk_input(mp_ctx_t *ctx, void *state, const mp_input_evt_t *ev)
{
    decision_state_t *st = (decision_state_t *)state;
    if (!ctx || !st || !ev) return;
    bool en = ctx->lang_en;

    if (ev->type == MP_INP_IMU_SHAKE || ev->type == MP_INP_BOOT_CLICK) {
        if (st->editor == DEC_EDITOR_NONE) dec_activate(ctx, st);
        return;
    }
    if (st->editor != DEC_EDITOR_NONE) {
        if (ev->type == MP_INP_TAP ||
            (ev->type == MP_INP_DOUBLE_TAP && ctx->now_ms >= st->ui_switch_until)) {
            handle_editor_tap(ctx, st, ev->x, ev->y);
        } else if (st->editor == DEC_EDITOR_WHEEL) {
            if (ev->type == MP_INP_SWIPE_UP || ev->type == MP_INP_INTERACT_RIGHT) {
                wheel_editor_page(ctx, st, 1);
            } else if (ev->type == MP_INP_SWIPE_DOWN || ev->type == MP_INP_INTERACT_LEFT) {
                wheel_editor_page(ctx, st, -1);
            }
        }
        return;
    }

    if (ev->type == MP_INP_SWIPE_LEFT || ev->type == MP_INP_INTERACT_RIGHT) {
        dec_next_scenario(ctx, st, 1);
        return;
    }
    if (ev->type == MP_INP_SWIPE_RIGHT || ev->type == MP_INP_INTERACT_LEFT) {
        dec_next_scenario(ctx, st, -1);
        return;
    }
    /* Vertical flicks near the rim spin in the direction of the applied torque. */
    if (st->mode == DEC_MODE_WHEEL && !st->wheel_spinning &&
        (ev->type == MP_INP_SWIPE_UP || ev->type == MP_INP_SWIPE_DOWN)) {
        int x = ev->x - ev->dx - 240, y = ev->y - ev->dy - 208;
        if (x * x + y * y <= 145 * 145) {
            dec_activate(ctx, st);
            if (st->wheel_spinning) {
                int torque = x * ev->dy - y * ev->dx;
                float travel = st->wheel_spin_to - st->wheel_spin_from;
                if ((torque > 0 && travel < 0) || (torque < 0 && travel > 0))
                    st->wheel_spin_to = st->wheel_spin_from - travel;
            }
        }
        return;
    }
    if (ev->type == MP_INP_SWIPE_UP && st->mode == DEC_MODE_COIN) { dec_activate(ctx, st); return; }

    if (ev->type != MP_INP_TAP &&
        !(ev->type == MP_INP_DOUBLE_TAP && ctx->now_ms >= st->ui_switch_until)) {
        return;
    }

    /* Top header controls: back circle | prev < | title | next > | right edit */
    if (ev->y < 68) {
        if (ev->x < 62) {
            if (ctx->go_home) ctx->go_home(ctx);
            return;
        }
        if (ev->x < 112) { dec_next_scenario(ctx, st, -1); return; }
        if (ev->x >= 368 && ev->x < 418) { dec_next_scenario(ctx, st, 1); return; }
        if (ev->x >= 418) {
            if (st->mode == DEC_MODE_WHEEL && !st->wheel_spinning) {
                open_wheel_editor(ctx, st);
            } else if (st->mode == DEC_MODE_NUMBER && !st->number_rolling) {
                open_range_editor(ctx, st);
            }
            return;
        }
    }

    /* Bottom 4-mode navigation rail (4 exact 120px columns) */
    if (ev->y >= DEC_NAV_Y) {
        int col = ev->x / DEC_NAV_COL_W;
        if (col >= 0 && col < 4) dec_set_mode(ctx, st, (dec_mode_t)col);
        return;
    }

    /* Mode-specific stage interaction */
    if (st->mode == DEC_MODE_WHEEL) {
        if (ev->y >= 352 && ev->x >= 276 && !st->wheel_spinning) {
            open_wheel_editor(ctx, st);
            return;
        }
        dec_activate(ctx, st);
    } else if (st->mode == DEC_MODE_NUMBER) {
        if (ev->y >= 62 && ev->y < 100 && ev->x >= 120 && ev->x <= 360 && !st->number_rolling) {
            open_range_editor(ctx, st);
            return;
        }
        dec_activate(ctx, st);
    } else if (st->mode == DEC_MODE_COIN) {
        dec_activate(ctx, st);
    } else if (st->mode == DEC_MODE_TOUCH) {
        if (st->touch_phase == DEC_TOUCH_RESULT) {
            sync_scenario(st, en);
            mp_audio_sfx(ctx->audio, MP_SFX_SWITCH);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            return;
        }
        if (st->touch_count < DEC_TOUCH_MAX && ev->y >= 82 && ev->y < DEC_NAV_Y - 12) {
            int16_t tx = (int16_t)mp_clampi(ev->x, 64, MP_LCD_W - 64);
            int16_t ty = (int16_t)mp_clampi(ev->y, 132, DEC_NAV_Y - 68);
            uint8_t slot = st->touch_count++;
            st->touches[slot] = (dec_touch_pt_t){tx, ty, true};
            if (st->touch_count == 1u) {
                st->touch_phase = DEC_TOUCH_WAITING;
                snprintf(st->result, sizeof(st->result), "%s", en ? "1 P" : "1 人");
                snprintf(st->hint, sizeof(st->hint), "%s",
                         en ? "Tap once more for P2" : "再点一处加入第 2 人");
            } else {
                st->touch_phase = DEC_TOUCH_SELECTING;
                st->touch_pick_elapsed = 0u;
                snprintf(st->result, sizeof(st->result), en ? "%u P" : "%u 人",
                         (unsigned)st->touch_count);
                snprintf(st->hint, sizeof(st->hint), "%s", en ? "Picking..." : "抽取中...");
            }
            mp_audio_sfx(ctx->audio, MP_SFX_POP);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
        }
    }
}

static bool lk_back(mp_ctx_t *ctx, void *state)
{
    decision_state_t *st = (decision_state_t *)state;
    if (!st) return false;
    if (st->editor != DEC_EDITOR_NONE) {
        st->editor = DEC_EDITOR_NONE;
        st->ui_switch_until = ctx ? (ctx->now_ms + 360u) : 0u;
        st->editor_error[0] = '\0';
        if (ctx) {
            mp_audio_sfx(ctx->audio, MP_SFX_SWITCH);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        }
        return true;
    }
    return false;
}

static void lk_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb)
{
    decision_state_t *st = (decision_state_t *)state;
    if (!st || !fb) return;
    bool en = ctx ? ctx->lang_en : false;

#ifndef MP_UI_INSPECT
    if (st->editor == DEC_EDITOR_NONE && st->mode == DEC_MODE_WHEEL && !st->wheel_spinning) {
        uint8_t sc = (st->scenario_index < DEC_SCENARIOS) ? st->scenario_index : 0u;
        uint32_t mask = st->wheel_masks[sc];
        if (fb->preserved && st->rend_wheel_valid &&
            st->rend_scenario == sc && st->rend_opt_count == st->wheel_option_count &&
            st->rend_sel == st->wheel_selection_index && st->rend_revealed == st->wheel_revealed &&
            st->rend_en == en && st->rend_mask == mask && st->rend_rot == st->wheel_rotation &&
            strcmp(st->rend_title, st->title) == 0 && strcmp(st->rend_result, st->result) == 0 &&
            strcmp(st->rend_hint, st->hint) == 0) {
            fb->no_change = true;
            return;
        }
        st->rend_wheel_valid = true;
        st->rend_scenario = sc;
        st->rend_opt_count = st->wheel_option_count;
        st->rend_sel = st->wheel_selection_index;
        st->rend_revealed = st->wheel_revealed;
        st->rend_en = en;
        st->rend_mask = mask;
        st->rend_rot = st->wheel_rotation;
        memcpy(st->rend_title, st->title, sizeof(st->rend_title));
        memcpy(st->rend_result, st->result, sizeof(st->rend_result));
        memcpy(st->rend_hint, st->hint, sizeof(st->rend_hint));
    } else {
        st->rend_wheel_valid = false;
    }
#endif

    if (st->editor == DEC_EDITOR_WHEEL) { render_wheel_editor(fb, st, en); return; }
    if (st->editor == DEC_EDITOR_RANGE) { render_range_editor(fb, st, en); return; }

    mp_canvas_clear(fb, DEC_C_BG);

    /* Symmetrical header: back circle (34) | < (84) | centered title (240) | > (396) | edit (446) */
    mp_gfx_fill_circle(fb, 34.0f, 34.0f, 19.0f, DEC_C_SELECTED, 255);
    mp_gfx_stroke_circle(fb, 34.0f, 34.0f, 19.0f, 1.0f, mp_rgb565_rgb(0x2C, 0x2E, 0x34), 220);
    mp_icon_chevron_left(fb, 33, 34, 15, DEC_C_FG);

    mp_icon_chevron_left(fb, 84, 34, 17, DEC_C_TERTIARY);
    mp_font_id_t tf = (mp_font_measure(MP_FONT_LG, st->title) <= 246) ? MP_FONT_LG : MP_FONT_BODY;
    int tlh = mp_font_line_height(tf);
    int title_y = (st->mode == DEC_MODE_TOUCH ? 30 : 34) - tlh / 2;
    mp_font_draw_aligned(fb, tf, 112, title_y, 256, MP_ALIGN_CENTER, st->title, DEC_C_FG, 255);
    mp_icon_chevron_right(fb, 396, 34, 17, DEC_C_TERTIARY);

    if (st->mode == DEC_MODE_WHEEL || st->mode == DEC_MODE_NUMBER) {
        mp_gfx_fill_circle(fb, 446.0f, 34.0f, 19.0f, DEC_C_SELECTED, 255);
        mp_gfx_stroke_circle(fb, 446.0f, 34.0f, 19.0f, 1.0f, mp_rgb565_rgb(0x2C, 0x2E, 0x34), 220);
        draw_pencil_icon(fb, 446.0f, 34.0f, 15.0f, DEC_C_TERTIARY);
    }

    if (st->mode == DEC_MODE_WHEEL) {
        render_wheel_rotor(fb, st, 240, 208, en);

        /* Lower tools bar (y = 356..398) matching home-exact.png */
        if (st->wheel_revealed && !st->wheel_spinning) {
            mp_font_draw(fb, MP_FONT_SM, 28, 369, st->hint, DEC_C_TERTIARY, 255);
        } else {
            draw_swipe_cue(fb, 56.0f, 379.0f, DEC_C_SECONDARY);
            mp_font_draw(fb, MP_FONT_SM, 88, 369, st->hint, DEC_C_SECONDARY, 255);
        }

        char opt_cnt[32];
        snprintf(opt_cnt, sizeof(opt_cnt), en ? "%u choices" : "%u 个选项",
                 (unsigned)st->wheel_option_count);
        draw_pencil_icon(fb, 326.0f, 377.0f, 17.0f, DEC_C_FG);
        mp_font_draw(fb, MP_FONT_SM, 346, 356, en ? "Options" : "选择选项", DEC_C_FG, 255);
        mp_font_draw(fb, MP_FONT_SM, 346, 379, opt_cnt, DEC_C_SECONDARY, 255);
    } else if (st->mode == DEC_MODE_COIN) {
        render_coin_3d(fb, st, 240, 194);
        if (st->coin_revealed && st->result[0]) {
            mp_font_draw_aligned(fb, MP_FONT_LG, 24, 326, 432, MP_ALIGN_CENTER,
                                 st->result, DEC_C_ACCENT, 255);
            mp_font_draw_aligned(fb, MP_FONT_SM, 24, 370, 432, MP_ALIGN_CENTER,
                                 st->hint, DEC_C_SECONDARY, 255);
        } else {
            mp_font_draw_aligned(fb, MP_FONT_SM, 24, 352, 432, MP_ALIGN_CENTER,
                                 st->hint,
                                 st->coin_phase == DEC_COIN_TOSS ? DEC_C_ACCENT : DEC_C_TERTIARY, 255);
        }
    } else if (st->mode == DEC_MODE_NUMBER) {
        char rng[64];
        snprintf(rng, sizeof(rng), "%ld  —  %ld", (long)st->number_min, (long)st->number_max);
        mp_gfx_fill_round_rect(fb, 148, 66, 184, 30, 15, DEC_C_RAISED);
        mp_gfx_stroke_round_rect(fb, 148, 66, 184, 30, 15, 1, mp_rgb565_rgb(0x2B, 0x2D, 0x33), 220);
        mp_font_draw_aligned(fb, MP_FONT_SM, 148, 72, 184, MP_ALIGN_CENTER, rng, DEC_C_TERTIARY, 255);

        render_number_dial(fb, st, 240, 234);
        mp_font_draw_aligned(fb, MP_FONT_SM, 24, 372, 432, MP_ALIGN_CENTER, st->hint,
                             st->number_rolling ? DEC_C_ACCENT : DEC_C_SECONDARY, 255);
    } else {
        render_touch_stage(fb, st, en);
    }

    render_nav_rail(fb, st->mode, en);
}

static void lk_json_escape(const char *src, char *dst, size_t cap)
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

static bool lk_mcp_cmd(mp_ctx_t *ctx, void *state, const char *action, int32_t p1, const char *p2, char *reply, size_t cap)
{
    decision_state_t *st = (decision_state_t *)state;
    (void)p1;
    if (!st || !action || !reply || cap == 0u || strcmp(action, "lucky_draw") != 0) return false;
    bool en = ctx ? ctx->lang_en : false;
    char qesc[96];
    if (p2 && (strcmp(p2, "coin") == 0)) {
        st->mode = DEC_MODE_COIN;
        sync_scenario(st, en);
        dec_activate(ctx, st);
        lk_json_escape(st->title, qesc, sizeof(qesc));
        snprintf(reply, cap, "{\"mode\":\"coin\",\"question\":\"%.80s\"}", qesc);
    } else if (p2 && (strcmp(p2, "dice") == 0 || strcmp(p2, "number") == 0)) {
        st->mode = DEC_MODE_NUMBER;
        st->scenario_by_mode[DEC_MODE_NUMBER] = (strcmp(p2, "dice") == 0) ? 1u : 0u;
        sync_scenario(st, en);
        dec_activate(ctx, st);
        snprintf(reply, cap, "{\"mode\":\"number\",\"range\":[%ld,%ld]}", (long)st->number_min, (long)st->number_max);
    } else if (p2 && (strcmp(p2, "touch") == 0)) {
        st->mode = DEC_MODE_TOUCH;
        sync_scenario(st, en);
        lk_json_escape(st->title, qesc, sizeof(qesc));
        snprintf(reply, cap, "{\"mode\":\"touch\",\"question\":\"%.80s\"}", qesc);
    } else {
        st->mode = DEC_MODE_WHEEL;
        sync_scenario(st, en);
        dec_activate(ctx, st);
        lk_json_escape(st->title, qesc, sizeof(qesc));
        snprintf(reply, cap, "{\"mode\":\"wheel\",\"question\":\"%.80s\"}", qesc);
    }
    return true;
}

static void save_session(void *dst, const void *state)
{
    decision_state_t *v = dst;
    memcpy(dst, state, sizeof(decision_state_t));
    v->touch_count = 0;
    v->touch_winner = -1;
    v->touch_phase = 0;
    v->ui_switch_until = 0;
}

static void restore_session(void *state, const void *src)
{
    memcpy(state, src, sizeof(decision_state_t));
#ifndef MP_UI_INSPECT
    ((decision_state_t *)state)->rend_wheel_valid = false;
#endif
}

const mp_app_desc_t mp_app_lucky = {
    .id = MP_APP_LUCKY,
    .slug = "lucky",
    .name_zh = "小决定",
    .name_en = "Decision",
    .icon = MP_ICO_LUCKY,
    .page = 2,
    .slot = 4,
    .flags = MP_APP_FLAG_NEEDS_IMU,
    .save_session = save_session,
    .restore_session = restore_session,
    .state_size = sizeof(decision_state_t),
    .on_enter = lk_enter,
    .on_exit = lk_exit,
    .on_input = lk_input,
    .on_tick = lk_tick,
    .on_render = lk_render,
    .on_back = lk_back,
    .on_mcp_cmd = lk_mcp_cmd,
};
