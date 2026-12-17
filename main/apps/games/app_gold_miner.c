// SPDX-License-Identifier: Apache-2.0
/**
 * Page 6 Slot 2: Ore Miner / 深矿寻宝 (Lantern Depths · 灯火矿脉)
 * Faithful 480x480 RGB565 mining winch arcade game:
 *  - Live playable Lantern Depths mine shaft on frame 1 ("首钩启钟" clock starts on first drop)
 *  - 5-level progressive campaign:
 *      L1 First Light  (50s, $550, static shaft, first-drop clock)
 *      L2 Heavy Haul   (48s, $950, heavy $550 gold, patrolling winch, Turbo, 3-catch Lucky +$100)
 *      L3 Rail Rush    (47s, $1350, steel-rail moving minecart cycling $120/$260/$420 + lock-on)
 *      L4 Rock Run     (46s, $1580, crossing rocks + cart + TNT blast via tap or IMU shake)
 *      L5 Deep Core    (45s, $1850, moving cart/rocks/diamond, 3s Chain x1.0..x1.5, Gold Rush, Bonus Rush)
 *  - Fixed 16ms swept segment-circle collision physics, curved braided rope,
 *    articulated dual-claw hook, sculpted faceted ores, and R60-safe HUD + bottom action deck.
 */
#include "mp_apps_decl.h"
#include "mp_audio.h"
#include "mp_font.h"
#include "mp_icons.h"
#include "mp_store.h"
#include "mp_theme.h"
#include "mp_ui.h"

#include <stdio.h>
#include <string.h>

/* ---- Physics & Playfield Constants (exact from mosaico-ui game.js) ---- */
#define GM_DEG2RAD_F          0.01745329f
#define GM_ORIGIN_X           240.0f
#define GM_ORIGIN_Y           104.0f
#define GM_PLAYFIELD_SCALE    0.88f
#define GM_MIN_ROPE_LEN       48.0f
#define GM_MAX_ROPE_LEN       326.0f
#define GM_HOOK_RADIUS        11.0f
#define GM_SWING_LIMIT_DEG    60.0f
#define GM_EXTEND_SPEED       0.48f    /* px/ms */
#define GM_EMPTY_RETRACT_SPD  0.56f    /* px/ms */
#define GM_PHYSICS_STEP_MS    16u
#define GM_PERFECT_BONUS      50
#define GM_CHAIN_WIN_MS       3000u
#define GM_PERFECT_CHAIN_MS   3800u
#define GM_RUSH_TRIGGER       3
#define GM_RUSH_DUR_MS        6000u
#define GM_RUSH_SPEED_MULT    1.34f
#define GM_BOOST_MAX          100.0f
#define GM_BOOST_DRAIN_MS     0.080f
#define GM_BOOST_RECOVER_MS   0.015f
#define GM_BOOST_SPEED_MULT   2.25f
#define GM_MISS_JAM_MS        700u
#define GM_ROCK_JAM_MS        360u
#define GM_ROCK_PENALTY_MS    2000u
#define GM_EVENT_NOTICE_MS    960u

#define GM_LEVEL_COUNT        5
#define GM_MAX_ITEMS          8
#define GM_MAX_PARTS          48
#define GM_MAX_RINGS          6
#define GM_MAX_POPS           8

/* ---- Lantern Depths RGB565 Palette (warm umber/crimson/molten-gold/forged-steel) ---- */
#define GM_ITEM_VIS_SCALE     1.24f

#define GM_C_WALL             ((uint16_t)0x0820u) /* #080503 deep obsidian basalt */
#define GM_C_TIMBER_DARK      ((uint16_t)0x28E2u) /* #2C1C10 dark mine beam */
#define GM_C_TIMBER_MID       ((uint16_t)0x4983u) /* #4A311E warm wood plank */
#define GM_C_TIMBER_HI        ((uint16_t)0x6A66u) /* #6E4C30 wood edge highlight */
#define GM_C_RAIL_STEEL       ((uint16_t)0x9D36u) /* #9EA6B0 forged steel rail */
#define GM_C_RAIL_DARK        ((uint16_t)0x39E7u) /* #3B3C3D rail tie */

#define GM_C_GOLD_SPEC        ((uint16_t)0xFFDAu) /* #FFFAD4 molten specular */
#define GM_C_GOLD_HI          ((uint16_t)0xFF0Cu) /* #FFE066 upper crown gold */
#define GM_C_GOLD_BRIGHT      ((uint16_t)0xFE04u) /* #FFC226 warm gold primary */
#define GM_C_GOLD_MID         ((uint16_t)0xF461u) /* #F28C0C rich amber gold */
#define GM_C_GOLD_DEEP        ((uint16_t)0xBA81u) /* #B85008 burnished bronze */
#define GM_C_GOLD_RIM         ((uint16_t)0x7960u) /* #782C04 bronze shadow bevel */
#define GM_C_GOLD_OUT         ((uint16_t)0x1860u) /* #1A0C04 nugget dark outline */

#define GM_C_DIA_OUT          ((uint16_t)0x0928u) /* #0A2640 deep sapphire rim */
#define GM_C_DIA_DEEP         ((uint16_t)0x1377u) /* #116EB8 sapphire pavilion */
#define GM_C_DIA_MID          ((uint16_t)0x365Eu) /* #35C8F5 electric cyan crystal */
#define GM_C_DIA_HI           ((uint16_t)0x9FDFu) /* #9EF8FF ice highlight */

#define GM_C_ROCK_OUT         ((uint16_t)0x1081u) /* #12100F obsidian boulder rim */
#define GM_C_ROCK_DARK        ((uint16_t)0x2945u) /* #2D2A28 basalt shadow */
#define GM_C_ROCK_MID         ((uint16_t)0x5269u) /* #524F4C granite mid */
#define GM_C_ROCK_HI          ((uint16_t)0x7BCFu) /* #7E7B78 chiseled granite */
#define GM_C_ROCK_CRACK       ((uint16_t)0x18C3u) /* #1B1918 deep fissure */

#define GM_C_CART_BODY        ((uint16_t)0x4A69u) /* #4C4E4F cast iron */
#define GM_C_CART_RIM         ((uint16_t)0x8C71u) /* #8E8F90 steel rim */
#define GM_C_CART_DARK        ((uint16_t)0x2124u) /* #232426 shadow iron */
#define GM_C_IRON_OUT         ((uint16_t)0x10A3u) /* #14161A forged iron outline */

#define GM_C_TNT_RED          ((uint16_t)0xD944u) /* #D92B24 dynamite stick */
#define GM_C_TNT_DARK         ((uint16_t)0x88C2u) /* #8A1812 dynamite shade */
#define GM_C_HAT_RED          ((uint16_t)0xD944u) /* #D92B24 crimson hard hat */
#define GM_C_HAT_HI           ((uint16_t)0xF288u) /* #F45042 helmet gloss */
#define GM_C_HAT_DARK         ((uint16_t)0x88C2u) /* #8A1812 helmet brim shade */
#define GM_C_HAT_OUT          ((uint16_t)0x2840u) /* #2A0806 helmet dark outline */
#define GM_C_SKIN             ((uint16_t)0xED6Fu) /* #E8AC7E warm miner skin */
#define GM_C_CHEEK            ((uint16_t)0xE42Du) /* #E0866A rosy cheek & nose */
#define GM_C_BEARD            ((uint16_t)0x20C2u) /* #261810 bushy dark beard */
#define GM_C_BEARD_HI         ((uint16_t)0x4183u) /* #42301C beard warm highlight */
#define GM_C_OVERALL          ((uint16_t)0x2988u) /* #283040 sturdy denim coat */
#define GM_C_OVERALL_HI       ((uint16_t)0x3A4Cu) /* #3E4A60 coat shoulder bevel */
#define GM_C_GLOVE            ((uint16_t)0xEB43u) /* #E86A1E leather work glove */
#define GM_C_ROPE_HI          ((uint16_t)0xFF99u) /* #FFF2CC bright braided rope highlight */
#define GM_C_ROPE_BASE        ((uint16_t)0xE5EEu) /* #E4BC74 high-visibility golden hemp rope */
#define GM_C_ROPE_DARK        ((uint16_t)0x9B66u) /* #986C34 rope twist shadow */
#define GM_C_STEEL_HI         ((uint16_t)0xF7BFu) /* #F2F5F8 honed silver claw */
#define GM_C_STEEL_MID        ((uint16_t)0x9D36u) /* #9EA6B0 forged steel mid */
#define GM_C_STEEL_SHADE      ((uint16_t)0x52CCu) /* #545B63 forged steel shade */
#define GM_C_TURBO_GLOW       ((uint16_t)0xFDC3u) /* #FFB81C electric amber boost */
#define GM_C_ELEC_HI          ((uint16_t)0xFF2Cu) /* #FFE666 electric amber peak */
#define GM_C_STONE_TXT        ((uint16_t)0xB594u) /* #B8B0A6 warm secondary */
#define GM_C_CARD_BG          ((uint16_t)0x1881u) /* #1B130C overlay card */
#define GM_C_CARD_RIM         ((uint16_t)0x6A66u) /* #6E4C30 brass card rim */
#define GM_C_POD_BG           ((uint16_t)0x1061u) /* #120C08 bottom deck pod */
#define GM_C_POD_RIM          ((uint16_t)0x5A04u) /* #5C4024 warm bronze pod rim */

/* ---- Enums ---- */
typedef enum {
    GM_MODE_PLAYING = 0,
    GM_MODE_PAUSED,
    GM_MODE_WON,
    GM_MODE_OVER,
} gm_mode_t;

typedef enum {
    GM_PHASE_SWING = 0,
    GM_PHASE_EXTEND,
    GM_PHASE_RETRACT,
    GM_PHASE_JAM,
} gm_phase_t;

typedef enum {
    GM_KIND_GOLD = 0,
    GM_KIND_DIAMOND,
    GM_KIND_CART,
    GM_KIND_ROCK,
} gm_kind_t;

typedef enum {
    GM_AXIS_NONE = 0,
    GM_AXIS_X,
    GM_AXIS_Y,
} gm_axis_t;

typedef enum {
    GM_EVT_NONE = 0,
    GM_EVT_LAUNCH,
    GM_EVT_CATCH,
    GM_EVT_BANK,
    GM_EVT_STREAK,
    GM_EVT_RUSH,
    GM_EVT_BONUS,
    GM_EVT_BLAST,
    GM_EVT_ROCK,
    GM_EVT_MISS,
    GM_EVT_RECALL,
    GM_EVT_CHAIN_LOST,
} gm_evt_kind_t;

/* ---- Static Level Definitions (exact match to mosaico-ui levels.js) ---- */
typedef struct {
    gm_kind_t kind;
    uint8_t variant;      /* gold: 0=small, 1=medium, 2=large */
    uint8_t priority;     /* 1=obstacle, 2=treasure */
    gm_axis_t axis;
    int16_t value;
    float x, y;
    float radius;
    float size;
    float retract_speed;
    float rotation_deg;
    float min_pos;
    float max_pos;
    float move_speed;     /* signed: initial direction */
} gm_item_def_t;

typedef struct {
    const char *name_zh;
    const char *name_en;
    const char *rule_zh;
    const char *rule_en;
    uint32_t duration_ms;
    int32_t target_score;
    float swing_speed;
    float perfect_ratio;
    float miner_move_range;
    float miner_move_speed;
    uint32_t cart_cycle_ms;
    bool start_clock_on_drop;
    bool turbo_enabled;
    bool streak_enabled;
    bool chain_enabled;
    bool rush_enabled;
    bool finish_on_goal;
    uint8_t blast_charges;
    uint8_t item_count;
    gm_item_def_t items[GM_MAX_ITEMS];
} gm_level_def_t;

static const int16_t s_cart_values[4] = {120, 260, 420, 260};
static const float s_chain_mults[5] = {1.0f, 1.0f, 1.15f, 1.30f, 1.50f};
static const char *const s_chain_labels[5] = {"×1.00", "×1.00", "×1.15", "×1.30", "×1.50"};

static const gm_level_def_t s_levels[GM_LEVEL_COUNT] = {
    /* L1: First Light */
    {
        .name_zh = "微光初探",
        .name_en = "FIRST LIGHT",
        .rule_zh = "首钩启钟 · 抓钻石加金块过关",
        .rule_en = "Clock starts on first drop",
        .duration_ms = 50000u,
        .target_score = 550,
        .swing_speed = 0.034f,
        .perfect_ratio = 0.48f,
        .miner_move_range = 0.0f,
        .miner_move_speed = 0.0f,
        .cart_cycle_ms = 800u,
        .start_clock_on_drop = true,
        .turbo_enabled = false,
        .streak_enabled = false,
        .chain_enabled = false,
        .rush_enabled = false,
        .finish_on_goal = true,
        .blast_charges = 0u,
        .item_count = 4u,
        .items = {
            {GM_KIND_GOLD,    0u, 2u, GM_AXIS_NONE, 140, 150.0f, 230.0f, 20.0f, 36.0f, 0.34f, -7.0f, 0.0f, 0.0f, 0.0f},
            {GM_KIND_DIAMOND, 0u, 2u, GM_AXIS_NONE, 450, 350.0f, 230.0f, 14.0f, 38.0f, 0.44f,  2.0f, 0.0f, 0.0f, 0.0f},
            {GM_KIND_GOLD,    1u, 2u, GM_AXIS_NONE, 300, 112.0f, 390.0f, 27.0f, 50.0f, 0.24f,  7.0f, 0.0f, 0.0f, 0.0f},
            {GM_KIND_GOLD,    0u, 2u, GM_AXIS_NONE, 140, 355.0f, 390.0f, 20.0f, 36.0f, 0.34f,  6.0f, 0.0f, 0.0f, 0.0f},
        }
    },
    /* L2: Heavy Haul */
    {
        .name_zh = "重金拉锯",
        .name_en = "HEAVY HAUL",
        .rule_zh = "解锁长按加速 · 3连抓奖 $100",
        .rule_en = "Hold for Turbo · 3 catches +$100",
        .duration_ms = 48000u,
        .target_score = 950,
        .swing_speed = 0.040f,
        .perfect_ratio = 0.44f,
        .miner_move_range = 28.0f,
        .miner_move_speed = 0.015f,
        .cart_cycle_ms = 800u,
        .start_clock_on_drop = false,
        .turbo_enabled = true,
        .streak_enabled = true,
        .chain_enabled = false,
        .rush_enabled = false,
        .finish_on_goal = true,
        .blast_charges = 0u,
        .item_count = 5u,
        .items = {
            {GM_KIND_GOLD,    0u, 2u, GM_AXIS_NONE, 140, 145.0f, 230.0f, 20.0f, 36.0f, 0.34f, -7.0f, 0.0f, 0.0f, 0.0f},
            {GM_KIND_DIAMOND, 0u, 2u, GM_AXIS_NONE, 450, 350.0f, 230.0f, 14.0f, 38.0f, 0.44f,  2.0f, 0.0f, 0.0f, 0.0f},
            {GM_KIND_GOLD,    1u, 2u, GM_AXIS_NONE, 300, 102.0f, 382.0f, 27.0f, 50.0f, 0.24f,  7.0f, 0.0f, 0.0f, 0.0f},
            {GM_KIND_GOLD,    2u, 2u, GM_AXIS_NONE, 550, 248.0f, 390.0f, 35.0f, 66.0f, 0.13f, -8.0f, 0.0f, 0.0f, 0.0f},
            {GM_KIND_GOLD,    0u, 2u, GM_AXIS_NONE, 140, 382.0f, 380.0f, 20.0f, 36.0f, 0.34f,  6.0f, 0.0f, 0.0f, 0.0f},
        }
    },
    /* L3: Rail Rush */
    {
        .name_zh = "铁轨矿车",
        .name_en = "RAIL RUSH",
        .rule_zh = "矿车实时变价 · 抓中瞬间锁价",
        .rule_en = "Cart value locks on contact ($420!)",
        .duration_ms = 47000u,
        .target_score = 1350,
        .swing_speed = 0.045f,
        .perfect_ratio = 0.40f,
        .miner_move_range = 0.0f,
        .miner_move_speed = 0.0f,
        .cart_cycle_ms = 1000u,
        .start_clock_on_drop = false,
        .turbo_enabled = true,
        .streak_enabled = true,
        .chain_enabled = false,
        .rush_enabled = false,
        .finish_on_goal = true,
        .blast_charges = 0u,
        .item_count = 6u,
        .items = {
            {GM_KIND_GOLD,    0u, 2u, GM_AXIS_NONE, 140, 145.0f, 225.0f, 20.0f, 36.0f, 0.34f,  6.0f,   0.0f,   0.0f, 0.0f},
            {GM_KIND_DIAMOND, 0u, 2u, GM_AXIS_NONE, 450, 350.0f, 235.0f, 14.0f, 38.0f, 0.44f, -3.0f,   0.0f,   0.0f, 0.0f},
            {GM_KIND_CART,    0u, 2u, GM_AXIS_X,    120, 235.0f, 300.0f, 23.0f, 48.0f, 0.20f,  0.0f, 190.0f, 290.0f, 0.022f},
            {GM_KIND_GOLD,    1u, 2u, GM_AXIS_NONE, 300, 100.0f, 385.0f, 27.0f, 50.0f, 0.24f, -8.0f,   0.0f,   0.0f, 0.0f},
            {GM_KIND_GOLD,    2u, 2u, GM_AXIS_NONE, 550, 245.0f, 390.0f, 35.0f, 66.0f, 0.13f,  9.0f,   0.0f,   0.0f, 0.0f},
            {GM_KIND_GOLD,    0u, 2u, GM_AXIS_NONE, 140, 390.0f, 380.0f, 20.0f, 36.0f, 0.34f, -4.0f,   0.0f,   0.0f, 0.0f},
        }
    },
    /* L4: Rock Run */
    {
        .name_zh = "爆破突围",
        .name_en = "ROCK RUN",
        .rule_zh = "巡逻巨石挡路 · 点炸药或摇一摇炸石",
        .rule_en = "Patrolling rocks · Tap TNT or Shake",
        .duration_ms = 46000u,
        .target_score = 1580,
        .swing_speed = 0.049f,
        .perfect_ratio = 0.37f,
        .miner_move_range = 0.0f,
        .miner_move_speed = 0.0f,
        .cart_cycle_ms = 900u,
        .start_clock_on_drop = false,
        .turbo_enabled = true,
        .streak_enabled = false,
        .chain_enabled = false,
        .rush_enabled = false,
        .finish_on_goal = true,
        .blast_charges = 1u,
        .item_count = 8u,
        .items = {
            {GM_KIND_GOLD,    0u, 2u, GM_AXIS_NONE, 160, 100.0f, 250.0f, 20.0f, 36.0f, 0.34f,  6.0f,   0.0f,   0.0f,  0.0f},
            {GM_KIND_DIAMOND, 0u, 2u, GM_AXIS_NONE, 450, 320.0f, 205.0f, 14.0f, 38.0f, 0.44f,  3.0f,   0.0f,   0.0f,  0.0f},
            {GM_KIND_CART,    0u, 2u, GM_AXIS_X,    120, 249.0f, 250.0f, 23.0f, 48.0f, 0.20f,  0.0f, 225.0f, 275.0f,  0.028f},
            {GM_KIND_ROCK,    0u, 1u, GM_AXIS_Y,     20, 165.0f, 260.0f, 28.0f, 55.0f, 0.10f, -8.0f, 240.0f, 305.0f,  0.034f},
            {GM_KIND_GOLD,    1u, 2u, GM_AXIS_NONE, 300,  90.0f, 390.0f, 27.0f, 50.0f, 0.24f,  9.0f,   0.0f,   0.0f,  0.0f},
            {GM_KIND_GOLD,    2u, 2u, GM_AXIS_NONE, 550, 250.0f, 390.0f, 35.0f, 66.0f, 0.13f, -7.0f,   0.0f,   0.0f,  0.0f},
            {GM_KIND_GOLD,    0u, 2u, GM_AXIS_NONE, 140, 395.0f, 390.0f, 20.0f, 36.0f, 0.34f, -6.0f,   0.0f,   0.0f,  0.0f},
            {GM_KIND_ROCK,    0u, 1u, GM_AXIS_Y,     20, 330.0f, 280.0f, 30.0f, 59.0f, 0.10f,  8.0f, 260.0f, 305.0f, -0.030f},
        }
    },
    /* L5: Deep Core */
    {
        .name_zh = "深渊矿心",
        .name_en = "DEEP CORE",
        .rule_zh = "3秒连击倍率 + GOLD RUSH 全开",
        .rule_en = "3s Chain ×1.5 + 6s Gold Rush",
        .duration_ms = 45000u,
        .target_score = 1850,
        .swing_speed = 0.052f,
        .perfect_ratio = 0.35f,
        .miner_move_range = 0.0f,
        .miner_move_speed = 0.0f,
        .cart_cycle_ms = 800u,
        .start_clock_on_drop = false,
        .turbo_enabled = true,
        .streak_enabled = false,
        .chain_enabled = true,
        .rush_enabled = true,
        .finish_on_goal = false,
        .blast_charges = 1u,
        .item_count = 8u,
        .items = {
            {GM_KIND_GOLD,    0u, 2u, GM_AXIS_NONE, 140, 150.0f, 225.0f, 20.0f, 36.0f, 0.34f,  6.0f,   0.0f,   0.0f,  0.0f},
            {GM_KIND_ROCK,    0u, 1u, GM_AXIS_Y,     20,  65.0f, 245.0f, 28.0f, 55.0f, 0.10f, -8.0f, 210.0f, 300.0f,  0.030f},
            {GM_KIND_DIAMOND, 0u, 2u, GM_AXIS_Y,    450, 315.0f, 264.0f, 14.0f, 38.0f, 0.44f,  3.0f, 220.0f, 320.0f,  0.025f},
            {GM_KIND_CART,    0u, 2u, GM_AXIS_X,    120, 230.0f, 300.0f, 23.0f, 48.0f, 0.20f,  0.0f, 190.0f, 270.0f,  0.034f},
            {GM_KIND_GOLD,    1u, 2u, GM_AXIS_NONE, 300, 380.0f, 380.0f, 27.0f, 50.0f, 0.24f,  9.0f,   0.0f,   0.0f,  0.0f},
            {GM_KIND_GOLD,    2u, 2u, GM_AXIS_NONE, 550, 140.0f, 390.0f, 35.0f, 66.0f, 0.13f, -7.0f,   0.0f,   0.0f,  0.0f},
            {GM_KIND_GOLD,    0u, 2u, GM_AXIS_NONE, 140, 300.0f, 410.0f, 20.0f, 36.0f, 0.34f, -6.0f,   0.0f,   0.0f,  0.0f},
            {GM_KIND_ROCK,    0u, 1u, GM_AXIS_Y,     20, 430.0f, 260.0f, 30.0f, 59.0f, 0.10f,  8.0f, 215.0f, 300.0f, -0.032f},
        }
    }
};

/* ---- Runtime Structures ---- */
typedef struct {
    gm_kind_t kind;
    uint8_t variant;
    uint8_t priority;
    gm_axis_t axis;
    int16_t value;
    int16_t locked_value;   /* 0 = unlocked */
    float x, y;
    float radius;
    float size;
    float retract_speed;
    float rotation_deg;
    float min_pos;
    float max_pos;
    float move_speed;       /* always >= 0 */
    int8_t dir;             /* -1 or +1 */
    bool collected;
    bool blasted;
} gm_item_t;

typedef struct {
    float x, y;
    float vx, vy;
    float r;
    uint16_t age_ms;
    uint16_t life_ms;
    uint16_t color;
    uint8_t kind;           /* 0=spark dot, 1=ember streak, 2=boom fireball, 3=rock shard */
    bool active;
} gm_part_t;

typedef struct {
    float x, y;
    float r_start;
    float r_end;
    float thickness;
    uint16_t age_ms;
    uint16_t life_ms;
    uint16_t color;
    bool active;
} gm_ring_t;

typedef struct {
    float x, y;
    uint16_t age_ms;
    uint16_t life_ms;
    uint16_t color;
    char text[28];
    bool active;
} gm_pop_t;

typedef struct {
    gm_mode_t mode;
    gm_phase_t phase;
    uint8_t level_idx;      /* 0..4 */
    uint8_t highest_cleared;/* 0..5 */

    int32_t score;
    int32_t target_score;
    uint32_t duration_ms;
    uint32_t remaining_ms;
    uint32_t elapsed_ms;
    uint32_t anim_ms;
    uint32_t physics_carry_ms;
    bool clock_started;
    bool time_expired;

    float origin_x;
    int8_t origin_dir;
    float angle_deg;
    int8_t swing_dir;
    float rope_len;
    float jaw_open;         /* 0.0f clamped .. 1.0f wide open */

    int8_t caught_idx;      /* -1 if none */
    bool caught_perfect;
    bool recalled;

    int8_t chain;
    uint32_t chain_win_ms;
    uint32_t chain_win_limit_ms;
    bool chain_locked;
    uint32_t rush_rem_ms;
    bool bonus_mode;

    int8_t streak;
    int8_t blast_charges;
    float boost_energy;
    bool boosting;
    uint32_t jam_rem_ms;

    /* Visual feedback & juice */
    gm_evt_kind_t evt_kind;
    uint32_t evt_rem_ms;
    uint32_t shake_ms;
    uint32_t impact_flash_ms;
    uint16_t impact_color;
    uint32_t turbo_spark_acc_ms;
    uint32_t toast_ms;
    uint16_t toast_color;
    char toast_text[64];

    /* Round statistics */
    int16_t drops;
    int16_t hits;
    int16_t misses;
    int16_t perfect_hits;
    int16_t max_chain;
    int16_t blasts;
    int16_t time_bonus;

    /* Input guard */
    bool touch_held;
    bool boot_held;
    bool ia_l_held;
    bool ia_r_held;
    bool turbo_used_in_hold;
    bool boot_down_acted;
    uint16_t suppress_drop_ms;
    uint16_t overlay_guard_ms;

    uint8_t item_count;
    gm_item_t items[GM_MAX_ITEMS];
    gm_part_t parts[GM_MAX_PARTS];
    gm_ring_t rings[GM_MAX_RINGS];
    gm_pop_t pops[GM_MAX_POPS];

    uint32_t rng;

    /* Cached static 480-row cavern strata & rock wall bounds (in PSRAM app arena). */
    bool bg_lut_ready;
    uint16_t bg_base[480];
    uint16_t bg_wl[480];
    uint16_t bg_wr[480];
} miner_state_t;

_Static_assert(sizeof(miner_state_t) <= MP_APP_STATE_ARENA_BYTES, "miner_state_t exceeds 64 KiB arena");

/* ---- Pure-Float Helpers (zero double) ---- */
static inline float gm_absf(float x)
{
    return x < 0.0f ? -x : x;
}

static inline uint32_t gm_rng(miner_state_t *st)
{
    st->rng = st->rng * 1664525u + 1013904223u;
    return st->rng >> 8;
}

static inline float gm_rngf(miner_state_t *st)
{
    return (float)(gm_rng(st) & 0xFFFFu) * (1.0f / 65536.0f);
}

static inline float gm_sx(float wx)
{
    return GM_ORIGIN_X + (wx - GM_ORIGIN_X) * GM_PLAYFIELD_SCALE;
}

static inline float gm_sy(float wy)
{
    return GM_ORIGIN_Y + (wy - GM_ORIGIN_Y) * GM_PLAYFIELD_SCALE;
}

static inline int32_t gm_round_to_ten(float v)
{
    int32_t q = (int32_t)((v + 5.0f) * 0.1f);
    return q * 10;
}

static inline void gm_rot(float cx, float cy, float lx, float ly,
                          float cs, float sn, float *ox, float *oy)
{
    *ox = cx + lx * cs - ly * sn;
    *oy = cy + lx * sn + ly * cs;
}

static void gm_fill_poly(mp_canvas_t *fb, const float *xs, const float *ys,
                         int count, uint16_t color, uint8_t alpha)
{
    if (count < 3 || alpha == 0u) return;
    float cx = 0.0f, cy = 0.0f;
    float inv = 1.0f / (float)count;
    for (int i = 0; i < count; i++) {
        cx += xs[i];
        cy += ys[i];
    }
    cx *= inv;
    cy *= inv;
    for (int i = 0; i < count; i++) {
        int j = (i + 1 < count) ? (i + 1) : 0;
        mp_gfx_fill_tri(fb, cx, cy, xs[i], ys[i], xs[j], ys[j], color, alpha);
    }
}

static void gm_stroke_poly(mp_canvas_t *fb, const float *xs, const float *ys,
                           int count, float thickness, uint16_t color, uint8_t alpha)
{
    if (count < 2 || alpha == 0u) return;
    for (int i = 0; i < count; i++) {
        int j = (i + 1 < count) ? (i + 1) : 0;
        mp_gfx_line(fb, xs[i], ys[i], xs[j], ys[j], thickness, color, alpha);
    }
}

static void gm_hook_pt(float angle_deg, float rope_len, float origin_x, float *hx, float *hy)
{
    float rad = angle_deg * GM_DEG2RAD_F;
    *hx = origin_x + mp_sinf(rad) * rope_len;
    *hy = GM_ORIGIN_Y + mp_cosf(rad) * rope_len;
}

static float gm_max_reach(float angle_deg, float origin_x)
{
    float rad = angle_deg * GM_DEG2RAD_F;
    float dx = mp_sinf(rad);
    float dy = mp_cosf(rad);
    float inset = GM_HOOK_RADIUS + 4.0f;
    float x_lim = 10000.0f;
    if (dx > 0.001f) {
        x_lim = (480.0f - inset - origin_x) / dx;
    } else if (dx < -0.001f) {
        x_lim = (inset - origin_x) / dx;
    }
    float dy_safe = (dy > 0.001f) ? dy : 0.001f;
    float y_lim = (480.0f - inset - GM_ORIGIN_Y) / dy_safe;
    float reach = GM_MAX_ROPE_LEN;
    if (x_lim < reach) reach = x_lim;
    if (y_lim < reach) reach = y_lim;
    return reach;
}

static float gm_dist_to_seg(float px, float py, float ax, float ay, float bx, float by)
{
    float dx = bx - ax;
    float dy = by - ay;
    float len2 = dx * dx + dy * dy;
    if (len2 < 1e-5f) {
        float ex = px - ax, ey = py - ay;
        return mp_sqrtf(ex * ex + ey * ey);
    }
    float t = mp_clampf(((px - ax) * dx + (py - ay) * dy) / len2, 0.0f, 1.0f);
    float ex = px - (ax + t * dx);
    float ey = py - (ay + t * dy);
    return mp_sqrtf(ex * ex + ey * ey);
}

/* Returns entry ratio in [0..1] if segment [start..end] intersects circle(0,0,radius), else -1.0f */
static float gm_seg_entry_ratio(float sx, float sy, float ex, float ey, float radius)
{
    float dx = ex - sx;
    float dy = ey - sy;
    float a = dx * dx + dy * dy;
    float r2 = radius * radius;
    float c = sx * sx + sy * sy - r2;
    if (c <= 0.0f) return 0.0f;
    if (a < 1e-6f) return -1.0f;
    float b = 2.0f * (sx * dx + sy * dy);
    float disc = b * b - 4.0f * a * c;
    if (disc < 0.0f) return -1.0f;
    float entry = (-b - mp_sqrtf(disc)) / (2.0f * a);
    if (entry >= 0.0f && entry <= 1.0f) return entry;
    return -1.0f;
}

static int16_t gm_cart_value_at(const gm_level_def_t *lv, uint32_t ms)
{
    uint32_t cyc = lv->cart_cycle_ms > 0u ? lv->cart_cycle_ms : 800u;
    uint32_t idx = (ms / cyc) & 3u;
    return s_cart_values[idx];
}

static inline bool gm_can_blast(const miner_state_t *st)
{
    return st->mode == GM_MODE_PLAYING &&
           st->phase == GM_PHASE_RETRACT &&
           st->caught_idx >= 0 &&
           st->caught_idx < (int8_t)st->item_count &&
           st->items[st->caught_idx].kind == GM_KIND_ROCK &&
           st->blast_charges > 0;
}

static inline bool gm_can_boost(const miner_state_t *st)
{
    const gm_level_def_t *lv = &s_levels[st->level_idx];
    if (!lv->turbo_enabled || st->mode != GM_MODE_PLAYING || st->phase != GM_PHASE_RETRACT) return false;
    if (st->boost_energy <= 0.5f) return false;
    if (st->caught_idx >= 0 && st->caught_idx < (int8_t)st->item_count &&
        st->items[st->caught_idx].kind == GM_KIND_ROCK && st->blast_charges > 0) {
        return false;
    }
    return true;
}

static inline bool gm_rush_active(const miner_state_t *st)
{
    return st->bonus_mode || st->rush_rem_ms > 0u;
}

/* ---- FX Spawners ---- */
static void gm_set_toast(miner_state_t *st, const char *txt, uint16_t col, uint32_t dur_ms)
{
    if (!txt) return;
    snprintf(st->toast_text, sizeof(st->toast_text), "%s", txt);
    st->toast_color = col;
    st->toast_ms = dur_ms;
}

static void gm_spawn_pop(miner_state_t *st, float sx, float sy, const char *txt, uint16_t col, uint16_t life_ms)
{
    int slot = 0;
    uint16_t oldest = 0u;
    for (int i = 0; i < GM_MAX_POPS; i++) {
        if (!st->pops[i].active) { slot = i; break; }
        if (st->pops[i].age_ms >= oldest) { oldest = st->pops[i].age_ms; slot = i; }
    }
    gm_pop_t *p = &st->pops[slot];
    p->x = mp_clampf(sx, 86.0f, 394.0f);
    p->y = mp_clampf(sy, 118.0f, 392.0f);
    p->age_ms = 0u;
    p->life_ms = life_ms;
    p->color = col;
    snprintf(p->text, sizeof(p->text), "%.*s", (int)(sizeof(p->text) - 1u), txt);
    p->active = true;
}

static void gm_spawn_ring(miner_state_t *st, float sx, float sy, float r0, float r1,
                          float thick, uint16_t col, uint16_t life_ms)
{
    int slot = 0;
    uint16_t oldest = 0u;
    for (int i = 0; i < GM_MAX_RINGS; i++) {
        if (!st->rings[i].active) { slot = i; break; }
        if (st->rings[i].age_ms >= oldest) { oldest = st->rings[i].age_ms; slot = i; }
    }
    gm_ring_t *r = &st->rings[slot];
    r->x = sx;
    r->y = sy;
    r->r_start = r0;
    r->r_end = r1;
    r->thickness = thick;
    r->age_ms = 0u;
    r->life_ms = life_ms;
    r->color = col;
    r->active = true;
}

static void gm_spawn_part(miner_state_t *st, float sx, float sy, float vx, float vy,
                          float rad, uint16_t col, uint16_t life_ms, uint8_t kind)
{
    int slot = 0;
    uint16_t max_age = 0u;
    for (int i = 0; i < GM_MAX_PARTS; i++) {
        if (!st->parts[i].active) { slot = i; break; }
        if (st->parts[i].age_ms >= max_age) { max_age = st->parts[i].age_ms; slot = i; }
    }
    gm_part_t *p = &st->parts[slot];
    p->x = sx;
    p->y = sy;
    p->vx = vx;
    p->vy = vy;
    p->r = rad;
    p->age_ms = 0u;
    p->life_ms = life_ms;
    p->color = col;
    p->kind = kind;
    p->active = true;
}

static void gm_burst_sparks(miner_state_t *st, float sx, float sy, uint16_t col_a, uint16_t col_b, int count)
{
    for (int i = 0; i < count; i++) {
        float ang = (float)i * (6.2831853f / (float)count) + gm_rngf(st) * 0.45f;
        float spd = 55.0f + gm_rngf(st) * 115.0f;
        uint16_t col = (i & 1) ? col_b : col_a;
        gm_spawn_part(st, sx, sy, mp_cosf(ang) * spd, mp_sinf(ang) * spd - 20.0f,
                      2.0f + gm_rngf(st) * 2.2f, col, (uint16_t)(280u + (gm_rng(st) % 240u)),
                      (i & 1) ? 1u : 0u);
    }
}

static void gm_burst_blast(miner_state_t *st, float sx, float sy)
{
    gm_spawn_ring(st, sx, sy, 10.0f, 64.0f, 5.0f, MP_C_ORANGE, 380u);
    gm_spawn_ring(st, sx, sy, 6.0f, 44.0f, 3.0f, GM_C_GOLD_BRIGHT, 280u);
    /* Fiery boom cores */
    for (int i = 0; i < 6; i++) {
        float ang = gm_rngf(st) * 6.2831853f;
        float spd = 16.0f + gm_rngf(st) * 44.0f;
        gm_spawn_part(st, sx, sy, mp_cosf(ang) * spd, mp_sinf(ang) * spd,
                      12.0f + gm_rngf(st) * 8.0f, MP_C_ORANGE, (uint16_t)(320u + (gm_rng(st) % 180u)), 2u);
    }
    /* Embers & granite shrapnel */
    for (int i = 0; i < 20; i++) {
        float ang = gm_rngf(st) * 6.2831853f;
        float spd = 75.0f + gm_rngf(st) * 170.0f;
        bool is_rock = (i % 3 == 0);
        uint16_t col = is_rock ? GM_C_ROCK_HI : ((i & 1) ? GM_C_GOLD_BRIGHT : MP_C_ORANGE);
        gm_spawn_part(st, sx, sy, mp_cosf(ang) * spd, mp_sinf(ang) * spd - 30.0f,
                      is_rock ? (3.2f + gm_rngf(st) * 2.4f) : (2.2f + gm_rngf(st) * 2.0f),
                      col, (uint16_t)(420u + (gm_rng(st) % 300u)), is_rock ? 3u : 1u);
    }
    st->shake_ms = 320u;
    st->impact_flash_ms = 210u;
    st->impact_color = MP_C_ORANGE;
}

static void gm_stop_haptic_pwm(mp_ctx_t *ctx)
{
    if (ctx && ctx->haptic_pwm) ctx->haptic_pwm(ctx, 0u);
}

/* ---- Core Game Engine (100% ported from mosaico-ui game.js) ---- */
static void gm_clear_chain(miner_state_t *st, bool notify, bool en)
{
    if (st->chain > 0 && notify) {
        st->evt_kind = GM_EVT_CHAIN_LOST;
        st->evt_rem_ms = GM_EVENT_NOTICE_MS;
        gm_set_toast(st, en ? "CHAIN LOST" : "连击中断", MP_C_TEXT_SEC, 1200u);
    }
    st->chain = 0;
    st->chain_win_ms = 0u;
    st->chain_win_limit_ms = GM_CHAIN_WIN_MS;
    st->chain_locked = false;
}

static void gm_load_level(mp_ctx_t *ctx, miner_state_t *st, uint8_t level_idx)
{
    if (level_idx >= GM_LEVEL_COUNT) level_idx = 0u;
    const gm_level_def_t *lv = &s_levels[level_idx];

    gm_stop_haptic_pwm(ctx);

    st->level_idx = level_idx;
    st->mode = GM_MODE_PLAYING;
    st->phase = GM_PHASE_SWING;
    st->score = 0;
    st->target_score = lv->target_score;
    st->duration_ms = lv->duration_ms;
    st->remaining_ms = lv->duration_ms;
    st->elapsed_ms = 0u;
    st->physics_carry_ms = 0u;
    st->clock_started = !lv->start_clock_on_drop;
    st->time_expired = false;

    st->origin_x = GM_ORIGIN_X;
    st->origin_dir = 1;
    /* Start at a dynamic live angle (-32 deg swinging right) so frame 1 looks alive! */
    st->angle_deg = -32.0f;
    st->swing_dir = 1;
    st->rope_len = GM_MIN_ROPE_LEN;
    st->jaw_open = 1.0f;

    st->caught_idx = -1;
    st->caught_perfect = false;
    st->recalled = false;

    st->chain = 0;
    st->chain_win_ms = 0u;
    st->chain_win_limit_ms = GM_CHAIN_WIN_MS;
    st->chain_locked = false;
    st->rush_rem_ms = 0u;
    st->bonus_mode = false;

    st->streak = 0;
    st->blast_charges = (int8_t)lv->blast_charges;
    st->boost_energy = GM_BOOST_MAX;
    st->boosting = false;
    st->jam_rem_ms = 0u;

    st->evt_kind = GM_EVT_NONE;
    st->evt_rem_ms = 0u;
    st->shake_ms = 0u;
    st->impact_flash_ms = 0u;
    st->toast_ms = 0u;
    st->toast_text[0] = '\0';

    st->drops = 0;
    st->hits = 0;
    st->misses = 0;
    st->perfect_hits = 0;
    st->max_chain = 0;
    st->blasts = 0;
    st->time_bonus = 0;

    st->touch_held = false;
    st->boot_held = false;
    st->turbo_used_in_hold = false;
    st->boot_down_acted = false;
    st->suppress_drop_ms = 0u;
    st->overlay_guard_ms = 0u;

    st->item_count = lv->item_count;
    for (uint8_t i = 0u; i < lv->item_count; i++) {
        const gm_item_def_t *d = &lv->items[i];
        gm_item_t *it = &st->items[i];
        it->kind = d->kind;
        it->variant = d->variant;
        it->priority = d->priority;
        it->axis = d->axis;
        it->value = d->value;
        it->locked_value = 0;
        it->x = d->x;
        it->y = d->y;
        it->radius = d->radius;
        it->size = d->size;
        it->retract_speed = d->retract_speed;
        it->rotation_deg = d->rotation_deg;
        it->min_pos = d->min_pos;
        it->max_pos = d->max_pos;
        it->dir = (d->move_speed < 0.0f) ? -1 : 1;
        it->move_speed = gm_absf(d->move_speed);
        it->collected = false;
        it->blasted = false;
    }

    memset(st->parts, 0, sizeof(st->parts));
    memset(st->rings, 0, sizeof(st->rings));
    memset(st->pops, 0, sizeof(st->pops));

    /* Show crisp level intro toast on levels 2-5 */
    if (level_idx > 0u) {
        bool en = ctx && ctx->lang_en;
        gm_set_toast(st, en ? lv->rule_en : lv->rule_zh, GM_C_GOLD_BRIGHT, 2400u);
    }
}

static void gm_commit_best(mp_ctx_t *ctx, int32_t score)
{
    if (!ctx || !ctx->store || score <= 0) return;
    if ((uint32_t)score > ctx->store->best_copycat) {
        ctx->store->best_copycat = (uint32_t)score;
        if (ctx->request_save) ctx->request_save(ctx);
    }
}

static void gm_finish_round(mp_ctx_t *ctx, miner_state_t *st, bool cleared)
{
    gm_stop_haptic_pwm(ctx);
    st->time_bonus = 0;
    if (cleared && st->score >= st->target_score && st->remaining_ms > 0u) {
        int32_t tb = (int32_t)(st->remaining_ms / 1000u) * 10;
        st->score += tb;
        st->time_bonus = (int16_t)tb;
        st->remaining_ms = 0u;
        st->time_expired = true;
    }
    bool won = (st->score >= st->target_score);
    st->mode = won ? GM_MODE_WON : GM_MODE_OVER;
    st->phase = GM_PHASE_SWING;
    st->rope_len = GM_MIN_ROPE_LEN;
    st->caught_idx = -1;
    st->boosting = false;
    st->chain_locked = false;
    st->touch_held = false;
    st->boot_held = false;
    st->turbo_used_in_hold = false;
    st->overlay_guard_ms = 450u;

    gm_commit_best(ctx, st->score);
    if (won) {
        if ((uint8_t)(st->level_idx + 1u) > st->highest_cleared) {
            st->highest_cleared = (uint8_t)(st->level_idx + 1u);
        }
        mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_SUCCESS);
        if (ctx && ctx->audio) {
            mp_audio_note(ctx->audio, MP_WAVE_TRI, 523.25f, 1046.5f, 220u, 0.25f);
        }
        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
    } else {
        mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_ERROR);
        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_HEAVY);
    }
}

static void gm_enter_jam(mp_ctx_t *ctx, miner_state_t *st, uint32_t dur_ms)
{
    gm_stop_haptic_pwm(ctx);
    st->phase = GM_PHASE_JAM;
    st->jam_rem_ms = dur_ms;
    st->rope_len = GM_MIN_ROPE_LEN;
    st->caught_idx = -1;
    st->boosting = false;
    st->recalled = false;
}

static void gm_collect_caught(mp_ctx_t *ctx, miner_state_t *st)
{
    if (st->caught_idx < 0 || (uint8_t)st->caught_idx >= st->item_count) return;
    gm_item_t *it = &st->items[st->caught_idx];
    if (it->collected) return;
    const gm_level_def_t *lv = &s_levels[st->level_idx];
    bool en = ctx && ctx->lang_en;

    it->collected = true;
    float pop_x = gm_sx(st->origin_x);
    float pop_y = 148.0f;

    if (it->kind == GM_KIND_ROCK) {
        int32_t before = st->score;
        st->score += it->value;
        gm_commit_best(ctx, st->score);
        st->remaining_ms = (st->remaining_ms > GM_ROCK_PENALTY_MS) ? (st->remaining_ms - GM_ROCK_PENALTY_MS) : 0u;
        st->time_expired = (st->remaining_ms == 0u);
        gm_clear_chain(st, false, en);
        st->streak = 0;

        bool reached = (before < st->target_score && st->score >= st->target_score);
        if (reached && lv->finish_on_goal) {
            gm_finish_round(ctx, st, true);
            return;
        }
        char buf[32];
        if (reached) {
            st->bonus_mode = true;
            if (st->remaining_ms > st->rush_rem_ms) st->rush_rem_ms = st->remaining_ms;
            st->evt_kind = GM_EVT_BONUS;
            st->evt_rem_ms = GM_EVENT_NOTICE_MS;
            gm_set_toast(st, en ? "GOAL! BONUS RUSH!" : "达标! BONUS RUSH!", MP_C_OK, 1800u);
            gm_spawn_pop(st, pop_x, pop_y, "+$20", MP_C_OK, 950u);
        } else {
            st->evt_kind = GM_EVT_ROCK;
            st->evt_rem_ms = GM_EVENT_NOTICE_MS;
            st->shake_ms = 180u;
            snprintf(buf, sizeof(buf), en ? "ROCK +$%d · -2s" : "巨石 +$%d · -2秒", (int)it->value);
            gm_set_toast(st, buf, MP_C_ORANGE, 1400u);
            gm_spawn_pop(st, pop_x, pop_y, en ? "+$20 -2s" : "+$20 -2秒", MP_C_ORANGE, 950u);
            mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_ERROR);
            if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_HEAVY);
        }
        gm_enter_jam(ctx, st, GM_ROCK_JAM_MS);
        return;
    }

    bool was_perfect = st->caught_perfect;
    int8_t next_chain = 0;
    if (lv->chain_enabled) {
        next_chain = (st->chain_locked && st->chain > 0) ? (int8_t)(st->chain + 1) : 1;
        if (next_chain > 4) next_chain = 4;
    }
    float mult = s_chain_mults[next_chain];
    int32_t combo_val = gm_round_to_ten((float)it->value * mult);
    int32_t awarded = combo_val + (was_perfect ? GM_PERFECT_BONUS : 0);
    int32_t before = st->score;

    st->chain = next_chain;
    if (st->chain > st->max_chain) st->max_chain = st->chain;
    st->chain_win_limit_ms = was_perfect ? GM_PERFECT_CHAIN_MS : GM_CHAIN_WIN_MS;
    st->chain_win_ms = lv->chain_enabled ? st->chain_win_limit_ms : 0u;
    st->chain_locked = false;
    st->score += awarded;
    gm_commit_best(ctx, st->score);

    int32_t streak_bonus = 0;
    if (lv->streak_enabled) {
        st->streak++;
        if (st->streak >= 3) {
            streak_bonus = 100;
            st->streak = 0;
            st->score += streak_bonus;
            gm_commit_best(ctx, st->score);
        }
    }
    if (was_perfect) st->perfect_hits++;

    bool reached = (before < st->target_score && st->score >= st->target_score);
    gm_stop_haptic_pwm(ctx);
    st->phase = GM_PHASE_SWING;
    st->rope_len = GM_MIN_ROPE_LEN;
    st->caught_idx = -1;
    st->caught_perfect = false;
    st->boosting = false;
    st->recalled = false;

    gm_burst_sparks(st, pop_x, 118.0f, GM_C_GOLD_BRIGHT,
                    (it->kind == GM_KIND_DIAMOND) ? GM_C_DIA_MID : MP_C_WHITE, 14);
    gm_spawn_ring(st, pop_x, 118.0f, 8.0f, 38.0f, 2.6f, GM_C_GOLD_BRIGHT, 320u);

    if (reached && lv->finish_on_goal) {
        gm_finish_round(ctx, st, true);
        return;
    }

    char pop_buf[28];
    char toast_buf[64];
    if (reached) {
        st->bonus_mode = true;
        if (st->remaining_ms > st->rush_rem_ms) st->rush_rem_ms = st->remaining_ms;
        st->evt_kind = GM_EVT_BONUS;
        st->evt_rem_ms = GM_EVENT_NOTICE_MS;
        snprintf(pop_buf, sizeof(pop_buf), "+$%d", (int)(awarded + streak_bonus));
        gm_spawn_pop(st, pop_x, pop_y, pop_buf, MP_C_OK, 1050u);
        gm_set_toast(st, en ? "GOAL! BONUS RUSH!" : "达标! BONUS RUSH!", MP_C_OK, 2000u);
        mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_SUCCESS);
        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
    } else if (streak_bonus > 0) {
        st->evt_kind = GM_EVT_STREAK;
        st->evt_rem_ms = GM_EVENT_NOTICE_MS;
        snprintf(pop_buf, sizeof(pop_buf), "+$%d +$100!", (int)awarded);
        gm_spawn_pop(st, pop_x, pop_y, pop_buf, GM_C_GOLD_BRIGHT, 1100u);
        gm_set_toast(st, en ? "LUCKY 3! +$100" : "3连击! +$100", GM_C_GOLD_BRIGHT, 1800u);
        mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_SUCCESS);
        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
    } else if (lv->rush_enabled && st->chain >= GM_RUSH_TRIGGER) {
        st->rush_rem_ms = GM_RUSH_DUR_MS;
        st->evt_kind = GM_EVT_RUSH;
        st->evt_rem_ms = GM_EVENT_NOTICE_MS;
        st->impact_flash_ms = 180u;
        st->impact_color = GM_C_GOLD_BRIGHT;
        snprintf(pop_buf, sizeof(pop_buf), "+$%d %s", (int)awarded, s_chain_labels[st->chain]);
        gm_spawn_pop(st, pop_x, pop_y, pop_buf, GM_C_GOLD_BRIGHT, 1100u);
        snprintf(toast_buf, sizeof(toast_buf), "GOLD RUSH %s!", s_chain_labels[st->chain]);
        gm_set_toast(st, toast_buf, GM_C_GOLD_BRIGHT, 2000u);
        mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_SUCCESS);
        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
    } else {
        st->evt_kind = GM_EVT_BANK;
        st->evt_rem_ms = GM_EVENT_NOTICE_MS;
        if (was_perfect) {
            snprintf(pop_buf, sizeof(pop_buf), en ? "PERFECT +$%d" : "精准 +$%d!", (int)awarded);
            snprintf(toast_buf, sizeof(toast_buf), en ? "PERFECT +$%d!" : "精准 +$%d!", (int)awarded);
        } else {
            snprintf(pop_buf, sizeof(pop_buf), "+$%d", (int)awarded);
            if (lv->chain_enabled && st->chain >= 2) {
                snprintf(toast_buf, sizeof(toast_buf), en ? "CHAIN %s · +$%d" : "连击 %s · +$%d",
                         s_chain_labels[st->chain], (int)awarded);
            } else {
                snprintf(toast_buf, sizeof(toast_buf), en ? "BANKED +$%d" : "入账 +$%d", (int)awarded);
            }
        }
        gm_spawn_pop(st, pop_x, pop_y, pop_buf, was_perfect ? GM_C_GOLD_SPEC : GM_C_GOLD_BRIGHT, 960u);
        gm_set_toast(st, toast_buf, GM_C_GOLD_BRIGHT, 1300u);
        mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_COIN);
        if (ctx && ctx->haptic) ctx->haptic(ctx, was_perfect ? MP_HAPTIC_DOUBLE : MP_HAPTIC_CLICK);
    }

    /* Check if all non-rock treasures are cleared */
    bool all_cleared = true;
    for (uint8_t i = 0u; i < st->item_count; i++) {
        if (st->items[i].kind != GM_KIND_ROCK && !st->items[i].collected) {
            all_cleared = false;
            break;
        }
    }
    if (all_cleared && st->score >= st->target_score) {
        gm_finish_round(ctx, st, true);
    }
}

static void gm_advance_step(mp_ctx_t *ctx, miner_state_t *st, uint32_t step_ms)
{
    if (st->mode != GM_MODE_PLAYING) return;
    const gm_level_def_t *lv = &s_levels[st->level_idx];
    bool en = ctx && ctx->lang_en;
    float dt_f = (float)step_ms;

    st->elapsed_ms += step_ms;
    if (st->evt_rem_ms > 0u) {
        st->evt_rem_ms = (st->evt_rem_ms > step_ms) ? (st->evt_rem_ms - step_ms) : 0u;
        if (st->evt_rem_ms == 0u) st->evt_kind = GM_EVT_NONE;
    }
    if (st->rush_rem_ms > 0u) {
        st->rush_rem_ms = (st->rush_rem_ms > step_ms) ? (st->rush_rem_ms - step_ms) : 0u;
    }
    if (st->clock_started && !st->time_expired) {
        st->remaining_ms = (st->remaining_ms > step_ms) ? (st->remaining_ms - step_ms) : 0u;
        if (st->remaining_ms == 0u) st->time_expired = true;
    }

    /* Snapshot previous positions and update moving items */
    float prev_x[GM_MAX_ITEMS];
    float prev_y[GM_MAX_ITEMS];
    for (uint8_t i = 0u; i < st->item_count; i++) {
        gm_item_t *it = &st->items[i];
        prev_x[i] = it->x;
        prev_y[i] = it->y;
        if (it->collected || (int8_t)i == st->caught_idx) continue;
        if (it->kind == GM_KIND_CART) {
            it->value = gm_cart_value_at(lv, st->elapsed_ms);
        }
        if (it->axis == GM_AXIS_NONE || it->move_speed <= 0.0f) continue;
        float pos = (it->axis == GM_AXIS_X) ? it->x : it->y;
        pos += (float)it->dir * it->move_speed * dt_f;
        int guard = 4;
        while ((pos > it->max_pos || pos < it->min_pos) && guard-- > 0) {
            if (pos > it->max_pos) {
                pos = it->max_pos - (pos - it->max_pos);
                it->dir = -1;
            } else {
                pos = it->min_pos + (it->min_pos - pos);
                it->dir = 1;
            }
        }
        pos = mp_clampf(pos, it->min_pos, it->max_pos);
        if (it->axis == GM_AXIS_X) it->x = pos;
        else it->y = pos;
    }

    /* Swing phase */
    if (st->phase == GM_PHASE_SWING) {
        if (lv->miner_move_range > 0.0f && lv->miner_move_speed > 0.0f) {
            float lo = GM_ORIGIN_X - lv->miner_move_range;
            float hi = GM_ORIGIN_X + lv->miner_move_range;
            float nx = st->origin_x + (float)st->origin_dir * lv->miner_move_speed * dt_f;
            if (nx > hi) { nx = hi - (nx - hi); st->origin_dir = -1; }
            else if (nx < lo) { nx = lo + (lo - nx); st->origin_dir = 1; }
            st->origin_x = mp_clampf(nx, lo, hi);
        }
        if (st->boosting) {
            st->boosting = false;
            gm_stop_haptic_pwm(ctx);
        }
        st->boost_energy = mp_clampf(st->boost_energy + GM_BOOST_RECOVER_MS * dt_f, 0.0f, GM_BOOST_MAX);
        if (lv->chain_enabled && st->chain > 0 && st->chain_win_ms > 0u) {
            st->chain_win_ms = (st->chain_win_ms > step_ms) ? (st->chain_win_ms - step_ms) : 0u;
            if (st->chain_win_ms == 0u) gm_clear_chain(st, true, en);
        }
        if (st->time_expired) {
            gm_finish_round(ctx, st, false);
            return;
        }
        float spd = gm_rush_active(st) ? GM_RUSH_SPEED_MULT : 1.0f;
        st->angle_deg += (float)st->swing_dir * lv->swing_speed * spd * dt_f;
        if (st->angle_deg >= GM_SWING_LIMIT_DEG) {
            st->angle_deg = GM_SWING_LIMIT_DEG;
            st->swing_dir = -1;
        } else if (st->angle_deg <= -GM_SWING_LIMIT_DEG) {
            st->angle_deg = -GM_SWING_LIMIT_DEG;
            st->swing_dir = 1;
        }
        return;
    }

    /* Jam phase */
    if (st->phase == GM_PHASE_JAM) {
        st->boost_energy = mp_clampf(st->boost_energy + GM_BOOST_RECOVER_MS * dt_f, 0.0f, GM_BOOST_MAX);
        st->jam_rem_ms = (st->jam_rem_ms > step_ms) ? (st->jam_rem_ms - step_ms) : 0u;
        if (st->jam_rem_ms == 0u) {
            st->phase = GM_PHASE_SWING;
            if (st->time_expired) gm_finish_round(ctx, st, false);
        }
        return;
    }

    float rush_spd = gm_rush_active(st) ? GM_RUSH_SPEED_MULT : 1.0f;

    /* Extend phase with exact swept relative collision */
    if (st->phase == GM_PHASE_EXTEND) {
        float reach = gm_max_reach(st->angle_deg, st->origin_x);
        float phx, phy, chx, chy, tx, ty;
        gm_hook_pt(st->angle_deg, st->rope_len, st->origin_x, &phx, &phy);
        st->rope_len += GM_EXTEND_SPEED * rush_spd * dt_f;
        if (st->rope_len > reach) st->rope_len = reach;
        gm_hook_pt(st->angle_deg, st->rope_len, st->origin_x, &chx, &chy);
        gm_hook_pt(st->angle_deg, reach, st->origin_x, &tx, &ty);

        int8_t best_idx = -1;
        float best_ratio = 2.0f;
        uint8_t best_prio = 255u;
        float best_cx = 0.0f, best_cy = 0.0f;

        for (uint8_t i = 0u; i < st->item_count; i++) {
            const gm_item_t *it = &st->items[i];
            if (it->collected) continue;
            float r = gm_seg_entry_ratio(phx - prev_x[i], phy - prev_y[i],
                                         chx - it->x, chy - it->y,
                                         it->radius + GM_HOOK_RADIUS);
            if (r < 0.0f) continue;
            bool better = false;
            if (best_idx < 0) better = true;
            else if (r < best_ratio - 1e-4f) better = true;
            else if (gm_absf(r - best_ratio) <= 1e-4f && it->priority < best_prio) better = true;
            if (better) {
                best_idx = (int8_t)i;
                best_ratio = r;
                best_prio = it->priority;
                best_cx = prev_x[i] + (it->x - prev_x[i]) * r;
                best_cy = prev_y[i] + (it->y - prev_y[i]) * r;
            }
        }

        if (best_idx >= 0) {
            gm_item_t *hit = &st->items[best_idx];
            hit->x = best_cx;
            hit->y = best_cy;
            st->caught_idx = best_idx;
            float aim_d = gm_dist_to_seg(best_cx, best_cy, st->origin_x, GM_ORIGIN_Y, tx, ty);
            st->caught_perfect = (hit->kind != GM_KIND_ROCK) && (aim_d <= hit->radius * lv->perfect_ratio);
            st->hits++;
            st->phase = GM_PHASE_RETRACT;
            st->evt_kind = GM_EVT_CATCH;
            st->evt_rem_ms = GM_EVENT_NOTICE_MS;

            float hsx = gm_sx(best_cx);
            float hsy = gm_sy(best_cy);
            if (hit->kind == GM_KIND_CART) {
                uint32_t sample_ms = st->elapsed_ms - step_ms + (uint32_t)(best_ratio * dt_f);
                hit->locked_value = gm_cart_value_at(lv, sample_ms);
                hit->value = hit->locked_value;
                char tbuf[40];
                snprintf(tbuf, sizeof(tbuf), en ? "CART $%d LOCKED!" : "矿车 $%d 锁定!", (int)hit->locked_value);
                gm_set_toast(st, tbuf, GM_C_GOLD_BRIGHT, 1600u);
                gm_spawn_pop(st, hsx, hsy - 26.0f, tbuf, GM_C_GOLD_BRIGHT, 1000u);
                gm_burst_sparks(st, hsx, hsy, GM_C_GOLD_BRIGHT, MP_C_ORANGE, 12);
                gm_spawn_ring(st, hsx, hsy, 10.0f, 40.0f, 3.0f, GM_C_GOLD_BRIGHT, 320u);
                mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_COIN);
                if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
            } else if (hit->kind == GM_KIND_ROCK) {
                gm_set_toast(st,
                             (st->blast_charges > 0)
                                 ? (en ? "ROCK! TNT/SHAKE" : "抓巨石! 点TNT/摇震")
                                 : (en ? "HEAVY ROCK!" : "沉重巨石!"),
                             MP_C_ORANGE, 1500u);
                gm_burst_sparks(st, hsx, hsy, GM_C_ROCK_HI, GM_C_ROCK_MID, 8);
                if (ctx && ctx->audio) {
                    mp_audio_note(ctx->audio, MP_WAVE_SQUARE, 130.0f, 72.0f, 120u, 0.24f);
                }
                if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_HEAVY);
            } else {
                uint16_t sc = (hit->kind == GM_KIND_DIAMOND) ? GM_C_DIA_MID : GM_C_GOLD_BRIGHT;
                gm_burst_sparks(st, hsx, hsy, sc, MP_C_WHITE, st->caught_perfect ? 14 : 9);
                gm_spawn_ring(st, hsx, hsy, 8.0f, 34.0f, 2.5f, sc, 280u);
                if (st->caught_perfect) {
                    gm_spawn_pop(st, hsx, hsy - 20.0f, en ? "PERFECT!" : "精准命中!", GM_C_GOLD_SPEC, 820u);
                    if (ctx && ctx->audio) {
                        mp_audio_note(ctx->audio, MP_WAVE_TRI, 880.0f, 1320.0f, 110u, 0.25f);
                    }
                    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
                } else {
                    mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_POP);
                    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
                }
            }
            /* If user is already holding touch/boot/interact while catching non-blast target, engage Turbo cleanly */
            if ((st->touch_held || st->boot_held || st->ia_l_held || st->ia_r_held) && gm_can_boost(st)) {
                st->boosting = true;
                if (ctx && ctx->haptic_pwm) ctx->haptic_pwm(ctx, 26u);
            }
        } else if (st->rope_len >= reach - 0.05f) {
            st->phase = GM_PHASE_RETRACT;
            st->recalled = false;
            st->evt_kind = GM_EVT_MISS;
            st->evt_rem_ms = GM_EVENT_NOTICE_MS;
            gm_set_toast(st, en ? "EMPTY CLAW" : "落空回收", MP_C_TEXT_SEC, 1000u);
            mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_TAP);
            if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_SOFT);
        }
        return;
    }

    /* Retract phase */
    if (st->boosting && st->boost_energy > 0.0f) {
        st->boost_energy -= GM_BOOST_DRAIN_MS * dt_f;
        if (st->boost_energy <= 0.0f) {
            st->boost_energy = 0.0f;
            st->boosting = false;
            gm_stop_haptic_pwm(ctx);
        }
    } else if (!st->boosting) {
        st->boost_energy = mp_clampf(st->boost_energy + GM_BOOST_RECOVER_MS * 0.35f * dt_f, 0.0f, GM_BOOST_MAX);
    }

    float base_spd = (st->caught_idx >= 0 && st->caught_idx < (int8_t)st->item_count)
                         ? st->items[st->caught_idx].retract_speed : GM_EMPTY_RETRACT_SPD;
    float boost_mult = st->boosting ? GM_BOOST_SPEED_MULT : 1.0f;
    st->rope_len -= base_spd * rush_spd * boost_mult * dt_f;
    if (st->rope_len <= GM_MIN_ROPE_LEN + 0.05f) {
        st->rope_len = GM_MIN_ROPE_LEN;
        if (st->caught_idx >= 0) {
            gm_collect_caught(ctx, st);
        } else if (st->recalled) {
            gm_stop_haptic_pwm(ctx);
            st->phase = GM_PHASE_SWING;
            st->recalled = false;
            st->boosting = false;
            if (st->time_expired) { gm_finish_round(ctx, st, false); return; }
        } else {
            st->misses++;
            gm_clear_chain(st, false, en);
            st->streak = 0;
            st->evt_kind = GM_EVT_MISS;
            st->evt_rem_ms = GM_EVENT_NOTICE_MS;
            gm_set_toast(st, en ? "MISS · WINCH RESET" : "空钩 · 绞盘复位", MP_C_TEXT_SEC, 1000u);
            gm_enter_jam(ctx, st, GM_MISS_JAM_MS);
        }
        if (st->mode == GM_MODE_PLAYING && st->phase == GM_PHASE_SWING && st->time_expired) {
            gm_finish_round(ctx, st, false);
        }
    }
}

/* ---- Actions ---- */
static bool gm_drop(mp_ctx_t *ctx, miner_state_t *st)
{
    if (st->mode != GM_MODE_PLAYING || st->phase != GM_PHASE_SWING || st->time_expired) return false;
    st->clock_started = true;
    if (st->chain > 0 && st->chain_win_ms > 0u) {
        st->chain_locked = true;
    } else if (st->chain > 0) {
        gm_clear_chain(st, false, ctx && ctx->lang_en);
    }
    st->phase = GM_PHASE_EXTEND;
    st->recalled = false;
    st->drops++;
    st->evt_kind = GM_EVT_LAUNCH;
    st->evt_rem_ms = 420u;
    mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_CLICK);
    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
    return true;
}

static bool gm_recall(mp_ctx_t *ctx, miner_state_t *st)
{
    if (st->mode != GM_MODE_PLAYING || st->phase != GM_PHASE_EXTEND) return false;
    bool en = ctx && ctx->lang_en;
    st->phase = GM_PHASE_RETRACT;
    st->recalled = true;
    gm_clear_chain(st, false, en);
    st->streak = 0;
    st->evt_kind = GM_EVT_RECALL;
    st->evt_rem_ms = 600u;
    gm_set_toast(st, en ? "EARLY RECALL" : "提前收钩", MP_C_WHITE, 850u);
    mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_SWITCH);
    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_SOFT);
    return true;
}

static bool gm_blast(mp_ctx_t *ctx, miner_state_t *st, bool from_shake)
{
    if (!gm_can_blast(st)) return false;
    bool en = ctx && ctx->lang_en;
    gm_item_t *it = &st->items[st->caught_idx];
    float hx, hy;
    gm_hook_pt(st->angle_deg, st->rope_len, st->origin_x, &hx, &hy);
    float bsx = gm_sx(hx);
    float bsy = gm_sy(hy + 22.0f);

    bool saved_chain = (st->chain > 0);
    it->collected = true;
    it->blasted = true;
    st->blast_charges--;
    st->blasts++;
    st->caught_idx = -1;
    st->caught_perfect = false;
    st->rope_len = GM_MIN_ROPE_LEN;
    st->phase = GM_PHASE_SWING;
    st->boosting = false;
    st->chain_locked = false;
    gm_stop_haptic_pwm(ctx);

    if (st->chain > 0 && st->chain_win_ms < 2500u) st->chain_win_ms = 2500u;
    st->evt_kind = GM_EVT_BLAST;
    st->evt_rem_ms = GM_EVENT_NOTICE_MS;

    gm_burst_blast(st, bsx, bsy);
    const char *pop_msg = from_shake
                              ? (en ? "SHAKE BOOM!" : "摇震爆破!")
                              : (saved_chain ? (en ? "BOOM! CHAIN SAVED" : "轰! 保住连击!")
                                             : (en ? "BOOM!" : "轰! 炸碎巨石!"));
    gm_spawn_pop(st, bsx, bsy - 18.0f, pop_msg, MP_C_ORANGE, 1050u);
    gm_set_toast(st, pop_msg, MP_C_ORANGE, 1500u);

    if (ctx && ctx->audio) {
        mp_audio_note(ctx->audio, MP_WAVE_SQUARE, 180.0f, 42.0f, 220u, 0.36f);
        mp_audio_sfx(ctx->audio, MP_SFX_BEAT_ACCENT);
    }
    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_HEAVY);

    if (st->time_expired) gm_finish_round(ctx, st, false);
    return true;
}

static void gm_set_boosting(mp_ctx_t *ctx, miner_state_t *st, bool want)
{
    bool next = want && gm_can_boost(st);
    if (next == st->boosting) return;
    st->boosting = next;
    if (ctx && ctx->haptic_pwm) ctx->haptic_pwm(ctx, next ? 28u : 0u);
    if (next) {
        mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_TAP);
    }
}

/* ---- Rendering: Lantern Depths 480x480 RGB565 ---- */
static void gm_fmt_money(char *buf, size_t cap, int32_t val)
{
    if (val < 0) val = 0;
    if (val >= 1000) {
        snprintf(buf, cap, "$%d,%03d", (int)(val / 1000), (int)(val % 1000));
    } else {
        snprintf(buf, cap, "$%d", (int)val);
    }
}

static void gm_draw_star4(mp_canvas_t *fb, float cx, float cy, float rad, uint16_t col, uint8_t alpha)
{
    if (rad < 1.0f || alpha == 0u) return;
    float w = rad * 0.24f;
    if (w < 0.85f) w = 0.85f;
    mp_gfx_fill_tri(fb, cx, cy - rad, cx - w, cy, cx + w, cy, col, alpha);
    mp_gfx_fill_tri(fb, cx, cy + rad, cx - w, cy, cx + w, cy, col, alpha);
    mp_gfx_fill_tri(fb, cx - rad, cy, cx, cy - w, cx, cy + w, col, alpha);
    mp_gfx_fill_tri(fb, cx + rad, cy, cx, cy - w, cx, cy + w, col, alpha);
}

static void gm_draw_cave_bg(mp_canvas_t *fb, miner_state_t *st, float miner_sx)
{
    int x0 = fb->clip.x0;
    int y0 = fb->clip.y0;
    int x1 = fb->clip.x1;
    int y1 = fb->clip.y1;
    if (x0 >= x1 || y0 >= y1) return;

    if (!st->bg_lut_ready) {
        for (int py = 0; py < 480; ++py) {
            uint16_t bc;
            if (py < 92) {
                bc = mp_lerp_rgb(0x0B0806u, 0x1D140Du, (uint8_t)((py * 255) / 92));
            } else if (py < 210) {
                bc = mp_lerp_rgb(0x261B12u, 0x150E09u, (uint8_t)(((py - 92) * 255) / 118));
            } else if (py < 335) {
                bc = mp_lerp_rgb(0x150E09u, 0x0D0906u, (uint8_t)(((py - 210) * 255) / 125));
            } else {
                bc = mp_lerp_rgb(0x0D0906u, 0x070504u, (uint8_t)(((py - 335) * 255) / 145));
            }
            float wy_f = (float)py;
            int wl_i = 20 + (int)(mp_sinf(wy_f * 0.028f) * 9.5f + mp_cosf(wy_f * 0.069f) * 5.0f);
            int wr_i = 460 - (int)(mp_sinf(wy_f * 0.026f + 1.7f) * 9.5f + mp_cosf(wy_f * 0.063f) * 5.0f);
            if (py < 94) {
                wl_i = 4;
                wr_i = 476;
            }
            st->bg_base[py] = bc;
            st->bg_wl[py] = (uint16_t)mp_clampi(wl_i, 4, 38);
            st->bg_wr[py] = (uint16_t)mp_clampi(wr_i, 442, 476);
        }
        st->bg_lut_ready = true;
    }

    bool rush = gm_rush_active(st);
    uint16_t amb_col = st->bonus_mode ? MP_C_OK : (rush ? GM_C_GOLD_BRIGHT : GM_C_GOLD_MID);
    uint16_t lan_col = GM_C_GOLD_MID;
    int mx_i = (int)(miner_sx + 0.5f);
    int amb_scale = st->bonus_mode ? 54 : (rush ? 52 : 34);
    int beam_scale = st->bonus_mode ? 34 : (rush ? 34 : 24);

    /* Subtle animated lantern flicker factor (235..268) */
    int flick_l = 248 + (int)(mp_sinf((float)st->anim_ms * 0.0085f) * 16.0f);
    int flick_r = 248 + (int)(mp_sinf((float)st->anim_ms * 0.0085f + 2.1f) * 16.0f);

    for (int py = y0; py < y1; py++) {
        uint16_t *row = &fb->pixels[py * fb->width];

        uint16_t base_col = st->bg_base[py];
        int wall_l = (int)st->bg_wl[py];
        int wall_r = (int)st->bg_wr[py];
        int rim_w = (py >= 96 && py < 432) ? 6 : 0;
        uint16_t rim_col = (py < 220) ? 0x28E2u : ((py < 340) ? 0x20A1u : 0x1861u);

        /* Precompute vertical terms for silky per-pixel radial lantern + headlamp bloom */
        int dy_m = py - 106;
        bool in_amb_y = (py >= 76 && dy_m < 330);
        int dy_m_sc = (dy_m < 0) ? (dy_m * 3) : ((dy_m * 3) >> 2);
        int dy_m2 = dy_m_sc * dy_m_sc;

        bool in_beam_y = (dy_m >= 2 && dy_m < 260);
        int beam_hw = 30 + ((dy_m * 5) >> 3);
        int beam_vfade = in_beam_y ? ((260 - dy_m) * beam_scale) / 260 : 0;

        int dy_l = py - 126;
        bool in_lan_y = (dy_l > -90 && dy_l < 90);
        int dy_l2 = dy_l * dy_l;

        int wl = mp_clampi(wall_l, x0, x1);
        int wr = mp_clampi(wall_r, wl, x1);
        for (int px = x0; px < wl; ++px) row[px] = GM_C_WALL;
        for (int px = wl; px < wr; ++px) row[px] = base_col;
        for (int px = wr; px < x1; ++px) row[px] = GM_C_WALL;

        if (rim_w > 0 && wl < wr) {
            int rl_end = mp_clampi(wall_l + rim_w, wl, wr);
            for (int px = wl; px < rl_end; ++px) {
                int dl = px - wall_l;
                uint8_t ra = (uint8_t)((rim_w - dl) * 34);
                row[px] = mp_blend565(base_col, (dl == 0) ? GM_C_WALL : rim_col, ra);
            }
            int rr_start = mp_clampi(wall_r - rim_w, rl_end, wr);
            for (int px = rr_start; px < wr; ++px) {
                int dr = wall_r - 1 - px;
                uint8_t ra = (uint8_t)((rim_w - dr) * 34);
                row[px] = mp_blend565(base_col, (dr == 0) ? GM_C_WALL : rim_col, ra);
            }
        }

        /* 1. Soft radial upper-shaft & headlamp ambient warmth (exact bounded span) */
        if (in_amb_y && wl < wr) {
            int amb_hw = (dy_m2 < 52900) ? ((int)mp_sqrtf((float)(52900 - dy_m2 - 1)) + 1) : 0;
            int span_hw = amb_hw;
            if (in_beam_y && beam_hw > span_hw) span_hw = beam_hw;
            int ax0 = mp_clampi(mx_i - span_hw, wl, wr);
            int ax1 = mp_clampi(mx_i + span_hw, ax0, wr);
            if (in_beam_y) {
                /* Exact (d * 255) / beam_hw for beam_hw in [1, 300], d in [0, beam_hw]. */
                uint32_t m_beam = ((255u << 20) + (uint32_t)beam_hw - 1u) / (uint32_t)beam_hw;
                for (int px = ax0; px < ax1; ++px) {
                    int dx_m = px - mx_i;
                    int amb_a = 0;
                    int d2 = dx_m * dx_m + dy_m2;
                    if (d2 < 52900) {
                        int u = (52900 - d2) >> 8;
                        amb_a += (((u * u) >> 8) * amb_scale) >> 7;
                    }
                    int adx = (dx_m < 0) ? -dx_m : dx_m;
                    if (adx < beam_hw) {
                        int f = (int)(((uint32_t)(beam_hw - adx) * m_beam) >> 20);
                        int f2 = (f * f) >> 8;
                        amb_a += (f2 * beam_vfade) >> 8;
                    }
                    if (amb_a > 0) {
                        if (amb_a > 92) amb_a = 92;
                        row[px] = mp_blend565(row[px], amb_col, (uint8_t)amb_a);
                    }
                }
            } else {
                for (int px = ax0; px < ax1; ++px) {
                    int dx_m = px - mx_i;
                    int d2 = dx_m * dx_m + dy_m2;
                    if (d2 < 52900) {
                        int u = (52900 - d2) >> 8;
                        int amb_a = (((u * u) >> 8) * amb_scale) >> 7;
                        if (amb_a > 0) {
                            if (amb_a > 92) amb_a = 92;
                            row[px] = mp_blend565(row[px], amb_col, (uint8_t)amb_a);
                        }
                    }
                }
            }
        }

        /* 2. Silky per-pixel radial amber bloom for twin hanging lanterns */
        if (in_lan_y && dy_l2 < 8100 && wl < wr) {
            int lan_hw = (int)mp_sqrtf((float)(8100 - dy_l2 - 1)) + 1;
            int lx0 = mp_clampi(64 - lan_hw, wl, wr);
            int lx1 = mp_clampi(64 + lan_hw, lx0, wr < 156 ? wr : 156);
            for (int px = lx0; px < lx1; ++px) {
                int dx = px - 64;
                int d2 = dx * dx + dy_l2;
                if (d2 < 8100) {
                    int u = (8100 - d2) >> 5;
                    int lan_a = (((u * u) >> 9) * flick_l) >> 8;
                    if (lan_a > 0) {
                        if (lan_a > 132) lan_a = 132;
                        row[px] = mp_blend565(row[px], lan_col, (uint8_t)lan_a);
                    }
                }
            }
            int rx0_l = wl > 325 ? wl : 325;
            int rx0 = mp_clampi(416 - lan_hw, rx0_l, wr);
            int rx1 = mp_clampi(416 + lan_hw, rx0, wr);
            for (int px = rx0; px < rx1; ++px) {
                int dx = px - 416;
                int d2 = dx * dx + dy_l2;
                if (d2 < 8100) {
                    int u = (8100 - d2) >> 5;
                    int lan_a = (((u * u) >> 9) * flick_r) >> 8;
                    if (lan_a > 0) {
                        if (lan_a > 132) lan_a = 132;
                        row[px] = mp_blend565(row[px], lan_col, (uint8_t)lan_a);
                    }
                }
            }
        }
    }
    mp_canvas_mark_dirty(fb, x0, y0, x1 - x0, y1 - y0);

    /* Sculpted dark-umber rock floor mounds & background rubble silhouettes */
    static const int16_t s_mounds[10][3] = {
        { 46, 408, 36}, {108, 414, 30}, {178, 412, 26}, {244, 416, 32}, {314, 412, 28},
        {380, 414, 34}, {438, 406, 36}, { 34, 280, 22}, {448, 294, 24}, { 36, 356, 20},
    };
    for (int i = 0; i < 10; i++) {
        float rx = (float)s_mounds[i][0];
        float ry = (float)s_mounds[i][1];
        float rr = (float)s_mounds[i][2];
        mp_gfx_fill_circle(fb, rx, ry, rr, 0x1881u, 115u);
        mp_gfx_fill_circle(fb, rx - rr * 0.16f, ry - rr * 0.20f, rr * 0.56f, 0x20C2u, 95u);
    }

    /* Embedded subtle warm-umber cave pebbles & faint wall ore micro-glints */
    for (int i = 0; i < 24; i++) {
        uint32_t h = (uint32_t)(i * 73 + (int)st->level_idx * 41 + 17);
        float gx = 38.0f + (float)((h * 53u) % 404u);
        float gy = 138.0f + (float)((h * 89u) % 268u);
        if ((i % 5) == 0) {
            float tw = 0.5f + 0.5f * mp_sinf((float)st->anim_ms * 0.0032f + (float)i * 1.7f);
            uint8_t a = (uint8_t)(30.0f + tw * 64.0f);
            mp_gfx_fill_circle(fb, gx, gy, 1.6f, GM_C_GOLD_BRIGHT, a);
        } else {
            float pr = 2.4f + (float)(i % 3) * 1.1f;
            mp_gfx_fill_circle(fb, gx, gy, pr, 0x20A1u, 96u);
            mp_gfx_fill_circle(fb, gx - 0.6f, gy - 0.7f, pr * 0.5f, 0x28E2u, 75u);
        }
    }

    /* Gentle drifting warm cave dust motes in upper lantern glow */
    for (int i = 0; i < 9; i++) {
        float t = (float)st->anim_ms * 0.00075f + (float)i * 1.13f;
        float dmx = 70.0f + (float)((i * 79 + (int)st->level_idx * 29) % 340);
        float dmy = 140.0f + (float)((i * 59) % 210) + mp_sinf(t) * 6.0f;
        uint8_t a = (uint8_t)(30.0f + 26.0f * (0.5f + 0.5f * mp_cosf(t * 1.6f)));
        mp_gfx_fill_circle(fb, dmx, dmy, (i & 1) ? 1.8f : 1.3f, GM_C_GOLD_SPEC, a);
    }
}

static void gm_draw_lantern(mp_canvas_t *fb, float lx, float ly, uint32_t anim_ms, float phase)
{
    float sway = mp_sinf((float)anim_ms * 0.0018f + phase) * 2.0f;
    float flick = 0.92f + 0.08f * mp_sinf((float)anim_ms * 0.009f + phase * 2.3f);
    float cx = lx + sway;

    /* Hanging wrought-iron chain from bridge underside */
    mp_gfx_line(fb, lx, 102.0f, cx, ly - 14.0f, 2.0f, GM_C_IRON_OUT, 240u);
    mp_gfx_line(fb, lx, 102.0f, cx, ly - 14.0f, 1.0f, GM_C_STEEL_MID, 180u);

    /* Subtle tight core halo (outer radial bloom is smoothly baked into cave_bg!) */
    mp_gfx_fill_circle(fb, cx, ly, 19.0f * flick, GM_C_GOLD_MID, 46u);
    mp_gfx_fill_circle(fb, cx, ly, 12.0f * flick, GM_C_GOLD_BRIGHT, 78u);

    /* Wrought-iron top cap, glowing amber glass chamber, cage mullions & base */
    mp_gfx_fill_circle(fb, cx, ly - 13.0f, 3.2f, GM_C_IRON_OUT, 255u);
    mp_gfx_fill_round_rect(fb, (int)(cx - 9.0f), (int)(ly - 12.0f), 18, 4, 2, GM_C_IRON_OUT);
    mp_gfx_hline(fb, (int)(cx - 7.0f), (int)(ly - 11.0f), 14, GM_C_STEEL_SHADE, 200u);

    mp_gfx_fill_round_rect(fb, (int)(cx - 7.0f), (int)(ly - 8.0f), 14, 17, 4, GM_C_GOLD_MID);
    mp_gfx_fill_circle(fb, cx, ly + 0.5f, 5.2f * flick, GM_C_GOLD_HI, 255u);
    mp_gfx_fill_circle(fb, cx, ly - 0.5f, 2.7f, MP_C_WHITE, 255u);

    /* Iron lantern cage bars + heavy rim */
    mp_gfx_vline(fb, (int)(cx - 2.5f), (int)(ly - 8.0f), 17, GM_C_IRON_OUT, 175u);
    mp_gfx_vline(fb, (int)(cx + 2.5f), (int)(ly - 8.0f), 17, GM_C_IRON_OUT, 175u);
    mp_gfx_stroke_round_rect(fb, (int)(cx - 7.0f), (int)(ly - 8.0f), 14, 17, 4, 2, GM_C_IRON_OUT, 245u);
    mp_gfx_fill_round_rect(fb, (int)(cx - 9.0f), (int)(ly + 9.0f), 18, 4, 2, GM_C_IRON_OUT);
    mp_gfx_hline(fb, (int)(cx - 7.0f), (int)(ly + 9.0f), 14, GM_C_GOLD_DEEP, 150u);
}

static void gm_draw_timber_and_lanterns(mp_canvas_t *fb, const miner_state_t *st, float sx, float sy)
{
    float mx = gm_sx(st->origin_x) + sx;
    int deck_y = 92 + (int)sy;

    /* Sturdy dark-timber vertical/angled support pillars + knee braces */
    mp_gfx_line(fb, 46.0f + sx, (float)(deck_y + 12), 20.0f + sx, 202.0f + sy, 14.0f, GM_C_IRON_OUT, 255u);
    mp_gfx_line(fb, 46.0f + sx, (float)(deck_y + 12), 20.0f + sx, 202.0f + sy, 10.0f, GM_C_TIMBER_DARK, 255u);
    mp_gfx_line(fb, 44.0f + sx, (float)(deck_y + 12), 18.0f + sx, 202.0f + sy, 3.0f, GM_C_TIMBER_MID, 195u);

    mp_gfx_line(fb, 434.0f + sx, (float)(deck_y + 12), 460.0f + sx, 202.0f + sy, 14.0f, GM_C_IRON_OUT, 255u);
    mp_gfx_line(fb, 434.0f + sx, (float)(deck_y + 12), 460.0f + sx, 202.0f + sy, 10.0f, GM_C_TIMBER_DARK, 255u);
    mp_gfx_line(fb, 436.0f + sx, (float)(deck_y + 12), 462.0f + sx, 202.0f + sy, 3.0f, GM_C_TIMBER_MID, 195u);

    /* Inner secondary timber posts receding into shadow */
    mp_gfx_line(fb, 118.0f + sx, (float)(deck_y + 12), 110.0f + sx, 168.0f + sy, 8.0f, GM_C_TIMBER_DARK, 170u);
    mp_gfx_line(fb, 362.0f + sx, (float)(deck_y + 12), 370.0f + sx, 168.0f + sy, 8.0f, GM_C_TIMBER_DARK, 170u);

    /* Diagonal timber knee braces */
    mp_gfx_line(fb, 38.0f + sx, (float)(deck_y + 42), 86.0f + sx, (float)(deck_y + 11), 7.5f, GM_C_TIMBER_DARK, 245u);
    mp_gfx_line(fb, 442.0f + sx, (float)(deck_y + 42), 394.0f + sx, (float)(deck_y + 11), 7.5f, GM_C_TIMBER_DARK, 245u);

    /* Wooden trestle handrail & vertical balustrade pickets (passing cleanly behind miner) */
    int rail_y = deck_y - 12;
    mp_gfx_fill_rect(fb, 4 + (int)sx, rail_y, 472, 4, GM_C_TIMBER_MID);
    mp_gfx_hline(fb, 4 + (int)sx, rail_y, 472, GM_C_TIMBER_HI, 155u);
    for (int px = 14; px <= 466; px += 26) {
        if ((float)px > mx - 38.0f && (float)px < mx + 38.0f) continue;
        mp_gfx_fill_rect(fb, px + (int)sx, rail_y + 3, 4, 10, GM_C_TIMBER_DARK);
        mp_gfx_vline(fb, px + (int)sx, rail_y + 3, 10, GM_C_TIMBER_MID, 180u);
    }

    /* Main steel-topped timber mine bridge deck (y=92..106) */
    mp_gfx_fill_rect(fb, 4 + (int)sx, deck_y, 472, 14, GM_C_TIMBER_DARK);
    mp_gfx_fill_rect(fb, 4 + (int)sx, deck_y + 3, 472, 6, GM_C_TIMBER_MID);
    mp_gfx_hline(fb, 4 + (int)sx, deck_y, 472, GM_C_STEEL_MID, 235u);
    mp_gfx_hline(fb, 4 + (int)sx, deck_y + 1, 472, GM_C_STEEL_HI, 150u);
    mp_gfx_hline(fb, 4 + (int)sx, deck_y + 4, 472, GM_C_TIMBER_HI, 175u);
    mp_gfx_hline(fb, 4 + (int)sx, deck_y + 13, 472, GM_C_WALL, 225u);

    /* Copper-brass square bridge tie brackets along underside */
    for (int bkx = 24; bkx <= 456; bkx += 54) {
        mp_gfx_fill_round_rect(fb, bkx + (int)sx - 4, deck_y + 10, 8, 6, 1, GM_C_GOLD_RIM);
        mp_gfx_fill_rect(fb, bkx + (int)sx - 3, deck_y + 11, 6, 3, GM_C_GOLD_DEEP);
    }

    /* Level 2 patrolling winch golden rail indicator */
    const gm_level_def_t *lv = &s_levels[st->level_idx];
    if (lv->miner_move_range > 0.0f) {
        float rx0 = gm_sx(GM_ORIGIN_X - lv->miner_move_range) + sx;
        float rx1 = gm_sx(GM_ORIGIN_X + lv->miner_move_range) + sx;
        mp_gfx_line(fb, rx0 - 20.0f, (float)(deck_y + 1), rx1 + 20.0f, (float)(deck_y + 1), 3.2f, GM_C_GOLD_MID, 210u);
        mp_gfx_fill_circle(fb, rx0 - 20.0f, (float)(deck_y + 1), 3.8f, GM_C_GOLD_BRIGHT, 230u);
        mp_gfx_fill_circle(fb, rx1 + 20.0f, (float)(deck_y + 1), 3.8f, GM_C_GOLD_BRIGHT, 230u);
    }

    /* Twin hanging glowing wrought-iron miner lanterns */
    gm_draw_lantern(fb, 64.0f + sx, 126.0f + sy, st->anim_ms, 0.0f);
    gm_draw_lantern(fb, 416.0f + sx, 126.0f + sy, st->anim_ms, 2.1f);
}

static void gm_draw_miner_and_winch(mp_canvas_t *fb, const miner_state_t *st, float sx, float sy)
{
    float mx = gm_sx(st->origin_x) + sx;
    bool pulling = (st->phase == GM_PHASE_RETRACT && st->caught_idx >= 0 && st->caught_idx < (int8_t)st->item_count);
    bool moving_rope = (st->phase == GM_PHASE_EXTEND || st->phase == GM_PHASE_RETRACT);
    float heavy = 0.0f;
    if (pulling) {
        heavy = mp_clampf((0.45f - st->items[st->caught_idx].retract_speed) * 2.85f, 0.0f, 1.0f);
    }
    bool celebrate = (st->mode == GM_MODE_WON || st->bonus_mode);
    float bob = (st->mode == GM_MODE_PLAYING && !pulling)
                    ? mp_sinf((float)st->anim_ms * 0.0038f) * 1.4f
                    : (-heavy * 2.4f);
    float my = 43.0f + bob + sy;
    float wy = GM_ORIGIN_Y - 2.0f + sy; /* 102.0f + sy */
    float w_ang = st->rope_len * 0.085f + (st->boosting ? (float)st->anim_ms * 0.018f : 0.0f);

    /* ---- 1. Muscular Bent Arms + Animated Crank Arm ---- */
    if (celebrate) {
        /* Left & right arms raised overhead in triumph */
        mp_gfx_line(fb, mx - 20.0f, my + 30.0f, mx - 35.0f, my + 2.0f, 13.0f, GM_C_IRON_OUT, 255u);
        mp_gfx_line(fb, mx - 20.0f, my + 30.0f, mx - 35.0f, my + 2.0f, 9.0f, GM_C_OVERALL, 255u);
        mp_gfx_line(fb, mx + 20.0f, my + 30.0f, mx + 35.0f, my + 2.0f, 13.0f, GM_C_IRON_OUT, 255u);
        mp_gfx_line(fb, mx + 20.0f, my + 30.0f, mx + 35.0f, my + 2.0f, 9.0f, GM_C_OVERALL, 255u);
        mp_gfx_fill_circle(fb, mx - 36.0f, my + 1.0f, 7.6f, GM_C_IRON_OUT, 255u);
        mp_gfx_fill_circle(fb, mx - 36.0f, my + 1.0f, 5.8f, GM_C_GLOVE, 255u);
        mp_gfx_fill_circle(fb, mx + 36.0f, my + 1.0f, 7.6f, GM_C_IRON_OUT, 255u);
        mp_gfx_fill_circle(fb, mx + 36.0f, my + 1.0f, 5.8f, GM_C_GLOVE, 255u);
    } else {
        /* Left arm braced firmly on left winch stanchion grip */
        float lx_elb = mx - 34.0f;
        float ly_elb = my + 34.0f;
        float lx_hand = mx - 28.0f;
        float ly_hand = wy - 10.0f;
        mp_gfx_line(fb, mx - 20.0f, my + 28.0f, lx_elb, ly_elb, 12.5f, GM_C_IRON_OUT, 255u);
        mp_gfx_line(fb, lx_elb, ly_elb, lx_hand, ly_hand, 12.0f, GM_C_IRON_OUT, 255u);
        mp_gfx_line(fb, mx - 20.0f, my + 28.0f, lx_elb, ly_elb, 8.6f, GM_C_OVERALL, 255u);
        mp_gfx_line(fb, lx_elb, ly_elb, lx_hand, ly_hand, 8.2f, GM_C_OVERALL_HI, 255u);

        /* Right arm turning animated brass-and-iron winch crank handle */
        float crank_ang = moving_rope ? (w_ang * 1.45f) : -0.65f;
        float rx_hand = mx + 30.0f + mp_cosf(crank_ang) * 5.0f;
        float ry_hand = wy - 8.0f + mp_sinf(crank_ang) * 6.5f;
        float rx_elb = mx + 35.0f + mp_cosf(crank_ang) * 2.2f;
        float ry_elb = my + 33.0f + mp_sinf(crank_ang) * 2.5f;
        mp_gfx_line(fb, mx + 20.0f, my + 28.0f, rx_elb, ry_elb, 12.5f, GM_C_IRON_OUT, 255u);
        mp_gfx_line(fb, rx_elb, ry_elb, rx_hand, ry_hand, 12.0f, GM_C_IRON_OUT, 255u);
        mp_gfx_line(fb, mx + 20.0f, my + 28.0f, rx_elb, ry_elb, 8.6f, GM_C_OVERALL, 255u);
        mp_gfx_line(fb, rx_elb, ry_elb, rx_hand, ry_hand, 8.2f, GM_C_OVERALL_HI, 255u);

        /* Forged steel crank arm connecting drum hub to right work glove */
        mp_gfx_line(fb, mx + 21.0f, wy - 1.0f, rx_hand, ry_hand, 5.2f, GM_C_IRON_OUT, 255u);
        mp_gfx_line(fb, mx + 21.0f, wy - 1.0f, rx_hand, ry_hand, 2.8f, GM_C_GOLD_BRIGHT, 255u);

        /* Sturdy leather work gloves */
        mp_gfx_fill_circle(fb, lx_hand, ly_hand, 7.6f, GM_C_IRON_OUT, 255u);
        mp_gfx_fill_circle(fb, lx_hand, ly_hand, 5.8f, GM_C_GLOVE, 255u);
        mp_gfx_fill_circle(fb, lx_hand - 1.4f, ly_hand - 1.6f, 2.2f, GM_C_GOLD_BRIGHT, 165u);

        mp_gfx_fill_circle(fb, rx_hand, ry_hand, 7.6f, GM_C_IRON_OUT, 255u);
        mp_gfx_fill_circle(fb, rx_hand, ry_hand, 5.8f, GM_C_GLOVE, 255u);
        mp_gfx_fill_circle(fb, rx_hand - 1.4f, ry_hand - 1.6f, 2.2f, GM_C_GOLD_BRIGHT, 165u);
    }

    /* ---- 2. Sturdy Overalls Torso, Collar & Brass Suspender Buttons ---- */
    mp_gfx_fill_round_rect(fb, (int)(mx - 28.0f), (int)(my + 22.0f), 56, 30, 14, GM_C_IRON_OUT);
    mp_gfx_fill_round_rect(fb, (int)(mx - 26.0f), (int)(my + 24.0f), 52, 26, 12, GM_C_OVERALL);
    mp_gfx_fill_round_rect(fb, (int)(mx - 22.0f), (int)(my + 25.0f), 44, 10, 6, GM_C_OVERALL_HI);
    /* Warm crimson-amber flannel shirt collar peeking beneath beard */
    mp_gfx_fill_tri(fb, mx - 11.0f, my + 24.0f, mx + 11.0f, my + 24.0f, mx, my + 34.0f, GM_C_HAT_RED, 255u);
    /* Thick leather overall straps + gleaming brass suspender buttons */
    mp_gfx_fill_rect(fb, (int)(mx - 15.0f), (int)(my + 24.0f), 6, 23, GM_C_GOLD_DEEP);
    mp_gfx_fill_rect(fb, (int)(mx + 9.0f), (int)(my + 24.0f), 6, 23, GM_C_GOLD_DEEP);
    mp_gfx_fill_circle(fb, mx - 12.0f, my + 35.0f, 3.0f, GM_C_GOLD_BRIGHT, 255u);
    mp_gfx_fill_circle(fb, mx + 12.0f, my + 35.0f, 3.0f, GM_C_GOLD_BRIGHT, 255u);

    /* ---- 3. Expressive Storybook Face, Ears, Catchlight Eyes & Bushy Beard ---- */
    /* Ears */
    mp_gfx_fill_circle(fb, mx - 20.5f, my + 6.0f, 6.2f, GM_C_IRON_OUT, 255u);
    mp_gfx_fill_circle(fb, mx - 20.5f, my + 6.0f, 4.4f, GM_C_SKIN, 255u);
    mp_gfx_fill_circle(fb, mx + 20.5f, my + 6.0f, 6.2f, GM_C_IRON_OUT, 255u);
    mp_gfx_fill_circle(fb, mx + 20.5f, my + 6.0f, 4.4f, GM_C_SKIN, 255u);

    /* Face silhouette */
    mp_gfx_fill_round_rect(fb, (int)(mx - 21.0f), (int)(my - 10.0f), 42, 34, 15, GM_C_IRON_OUT);
    mp_gfx_fill_round_rect(fb, (int)(mx - 19.0f), (int)(my - 8.0f), 38, 30, 13, GM_C_SKIN);
    /* Subtle cast shadow under hard hat brim */
    mp_gfx_fill_rect_a(fb, (int)(mx - 18.0f), (int)(my - 8.0f), 36, 6, GM_C_GOLD_OUT, 72u);

    /* Warm rosy cheeks */
    mp_gfx_fill_circle(fb, mx - 11.5f, my + 8.5f, 4.2f, GM_C_CHEEK, 125u);
    mp_gfx_fill_circle(fb, mx + 11.5f, my + 8.5f, 4.2f, GM_C_CHEEK, 125u);

    /* Expressive dark eyes + white specular catchlights + brows */
    mp_gfx_fill_circle(fb, mx - 7.5f, my + 3.5f, 3.1f, GM_C_IRON_OUT, 255u);
    mp_gfx_fill_circle(fb, mx + 7.5f, my + 3.5f, 3.1f, GM_C_IRON_OUT, 255u);
    mp_gfx_fill_circle(fb, mx - 8.5f, my + 2.4f, 1.1f, MP_C_WHITE, 240u);
    mp_gfx_fill_circle(fb, mx + 6.5f, my + 2.4f, 1.1f, MP_C_WHITE, 240u);
    mp_gfx_line(fb, mx - 12.0f, my - 1.5f, mx - 4.0f, my - 2.0f, 2.2f, GM_C_BEARD, 235u);
    mp_gfx_line(fb, mx + 4.0f, my - 2.0f, mx + 12.0f, my - 1.5f, 2.2f, GM_C_BEARD, 235u);

    /* Bushy dark beard & sculptural handlebar moustache */
    mp_gfx_fill_circle(fb, mx, my + 18.5f, 10.5f, GM_C_BEARD, 255u);
    mp_gfx_fill_circle(fb, mx - 9.5f, my + 16.0f, 7.6f, GM_C_BEARD, 255u);
    mp_gfx_fill_circle(fb, mx + 9.5f, my + 16.0f, 7.6f, GM_C_BEARD, 255u);
    mp_gfx_fill_circle(fb, mx - 7.0f, my + 13.0f, 6.2f, GM_C_BEARD, 255u);
    mp_gfx_fill_circle(fb, mx + 7.0f, my + 13.0f, 6.2f, GM_C_BEARD, 255u);
    mp_gfx_fill_circle(fb, mx, my + 11.5f, 5.2f, GM_C_BEARD, 255u);
    /* Warm chestnut highlight tufts in beard/moustache */
    mp_gfx_fill_circle(fb, mx - 6.0f, my + 12.5f, 2.6f, GM_C_BEARD_HI, 165u);
    mp_gfx_fill_circle(fb, mx + 6.0f, my + 12.5f, 2.6f, GM_C_BEARD_HI, 165u);
    /* Warm round nose */
    mp_gfx_fill_circle(fb, mx, my + 8.5f, 3.8f, GM_C_CHEEK, 255u);
    mp_gfx_fill_circle(fb, mx - 1.0f, my + 7.4f, 1.3f, GM_C_GOLD_SPEC, 180u);

    /* ---- 4. Bright Crimson-Red Hard Hat + Golden Headlamp Dome ---- */
    mp_gfx_fill_round_rect(fb, (int)(mx - 26.0f), (int)(my - 32.0f), 52, 24, 15, GM_C_HAT_OUT);
    mp_gfx_fill_round_rect(fb, (int)(mx - 24.0f), (int)(my - 30.0f), 48, 21, 13, GM_C_HAT_RED);
    /* Glossy crimson crown highlight */
    mp_gfx_fill_round_rect(fb, (int)(mx - 18.0f), (int)(my - 27.0f), 17, 7, 3, GM_C_HAT_HI);
    /* Sculpted curved helmet brim with dark outline + golden trim */
    mp_gfx_fill_round_rect(fb, (int)(mx - 31.0f), (int)(my - 13.0f), 62, 9, 4, GM_C_HAT_OUT);
    mp_gfx_fill_round_rect(fb, (int)(mx - 29.0f), (int)(my - 11.0f), 58, 6, 3, GM_C_HAT_DARK);
    mp_gfx_hline(fb, (int)(mx - 26.0f), (int)(my - 11.0f), 52, GM_C_HAT_HI, 195u);

    /* Prominent Golden Headlamp Dome + warm glowing halo */
    float hl_y = my - 19.0f;
    mp_gfx_fill_circle(fb, mx, hl_y, 15.5f, GM_C_GOLD_BRIGHT, 48u);
    mp_gfx_fill_circle(fb, mx, hl_y, 10.0f, GM_C_HAT_OUT, 255u);
    mp_gfx_fill_circle(fb, mx, hl_y, 8.4f, GM_C_GOLD_BRIGHT, 255u);
    mp_gfx_fill_circle(fb, mx, hl_y, 6.2f, GM_C_GOLD_HI, 255u);
    mp_gfx_fill_circle(fb, mx, hl_y - 0.5f, 3.8f, MP_C_WHITE, 255u);

    /* ---- 5. Detailed Brass-and-Iron Winch Drum & Twin Cast-Iron Stanchions ---- */
    /* Twin heavy cast-iron mounting stanchions flanking the drum */
    for (int side = -1; side <= 1; side += 2) {
        int stx = (side < 0) ? (int)(mx - 34.0f) : (int)(mx + 21.0f);
        mp_gfx_fill_round_rect(fb, stx, (int)(wy - 17.0f), 13, 33, 4, GM_C_IRON_OUT);
        mp_gfx_fill_round_rect(fb, stx + 2, (int)(wy - 15.0f), 9, 29, 3, GM_C_CART_BODY);
        mp_gfx_vline(fb, stx + 2, (int)(wy - 14.0f), 26, GM_C_STEEL_MID, 145u);
        mp_gfx_fill_circle(fb, (float)(stx + 6), wy - 9.0f, 2.4f, GM_C_IRON_OUT, 255u);
        mp_gfx_fill_circle(fb, (float)(stx + 6), wy - 9.0f, 1.3f, GM_C_STEEL_HI, 220u);
        mp_gfx_fill_circle(fb, (float)(stx + 6), wy + 8.0f, 2.4f, GM_C_IRON_OUT, 255u);
        mp_gfx_fill_circle(fb, (float)(stx + 6), wy + 8.0f, 1.3f, GM_C_STEEL_HI, 220u);
    }

    /* Electric amber / gold aura when Turbo boosting or Gold Rush active */
    if (st->boosting) {
        mp_gfx_fill_circle(fb, mx, wy, 29.0f, GM_C_TURBO_GLOW, 62u);
    } else if (gm_rush_active(st)) {
        mp_gfx_fill_circle(fb, mx, wy, 26.0f, GM_C_GOLD_BRIGHT, 42u);
    }

    /* Brass-and-iron circular winch drum with visible coiled cable grooves */
    uint16_t flange_col = st->boosting ? GM_C_TURBO_GLOW : (gm_rush_active(st) ? GM_C_GOLD_BRIGHT : GM_C_GOLD_DEEP);
    mp_gfx_fill_circle(fb, mx, wy, 21.5f, GM_C_IRON_OUT, 255u);
    mp_gfx_fill_circle(fb, mx, wy, 19.2f, flange_col, 255u);
    mp_gfx_stroke_circle(fb, mx, wy, 18.8f, 1.6f, GM_C_GOLD_HI, 190u);
    /* Recessed drum barrel + concentric coiled cable grooves */
    mp_gfx_fill_circle(fb, mx, wy, 15.4f, GM_C_GOLD_RIM, 255u);
    mp_gfx_stroke_circle(fb, mx, wy, 14.0f, 1.8f, GM_C_ROPE_BASE, 235u);
    mp_gfx_stroke_circle(fb, mx, wy, 11.2f, 1.7f, GM_C_ROPE_HI, 220u);
    mp_gfx_stroke_circle(fb, mx, wy, 8.4f, 1.5f, GM_C_ROPE_BASE, 215u);

    /* Spinning drum spokes & coiled-cable groove highlights */
    for (int i = 0; i < 3; i++) {
        float a = w_ang + (float)i * 2.0943951f;
        float ca = mp_cosf(a);
        float sa = mp_sinf(a);
        mp_gfx_line(fb, mx + ca * 4.5f, wy + sa * 4.5f,
                    mx + ca * 15.0f, wy + sa * 15.0f,
                    3.2f, GM_C_IRON_OUT, 235u);
        mp_gfx_line(fb, mx + ca * 4.5f, wy + sa * 4.5f,
                    mx + ca * 14.5f, wy + sa * 14.5f,
                    1.8f, GM_C_GOLD_HI, 240u);
    }
    /* Upper-left metallic drum rim specular highlight */
    mp_gfx_arc(fb, mx, wy, 17.5f, 2.0f, 200.0f, 75.0f, GM_C_GOLD_SPEC, 205u);
    /* Central forged axle boss */
    mp_gfx_fill_circle(fb, mx, wy, 5.4f, GM_C_IRON_OUT, 255u);
    mp_gfx_fill_circle(fb, mx, wy, 3.0f, GM_C_GOLD_BRIGHT, 255u);
    mp_gfx_fill_circle(fb, mx - 0.8f, wy - 0.8f, 1.2f, MP_C_WHITE, 235u);
}

/* ---- Sculpted Procedural Ores, Minecart & Guides ---- */
static void gm_draw_motion_guides(mp_canvas_t *fb, const miner_state_t *st, float sx, float sy)
{
    for (uint8_t i = 0u; i < st->item_count; i++) {
        const gm_item_t *it = &st->items[i];
        if (it->axis == GM_AXIS_NONE || it->collected || (int8_t)i == st->caught_idx) continue;

        if (it->kind == GM_KIND_CART && it->axis == GM_AXIS_X) {
            /* Visible dual steel rails + wooden crossties across the shaft */
            float rx0 = gm_sx(it->min_pos - 36.0f) + sx;
            float rx1 = gm_sx(it->max_pos + 36.0f) + sx;
            float ry = gm_sy(it->y + it->radius * 0.90f) + sy;

            for (float tx = rx0 + 4.0f; tx <= rx1 - 4.0f; tx += 13.0f) {
                mp_gfx_fill_rect(fb, (int)tx - 2, (int)(ry - 5.0f), 4, 15, GM_C_TIMBER_MID);
                mp_gfx_hline(fb, (int)tx - 2, (int)(ry - 5.0f), 4, GM_C_TIMBER_HI, 150u);
            }
            mp_gfx_line(fb, rx0, ry - 2.0f, rx1, ry - 2.0f, 3.2f, GM_C_RAIL_DARK, 255u);
            mp_gfx_line(fb, rx0, ry - 2.5f, rx1, ry - 2.5f, 1.5f, GM_C_RAIL_STEEL, 240u);
            mp_gfx_line(fb, rx0, ry + 6.0f, rx1, ry + 6.0f, 3.2f, GM_C_RAIL_DARK, 255u);
            mp_gfx_line(fb, rx0, ry + 5.5f, rx1, ry + 5.5f, 1.5f, GM_C_RAIL_STEEL, 240u);
            mp_gfx_fill_round_rect(fb, (int)rx0 - 3, (int)(ry - 6.0f), 5, 16, 2, MP_C_ORANGE);
            mp_gfx_fill_round_rect(fb, (int)rx1 - 2, (int)(ry - 6.0f), 5, 16, 2, MP_C_ORANGE);
            continue;
        }

        /* Dashed patrol guide + motion trail + directional arrowhead */
        float ax = gm_sx(it->axis == GM_AXIS_X ? it->min_pos : it->x) + sx;
        float ay = gm_sy(it->axis == GM_AXIS_Y ? it->min_pos : it->y) + sy;
        float bx = gm_sx(it->axis == GM_AXIS_X ? it->max_pos : it->x) + sx;
        float by = gm_sy(it->axis == GM_AXIS_Y ? it->max_pos : it->y) + sy;
        uint16_t tcol = (it->kind == GM_KIND_ROCK) ? GM_C_STEEL_SHADE : GM_C_DIA_MID;

        int dashes = 8;
        for (int d = 0; d < dashes; d++) {
            float t0 = (float)d / (float)dashes;
            float t1 = ((float)d + 0.50f) / (float)dashes;
            mp_gfx_line(fb, ax + (bx - ax) * t0, ay + (by - ay) * t0,
                        ax + (bx - ax) * t1, ay + (by - ay) * t1,
                        1.8f, tcol, (it->kind == GM_KIND_ROCK) ? 95u : 150u);
        }

        float ix = gm_sx(it->x) + sx;
        float iy = gm_sy(it->y) + sy;
        float off = it->radius * GM_PLAYFIELD_SCALE * GM_ITEM_VIS_SCALE + 8.0f;
        uint16_t acol = (it->kind == GM_KIND_ROCK) ? GM_C_STONE_TXT : GM_C_DIA_HI;
        if (it->axis == GM_AXIS_Y) {
            /* Subtle speed streaks behind patrolling rock */
            if (it->kind == GM_KIND_ROCK) {
                float tr_dir = -(float)it->dir;
                for (int s = -1; s <= 1; s++) {
                    float lx = ix + (float)s * 10.0f;
                    float ly0 = iy + tr_dir * (off - 2.0f);
                    float ly1 = ly0 + tr_dir * (14.0f - (float)(s == 0 ? 0 : 4));
                    mp_gfx_line(fb, lx, ly0, lx, ly1, 2.2f, GM_C_ROCK_HI, 65u);
                }
            }
            float tip_y = iy + (float)it->dir * (off + 6.0f);
            float base_y = iy + (float)it->dir * (off - 2.0f);
            mp_gfx_fill_tri(fb, ix, tip_y, ix - 5.0f, base_y, ix + 5.0f, base_y, acol, 225u);
        } else {
            float tip_x = ix + (float)it->dir * (off + 6.0f);
            float base_x = ix + (float)it->dir * (off - 2.0f);
            mp_gfx_fill_tri(fb, tip_x, iy, base_x, iy - 5.0f, base_x, iy + 5.0f, acol, 225u);
        }
    }
}

static void gm_draw_gold_sprite(mp_canvas_t *fb, float cx, float cy, float rad, float rot_deg)
{
    /* Feathered warm golden ambient halo (soft 2-step, zero hard ring!) */
    mp_gfx_fill_circle(fb, cx, cy, rad * 1.44f, GM_C_GOLD_MID, 16u);
    mp_gfx_fill_circle(fb, cx, cy, rad * 1.18f, GM_C_GOLD_BRIGHT, 26u);

    /* 8-vertex sculptural chunky faceted metallic gold nugget */
    static const float s_ux[8] = { 0.04f,  0.68f,  0.98f,  0.74f,  0.10f, -0.62f, -0.98f, -0.68f};
    static const float s_uy[8] = {-0.98f, -0.74f, -0.10f,  0.66f,  0.98f,  0.76f,  0.12f, -0.64f};
    float cs = mp_cosf(rot_deg * GM_DEG2RAD_F);
    float sn = mp_sinf(rot_deg * GM_DEG2RAD_F);
    float xs[8], ys[8], ixs[8], iys[8];
    for (int i = 0; i < 8; i++) {
        gm_rot(cx, cy, s_ux[i] * rad, s_uy[i] * rad, cs, sn, &xs[i], &ys[i]);
        gm_rot(cx, cy, s_ux[i] * rad * 0.58f - rad * 0.08f, s_uy[i] * rad * 0.58f - rad * 0.10f,
               cs, sn, &ixs[i], &iys[i]);
    }

    /* Base rich warm gold midtone */
    gm_fill_poly(fb, xs, ys, 8, GM_C_GOLD_MID, 255u);

    /* Tier 1: Deep burnished bronze lower & right shadow bevel facets */
    mp_gfx_fill_tri(fb, ixs[2], iys[2], xs[2], ys[2], xs[3], ys[3], GM_C_GOLD_DEEP, 245u);
    mp_gfx_fill_tri(fb, ixs[2], iys[2], xs[3], ys[3], ixs[3], iys[3], GM_C_GOLD_DEEP, 245u);
    mp_gfx_fill_tri(fb, ixs[3], iys[3], xs[3], ys[3], xs[4], ys[4], GM_C_GOLD_RIM, 245u);
    mp_gfx_fill_tri(fb, ixs[3], iys[3], xs[4], ys[4], ixs[4], iys[4], GM_C_GOLD_RIM, 235u);
    mp_gfx_fill_tri(fb, ixs[4], iys[4], xs[4], ys[4], xs[5], ys[5], GM_C_GOLD_DEEP, 240u);
    mp_gfx_fill_tri(fb, ixs[4], iys[4], xs[5], ys[5], ixs[5], iys[5], GM_C_GOLD_DEEP, 235u);

    /* Tier 2: Warm amber-gold side bevel facets */
    mp_gfx_fill_tri(fb, ixs[1], iys[1], xs[1], ys[1], xs[2], ys[2], GM_C_GOLD_MID, 255u);
    mp_gfx_fill_tri(fb, ixs[5], iys[5], xs[5], ys[5], xs[6], ys[6], GM_C_GOLD_MID, 255u);

    /* Tier 3: Bright molten-gold upper-left facets */
    mp_gfx_fill_tri(fb, ixs[6], iys[6], xs[6], ys[6], xs[7], ys[7], GM_C_GOLD_BRIGHT, 255u);
    mp_gfx_fill_tri(fb, ixs[6], iys[6], xs[7], ys[7], ixs[7], iys[7], GM_C_GOLD_BRIGHT, 255u);
    mp_gfx_fill_tri(fb, ixs[7], iys[7], xs[7], ys[7], xs[0], ys[0], GM_C_GOLD_HI, 255u);
    mp_gfx_fill_tri(fb, ixs[7], iys[7], xs[0], ys[0], ixs[0], iys[0], GM_C_GOLD_HI, 255u);
    mp_gfx_fill_tri(fb, ixs[0], iys[0], xs[0], ys[0], xs[1], ys[1], GM_C_GOLD_BRIGHT, 255u);

    /* Tier 4: Faceted luminous inner crown table */
    float kcx, kcy;
    gm_rot(cx, cy, -rad * 0.10f, -rad * 0.12f, cs, sn, &kcx, &kcy);
    gm_fill_poly(fb, ixs, iys, 8, GM_C_GOLD_BRIGHT, 255u);
    mp_gfx_fill_tri(fb, kcx, kcy, ixs[7], iys[7], ixs[0], iys[0], GM_C_GOLD_HI, 255u);
    mp_gfx_fill_tri(fb, kcx, kcy, ixs[0], iys[0], ixs[1], iys[1], GM_C_GOLD_SPEC, 215u);
    mp_gfx_fill_tri(fb, kcx, kcy, ixs[3], iys[3], ixs[4], iys[4], GM_C_GOLD_MID, 235u);
    mp_gfx_fill_tri(fb, kcx, kcy, ixs[4], iys[4], ixs[5], iys[5], GM_C_GOLD_MID, 200u);

    /* Subtle internal facet ridge creases + bold dark obsidian-bronze silhouette */
    float out_w = mp_clampf(rad * 0.11f, 1.3f, 3.0f);
    float spec_w = mp_clampf(rad * 0.11f, 1.4f, 2.8f);
    gm_stroke_poly(fb, ixs, iys, 8, mp_clampf(rad * 0.05f, 0.8f, 1.4f), GM_C_GOLD_HI, 130u);
    gm_stroke_poly(fb, xs, ys, 8, out_w, GM_C_GOLD_OUT, 255u);

    /* Crisp white-gold specular bevel streak & sharp 4-point glint star */
    float hx0, hy0, hx1, hy1, sx0, sy0;
    gm_rot(cx, cy, -rad * 0.48f, -rad * 0.34f, cs, sn, &hx0, &hy0);
    gm_rot(cx, cy,  rad * 0.14f, -rad * 0.56f, cs, sn, &hx1, &hy1);
    gm_rot(cx, cy, -rad * 0.24f, -rad * 0.40f, cs, sn, &sx0, &sy0);
    mp_gfx_line(fb, hx0, hy0, hx1, hy1, spec_w, GM_C_GOLD_SPEC, 240u);
    if (rad >= 11.0f) {
        gm_draw_star4(fb, sx0, sy0, rad * 0.24f, MP_C_WHITE, 230u);
    }
}

static void gm_draw_diamond_sprite(mp_canvas_t *fb, float cx, float cy, float rad, float rot_deg, uint32_t anim_ms)
{
    /* Feathered multi-layer ice-cyan crystalline aura */
    float pulse = 0.92f + 0.10f * mp_sinf((float)anim_ms * 0.006f + cx * 0.05f);
    mp_gfx_fill_circle(fb, cx, cy, rad * 1.62f * pulse, GM_C_DIA_MID, 18u);
    mp_gfx_fill_circle(fb, cx, cy, rad * 1.24f * pulse, GM_C_DIA_HI, 30u);

    /* 6-vertex brilliant-cut crystal gem silhouette */
    static const float s_dx[6] = { 0.00f,  0.90f,  0.56f, 0.00f, -0.56f, -0.90f};
    static const float s_dy[6] = {-1.00f, -0.26f,  0.54f, 1.00f,  0.54f, -0.26f};
    float cs = mp_cosf(rot_deg * GM_DEG2RAD_F);
    float sn = mp_sinf(rot_deg * GM_DEG2RAD_F);
    float xs[6], ys[6];
    for (int i = 0; i < 6; i++) {
        gm_rot(cx, cy, s_dx[i] * rad, s_dy[i] * rad, cs, sn, &xs[i], &ys[i]);
    }
    float clx, cly, crx, cry, tlx, tly, trx, try_y;
    gm_rot(cx, cy, -0.28f * rad, -0.26f * rad, cs, sn, &clx, &cly);
    gm_rot(cx, cy,  0.28f * rad, -0.26f * rad, cs, sn, &crx, &cry);
    gm_rot(cx, cy, -0.36f * rad, -0.68f * rad, cs, sn, &tlx, &tly);
    gm_rot(cx, cy,  0.36f * rad, -0.68f * rad, cs, sn, &trx, &try_y);

    /* Multi-faceted sapphire -> electric cyan -> luminous white shading */
    gm_fill_poly(fb, xs, ys, 6, GM_C_DIA_MID, 255u);
    mp_gfx_fill_tri(fb, xs[0], ys[0], clx, cly, xs[5], ys[5], MP_C_WHITE, 250u);
    mp_gfx_fill_tri(fb, xs[0], ys[0], crx, cry, clx, cly, GM_C_DIA_HI, 255u);
    mp_gfx_fill_tri(fb, xs[0], ys[0], xs[1], ys[1], crx, cry, GM_C_DIA_MID, 255u);
    mp_gfx_fill_tri(fb, tlx, tly, trx, try_y, clx, cly, MP_C_WHITE, 220u);
    mp_gfx_fill_tri(fb, clx, cly, crx, cry, xs[3], ys[3], GM_C_DIA_HI, 235u);
    mp_gfx_fill_tri(fb, xs[5], ys[5], clx, cly, xs[4], ys[4], GM_C_DIA_MID, 245u);
    mp_gfx_fill_tri(fb, xs[4], ys[4], clx, cly, xs[3], ys[3], GM_C_DIA_DEEP, 210u);
    mp_gfx_fill_tri(fb, crx, cry, xs[1], ys[1], xs[2], ys[2], GM_C_DIA_DEEP, 245u);
    mp_gfx_fill_tri(fb, crx, cry, xs[2], ys[2], xs[3], ys[3], GM_C_DIA_OUT, 185u);

    /* Crisp dark sapphire outer silhouette + bright white internal crystal ridges */
    float dia_out_w = mp_clampf(rad * 0.11f, 1.3f, 2.5f);
    gm_stroke_poly(fb, xs, ys, 6, dia_out_w, GM_C_DIA_OUT, 255u);
    gm_stroke_poly(fb, xs, ys, 6, 1.0f, MP_C_WHITE, 195u);
    mp_gfx_line(fb, xs[5], ys[5], xs[1], ys[1], 1.4f, MP_C_WHITE, 225u);
    mp_gfx_line(fb, xs[0], ys[0], clx, cly, 1.3f, MP_C_WHITE, 210u);
    mp_gfx_line(fb, xs[0], ys[0], crx, cry, 1.2f, GM_C_DIA_HI, 195u);
    mp_gfx_line(fb, clx, cly, xs[3], ys[3], 1.3f, GM_C_DIA_DEEP, 200u);
    mp_gfx_line(fb, crx, cry, xs[3], ys[3], 1.3f, GM_C_DIA_OUT, 190u);

    /* Crisp 4-point brilliance star on upper-left crown */
    float bx = xs[0] * 0.52f + xs[5] * 0.48f;
    float by = ys[0] * 0.52f + ys[5] * 0.48f;
    gm_draw_star4(fb, bx, by, mp_clampf(rad * 0.34f, 2.6f, 7.6f) * pulse, MP_C_WHITE, 250u);
}

static void gm_draw_rock_sprite(mp_canvas_t *fb, float cx, float cy, float rad, float rot_deg)
{
    static const float s_rx[8] = {-0.84f, -0.22f,  0.54f,  0.98f,  0.76f,  0.14f, -0.58f, -0.98f};
    static const float s_ry[8] = {-0.54f, -0.96f, -0.78f, -0.10f,  0.66f,  0.96f,  0.80f,  0.14f};
    float cs = mp_cosf(rot_deg * GM_DEG2RAD_F);
    float sn = mp_sinf(rot_deg * GM_DEG2RAD_F);
    float xs[8], ys[8], ixs[8], iys[8];
    for (int i = 0; i < 8; i++) {
        gm_rot(cx, cy, s_rx[i] * rad, s_ry[i] * rad, cs, sn, &xs[i], &ys[i]);
        gm_rot(cx, cy, s_rx[i] * rad * 0.54f - rad * 0.06f, s_ry[i] * rad * 0.54f - rad * 0.08f,
               cs, sn, &ixs[i], &iys[i]);
    }

    /* Layered chiseled granite boulder */
    gm_fill_poly(fb, xs, ys, 8, GM_C_ROCK_MID, 255u);
    /* Chiseled lit upper-left granite faces */
    mp_gfx_fill_tri(fb, ixs[0], iys[0], xs[0], ys[0], xs[1], ys[1], GM_C_ROCK_HI, 250u);
    mp_gfx_fill_tri(fb, ixs[0], iys[0], xs[1], ys[1], ixs[1], iys[1], GM_C_ROCK_HI, 240u);
    mp_gfx_fill_tri(fb, ixs[7], iys[7], xs[7], ys[7], xs[0], ys[0], GM_C_ROCK_HI, 200u);
    mp_gfx_fill_tri(fb, ixs[1], iys[1], xs[1], ys[1], xs[2], ys[2], GM_C_ROCK_HI, 175u);
    /* Deep basalt bottom-right shadow faces */
    mp_gfx_fill_tri(fb, ixs[3], iys[3], xs[3], ys[3], xs[4], ys[4], GM_C_ROCK_DARK, 245u);
    mp_gfx_fill_tri(fb, ixs[4], iys[4], xs[4], ys[4], xs[5], ys[5], GM_C_ROCK_DARK, 255u);
    mp_gfx_fill_tri(fb, ixs[4], iys[4], xs[5], ys[5], ixs[5], iys[5], GM_C_ROCK_DARK, 240u);
    mp_gfx_fill_tri(fb, ixs[5], iys[5], xs[5], ys[5], xs[6], ys[6], GM_C_ROCK_CRACK, 225u);
    /* Inner chiseled flat table */
    gm_fill_poly(fb, ixs, iys, 8, GM_C_ROCK_MID, 245u);
    mp_gfx_fill_tri(fb, cx - rad * 0.08f, cy - rad * 0.08f, ixs[0], iys[0], ixs[1], iys[1], GM_C_ROCK_HI, 210u);
    /* Bold obsidian rock outline */
    gm_stroke_poly(fb, xs, ys, 8, 2.8f, GM_C_ROCK_OUT, 255u);

    /* Branching granite fracture fissures & chiseled mineral pits */
    float c0x, c0y, c1x, c1y, c2x, c2y, c3x, c3y, p0x, p0y;
    gm_rot(cx, cy, -0.44f * rad, -0.20f * rad, cs, sn, &c0x, &c0y);
    gm_rot(cx, cy,  0.08f * rad, -0.38f * rad, cs, sn, &c1x, &c1y);
    gm_rot(cx, cy,  0.46f * rad, -0.02f * rad, cs, sn, &c2x, &c2y);
    gm_rot(cx, cy, -0.08f * rad,  0.38f * rad, cs, sn, &c3x, &c3y);
    gm_rot(cx, cy, -0.36f * rad,  0.22f * rad, cs, sn, &p0x, &p0y);
    mp_gfx_line(fb, c0x, c0y, c1x, c1y, 2.0f, GM_C_ROCK_CRACK, 230u);
    mp_gfx_line(fb, c1x, c1y, c2x, c2y, 1.8f, GM_C_ROCK_CRACK, 215u);
    mp_gfx_line(fb, c1x, c1y, c3x, c3y, 1.6f, GM_C_ROCK_CRACK, 200u);
    mp_gfx_fill_circle(fb, p0x, p0y, rad * 0.09f, GM_C_ROCK_DARK, 195u);
}

static void gm_draw_cart_sprite(mp_canvas_t *fb, const gm_item_t *it, float cx, float cy,
                                float scale, uint32_t anim_ms, bool show_tag)
{
    float r = (it->size * 0.5f) * scale;
    int16_t val = (it->locked_value > 0) ? it->locked_value : it->value;
    bool is_top = (val >= 420);
    bool locked = (it->locked_value > 0);

    /* Overflowing faceted golden ore pile inside cart */
    float sack_r = r * 0.50f;
    mp_gfx_fill_circle(fb, cx - sack_r * 0.45f, cy - r * 0.36f, sack_r * 0.65f, GM_C_GOLD_DEEP, 255u);
    mp_gfx_fill_circle(fb, cx + sack_r * 0.45f, cy - r * 0.36f, sack_r * 0.65f, GM_C_GOLD_MID, 255u);
    mp_gfx_fill_circle(fb, cx, cy - r * 0.46f, sack_r, GM_C_GOLD_BRIGHT, 255u);
    mp_gfx_fill_circle(fb, cx - sack_r * 0.25f, cy - r * 0.56f, sack_r * 0.45f, GM_C_GOLD_HI, 245u);
    mp_gfx_stroke_circle(fb, cx, cy - r * 0.46f, sack_r, 1.8f, GM_C_GOLD_OUT, 235u);

    /* Cast-iron trapezoidal ore cart hopper with heavy iron outline */
    float xs[4] = {cx - r * 1.04f, cx + r * 1.04f, cx + r * 0.78f, cx - r * 0.78f};
    float ys[4] = {cy - r * 0.34f, cy - r * 0.34f, cy + r * 0.44f, cy + r * 0.44f};
    gm_fill_poly(fb, xs, ys, 4, GM_C_CART_BODY, 255u);
    mp_gfx_fill_rect(fb, (int)(cx - r * 1.10f), (int)(cy - r * 0.46f), (int)(r * 2.20f), (int)(r * 0.22f) + 3, GM_C_CART_RIM);
    mp_gfx_hline(fb, (int)(cx - r * 1.06f), (int)(cy - r * 0.46f), (int)(r * 2.12f), GM_C_STEEL_HI, 200u);
    /* Golden emblem medallion on cart side */
    mp_gfx_fill_circle(fb, cx, cy + r * 0.06f, r * 0.30f, GM_C_IRON_OUT, 255u);
    mp_gfx_fill_circle(fb, cx, cy + r * 0.06f, r * 0.23f, is_top ? GM_C_GOLD_HI : GM_C_GOLD_MID, 255u);
    gm_stroke_poly(fb, xs, ys, 4, 2.4f, GM_C_IRON_OUT, 255u);

    /* Direction chevron leading ahead of moving cart */
    float dir_f = (float)it->dir;
    float ax = cx + dir_f * (r * 1.24f);
    mp_gfx_fill_tri(fb, ax + dir_f * 7.5f * scale, cy,
                    ax - dir_f * 3.0f * scale, cy - 5.8f * scale,
                    ax - dir_f * 3.0f * scale, cy + 5.8f * scale,
                    MP_C_ORANGE, 245u);

    /* Twin flanged iron wheels */
    float wy = cy + r * 0.58f;
    float wr = 5.8f * scale;
    float w_ang = cx * 0.14f;
    for (int s = -1; s <= 1; s += 2) {
        float wx = cx + (float)s * r * 0.54f;
        mp_gfx_fill_circle(fb, wx, wy, wr + 1.0f, GM_C_IRON_OUT, 255u);
        mp_gfx_fill_circle(fb, wx, wy, wr * 0.84f, GM_C_CART_DARK, 255u);
        mp_gfx_stroke_circle(fb, wx, wy, wr * 0.78f, 1.8f, GM_C_RAIL_STEEL, 245u);
        mp_gfx_line(fb, wx - mp_cosf(w_ang) * wr * 0.55f, wy - mp_sinf(w_ang) * wr * 0.55f,
                    wx + mp_cosf(w_ang) * wr * 0.55f, wy + mp_sinf(w_ang) * wr * 0.55f,
                    1.5f, GM_C_GOLD_BRIGHT, 210u);
    }

    /* Bold live-cycling price tag pill above cart (freezes at collision!) */
    if (show_tag) {
        char pbuf[24];
        if (locked) snprintf(pbuf, sizeof(pbuf), "$%d!", (int)val);
        else snprintf(pbuf, sizeof(pbuf), "$%d", (int)val);
        int pw = locked ? 78 : 68;
        int ph = 26;
        int px = (int)cx - pw / 2;
        int py = (int)(cy - r - 30.0f);
        uint16_t border = locked ? GM_C_GOLD_SPEC : (is_top ? GM_C_GOLD_BRIGHT : (val >= 260 ? MP_C_ORANGE : MP_C_GRAY5));
        uint16_t txt_c = (is_top || locked) ? GM_C_GOLD_BRIGHT : (val >= 260 ? GM_C_GOLD_MID : MP_C_LIGHT);
        if (is_top && !locked) {
            float p = 0.5f + 0.5f * mp_sinf((float)anim_ms * 0.014f);
            mp_gfx_fill_round_rect_a(fb, px - 3, py - 3, pw + 6, ph + 6, 14, GM_C_GOLD_BRIGHT, (uint8_t)(42.0f + p * 48.0f));
        }
        mp_gfx_fill_round_rect_a(fb, px, py, pw, ph, 13, MP_C_BG, 232u);
        mp_gfx_stroke_round_rect(fb, px, py, pw, ph, 13, (is_top || locked) ? 2 : 1, border, 250u);
        mp_font_draw_aligned(fb, MP_FONT_SM, px, py + 2, pw, MP_ALIGN_CENTER, pbuf, txt_c, 255u);
    }
}

static void gm_draw_item(mp_canvas_t *fb, const gm_item_t *it, float sx, float sy,
                         float scale, uint32_t anim_ms, bool is_caught)
{
    float bob = (it->kind == GM_KIND_CART && !is_caught)
                    ? mp_sinf((float)anim_ms * 0.011f + it->x * 0.04f) * 1.4f
                    : 0.0f;
    float vy = sy + bob;
    float rad = (it->size * 0.5f) * scale;

    /* Ground shadow anchoring ore in cavern floor */
    if (!is_caught) {
        mp_gfx_fill_circle(fb, sx + 1.5f, vy + rad * 0.72f, rad * 0.76f, MP_C_BG, 118u);
    }

    if (it->kind == GM_KIND_GOLD) {
        gm_draw_gold_sprite(fb, sx, vy, rad, it->rotation_deg);
    } else if (it->kind == GM_KIND_DIAMOND) {
        gm_draw_diamond_sprite(fb, sx, vy, rad, it->rotation_deg, anim_ms);
    } else if (it->kind == GM_KIND_ROCK) {
        gm_draw_rock_sprite(fb, sx, vy, rad, it->rotation_deg);
    } else {
        gm_draw_cart_sprite(fb, it, sx, vy, scale, anim_ms, true);
    }

    /* Delicate 4-point diamond-star sparkles flanking treasures (matching reference!) */
    if (!is_caught && it->kind != GM_KIND_ROCK) {
        float ang = (float)anim_ms * 0.0010f + it->x * 0.07f;
        float orb = rad + 6.5f;
        float spx = sx + mp_cosf(ang) * orb;
        float spy = vy + mp_sinf(ang) * orb;
        float pulse = 0.5f + 0.5f * mp_sinf((float)anim_ms * 0.0055f + it->y * 0.09f);
        uint8_t a = (uint8_t)(110.0f + pulse * 140.0f);
        uint16_t scol = (it->kind == GM_KIND_DIAMOND) ? MP_C_WHITE : GM_C_GOLD_HI;
        gm_draw_star4(fb, spx, spy, 4.2f + pulse * 2.8f, scol, a);
        /* Secondary opposite faint twinkle for extra jewel richness */
        float spx2 = sx - mp_cosf(ang + 0.6f) * (orb + 1.0f);
        float spy2 = vy - mp_sinf(ang + 0.6f) * (orb + 1.0f);
        gm_draw_star4(fb, spx2, spy2, 2.8f + (1.0f - pulse) * 2.0f, scol, (uint8_t)(a >> 1));
    }
}

static void gm_draw_tnt_bundle(mp_canvas_t *fb, float cx, float cy, float sc, uint32_t anim_ms, bool urgent)
{
    float pulse = urgent ? (1.0f + 0.10f * mp_sinf((float)anim_ms * 0.015f)) : 1.0f;
    float s = sc * pulse;
    if (urgent) {
        mp_gfx_fill_circle(fb, cx, cy, 24.0f * s, MP_C_ORANGE, 78u);
    } else {
        mp_gfx_fill_circle(fb, cx, cy, 16.0f * s, GM_C_TNT_RED, 34u);
    }
    int sw = (int)(6.6f * s + 0.5f);
    int sh = (int)(22.0f * s + 0.5f);
    if (sw < 4) sw = 4;
    if (sh < 13) sh = 13;
    /* 3 chunky crimson dynamite sticks with dark iron outline & black tape straps */
    for (int i = -1; i <= 1; i++) {
        int bx = (int)(cx + (float)i * (float)(sw + 1) - (float)sw * 0.5f);
        int by = (int)(cy - (float)sh * 0.5f) + (i == 0 ? -1 : 1);
        mp_gfx_fill_round_rect(fb, bx - 1, by - 1, sw + 2, sh + 2, 2, GM_C_IRON_OUT);
        mp_gfx_fill_round_rect(fb, bx, by, sw, sh, 2, (i == 0) ? GM_C_TNT_RED : GM_C_TNT_DARK);
        if (i == 0) {
            mp_gfx_vline(fb, bx + 1, by + 2, sh - 4, GM_C_HAT_HI, 175u);
        }
    }
    /* Twin dark binding straps + crisp white center TNT label strip */
    int bw = (int)((float)sw * 3.5f);
    int blx = (int)(cx - (float)bw * 0.5f);
    mp_gfx_fill_rect(fb, blx, (int)(cy - (float)sh * 0.28f), bw, (int)(3.0f * s) + 1, GM_C_IRON_OUT);
    mp_gfx_fill_rect(fb, blx, (int)(cy + (float)sh * 0.18f), bw, (int)(3.0f * s) + 1, GM_C_IRON_OUT);
    mp_gfx_fill_rect(fb, blx + 1, (int)(cy - 2.2f * s), bw - 2, (int)(4.4f * s) + 1, GM_C_GOLD_SPEC);

    /* Curved burning fuse + animated star spark */
    float fx0 = cx;
    float fy0 = cy - (float)sh * 0.5f - 1.0f;
    float fx1 = cx + 6.0f * s;
    float fy1 = fy0 - 6.5f * s;
    mp_gfx_line(fb, fx0, fy0, fx1, fy1, 2.0f, GM_C_ROPE_HI, 245u);
    float sp = 3.2f + 1.8f * mp_sinf((float)anim_ms * 0.024f);
    gm_draw_star4(fb, fx1, fy1, sp * 1.45f, GM_C_GOLD_HI, 245u);
    mp_gfx_fill_circle(fb, fx1, fy1, sp * 0.52f, MP_C_WHITE, 255u);
}

/* ---- Thick Braided Golden-Hemp Rope + Sculpted Beveled Forged-Steel Claw ---- */
static void gm_draw_rope_and_hook(mp_canvas_t *fb, const miner_state_t *st, float sx, float sy)
{
    float hx_w, hy_w;
    gm_hook_pt(st->angle_deg, st->rope_len, st->origin_x, &hx_w, &hy_w);

    float ox = gm_sx(st->origin_x) + sx;
    float oy = GM_ORIGIN_Y + sy;
    float hx = gm_sx(hx_w) + sx;
    float hy = gm_sy(hy_w) + sy;

    /* Faint dotted golden aim trajectory cue while swinging */
    if (st->mode == GM_MODE_PLAYING && st->phase == GM_PHASE_SWING) {
        float rad = st->angle_deg * GM_DEG2RAD_F;
        float dirx = mp_sinf(rad);
        float diry = mp_cosf(rad);
        uint16_t guide_col = gm_rush_active(st) ? GM_C_GOLD_HI : GM_C_GOLD_MID;
        for (int g = 1; g <= 7; g++) {
            float d = (float)g * 15.0f + 8.0f;
            float px = hx + dirx * d;
            float py = hy + diry * d;
            if (py > 402.0f || px < 32.0f || px > 448.0f) break;
            uint8_t ga = (uint8_t)mp_clampi(110 - g * 12, 20, 110);
            mp_gfx_fill_circle(fb, px, py, (g == 7) ? 2.6f : 1.6f, guide_col, ga);
        }
    }

    /* Quadratic Bezier control point for realistic rope sway & haul tension */
    float dx = hx - ox;
    float dy = hy - oy;
    float dist = mp_sqrtf(dx * dx + dy * dy);
    if (dist < 1.0f) dist = 1.0f;
    float phase_str = (st->phase == GM_PHASE_SWING) ? 3.2f : mp_clampf(dist * 0.040f, 3.0f, 9.5f);
    float load_str = 1.0f;
    if (st->caught_idx >= 0 && st->caught_idx < (int8_t)st->item_count) {
        load_str = (st->items[st->caught_idx].kind == GM_KIND_ROCK) ? 0.50f : 0.70f;
    }
    float sway = (st->mode == GM_MODE_PLAYING && !st->time_expired)
                     ? mp_sinf((float)st->anim_ms * 0.0068f + st->angle_deg * 0.035f) * phase_str * load_str
                     : 0.0f;
    float ctrl_x = (ox + hx) * 0.5f - (dy / dist) * sway;
    float ctrl_y = (oy + hy) * 0.5f + (dx / dist) * sway;

    /* Thick 3.4px+ golden-hemp braided rope with dark outline & alternating twist highlights */
    int segs = mp_clampi((int)(dist / 13.0f) + 6, 8, 22);
    float prev_x = ox, prev_y = oy;
    bool rush = gm_rush_active(st);
    float rope_w = st->boosting ? 4.4f : 3.4f;
    uint16_t rope_hi = st->boosting ? GM_C_ELEC_HI : (rush ? GM_C_GOLD_SPEC : GM_C_ROPE_HI);
    uint16_t rope_mid = st->boosting ? GM_C_TURBO_GLOW : (rush ? GM_C_GOLD_BRIGHT : GM_C_ROPE_BASE);

    for (int i = 1; i <= segs; i++) {
        float t = (float)i / (float)segs;
        float inv = 1.0f - t;
        float nx = inv * inv * ox + 2.0f * inv * t * ctrl_x + t * t * hx;
        float ny = inv * inv * oy + 2.0f * inv * t * ctrl_y + t * t * hy;

        if (rush || st->boosting) {
            mp_gfx_line(fb, prev_x, prev_y, nx, ny, rope_w + 5.2f,
                        st->boosting ? GM_C_TURBO_GLOW : GM_C_GOLD_MID, 48u);
        }
        /* Heavy dark outline backing */
        mp_gfx_line(fb, prev_x, prev_y, nx, ny, rope_w + 2.2f, GM_C_IRON_OUT, 245u);
        /* Golden-hemp braided core */
        mp_gfx_line(fb, prev_x, prev_y, nx, ny, rope_w, rope_mid, 255u);
        /* Alternating twist highlight & shadow notch */
        if ((i & 1) != 0) {
            mp_gfx_line(fb, prev_x, prev_y, nx, ny, rope_w * 0.55f, rope_hi, 235u);
        } else {
            mp_gfx_line(fb, prev_x, prev_y, nx, ny, rope_w * 0.45f, GM_C_ROPE_DARK, 165u);
        }
        prev_x = nx;
        prev_y = ny;
    }

    /* Draw caught item clamped firmly beneath hook */
    if (st->caught_idx >= 0 && st->caught_idx < (int8_t)st->item_count) {
        const gm_item_t *cit = &st->items[st->caught_idx];
        float rad = st->angle_deg * GM_DEG2RAD_F;
        float off = 18.0f + cit->radius * 0.62f * GM_PLAYFIELD_SCALE;
        float cix = hx + mp_sinf(rad) * off;
        float ciy = hy + mp_cosf(rad) * off;
        gm_draw_item(fb, cit, cix, ciy, GM_PLAYFIELD_SCALE * 0.86f, st->anim_ms, true);
    }

    /* ---- Chunky Beveled Forged-Steel Articulated Twin Claw ---- */
    float lag_rad = (st->mode == GM_MODE_PLAYING)
                        ? mp_sinf((float)st->anim_ms * 0.006f + st->angle_deg * 0.025f) *
                              (st->phase == GM_PHASE_SWING ? 0.042f : 0.070f)
                        : 0.0f;
    float hook_ang = -st->angle_deg * GM_DEG2RAD_F + lag_rad;
    float cs = mp_cosf(hook_ang);
    float sn = mp_sinf(hook_ang);

    uint16_t bevel_hi = (st->caught_idx >= 0) ? GM_C_GOLD_HI : GM_C_STEEL_HI;
    uint16_t steel_mid = (st->caught_idx >= 0) ? GM_C_GOLD_MID : GM_C_STEEL_MID;

    /* Top forged swivel shackle eye */
    float eye_x, eye_y, piv_x, piv_y;
    gm_rot(hx, hy, 0.0f, -7.5f, cs, sn, &eye_x, &eye_y);
    gm_rot(hx, hy, 0.0f,  5.5f, cs, sn, &piv_x, &piv_y);

    mp_gfx_fill_circle(fb, eye_x, eye_y, 6.4f, GM_C_IRON_OUT, 255u);
    mp_gfx_fill_circle(fb, eye_x, eye_y, 4.5f, GM_C_STEEL_MID, 255u);
    mp_gfx_fill_circle(fb, eye_x, eye_y, 2.1f, GM_C_WALL, 255u);

    /* Chunky beveled forged twin claw prongs (sculpted polygons, NOT wireframe!) */
    float spread = 0.56f + 0.58f * st->jaw_open; /* 0.56 clamped .. 1.14 open */
    for (int side = -1; side <= 1; side += 2) {
        float sf = (float)side;
        float uxs[4], uys[4]; /* Upper arm forged polygon */
        float lxs[4], lys[4]; /* Curved tapered lower claw blade polygon */
        float kx, ky;         /* Knuckle joint center */

        float k_lx = sf * (16.5f * spread);
        float k_ly = 14.5f;
        float tip_lx = sf * (7.2f * spread + 2.6f * (1.0f - st->jaw_open));
        float tip_ly = 27.5f;

        /* Upper forged arm (shoulder -> knuckle) */
        gm_rot(hx, hy, sf * 3.5f, 2.0f, cs, sn, &uxs[0], &uys[0]);
        gm_rot(hx, hy, k_lx + sf * 3.2f, k_ly - 2.4f, cs, sn, &uxs[1], &uys[1]);
        gm_rot(hx, hy, k_lx - sf * 2.2f, k_ly + 2.6f, cs, sn, &uxs[2], &uys[2]);
        gm_rot(hx, hy, sf * 2.0f, 8.8f, cs, sn, &uxs[3], &uys[3]);

        gm_fill_poly(fb, uxs, uys, 4, steel_mid, 255u);
        mp_gfx_fill_tri(fb, uxs[0], uys[0], uxs[1], uys[1], uxs[2], uys[2], bevel_hi, 190u);
        mp_gfx_fill_tri(fb, uxs[0], uys[0], uxs[2], uys[2], uxs[3], uys[3], GM_C_STEEL_SHADE, 160u);
        gm_stroke_poly(fb, uxs, uys, 4, 2.2f, GM_C_IRON_OUT, 255u);
        mp_gfx_line(fb, uxs[0], uys[0], uxs[1], uys[1], 1.5f, bevel_hi, 235u);

        /* Lower forged crescent blade (knuckle -> sharp inward barb tip) */
        gm_rot(hx, hy, k_lx + sf * 3.0f, k_ly - 1.2f, cs, sn, &lxs[0], &lys[0]);
        gm_rot(hx, hy, k_lx + sf * 1.4f, k_ly + 7.5f, cs, sn, &lxs[1], &lys[1]);
        gm_rot(hx, hy, tip_lx, tip_ly, cs, sn, &lxs[2], &lys[2]);
        gm_rot(hx, hy, k_lx - sf * 2.5f, k_ly + 2.4f, cs, sn, &lxs[3], &lys[3]);

        gm_fill_poly(fb, lxs, lys, 4, steel_mid, 255u);
        mp_gfx_fill_tri(fb, lxs[0], lys[0], lxs[1], lys[1], lxs[2], lys[2], bevel_hi, 240u);
        mp_gfx_fill_tri(fb, lxs[0], lys[0], lxs[2], lys[2], lxs[3], lys[3], GM_C_STEEL_SHADE, 180u);
        gm_stroke_poly(fb, lxs, lys, 4, 2.2f, GM_C_IRON_OUT, 255u);
        mp_gfx_line(fb, lxs[0], lys[0], lxs[1], lys[1], 1.6f, MP_C_WHITE, 225u);
        mp_gfx_line(fb, lxs[1], lys[1], lxs[2], lys[2], 1.5f, bevel_hi, 235u);

        /* Forged knuckle rivet pin */
        gm_rot(hx, hy, k_lx, k_ly, cs, sn, &kx, &ky);
        mp_gfx_fill_circle(fb, kx, ky, 4.2f, GM_C_IRON_OUT, 255u);
        mp_gfx_fill_circle(fb, kx, ky, 2.4f, bevel_hi, 255u);
    }

    /* Heavy forged hexagonal central clevis yoke & brass center bolt */
    float yxs[4], yys[4];
    gm_rot(hx, hy, -4.5f, -3.5f, cs, sn, &yxs[0], &yys[0]);
    gm_rot(hx, hy,  4.5f, -3.5f, cs, sn, &yxs[1], &yys[1]);
    gm_rot(hx, hy,  6.8f,  8.5f, cs, sn, &yxs[2], &yys[2]);
    gm_rot(hx, hy, -6.8f,  8.5f, cs, sn, &yxs[3], &yys[3]);
    gm_fill_poly(fb, yxs, yys, 4, steel_mid, 255u);
    mp_gfx_fill_tri(fb, yxs[0], yys[0], yxs[1], yys[1], yxs[3], yys[3], bevel_hi, 220u);
    gm_stroke_poly(fb, yxs, yys, 4, 2.2f, GM_C_IRON_OUT, 255u);
    mp_gfx_fill_circle(fb, piv_x, piv_y, 4.4f, GM_C_IRON_OUT, 255u);
    mp_gfx_fill_circle(fb, piv_x, piv_y, 2.5f, GM_C_GOLD_BRIGHT, 255u);
}

static void gm_draw_fx(mp_canvas_t *fb, const miner_state_t *st, float sx, float sy)
{
    /* Shockwave rings */
    for (int i = 0; i < GM_MAX_RINGS; i++) {
        const gm_ring_t *r = &st->rings[i];
        if (!r->active || r->life_ms == 0u) continue;
        float t = (float)r->age_ms / (float)r->life_ms;
        float ease = 1.0f - (1.0f - t) * (1.0f - t);
        float rad = r->r_start + (r->r_end - r->r_start) * ease;
        uint8_t a = (uint8_t)mp_clampi((int)((1.0f - t) * 230.0f), 0, 230);
        mp_gfx_stroke_circle(fb, r->x + sx, r->y + sy, rad, r->thickness, r->color, a);
    }

    /* Particles */
    for (int i = 0; i < GM_MAX_PARTS; i++) {
        const gm_part_t *p = &st->parts[i];
        if (!p->active || p->life_ms == 0u) continue;
        float t = (float)p->age_ms / (float)p->life_ms;
        uint8_t a = (uint8_t)mp_clampi((int)((1.0f - t) * 255.0f), 0, 255);
        float px = p->x + sx;
        float py = p->y + sy;
        if (p->kind == 2u) {
            if (t < 0.35f) {
                mp_gfx_fill_circle(fb, px, py, p->r * (0.7f + t), MP_C_ORANGE, 185u);
                mp_gfx_fill_circle(fb, px, py, p->r * (0.45f + t * 0.7f), MP_C_WHITE, 245u);
            } else {
                mp_gfx_fill_circle(fb, px, py, p->r * (1.15f - t * 0.45f), GM_C_GOLD_MID, a);
            }
        } else if (p->kind == 1u) {
            mp_gfx_line(fb, px - p->vx * 0.032f, py - p->vy * 0.032f, px, py, p->r, p->color, a);
        } else if (p->kind == 3u) {
            int sz = (int)(p->r * (1.1f - t * 0.4f));
            if (sz < 2) sz = 2;
            mp_gfx_fill_round_rect_a(fb, (int)px - sz / 2, (int)py - sz / 2, sz, sz, 1, p->color, a);
        } else {
            mp_gfx_fill_circle(fb, px, py, p->r * (1.0f - t * 0.4f), p->color, a);
        }
    }

    /* Floating score / event popups */
    for (int i = 0; i < GM_MAX_POPS; i++) {
        const gm_pop_t *p = &st->pops[i];
        if (!p->active || p->life_ms == 0u) continue;
        float t = (float)p->age_ms / (float)p->life_ms;
        uint8_t a = (uint8_t)mp_clampi((int)((1.0f - t * t) * 255.0f), 0, 255);
        int py = (int)(p->y - t * 34.0f);
        mp_font_draw_aligned(fb, MP_FONT_BODY, (int)p->x - 110 + 1, py + 1, 220, MP_ALIGN_CENTER,
                             p->text, MP_C_BG, (uint8_t)((a * 200u) >> 8));
        mp_font_draw_aligned(fb, MP_FONT_BODY, (int)p->x - 110, py, 220, MP_ALIGN_CENTER,
                             p->text, p->color, a);
    }

    /* Brief blast/rush screen impact flash */
    if (st->impact_flash_ms > 0u) {
        uint8_t fa = (uint8_t)mp_clampi((int)(st->impact_flash_ms / 3u), 0, 68);
        mp_gfx_fill_rect_a(fb, 0, 0, 480, 480, st->impact_color, fa);
    }
}

/* ---- Product HUD (Clean Refined Top Flanks + Tactile Bottom Arcade Action Deck) ---- */
static void gm_draw_hud(mp_canvas_t *fb, const mp_ctx_t *ctx, const miner_state_t *st)
{
    bool en = ctx && ctx->lang_en;
    const gm_level_def_t *lv = &s_levels[st->level_idx];

    /* Subtle borderless Top-Left '<' Back inside R60 safe corner (38, 38) */
    mp_gfx_line(fb, 43.0f, 29.0f, 33.0f, 39.0f, 3.4f, MP_C_BG, 165u);
    mp_gfx_line(fb, 33.0f, 39.0f, 43.0f, 49.0f, 3.4f, MP_C_BG, 165u);
    mp_gfx_line(fb, 42.0f, 28.0f, 32.0f, 38.0f, 3.0f, MP_C_WHITE, 245u);
    mp_gfx_line(fb, 32.0f, 38.0f, 42.0f, 48.0f, 3.0f, MP_C_WHITE, 245u);

    /* Subtle borderless Top-Right '||' Pause inside R60 safe corner (442, 38) */
    if (st->mode == GM_MODE_PAUSED) {
        mp_gfx_fill_tri(fb, 438.0f, 31.0f, 438.0f, 47.0f, 451.0f, 39.0f, MP_C_BG, 165u);
        mp_gfx_fill_tri(fb, 437.0f, 30.0f, 437.0f, 46.0f, 450.0f, 38.0f, GM_C_GOLD_BRIGHT, 255u);
    } else {
        mp_gfx_fill_round_rect_a(fb, 436, 30, 5, 18, 2, MP_C_BG, 165u);
        mp_gfx_fill_round_rect_a(fb, 446, 30, 5, 18, 2, MP_C_BG, 165u);
        mp_gfx_fill_round_rect(fb, 435, 29, 5, 18, 2, MP_C_WHITE);
        mp_gfx_fill_round_rect(fb, 445, 29, 5, 18, 2, MP_C_WHITE);
    }

    /* Left of Miner: Bold warm-gold $0 + clean crisp 目标 $550 directly below (NO boxes!) */
    char money_buf[24];
    gm_fmt_money(money_buf, sizeof(money_buf), st->score);
    mp_font_draw_aligned(fb, MP_FONT_LG, 58 + 2, 10 + 2, 118, MP_ALIGN_RIGHT, money_buf, MP_C_BG, 215u);
    mp_font_draw_aligned(fb, MP_FONT_LG, 58 + 1, 10, 118, MP_ALIGN_RIGHT, money_buf, GM_C_GOLD_MID, 235u);
    mp_font_draw_aligned(fb, MP_FONT_LG, 58, 10, 118, MP_ALIGN_RIGHT, money_buf, GM_C_GOLD_BRIGHT, 255u);

    char target_str[16];
    gm_fmt_money(target_str, sizeof(target_str), st->target_score);
    char goal_buf[36];
    if (en) snprintf(goal_buf, sizeof(goal_buf), "GOAL %s", target_str);
    else snprintf(goal_buf, sizeof(goal_buf), "目标 %s", target_str);
    uint16_t goal_col = (st->score >= st->target_score) ? MP_C_OK : GM_C_STONE_TXT;
    mp_font_draw_aligned(fb, MP_FONT_SM, 58 + 1, 46 + 1, 118, MP_ALIGN_RIGHT, goal_buf, MP_C_BG, 185u);
    mp_font_draw_aligned(fb, MP_FONT_SM, 58, 46, 118, MP_ALIGN_RIGHT, goal_buf, goal_col, 245u);

    const bool ia_ready = ctx && ctx->sensors && ctx->sensors->interact_ready;
    if (ia_ready) {
        const bool kl = ctx->sensors->interact_key_l;
        const bool kr = ctx->sensors->interact_key_r;
        const uint16_t l_bg = kl ? MP_C_ORANGE : GM_C_POD_BG;
        const uint16_t r_bg = kr ? MP_C_ORANGE : GM_C_POD_BG;
        mp_gfx_fill_round_rect(fb, 138, 66, 16, 16, 5, l_bg);
        mp_gfx_stroke_round_rect(fb, 138, 66, 16, 16, 5, 1, kl ? GM_C_GOLD_SPEC : GM_C_POD_RIM, 220u);
        mp_font_draw_aligned(fb, MP_FONT_SM, 138, 65, 16, MP_ALIGN_CENTER, "L", kl ? MP_C_WHITE : GM_C_STONE_TXT, 245u);
        mp_gfx_fill_round_rect(fb, 158, 66, 16, 16, 5, r_bg);
        mp_gfx_stroke_round_rect(fb, 158, 66, 16, 16, 5, 1, kr ? GM_C_GOLD_SPEC : GM_C_POD_RIM, 220u);
        mp_font_draw_aligned(fb, MP_FONT_SM, 158, 65, 16, MP_ALIGN_CENTER, "R", kr ? MP_C_WHITE : GM_C_STONE_TXT, 245u);
    }

    /* Right of Miner: Bold crisp white 50 (MP_FONT_DISP_48) + subtle clean amber L1 inline (NO box!) */
    int sec_left = (int)((st->remaining_ms + 999u) / 1000u);
    char time_buf[24];
    snprintf(time_buf, sizeof(time_buf), "%d", sec_left);
    uint16_t time_col = MP_C_WHITE;
    uint8_t time_a = 255u;
    if (sec_left <= 5 && st->clock_started) {
        time_col = MP_C_ERR;
        if (((st->anim_ms / 180u) & 1u) != 0u) time_a = 175u;
    } else if (sec_left <= 10 && st->clock_started) {
        time_col = GM_C_GOLD_BRIGHT;
    }
    mp_font_draw(fb, MP_FONT_DISP_48, 304 + 2, 8 + 2, time_buf, MP_C_BG, 210u);
    mp_font_draw(fb, MP_FONT_DISP_48, 304, 8, time_buf, time_col, time_a);

    /* Subtle clean amber L1..L5 inline right beside timer (zero bordered pill!) */
    char lv_buf[16];
    snprintf(lv_buf, sizeof(lv_buf), "L%u", (unsigned)(st->level_idx + 1u));
    int tw = mp_font_measure(MP_FONT_DISP_48, time_buf);
    int lbx = mp_clampi(304 + tw + 11, 352, 392);
    mp_font_draw(fb, MP_FONT_BODY, lbx + 1, 25 + 1, lv_buf, MP_C_BG, 185u);
    mp_font_draw(fb, MP_FONT_BODY, lbx, 25, lv_buf, GM_C_GOLD_BRIGHT, 245u);

    /* Clean dynamic Rush / Chain line directly beneath timer (matches reference RUSH 5s!) */
    if (st->mode == GM_MODE_PLAYING) {
        if (gm_rush_active(st)) {
            char rbuf[32];
            if (st->bonus_mode) {
                snprintf(rbuf, sizeof(rbuf), "%s", en ? "BONUS RUSH!" : "达标冲刺!");
            } else {
                int rs = (int)((st->rush_rem_ms + 999u) / 1000u);
                snprintf(rbuf, sizeof(rbuf), "RUSH %ds", rs);
            }
            uint16_t rc = st->bonus_mode ? MP_C_OK : GM_C_GOLD_BRIGHT;
            mp_font_draw_aligned(fb, MP_FONT_SM, 302 + 1, 57 + 1, 114, MP_ALIGN_LEFT, rbuf, MP_C_BG, 180u);
            mp_font_draw_aligned(fb, MP_FONT_SM, 302, 57, 114, MP_ALIGN_LEFT, rbuf, rc, 255u);
        } else if (lv->chain_enabled && st->chain > 0) {
            char cbuf[32];
            snprintf(cbuf, sizeof(cbuf), "%s %s", en ? "CHAIN" : "连击", s_chain_labels[st->chain]);
            mp_font_draw_aligned(fb, MP_FONT_SM, 302 + 1, 54 + 1, 114, MP_ALIGN_LEFT, cbuf, MP_C_BG, 180u);
            mp_font_draw_aligned(fb, MP_FONT_SM, 302, 54, 114, MP_ALIGN_LEFT, cbuf, GM_C_GOLD_BRIGHT, 255u);
            int cbw = 92;
            int cfill = (st->chain_win_limit_ms > 0u)
                            ? mp_clampi((int)((st->chain_win_ms * (uint32_t)cbw) / st->chain_win_limit_ms), 0, cbw)
                            : 0;
            mp_gfx_fill_round_rect(fb, 302, 75, cbw, 4, 2, GM_C_POD_BG);
            if (cfill > 0) mp_gfx_fill_round_rect(fb, 302, 75, cfill, 4, 2, GM_C_GOLD_BRIGHT);
        }
    }

    /* ---- Upgraded Tactile Bottom Arcade Action Deck (y=414..468, 100% R60-safe!) ---- */
    bool blast_ready = gm_can_blast(st);
    bool boost_ready = gm_can_boost(st);
    bool turbo_on = lv->turbo_enabled;
    float deck_pulse = 0.5f + 0.5f * mp_sinf((float)st->anim_ms * 0.0085f);

    /* 1) LEFT POD (x=50..136, y=416..466): Glowing TNT dynamite + count OR glowing faceted ores */
    int lpx = 50, lpy = 416, lpw = 86, lph = 50;
    if (blast_ready) {
        mp_gfx_fill_round_rect_a(fb, lpx - 3, lpy - 3, lpw + 6, lph + 6, 21, MP_C_ORANGE,
                                 (uint8_t)(48.0f + deck_pulse * 48.0f));
        mp_gfx_fill_vgrad_round_rect(fb, lpx, lpy, lpw, lph, 18, 0x5C1A08u, 0x260A04u);
        mp_gfx_stroke_round_rect(fb, lpx, lpy, lpw, lph, 18, 2, MP_C_ORANGE, 250u);
    } else {
        mp_gfx_fill_vgrad_round_rect(fb, lpx, lpy, lpw, lph, 18, 0x241910u, 0x110B07u);
        mp_gfx_stroke_round_rect(fb, lpx, lpy, lpw, lph, 18, 1, GM_C_POD_RIM, 225u);
        mp_gfx_hline(fb, lpx + 14, lpy + 1, lpw - 28, GM_C_GOLD_DEEP, 110u);
    }

    if (lv->blast_charges > 0u || st->blast_charges > 0) {
        if (st->blast_charges > 0) {
            gm_draw_tnt_bundle(fb, 75.0f, 443.0f, 0.90f, st->anim_ms, blast_ready);
            char tb[16];
            snprintf(tb, sizeof(tb), "×%d", (int)st->blast_charges);
            mp_font_draw(fb, MP_FONT_BODY, 96 + 1, 427 + 1, tb, MP_C_BG, 190u);
            mp_font_draw(fb, MP_FONT_BODY, 96, 427, tb, blast_ready ? GM_C_GOLD_SPEC : GM_C_GOLD_BRIGHT, 255u);
        } else {
            mp_font_draw_aligned(fb, MP_FONT_SM, lpx, 430, lpw, MP_ALIGN_CENTER, "TNT 0", GM_C_STONE_TXT, 155u);
        }
    } else if (lv->streak_enabled) {
        int rem_ore = 0;
        for (uint8_t i = 0u; i < st->item_count; i++) {
            if (!st->items[i].collected && st->items[i].kind != GM_KIND_ROCK) rem_ore++;
        }
        gm_draw_gold_sprite(fb, 73.0f, 434.0f, 9.5f, -8.0f);
        char obuf[16];
        snprintf(obuf, sizeof(obuf), "%d", rem_ore);
        mp_font_draw(fb, MP_FONT_SM, 88, 423, obuf, MP_C_WHITE, 245u);
        /* 3 luminous Lucky-streak pips tucked cleanly along bottom of pod */
        for (int p = 0; p < 3; p++) {
            float pip_x = 75.0f + (float)p * 18.0f;
            bool lit = (p < st->streak);
            if (lit) mp_gfx_fill_circle(fb, pip_x, 454.0f, 6.2f, GM_C_GOLD_BRIGHT, 65u);
            mp_gfx_fill_circle(fb, pip_x, 454.0f, 4.2f, lit ? GM_C_GOLD_BRIGHT : 0x2903u, 255u);
            if (lit) mp_gfx_fill_circle(fb, pip_x, 454.0f, 1.8f, MP_C_WHITE, 240u);
        }
    } else {
        int rem_gold = 0, rem_dia = 0;
        for (uint8_t i = 0u; i < st->item_count; i++) {
            if (st->items[i].collected) continue;
            if (st->items[i].kind == GM_KIND_DIAMOND) rem_dia++;
            else if (st->items[i].kind == GM_KIND_GOLD) rem_gold++;
        }
        gm_draw_gold_sprite(fb, 66.0f, 441.0f, 9.2f, -6.0f);
        char gbuf[16], dbuf[16];
        snprintf(gbuf, sizeof(gbuf), "%d", rem_gold);
        snprintf(dbuf, sizeof(dbuf), "%d", rem_dia);
        mp_font_draw(fb, MP_FONT_SM, 79, 430, gbuf, MP_C_WHITE, 250u);
        gm_draw_diamond_sprite(fb, 104.0f, 441.0f, 9.2f, 2.0f, st->anim_ms);
        mp_font_draw(fb, MP_FONT_SM, 117, 430, dbuf, MP_C_WHITE, 250u);
    }

    /* 2) CENTER BEVELED WARM-GOLD ARCADE ACTION PILL (x=144..336, y=414..468, w=192, h=54) */
    int cpx = 144, cpy = 414, cpw = 192, cph = 54;
    const char *center_msg = NULL;
    uint16_t center_txt_col = GM_C_GOLD_SPEC;
    uint32_t pill_top_rgb = 0x4E3211u;
    uint32_t pill_bot_rgb = 0x241507u;
    uint16_t pill_rim = GM_C_GOLD_BRIGHT;
    uint16_t pill_glow = GM_C_GOLD_MID;
    uint8_t pill_glow_a = 0u;
    bool interactive = false;
    bool wide_banner = false;

    if (st->toast_ms > 0u && st->toast_text[0] != '\0') {
        int tw_toast = mp_font_measure(MP_FONT_SM, st->toast_text);
        if (tw_toast <= cpw - 14) {
            center_msg = st->toast_text;
            center_txt_col = st->toast_color;
            pill_top_rgb = 0x3D2912u;
            pill_bot_rgb = 0x1A1108u;
            pill_rim = st->toast_color;
            pill_glow = st->toast_color;
            pill_glow_a = 42u;
        } else {
            wide_banner = true;
        }
    }
    if (!center_msg) {
        if (st->mode != GM_MODE_PLAYING) {
        center_msg = en ? "PAUSED" : "已暂停";
        center_txt_col = GM_C_STONE_TXT;
        pill_top_rgb = 0x241B14u;
        pill_bot_rgb = 0x130E0Au;
        pill_rim = GM_C_POD_RIM;
    } else if (st->phase == GM_PHASE_SWING) {
        center_msg = ia_ready ? (en ? "L: DROP CLAW" : "L 键看准落钩")
                              : (en ? "TAP TO DROP" : "看准落钩");
        center_txt_col = GM_C_GOLD_SPEC;
        pill_top_rgb = 0x6E4412u;
        pill_bot_rgb = 0x331D06u;
        pill_rim = GM_C_GOLD_HI;
        pill_glow = GM_C_GOLD_BRIGHT;
        pill_glow_a = (uint8_t)(32.0f + deck_pulse * 34.0f);
        interactive = true;
    } else if (st->phase == GM_PHASE_EXTEND) {
        center_msg = ia_ready ? (en ? "L: RECALL" : "L 键收钩")
                              : (en ? "TAP RECALL" : "再点收钩");
        center_txt_col = MP_C_WHITE;
        pill_top_rgb = 0x3A2A1Cu;
        pill_bot_rgb = 0x1B130Cu;
        pill_rim = GM_C_GOLD_MID;
        pill_glow = GM_C_GOLD_MID;
        pill_glow_a = 26u;
        interactive = true;
    } else if (st->phase == GM_PHASE_JAM) {
        center_msg = en ? "RESETTING..." : "绞盘复位中";
        center_txt_col = GM_C_STONE_TXT;
        pill_top_rgb = 0x241A12u;
        pill_bot_rgb = 0x130D09u;
        pill_rim = GM_C_POD_RIM;
    } else if (blast_ready) {
        center_msg = ia_ready ? (en ? "R: BLAST TNT!" : "R 键炸毁岩石")
                              : (en ? "BLAST ROCK!" : "炸毁岩石");
        center_txt_col = MP_C_WHITE;
        pill_top_rgb = 0x9E2B0Bu;
        pill_bot_rgb = 0x4C1104u;
        pill_rim = GM_C_GOLD_HI;
        pill_glow = MP_C_ORANGE;
        pill_glow_a = (uint8_t)(52.0f + deck_pulse * 48.0f);
        interactive = true;
    } else if (boost_ready) {
        center_msg = st->boosting
                         ? (en ? "TURBO BOOST!" : "涡轮加速中!")
                         : (ia_ready ? (en ? "HOLD L/R TURBO" : "按住 L/R 加速")
                                     : (en ? "HOLD TO TURBO" : "收钩中 · 长按加速"));
        center_txt_col = st->boosting ? MP_C_WHITE : GM_C_ELEC_HI;
        pill_top_rgb = st->boosting ? 0x8C5608u : 0x52340Eu;
        pill_bot_rgb = st->boosting ? 0x422403u : 0x241606u;
        pill_rim = st->boosting ? GM_C_ELEC_HI : GM_C_TURBO_GLOW;
        pill_glow = GM_C_TURBO_GLOW;
        pill_glow_a = st->boosting ? 72u : (uint8_t)(28.0f + deck_pulse * 26.0f);
        interactive = true;
    } else {
        center_msg = en ? "REELING IN..." : "正在回收...";
        center_txt_col = GM_C_STONE_TXT;
        pill_top_rgb = 0x2B1E13u;
        pill_bot_rgb = 0x160F0Au;
        pill_rim = GM_C_POD_RIM;
    }
    }

    if (wide_banner) {
        int tw_b = mp_font_measure(MP_FONT_SM, st->toast_text);
        int bw = mp_clampi(tw_b + 28, 180, 396);
        int bx = 240 - bw / 2;
        int by = 376;
        mp_gfx_fill_round_rect_a(fb, bx, by, bw, 30, 15, MP_C_BG, 224u);
        mp_gfx_stroke_round_rect(fb, bx, by, bw, 30, 15, 1, st->toast_color, 235u);
        mp_font_draw_aligned(fb, MP_FONT_SM, bx + 8, by + 4, bw - 16, MP_ALIGN_CENTER,
                             st->toast_text, st->toast_color, 255u);
    }

    if (pill_glow_a > 0u) {
        mp_gfx_fill_round_rect_a(fb, cpx - 4, cpy - 3, cpw + 8, cph + 6, 30, pill_glow, pill_glow_a);
    }
    mp_gfx_fill_vgrad_round_rect(fb, cpx, cpy, cpw, cph, 27, pill_top_rgb, pill_bot_rgb);
    /* Top tactile bevel specular arc + crisp rim */
    mp_gfx_hline(fb, cpx + 26, cpy + 2, cpw - 52, GM_C_GOLD_SPEC, interactive ? 170u : 70u);
    mp_gfx_hline(fb, cpx + 26, cpy + cph - 3, cpw - 52, GM_C_WALL, 180u);
    mp_gfx_stroke_round_rect(fb, cpx, cpy, cpw, cph, 27, interactive ? 2 : 1, pill_rim, 245u);

    /* Auto-choose bold MP_FONT_BODY when label fits cleanly, else crisp MP_FONT_SM */
    int body_w = mp_font_measure(MP_FONT_BODY, center_msg);
    if (body_w <= cpw - 22) {
        mp_font_draw_aligned(fb, MP_FONT_BODY, cpx + 1, cpy + 12 + 1, cpw, MP_ALIGN_CENTER, center_msg, MP_C_BG, 200u);
        mp_font_draw_aligned(fb, MP_FONT_BODY, cpx, cpy + 12, cpw, MP_ALIGN_CENTER, center_msg, center_txt_col, 255u);
    } else {
        mp_font_draw_aligned(fb, MP_FONT_SM, cpx + 1, cpy + 16 + 1, cpw, MP_ALIGN_CENTER, center_msg, MP_C_BG, 200u);
        mp_font_draw_aligned(fb, MP_FONT_SM, cpx, cpy + 16, cpw, MP_ALIGN_CENTER, center_msg, center_txt_col, 255u);
    }

    /* 3) RIGHT GLOWING HOLD / TURBO ARCADE POWER RING & BAR (x=344..430, y=416..466, w=86, h=50) */
    int rpx = 344, rpy = 416, rpw = 86, rph = 50;
    bool hold_lit = st->boosting || boost_ready;
    if (st->boosting) {
        mp_gfx_fill_round_rect_a(fb, rpx - 4, rpy - 4, rpw + 8, rph + 8, 22, GM_C_TURBO_GLOW,
                                 (uint8_t)(65.0f + deck_pulse * 50.0f));
        mp_gfx_fill_vgrad_round_rect(fb, rpx, rpy, rpw, rph, 18, 0x6B4308u, 0x2F1B04u);
        mp_gfx_stroke_round_rect(fb, rpx, rpy, rpw, rph, 18, 2, GM_C_ELEC_HI, 255u);
    } else if (boost_ready) {
        mp_gfx_fill_round_rect_a(fb, rpx - 3, rpy - 3, rpw + 6, rph + 6, 21, GM_C_TURBO_GLOW,
                                 (uint8_t)(30.0f + deck_pulse * 32.0f));
        mp_gfx_fill_vgrad_round_rect(fb, rpx, rpy, rpw, rph, 18, 0x452C0Bu, 0x1D1206u);
        mp_gfx_stroke_round_rect(fb, rpx, rpy, rpw, rph, 18, 2, GM_C_TURBO_GLOW, 245u);
    } else {
        mp_gfx_fill_vgrad_round_rect(fb, rpx, rpy, rpw, rph, 18, 0x241910u, 0x110B07u);
        mp_gfx_stroke_round_rect(fb, rpx, rpy, rpw, rph, 18, 1, turbo_on ? GM_C_GOLD_DEEP : GM_C_POD_RIM, 225u);
        mp_gfx_hline(fb, rpx + 14, rpy + 1, rpw - 28, GM_C_GOLD_DEEP, turbo_on ? 130u : 85u);
    }

    /* Circular glowing arcade power ring on left of HOLD pod */
    float ring_cx = 360.0f;
    float ring_cy = 441.0f;
    float ring_r = 10.5f;
    float energy_ratio = turbo_on ? mp_clampf(st->boost_energy / GM_BOOST_MAX, 0.0f, 1.0f) : 0.0f;
    if (hold_lit) {
        mp_gfx_fill_circle(fb, ring_cx, ring_cy, 15.0f, GM_C_TURBO_GLOW, st->boosting ? 80u : 38u);
    }
    mp_gfx_fill_circle(fb, ring_cx, ring_cy, ring_r + 1.5f, GM_C_WALL, 220u);
    mp_gfx_stroke_circle(fb, ring_cx, ring_cy, ring_r, 2.6f, 0x2903u, 240u);
    if (turbo_on && energy_ratio > 0.02f) {
        uint16_t arc_col = st->boosting ? GM_C_ELEC_HI : (hold_lit ? GM_C_TURBO_GLOW : GM_C_GOLD_MID);
        mp_gfx_arc(fb, ring_cx, ring_cy, ring_r, 2.8f, -90.0f, 360.0f * energy_ratio, arc_col, 255u);
        mp_gfx_fill_circle(fb, ring_cx, ring_cy, st->boosting ? 4.2f : 3.0f, arc_col, 255u);
        if (st->boosting) {
            mp_gfx_fill_circle(fb, ring_cx, ring_cy, 1.8f, MP_C_WHITE, 255u);
        }
    } else {
        /* Standby warm-bronze reticle ring in L1 (crisp readable hardware aesthetic) */
        mp_gfx_stroke_circle(fb, ring_cx, ring_cy, ring_r, 2.0f, mp_rgb565(0xB8955Au), 235u);
        mp_gfx_fill_circle(fb, ring_cx, ring_cy, 3.0f, GM_C_GOLD_MID, 230u);
    }

    /* Bold HOLD label + electric-amber power bar beside ring */
    uint16_t hlbl_col = st->boosting ? MP_C_WHITE : (hold_lit ? GM_C_ELEC_HI : (turbo_on ? GM_C_GOLD_BRIGHT : mp_rgb565(0xD8C39Eu)));
    mp_font_draw_aligned(fb, MP_FONT_SM, 373 + 1, 421 + 1, 53, MP_ALIGN_CENTER, "HOLD", MP_C_BG, 180u);
    mp_font_draw_aligned(fb, MP_FONT_SM, 373, 421, 53, MP_ALIGN_CENTER, "HOLD", hlbl_col, turbo_on ? 255u : 235u);

    int gx = 376, gy = 446, gw = 46, gh = 8;
    mp_gfx_fill_round_rect(fb, gx, gy, gw, gh, 4, GM_C_WALL);
    mp_gfx_stroke_round_rect(fb, gx, gy, gw, gh, 4, 1, hold_lit ? GM_C_GOLD_DEEP : GM_C_POD_RIM, 180u);
    if (turbo_on) {
        int gfill = mp_clampi((int)(energy_ratio * (float)(gw - 2) + 0.5f), 0, gw - 2);
        if (gfill > 0) {
            uint16_t gcol = st->boosting ? GM_C_ELEC_HI : (hold_lit ? GM_C_TURBO_GLOW : GM_C_GOLD_MID);
            mp_gfx_fill_round_rect(fb, gx + 1, gy + 1, gfill, gh - 2, 3, gcol);
            if (gfill > 6) {
                mp_gfx_hline(fb, gx + 3, gy + 2, gfill - 4, GM_C_GOLD_SPEC, st->boosting ? 220u : 130u);
            }
        }
    }
}

/* ---- Pause & End-of-Level Overlays ---- */
static const mp_box_t k_resume = {92, 232, 296, 46};
static const mp_box_t k_restart = {92, 286, 296, 44};
static const mp_box_t k_exit = {92, 338, 296, 42};
static const mp_box_t k_next = {76, 318, 328, 76};

static void gm_draw_level_dots(mp_canvas_t *fb, const miner_state_t *st, int cy)
{
    int total_w = 4 * 16 + 26;
    int x = 240 - total_w / 2;
    for (int i = 0; i < GM_LEVEL_COUNT; i++) {
        bool active = (i == (int)st->level_idx);
        bool done = (i < (int)st->highest_cleared);
        int w = active ? 24 : 9;
        uint16_t col = active ? GM_C_GOLD_BRIGHT : (done ? MP_C_OK : MP_C_GRAY5);
        mp_gfx_fill_round_rect(fb, x, cy - 4, w, 9, 4, col);
        x += w + 8;
    }
}

static void gm_draw_overlay(mp_canvas_t *fb, const mp_ctx_t *ctx, const miner_state_t *st)
{
    if (st->mode == GM_MODE_PLAYING) return;
    bool en = ctx && ctx->lang_en;
    const gm_level_def_t *lv = &s_levels[st->level_idx];

    mp_gfx_dim_rect(fb, 0, 0, 480, 480, 198u);

    if (st->mode == GM_MODE_PAUSED) {
        int cx = 56, cy = 84, cw = 368, ch = 312;
        mp_gfx_fill_round_rect(fb, cx, cy, cw, ch, 28, GM_C_CARD_BG);
        mp_gfx_stroke_round_rect(fb, cx, cy, cw, ch, 28, 2, GM_C_CARD_RIM, 240u);

        gm_draw_level_dots(fb, st, cy + 26);

        char kbuf[40];
        snprintf(kbuf, sizeof(kbuf), "L%u/%u · %s", (unsigned)(st->level_idx + 1u),
                 (unsigned)GM_LEVEL_COUNT, en ? lv->name_en : lv->name_zh);
        mp_font_draw_aligned(fb, MP_FONT_SM, cx, cy + 44, cw, MP_ALIGN_CENTER, kbuf, GM_C_GOLD_BRIGHT, 240u);
        mp_font_draw_aligned(fb, MP_FONT_LG, cx, cy + 72, cw, MP_ALIGN_CENTER,
                             en ? "PAUSED" : "游戏暂停", MP_C_WHITE, 255u);
        mp_font_draw_aligned(fb, MP_FONT_SM, cx + 20, cy + 112, cw - 40, MP_ALIGN_CENTER,
                             en ? lv->rule_en : lv->rule_zh, GM_C_STONE_TXT, 230u);

        mp_ui_action(fb, k_resume, en ? "Resume" : "继续挖矿", MP_ACTION_PRIMARY, false);
        mp_ui_action(fb, k_restart, en ? "Restart level" : "重玩本关", MP_ACTION_SECONDARY, false);
        mp_ui_action(fb, k_exit, en ? "Exit to desktop" : "返回桌面", MP_ACTION_SECONDARY, false);
        return;
    }

    /* Won / Over / Campaign Complete Card */
    bool won = (st->mode == GM_MODE_WON);
    bool master = won && (st->level_idx == GM_LEVEL_COUNT - 1u);

    int cx = 48, cy = 68, cw = 384, ch = 344;
    uint16_t rim = master ? GM_C_GOLD_BRIGHT : (won ? MP_C_OK : MP_C_ORANGE);
    if (master) {
        mp_gfx_fill_circle(fb, 240.0f, 150.0f, 130.0f, GM_C_GOLD_MID, 28u);
    }
    mp_gfx_fill_round_rect(fb, cx, cy, cw, ch, 28, GM_C_CARD_BG);
    mp_gfx_stroke_round_rect(fb, cx, cy, cw, ch, 28, 2, rim, 245u);

    gm_draw_level_dots(fb, st, cy + 26);

    char kicker[40];
    if (master) {
        snprintf(kicker, sizeof(kicker), "%s", en ? "ALL 5 SHAFTS CLEARED" : "全部 5 关矿脉征服");
    } else if (won) {
        snprintf(kicker, sizeof(kicker), en ? "LEVEL %u CLEARED" : "第 %u 关过关", (unsigned)(st->level_idx + 1u));
    } else {
        int32_t short_by = st->target_score - st->score;
        if (short_by < 0) short_by = 0;
        snprintf(kicker, sizeof(kicker), en ? "LEVEL %u · $%d SHORT" : "第 %u 关 · 还差 $%d",
                 (unsigned)(st->level_idx + 1u), (int)short_by);
    }
    mp_font_draw_aligned(fb, MP_FONT_SM, cx, cy + 44, cw, MP_ALIGN_CENTER, kicker, rim, 245u);

    const char *title = master
                            ? (en ? "MINE MASTER!" : "5关全破 · 矿神!")
                            : (won ? (en ? "SHAFT CLEARED!" : "成功过关!")
                                   : (en ? "SHIFT OVER" : "时间到"));
    mp_font_draw_aligned(fb, MP_FONT_LG, cx, cy + 72, cw, MP_ALIGN_CENTER, title,
                         won ? GM_C_GOLD_BRIGHT : MP_C_WHITE, 255u);

    char sub[48];
    if (won && st->time_bonus > 0) {
        snprintf(sub, sizeof(sub), en ? "+$%d TIME BONUS" : "含 +$%d 剩余时间奖励", (int)st->time_bonus);
    } else if (won && !master) {
        const gm_level_def_t *nxt = &s_levels[st->level_idx + 1u];
        snprintf(sub, sizeof(sub), en ? "NEXT: %s" : "下一关: %s", en ? nxt->name_en : nxt->name_zh);
    } else if (master) {
        snprintf(sub, sizeof(sub), "%s", en ? "Every mechanic mastered!" : "矿脉大师 · 满载而归!");
    } else {
        snprintf(sub, sizeof(sub), "%s", en ? lv->rule_en : lv->rule_zh);
    }
    mp_font_draw_aligned(fb, MP_FONT_SM, cx + 16, cy + 114, cw - 32, MP_ALIGN_CENTER, sub, GM_C_STONE_TXT, 240u);

    /* 3 Key Stats Columns: 金额 / 目标 / 精准次数 */
    int sy = cy + 150;
    mp_gfx_fill_round_rect(fb, cx + 20, sy, cw - 40, 86, 18, 0x1081u);
    mp_gfx_stroke_round_rect(fb, cx + 20, sy, cw - 40, 86, 18, 1, GM_C_CARD_RIM, 180u);

    int col_w = (cw - 40) / 3;
    mp_gfx_vline(fb, cx + 20 + col_w, sy + 14, 58, GM_C_CARD_RIM, 150u);
    mp_gfx_vline(fb, cx + 20 + col_w * 2, sy + 14, 58, GM_C_CARD_RIM, 150u);

    char v1[16], v2[16], v3[16];
    snprintf(v1, sizeof(v1), "$%d", (int)st->score);
    snprintf(v2, sizeof(v2), "$%d", (int)st->target_score);
    snprintf(v3, sizeof(v3), en ? "%d" : "%d次", (int)st->perfect_hits);

    mp_font_draw_aligned(fb, MP_TYPE_LABEL, cx + 20, sy + 16, col_w, MP_ALIGN_CENTER, v1, GM_C_GOLD_BRIGHT, 255u);
    mp_font_draw_aligned(fb, MP_FONT_SM, cx + 20, sy + 52, col_w, MP_ALIGN_CENTER,
                         en ? "BANKED" : "金额", GM_C_STONE_TXT, 235u);

    mp_font_draw_aligned(fb, MP_TYPE_LABEL, cx + 20 + col_w, sy + 16, col_w, MP_ALIGN_CENTER, v2, MP_C_WHITE, 255u);
    mp_font_draw_aligned(fb, MP_FONT_SM, cx + 20 + col_w, sy + 52, col_w, MP_ALIGN_CENTER,
                         en ? "GOAL" : "目标", GM_C_STONE_TXT, 235u);

    mp_font_draw_aligned(fb, MP_TYPE_LABEL, cx + 20 + col_w * 2, sy + 16, col_w, MP_ALIGN_CENTER, v3, GM_C_DIA_MID, 255u);
    mp_font_draw_aligned(fb, MP_FONT_SM, cx + 20 + col_w * 2, sy + 52, col_w, MP_ALIGN_CENTER,
                         en ? "PERFECT" : "精准", GM_C_STONE_TXT, 235u);

    /* Primary one-tap CTA button */
    const char *cta = master
                          ? (en ? "PLAY AGAIN" : "再战 5 关")
                          : (won ? (en ? "NEXT SHAFT" : "过关! 下一关")
                                 : (en ? "TRY AGAIN" : "重试本关"));
    mp_ui_action(fb, k_next, cta, MP_ACTION_PRIMARY, false);
}

/* ---- App Lifecycle Callbacks ---- */
static void gm_enter(mp_ctx_t *ctx, void *state, uint8_t tab)
{
    miner_state_t *st = (miner_state_t *)state;
    if (!st) return;
    memset(st, 0, sizeof(*st));
    st->rng = ((ctx ? ctx->now_ms : 0u) ^ 0x601D1357u) | 1u;
    uint8_t start_lv = (tab < GM_LEVEL_COUNT) ? tab : 0u;
    gm_load_level(ctx, st, start_lv);
}

static void gm_exit(mp_ctx_t *ctx, void *state)
{
    miner_state_t *st = (miner_state_t *)state;
    if (st) {
        st->boosting = false;
        st->touch_held = false;
        st->boot_held = false;
        st->ia_l_held = false;
        st->ia_r_held = false;
        st->turbo_used_in_hold = false;
        st->boot_down_acted = false;
        gm_commit_best(ctx, st->score);
    }
    gm_stop_haptic_pwm(ctx);
}

static void gm_tick(mp_ctx_t *ctx, void *state, uint32_t dt_ms)
{
    miner_state_t *st = (miner_state_t *)state;
    if (!st || dt_ms == 0u) return;
    if (dt_ms > 50u) dt_ms = 50u;

    st->anim_ms += dt_ms;

    /* Visual timers decay cleanly */
    if (st->shake_ms > 0u) st->shake_ms = (st->shake_ms > dt_ms) ? (st->shake_ms - dt_ms) : 0u;
    if (st->impact_flash_ms > 0u) {
        st->impact_flash_ms = (st->impact_flash_ms > dt_ms) ? (st->impact_flash_ms - dt_ms) : 0u;
    }
    if (st->toast_ms > 0u) {
        st->toast_ms = (st->toast_ms > dt_ms) ? (st->toast_ms - dt_ms) : 0u;
    }
    if (st->suppress_drop_ms > 0u) {
        st->suppress_drop_ms = (st->suppress_drop_ms > dt_ms) ? (uint16_t)(st->suppress_drop_ms - dt_ms) : 0u;
    }
    if (st->overlay_guard_ms > 0u) {
        st->overlay_guard_ms = (st->overlay_guard_ms > dt_ms) ? (uint16_t)(st->overlay_guard_ms - dt_ms) : 0u;
    }

    /* Smooth jaw articulation (open wide while swinging/extending, clamp shut on ore!) */
    float target_jaw = (st->caught_idx >= 0) ? 0.0f : (st->phase == GM_PHASE_EXTEND ? 1.0f : 0.78f);
    float jaw_step = (float)dt_ms * 0.0085f;
    if (st->jaw_open < target_jaw) {
        st->jaw_open += jaw_step;
        if (st->jaw_open > target_jaw) st->jaw_open = target_jaw;
    } else if (st->jaw_open > target_jaw) {
        st->jaw_open -= jaw_step;
        if (st->jaw_open < target_jaw) st->jaw_open = target_jaw;
    }

    /* Update particles, shockwave rings & popups */
    float dt_s = (float)dt_ms * 0.001f;
    for (int i = 0; i < GM_MAX_PARTS; i++) {
        gm_part_t *p = &st->parts[i];
        if (!p->active) continue;
        p->age_ms = (uint16_t)(p->age_ms + dt_ms);
        if (p->age_ms >= p->life_ms) { p->active = false; continue; }
        p->x += p->vx * dt_s;
        p->y += p->vy * dt_s;
        p->vy += (p->kind == 3u ? 240.0f : 110.0f) * dt_s;
    }
    for (int i = 0; i < GM_MAX_RINGS; i++) {
        gm_ring_t *r = &st->rings[i];
        if (!r->active) continue;
        r->age_ms = (uint16_t)(r->age_ms + dt_ms);
        if (r->age_ms >= r->life_ms) r->active = false;
    }
    for (int i = 0; i < GM_MAX_POPS; i++) {
        gm_pop_t *p = &st->pops[i];
        if (!p->active) continue;
        p->age_ms = (uint16_t)(p->age_ms + dt_ms);
        if (p->age_ms >= p->life_ms) p->active = false;
    }

    /* Track Interaction Subboard hold state for continuous Turbo winch acceleration */
    const mp_sensors_t *sen = ctx ? ctx->sensors : NULL;
    if (sen && sen->interact_ready) {
        st->ia_l_held = sen->interact_key_l;
        st->ia_r_held = sen->interact_key_r;
    } else {
        st->ia_l_held = false;
        st->ia_r_held = false;
    }

    if (st->mode != GM_MODE_PLAYING) return;

    if (st->phase == GM_PHASE_RETRACT) {
        if ((st->ia_l_held || st->ia_r_held) && gm_can_boost(st)) {
            if (!st->boosting) gm_set_boosting(ctx, st, true);
        } else if (st->boosting && !st->touch_held && !st->boot_held &&
                   !st->ia_l_held && !st->ia_r_held) {
            gm_set_boosting(ctx, st, false);
        }
    }

    /* Fixed 16ms physics step accumulator (identical timing at any FPS) */
    st->physics_carry_ms += dt_ms;
    while (st->physics_carry_ms >= GM_PHYSICS_STEP_MS && st->mode == GM_MODE_PLAYING) {
        gm_advance_step(ctx, st, GM_PHYSICS_STEP_MS);
        st->physics_carry_ms -= GM_PHYSICS_STEP_MS;
    }

    /* Emit Turbo winch sparks while actively boosting */
    if (st->boosting) {
        st->turbo_spark_acc_ms += dt_ms;
        if (st->turbo_spark_acc_ms >= 55u) {
            st->turbo_spark_acc_ms = 0u;
            float mx = gm_sx(st->origin_x);
            float ang = -2.6f + gm_rngf(st) * 2.1f;
            float spd = 55.0f + gm_rngf(st) * 75.0f;
            gm_spawn_part(st, mx + (gm_rngf(st) - 0.5f) * 14.0f, GM_ORIGIN_Y - 2.0f,
                          mp_cosf(ang) * spd, mp_sinf(ang) * spd,
                          2.0f, (gm_rng(st) & 1u) ? GM_C_TURBO_GLOW : GM_C_GOLD_BRIGHT, 260u, 1u);
        }
    }
}

static void gm_overlay_primary(mp_ctx_t *ctx, miner_state_t *st)
{
    if (st->mode == GM_MODE_PAUSED) {
        st->mode = GM_MODE_PLAYING;
        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
    } else if (st->mode == GM_MODE_WON) {
        uint8_t next_lv = (st->level_idx + 1u < GM_LEVEL_COUNT) ? (uint8_t)(st->level_idx + 1u) : 0u;
        gm_load_level(ctx, st, next_lv);
        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
    } else if (st->mode == GM_MODE_OVER) {
        gm_load_level(ctx, st, st->level_idx);
        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
    }
}

static void gm_input(mp_ctx_t *ctx, void *state, const mp_input_evt_t *ev)
{
    miner_state_t *st = (miner_state_t *)state;
    if (!st || !ev) return;

    /* IMU Shake blasts caught rock! */
    if (ev->type == MP_INP_IMU_SHAKE) {
        if (st->mode == GM_MODE_PLAYING && gm_can_blast(st)) {
            (void)gm_blast(ctx, st, true);
        }
        return;
    }

    /* Hardware BOOT button (supports press-to-drop, press-to-recall, press-to-blast, HOLD for Turbo!) */
    if (ev->type == MP_INP_BOOT_DOWN) {
        st->boot_held = true;
        st->boot_down_acted = true;
        if (st->mode != GM_MODE_PLAYING) {
            if (st->mode == GM_MODE_PAUSED || st->overlay_guard_ms == 0u) {
                gm_overlay_primary(ctx, st);
            }
            return;
        }
        if (st->phase == GM_PHASE_SWING) {
            (void)gm_drop(ctx, st);
        } else if (st->phase == GM_PHASE_EXTEND) {
            (void)gm_recall(ctx, st);
        } else if (gm_can_blast(st)) {
            (void)gm_blast(ctx, st, false);
        } else if (gm_can_boost(st)) {
            gm_set_boosting(ctx, st, true);
        }
        return;
    }
    if (ev->type == MP_INP_BOOT_UP) {
        st->boot_held = false;
        if (!st->touch_held && !st->ia_l_held && !st->ia_r_held) gm_set_boosting(ctx, st, false);
        return;
    }
    if (ev->type == MP_INP_BOOT_HOLD) {
        if (st->mode == GM_MODE_PLAYING && gm_can_boost(st)) {
            gm_set_boosting(ctx, st, true);
        }
        return;
    }
    if (ev->type == MP_INP_BOOT_CLICK) {
        if (st->boot_down_acted) {
            st->boot_down_acted = false;
            return;
        }
        if (st->mode != GM_MODE_PLAYING) {
            if (st->mode == GM_MODE_PAUSED || st->overlay_guard_ms == 0u) {
                gm_overlay_primary(ctx, st);
            }
            return;
        }
        if (st->phase == GM_PHASE_SWING) {
            (void)gm_drop(ctx, st);
        } else if (st->phase == GM_PHASE_EXTEND) {
            (void)gm_recall(ctx, st);
        } else if (gm_can_blast(st)) {
            (void)gm_blast(ctx, st, false);
        }
        return;
    }

    /* Optional Interaction Subboard keys: L = Drop / Recall / Hold-Turbo, R = TNT Blast / Turbo */
    if (ev->type == MP_INP_INTERACT_LEFT || ev->type == MP_INP_INTERACT_RIGHT) {
        bool is_r = (ev->type == MP_INP_INTERACT_RIGHT);
        if (st->mode != GM_MODE_PLAYING) {
            if (st->mode == GM_MODE_PAUSED || st->overlay_guard_ms == 0u) {
                gm_overlay_primary(ctx, st);
            }
            return;
        }
        if (is_r) {
            if (gm_can_blast(st)) {
                (void)gm_blast(ctx, st, false);
            } else if (st->phase == GM_PHASE_RETRACT && gm_can_boost(st)) {
                gm_set_boosting(ctx, st, true);
            } else if (st->phase == GM_PHASE_EXTEND) {
                (void)gm_recall(ctx, st);
            } else if (st->phase == GM_PHASE_SWING) {
                (void)gm_drop(ctx, st);
            }
        } else {
            if (st->phase == GM_PHASE_SWING) {
                (void)gm_drop(ctx, st);
            } else if (st->phase == GM_PHASE_EXTEND) {
                (void)gm_recall(ctx, st);
            } else if (st->phase == GM_PHASE_RETRACT && gm_can_boost(st)) {
                gm_set_boosting(ctx, st, true);
            } else if (gm_can_blast(st)) {
                (void)gm_blast(ctx, st, false);
            }
        }
        return;
    }

    /* Touch UP releases Turbo & briefly suppresses stray drop */
    if (ev->type == MP_INP_UP) {
        if (st->touch_held) {
            st->touch_held = false;
            if (st->turbo_used_in_hold) {
                st->turbo_used_in_hold = false;
                st->suppress_drop_ms = 360u;
            }
            if (!st->boot_held && !st->ia_l_held && !st->ia_r_held) gm_set_boosting(ctx, st, false);
        }
        return;
    }

    /* Zero-latency Touch DOWN inside mine during active play */
    if (ev->type == MP_INP_DOWN) {
        if (st->mode != GM_MODE_PLAYING) return;
        bool in_back = (ev->x < 78 && ev->y < 84);
        bool in_pause = (ev->x > 402 && ev->y < 84);
        if (in_back || in_pause) return;

        st->touch_held = true;
        if (st->phase == GM_PHASE_RETRACT) {
            if (gm_can_blast(st)) {
                (void)gm_blast(ctx, st, false);
                st->suppress_drop_ms = 340u;
            } else if (gm_can_boost(st)) {
                st->turbo_used_in_hold = true;
                gm_set_boosting(ctx, st, true);
            }
            return;
        }
        if (st->suppress_drop_ms > 0u) return;
        if (st->phase == GM_PHASE_SWING) {
            (void)gm_drop(ctx, st);
        } else if (st->phase == GM_PHASE_EXTEND) {
            (void)gm_recall(ctx, st);
        }
        return;
    }

    /* Swipe back toward the winch to recall a missed drop without lifting twice. */
    if (ev->type == MP_INP_SWIPE_UP && st->mode == GM_MODE_PLAYING &&
        st->phase == GM_PHASE_EXTEND && ev->y - ev->dy >= 84) {
        (void)gm_recall(ctx, st);
        return;
    }

    /* TAP / DOUBLE_TAP handles top HUD corners & overlay buttons */
    if (ev->type != MP_INP_TAP && ev->type != MP_INP_DOUBLE_TAP) return;

    if (ev->x < 78 && ev->y < 84) {
        gm_stop_haptic_pwm(ctx);
        st->boosting = false;
        st->touch_held = false;
        st->boot_held = false;
        st->ia_l_held = false;
        st->ia_r_held = false;
        if (ctx && ctx->go_home) ctx->go_home(ctx);
        return;
    }
    if (ev->x > 402 && ev->y < 84) {
        if (st->mode == GM_MODE_PLAYING) {
            gm_stop_haptic_pwm(ctx);
            st->boosting = false;
            st->touch_held = false;
            st->boot_held = false;
            st->ia_l_held = false;
            st->ia_r_held = false;
            st->turbo_used_in_hold = false;
            st->mode = GM_MODE_PAUSED;
            if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        } else if (st->mode == GM_MODE_PAUSED) {
            st->mode = GM_MODE_PLAYING;
            if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        }
        return;
    }

    if (st->mode == GM_MODE_PAUSED) {
        if (mp_box_hit(k_resume, ev->x, ev->y)) {
            st->mode = GM_MODE_PLAYING;
            if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        } else if (mp_box_hit(k_restart, ev->x, ev->y)) {
            gm_load_level(ctx, st, st->level_idx);
            if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
        } else if (mp_box_hit(k_exit, ev->x, ev->y)) {
            gm_stop_haptic_pwm(ctx);
            if (ctx && ctx->go_home) ctx->go_home(ctx);
        }
        return;
    }

    if (st->mode == GM_MODE_WON || st->mode == GM_MODE_OVER) {
        if (st->overlay_guard_ms == 0u && mp_box_hit(k_next, ev->x, ev->y)) {
            gm_overlay_primary(ctx, st);
        }
    }
}

static bool gm_back(mp_ctx_t *ctx, void *state)
{
    miner_state_t *st = (miner_state_t *)state;
    if (st->mode == GM_MODE_PLAYING) {
        gm_stop_haptic_pwm(ctx);
        st->boosting = false;
        st->touch_held = false;
        st->boot_held = false;
        st->ia_l_held = false;
        st->ia_r_held = false;
        st->turbo_used_in_hold = false;
        st->mode = GM_MODE_PAUSED;
        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        return true;
    }
    return false;
}

static bool gm_mcp_cmd(mp_ctx_t *ctx, void *state, const char *action,
                       int32_t p1, const char *p2, char *reply, size_t cap)
{
    (void)p2;
    miner_state_t *st = (miner_state_t *)state;
    if (!action) return false;
    if (strcmp(action, "level") == 0) {
        int lv = mp_clampi((int)p1 - 1, 0, GM_LEVEL_COUNT - 1);
        gm_load_level(ctx, st, (uint8_t)lv);
        if (reply && cap > 0u) snprintf(reply, cap, "L%d", lv + 1);
        return true;
    }
    if (strcmp(action, "drop") == 0) {
        bool ok = gm_drop(ctx, st);
        if (reply && cap > 0u) snprintf(reply, cap, ok ? "dropped" : "busy");
        return ok;
    }
    if (strcmp(action, "blast") == 0) {
        bool ok = gm_blast(ctx, st, false);
        if (reply && cap > 0u) snprintf(reply, cap, ok ? "blasted" : "no_rock");
        return ok;
    }
    if (strcmp(action, "restart") == 0) {
        gm_load_level(ctx, st, st->level_idx);
        if (reply && cap > 0u) snprintf(reply, cap, "restarted");
        return true;
    }
    return false;
}

static void gm_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb)
{
    miner_state_t *st = (miner_state_t *)state;

    /* Subtle deterministic camera shake on TNT blast / rock impact */
    float sx = 0.0f, sy = 0.0f;
    if (st->shake_ms > 0u) {
        float mag = (st->shake_ms > 150u) ? 4.2f : 2.2f;
        uint32_t ph = st->anim_ms / 24u;
        sx = ((ph & 1u) ? mag : -mag) * (((ph >> 1) & 1u) ? 0.65f : 1.0f);
        sy = (((ph >> 1) & 1u) ? mag : -mag) * ((ph & 1u) ? 0.55f : 0.9f);
    }

    float miner_sx = gm_sx(st->origin_x) + sx;

    /* 1. Layered Lantern Depths cave strata + downward amber lantern cone */
    gm_draw_cave_bg(fb, st, miner_sx);

    /* 2. Timber bridge, support posts & twin glowing hanging lanterns */
    gm_draw_timber_and_lanterns(fb, st, sx, sy);

    /* 3. Steel rails / patrol guides for moving minecart, rocks & lift diamond */
    gm_draw_motion_guides(fb, st, sx, sy);

    /* 4. Sculpted subterranean ores, rocks & moving minecart (~1.24x visual prominence, hitboxes preserved!) */
    for (uint8_t i = 0u; i < st->item_count; i++) {
        const gm_item_t *it = &st->items[i];
        if (it->collected || (int8_t)i == st->caught_idx) continue;
        float vis_sc = (it->kind == GM_KIND_CART) ? (GM_PLAYFIELD_SCALE * 1.14f) : (GM_PLAYFIELD_SCALE * GM_ITEM_VIS_SCALE);
        gm_draw_item(fb, it, gm_sx(it->x) + sx, gm_sy(it->y) + sy, vis_sc, st->anim_ms, false);
    }

    /* 5. Visible TNT reserve crate resting on left cavern timber ledge (L4-L5) */
    if (st->blast_charges > 0) {
        bool urgent = gm_can_blast(st);
        mp_gfx_fill_round_rect(fb, 40 + (int)sx, 355 + (int)sy, 36, 7, 2, GM_C_IRON_OUT);
        mp_gfx_fill_round_rect(fb, 41 + (int)sx, 356 + (int)sy, 34, 5, 2, GM_C_TIMBER_MID);
        gm_draw_tnt_bundle(fb, 58.0f + sx, 341.0f + sy, 1.08f, st->anim_ms, urgent);
    }

    /* 6. Centered industrial miner & spinning brass winch spool */
    gm_draw_miner_and_winch(fb, st, sx, sy);

    /* 7. Curved braided rope, clamped haul & articulated metallic dual-claw hook */
    gm_draw_rope_and_hook(fb, st, sx, sy);

    /* 8. Sparks, explosions, shockwaves & floating score popups */
    gm_draw_fx(fb, st, sx, sy);

    /* 9. R60-safe Top Product HUD & Fixed Bottom Resource/Action Bar */
    gm_draw_hud(fb, ctx, st);

    /* 10. Pause / Level Clear / Shift Over / Mine Master overlay */
    gm_draw_overlay(fb, ctx, st);
}

static void save_session(void *dst, const void *state)
{
    miner_state_t *v = dst;
    memcpy(dst, state, sizeof(miner_state_t));
    v->touch_held = v->boot_held = v->ia_l_held = v->ia_r_held = false;
    v->boot_down_acted = v->turbo_used_in_hold = false;
}

static void restore_session(void *state, const void *src)
{
    memcpy(state, src, sizeof(miner_state_t));
}

const mp_app_desc_t mp_app_copycat = {
    .id = MP_APP_COPYCAT,
    .slug = "miner",
    .name_zh = "深矿寻宝",
    .name_en = "Miner",
    .icon = MP_ICO_COPYCAT,
    .page = 5,
    .slot = 1,
    .flags = MP_APP_FLAG_GAME_PAUSE_ON_ALERT | MP_APP_FLAG_KEEP_AWAKE |
             MP_APP_FLAG_NO_EDGE_BACK | MP_APP_FLAG_BOOT_HOLD_OWNED,
    .save_session = save_session,
    .restore_session = restore_session,
    .state_size = sizeof(miner_state_t),
    .on_enter = gm_enter,
    .on_exit = gm_exit,
    .on_input = gm_input,
    .on_tick = gm_tick,
    .on_render = gm_render,
    .on_back = gm_back,
    .on_mcp_cmd = gm_mcp_cmd,
};
