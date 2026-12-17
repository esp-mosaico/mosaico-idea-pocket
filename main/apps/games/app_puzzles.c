// SPDX-License-Identifier: Apache-2.0
/**
 * Page 6 Slot 3: ESP-GSP 4-in-1 Puzzle Games Suite (益智合集 / Puzzles)
 * Directly migrated from native ESP-GSP C puzzle models (puzzle_models.c)
 * onto the 480x480 RGB565 Mosaico Pocket canvas (R60 corner-safe):
 *  - Tab 0 (合数方块 / Number Merge): Warm cream-parchment tabletop (#F4ECE0), bold 348x348
 *    walnut tray (#B8A896), warm terracotta/amber blocks, pop flash on merges
 *  - Tab 1 (推箱子 / Sokoban): Full-scale 350x350 (50px cells) stone-masonry &
 *    oak-plank warehouse, ALL 8 levels, 128-step Undo, deadlock warning
 *  - Tab 2 (翻牌 / Memory): Spacious full-canvas card table (y=64..424), 6
 *    progressive levels, preview countdown, 8 bold geometric emblems & hearts
 *  - Tab 3 (辨色 / Color Stroop): 15-round Stroop challenge with warm ivory
 *    (#F4ECE0) specimen card on #121316 slate & 2x2 tactile color blocks
 */
#include "mp_apps_decl.h"
#include "mp_compact_ui.h"
#include "mp_audio.h"
#include "mp_font.h"
#include "mp_icons.h"
#include "mp_store.h"
#include "mp_theme.h"
#include "mp_ui.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ============================================================================
 * 0. Legacy Host CTest Compatibility Verifier (test_mosaico_pocket.c)
 * ========================================================================== */

typedef struct {
    uint8_t start_y;
    uint8_t goal_y;
    uint8_t sw_count;
    struct { uint8_t x, y, d0, d1; } sw[4];
} pw_compat_level_t;

static const pw_compat_level_t k_pw_compat_levels[12] = {
    {2, 2, 2, {{1, 2, 1, 0}, {3, 2, 3, 0}}},
    {1, 3, 2, {{2, 1, 0, 1}, {2, 3, 1, 0}}},
    {3, 1, 2, {{2, 3, 0, 3}, {2, 1, 3, 0}}},
    {0, 4, 3, {{1, 0, 0, 1}, {1, 4, 1, 0}, {3, 4, 3, 0}}},
    {4, 0, 3, {{1, 4, 0, 3}, {1, 0, 3, 0}, {3, 0, 1, 0}}},
    {2, 0, 3, {{1, 2, 1, 3}, {1, 0, 3, 0}, {3, 0, 1, 0}}},
    {2, 4, 3, {{1, 2, 3, 1}, {1, 4, 1, 0}, {3, 4, 3, 0}}},
    {1, 2, 4, {{1, 1, 0, 1}, {1, 3, 0, 1}, {3, 3, 1, 3}, {3, 2, 3, 0}}},
    {3, 2, 4, {{1, 3, 0, 3}, {1, 1, 0, 3}, {3, 1, 3, 1}, {3, 2, 1, 0}}},
    {0, 2, 4, {{2, 0, 0, 1}, {2, 4, 0, 1}, {3, 4, 1, 3}, {3, 2, 3, 0}}},
    {4, 2, 4, {{2, 4, 0, 3}, {2, 0, 0, 3}, {3, 0, 3, 1}, {3, 2, 1, 0}}},
    {0, 4, 4, {{1, 0, 0, 1}, {1, 2, 1, 0}, {3, 2, 0, 1}, {3, 4, 3, 0}}},
};

bool mp_pointwork_simulate(int level_idx, uint8_t sw_mask,
                           int *out_path_x, int *out_path_y, int *out_len)
{
    if (level_idx < 0 || level_idx >= 12) return false;
    const pw_compat_level_t *lv = &k_pw_compat_levels[level_idx];
    int px = 0, py = lv->start_y, dir = 0, len = 0;
    for (int step = 0; step < 30; ++step) {
        if (out_path_x && out_path_y && len < 30) {
            out_path_x[len] = px;
            out_path_y[len] = py;
        }
        len++;
        if (px == 4 && py == lv->goal_y) {
            if (out_len) *out_len = len;
            return true;
        }
        for (int s = 0; s < (int)lv->sw_count; ++s) {
            if (lv->sw[s].x == px && lv->sw[s].y == py) {
                dir = (sw_mask & (1u << s)) ? lv->sw[s].d1 : lv->sw[s].d0;
                break;
            }
        }
        if (dir == 0) px++;
        else if (dir == 1) py++;
        else if (dir == 2) px--;
        else py--;
        if (px < 0 || px >= 5 || py < 0 || py >= 5) break;
    }
    if (out_len) *out_len = len;
    return false;
}

bool mp_pointwork_level_is_solvable(int level_idx)
{
    if (level_idx < 0 || level_idx >= 12) return false;
    int max_m = 1 << k_pw_compat_levels[level_idx].sw_count;
    for (int m = 0; m < max_m; ++m) {
        if (mp_pointwork_simulate(level_idx, (uint8_t)m, NULL, NULL, NULL)) return true;
    }
    return false;
}

/* ============================================================================
 * 1. Authoritative ESP-GSP Pure Puzzle Models (Direct C Port)
 * ========================================================================== */

typedef enum {
    PG_PHASE_READY = 0,
    PG_PHASE_PLAYING,
    PG_PHASE_PAUSED,
    PG_PHASE_RESULT,
} pg_phase_t;

typedef enum {
    PG_DIR_LEFT = 0,
    PG_DIR_RIGHT,
    PG_DIR_UP,
    PG_DIR_DOWN,
} pg_direction_t;

typedef enum {
    PG_OUTCOME_NONE = 0,
    PG_OUTCOME_BLOCKED,
    PG_OUTCOME_REACHED,
    PG_OUTCOME_MATCHED,
    PG_OUTCOME_FAILED,
    PG_OUTCOME_CLEAR,
    PG_OUTCOME_OUT_OF_LIVES,
} pg_outcome_t;

static uint32_t pg_next_random(uint32_t *seed)
{
    const uint32_t old = *seed ? *seed : 1u;
    *seed = old * 1664525u + 1013904223u;
    return *seed;
}

/* ---------- 1A. 2048 Model ---------- */
#define PG_2048_SIZE 4

typedef struct {
    pg_phase_t phase;
    pg_outcome_t outcome;
    uint32_t board[PG_2048_SIZE * PG_2048_SIZE];
    uint32_t rng_state;
    uint32_t score;
    uint32_t moves;
    uint32_t max_tile;
    bool keep_playing;
    uint8_t merged_cells[8];
    uint8_t merged_count;
    uint8_t last_spawn;
} pg_2048_state_t;

static uint32_t pg_2048_max_tile(const uint32_t *board)
{
    uint32_t value = 0u;
    for (size_t i = 0u; i < PG_2048_SIZE * PG_2048_SIZE; ++i) {
        if (board[i] > value) value = board[i];
    }
    return value;
}

static bool pg_2048_spawn(pg_2048_state_t *state, uint32_t force_val)
{
    uint8_t empty[PG_2048_SIZE * PG_2048_SIZE];
    uint8_t count = 0u;
    for (uint8_t i = 0u; i < PG_2048_SIZE * PG_2048_SIZE; ++i) {
        if (state->board[i] == 0u) empty[count++] = i;
    }
    if (count == 0u) return false;
    const uint32_t pick = pg_next_random(&state->rng_state);
    const uint32_t roll = pg_next_random(&state->rng_state);
    const uint8_t idx = empty[(uint8_t)(((uint64_t)pick * count) >> 32)];
    state->board[idx] = force_val ? force_val : ((roll / 429496730u < 9u) ? 2u : 4u);
    state->last_spawn = idx;
    return true;
}

static void pg_2048_line_indices(pg_direction_t dir, uint8_t line, uint8_t *indices)
{
    for (uint8_t i = 0u; i < PG_2048_SIZE; ++i) {
        if (dir == PG_DIR_LEFT) indices[i] = (uint8_t)(line * PG_2048_SIZE + i);
        else if (dir == PG_DIR_RIGHT) indices[i] = (uint8_t)(line * PG_2048_SIZE + (PG_2048_SIZE - 1u - i));
        else if (dir == PG_DIR_UP) indices[i] = (uint8_t)(i * PG_2048_SIZE + line);
        else indices[i] = (uint8_t)((PG_2048_SIZE - 1u - i) * PG_2048_SIZE + line);
    }
}

static void pg_2048_init_live(pg_2048_state_t *state, uint32_t seed)
{
    if (!state) return;
    memset(state, 0, sizeof(*state));
    state->phase = PG_PHASE_PLAYING;
    state->outcome = PG_OUTCOME_NONE;
    state->rng_state = seed ? seed : 0x2048BEEFu;
    state->last_spawn = 0xFFu;
    /* Lively opening board: 4 active tiles (two 2s, a 4, and a 2/4) ready to slide */
    (void)pg_2048_spawn(state, 2u);
    (void)pg_2048_spawn(state, 2u);
    (void)pg_2048_spawn(state, 4u);
    (void)pg_2048_spawn(state, 0u);
    state->last_spawn = 0xFFu;
    state->max_tile = pg_2048_max_tile(state->board);
}

static bool pg_2048_can_move(const pg_2048_state_t *state)
{
    if (!state) return false;
    for (uint8_t row = 0u; row < PG_2048_SIZE; ++row) {
        for (uint8_t col = 0u; col < PG_2048_SIZE; ++col) {
            const uint32_t val = state->board[row * PG_2048_SIZE + col];
            if (val == 0u) return true;
            if (col + 1u < PG_2048_SIZE && val == state->board[row * PG_2048_SIZE + col + 1u]) return true;
            if (row + 1u < PG_2048_SIZE && val == state->board[(row + 1u) * PG_2048_SIZE + col]) return true;
        }
    }
    return false;
}

static bool pg_2048_slide_dry(const uint32_t in_board[16], pg_direction_t dir,
                              uint32_t out_board[16], uint32_t *out_gain,
                              uint8_t *out_merged, uint8_t *out_merged_n)
{
    uint32_t gain = 0u;
    uint8_t mc = 0u;
    for (uint8_t line = 0u; line < PG_2048_SIZE; ++line) {
        uint8_t idx[PG_2048_SIZE];
        uint32_t compact[PG_2048_SIZE] = {0u};
        uint8_t count = 0u;
        pg_2048_line_indices(dir, line, idx);
        for (uint8_t i = 0u; i < PG_2048_SIZE; ++i) {
            const uint32_t v = in_board[idx[i]];
            if (v) compact[count++] = v;
        }
        uint8_t out_i = 0u;
        for (uint8_t i = 0u; i < count; ++i) {
            uint32_t v = compact[i];
            if (i + 1u < count && v == compact[i + 1u]) {
                v *= 2u;
                gain += v;
                ++i;
                if (out_merged && mc < 8u) out_merged[mc++] = idx[out_i];
            }
            out_board[idx[out_i++]] = v;
        }
        while (out_i < PG_2048_SIZE) out_board[idx[out_i++]] = 0u;
    }
    bool changed = false;
    for (size_t i = 0u; i < 16u; ++i) {
        if (out_board[i] != in_board[i]) { changed = true; break; }
    }
    if (out_gain) *out_gain = gain;
    if (out_merged_n) *out_merged_n = mc;
    return changed;
}

static bool pg_2048_move(pg_2048_state_t *state, pg_direction_t dir)
{
    if (!state || state->phase != PG_PHASE_PLAYING || dir > PG_DIR_DOWN) return false;
    uint32_t next_board[16];
    uint32_t gain = 0u;
    uint8_t mc = 0u;
    if (!pg_2048_slide_dry(state->board, dir, next_board, &gain, state->merged_cells, &mc)) {
        state->merged_count = 0u;
        if (!pg_2048_can_move(state)) {
            state->phase = PG_PHASE_RESULT;
            state->outcome = PG_OUTCOME_BLOCKED;
        }
        return false;
    }
    memcpy(state->board, next_board, sizeof(next_board));
    state->merged_count = mc;
    (void)pg_2048_spawn(state, 0u);
    state->score += gain;
    state->moves++;
    state->max_tile = pg_2048_max_tile(state->board);
    if (state->max_tile >= 2048u && !state->keep_playing) {
        state->phase = PG_PHASE_RESULT;
        state->outcome = PG_OUTCOME_REACHED;
    } else if (!pg_2048_can_move(state)) {
        state->phase = PG_PHASE_RESULT;
        state->outcome = PG_OUTCOME_BLOCKED;
    } else {
        state->phase = PG_PHASE_PLAYING;
        state->outcome = PG_OUTCOME_NONE;
    }
    return true;
}

static void pg_2048_continue(pg_2048_state_t *state)
{
    if (!state || state->phase != PG_PHASE_RESULT || state->outcome != PG_OUTCOME_REACHED) return;
    state->keep_playing = true;
    state->merged_count = 0u;
    if (pg_2048_can_move(state)) {
        state->phase = PG_PHASE_PLAYING;
        state->outcome = PG_OUTCOME_NONE;
    } else {
        state->phase = PG_PHASE_RESULT;
        state->outcome = PG_OUTCOME_BLOCKED;
    }
}

/* Heuristic 1-ply smart advisor for BOOT quick-hint / best move */
static bool pg_2048_find_best_move(const pg_2048_state_t *state, pg_direction_t *out_dir)
{
    if (!state || state->phase != PG_PHASE_PLAYING) return false;
    bool found = false;
    int32_t best_eval = INT32_MIN;
    pg_direction_t best_dir = PG_DIR_LEFT;

    for (uint8_t d = 0u; d < 4u; ++d) {
        uint32_t cand[16];
        uint32_t gain = 0u;
        uint8_t mc = 0u;
        if (!pg_2048_slide_dry(state->board, (pg_direction_t)d, cand, &gain, NULL, &mc)) continue;
        int32_t empty_n = 0;
        int32_t adj_eq = 0;
        int32_t mono = 0;
        uint32_t mx = 0u;
        for (int i = 0; i < 16; ++i) {
            if (cand[i] == 0u) empty_n++;
            if (cand[i] > mx) mx = cand[i];
        }
        for (int r = 0; r < 4; ++r) {
            int inc = 0, dec = 0;
            for (int c = 0; c < 3; ++c) {
                uint32_t a = cand[r * 4 + c];
                uint32_t b = cand[r * 4 + c + 1];
                if (a && a == b) adj_eq++;
                if (a >= b) dec++;
                if (a <= b) inc++;
            }
            if (dec == 3 || inc == 3) mono += 10;
        }
        for (int c = 0; c < 4; ++c) {
            int inc = 0, dec = 0;
            for (int r = 0; r < 3; ++r) {
                uint32_t a = cand[r * 4 + c];
                uint32_t b = cand[(r + 1) * 4 + c];
                if (a && a == b) adj_eq++;
                if (a >= b) dec++;
                if (a <= b) inc++;
            }
            if (dec == 3 || inc == 3) mono += 10;
        }
        int32_t corner = (cand[0] == mx || cand[3] == mx || cand[12] == mx || cand[15] == mx) ? 36 : 0;
        int32_t eval = (int32_t)gain * 3 + empty_n * 22 + adj_eq * 14 + mono + corner;
        if (!found || eval > best_eval) {
            found = true;
            best_eval = eval;
            best_dir = (pg_direction_t)d;
        }
    }
    if (found && out_dir) *out_dir = best_dir;
    return found;
}

/* ---------- 1B. Sokoban Model (ALL 8 Levels + 128-Step Undo + Deadlock) ---------- */
#define PG_SOKOBAN_SIZE          7
#define PG_SOKOBAN_CELL_COUNT    (PG_SOKOBAN_SIZE * PG_SOKOBAN_SIZE)
#define PG_SOKOBAN_MAX_BOXES     3
#define PG_SOKOBAN_LEVEL_COUNT   8
#define PG_SOKOBAN_HISTORY_LIMIT 128

typedef struct {
    uint8_t player;
    uint8_t boxes[PG_SOKOBAN_MAX_BOXES];
    uint32_t moves;
    uint32_t pushes;
    pg_direction_t facing;
    bool pushing;
} pg_sokoban_snapshot_t;

typedef struct {
    pg_phase_t phase;
    pg_outcome_t outcome;
    uint8_t level_index;
    bool walls[PG_SOKOBAN_CELL_COUNT];
    bool goals[PG_SOKOBAN_CELL_COUNT];
    uint8_t goal_count;
    uint8_t boxes[PG_SOKOBAN_MAX_BOXES];
    uint8_t box_count;
    uint8_t player;
    pg_direction_t facing;
    bool pushing;
    uint32_t moves;
    uint32_t pushes;
    pg_sokoban_snapshot_t history[PG_SOKOBAN_HISTORY_LIMIT];
    uint8_t history_count;
} pg_sokoban_state_t;

static const char *const k_sokoban_levels[PG_SOKOBAN_LEVEL_COUNT][PG_SOKOBAN_SIZE] = {
    {"#######", "#   . #", "#  $  #", "#  @  #", "#     #", "#     #", "#######"},
    {"#######", "# . . #", "#     #", "# $ $ #", "#  @  #", "#     #", "#######"},
    {"#######", "# .   #", "# $ # #", "#   #.#", "# $ @ #", "#     #", "#######"},
    {"#######", "#  . .#", "#  #  #", "# $$  #", "#  @  #", "#     #", "#######"},
    {"#######", "###  .#", "#@    #", "# . . #", "##$ $$#", "#     #", "#######"},
    {"#######", "# @  ##", "#..$$##", "## $  #", "#.    #", "#     #", "#######"},
    {"#######", "#    ##", "#$@   #", "# #  .#", "# #$ $#", "#..   #", "#######"},
    {"#######", "#   # #", "# $   #", "# .$ .#", "# @ #$#", "#  # .#", "#######"},
};

static inline uint8_t soko_xy(uint8_t x, uint8_t y) { return (uint8_t)(y * PG_SOKOBAN_SIZE + x); }
static inline uint8_t soko_x(uint8_t cell) { return (uint8_t)(cell % PG_SOKOBAN_SIZE); }
static inline uint8_t soko_y(uint8_t cell) { return (uint8_t)(cell / PG_SOKOBAN_SIZE); }

static uint8_t soko_box_at(const pg_sokoban_state_t *st, uint8_t cell)
{
    for (uint8_t i = 0u; i < st->box_count; ++i) {
        if (st->boxes[i] == cell) return i;
    }
    return UINT8_MAX;
}

static pg_direction_t soko_nearest_facing(const pg_sokoban_state_t *st)
{
    if (st->box_count == 0u) return PG_DIR_UP;
    uint8_t nearest = 0u;
    uint16_t best_dist = UINT16_MAX;
    const int px = (int)soko_x(st->player);
    const int py = (int)soko_y(st->player);
    for (uint8_t i = 0u; i < st->box_count; ++i) {
        const int di = abs((int)soko_x(st->boxes[i]) - px) + abs((int)soko_y(st->boxes[i]) - py);
        if (di < (int)best_dist) { best_dist = (uint16_t)di; nearest = i; }
    }
    const int dx = (int)soko_x(st->boxes[nearest]) - px;
    const int dy = (int)soko_y(st->boxes[nearest]) - py;
    if (abs(dx) > abs(dy)) return dx > 0 ? PG_DIR_RIGHT : PG_DIR_LEFT;
    return dy > 0 ? PG_DIR_DOWN : PG_DIR_UP;
}

static uint8_t pg_sokoban_goals_filled(const pg_sokoban_state_t *st)
{
    if (!st) return 0u;
    uint8_t count = 0u;
    for (uint8_t i = 0u; i < st->box_count; ++i) {
        if (st->goals[st->boxes[i]]) ++count;
    }
    return count;
}

static bool pg_sokoban_cell_deadlocked(const pg_sokoban_state_t *st, uint8_t cell)
{
    if (!st || st->goals[cell]) return false;
    const uint8_t cx = soko_x(cell);
    const uint8_t cy = soko_y(cell);
    const bool h_blk = (cx == 0u || st->walls[soko_xy((uint8_t)(cx - 1u), cy)]) ||
                       (cx + 1u >= PG_SOKOBAN_SIZE || st->walls[soko_xy((uint8_t)(cx + 1u), cy)]);
    const bool v_blk = (cy == 0u || st->walls[soko_xy(cx, (uint8_t)(cy - 1u))]) ||
                       (cy + 1u >= PG_SOKOBAN_SIZE || st->walls[soko_xy(cx, (uint8_t)(cy + 1u))]);
    return h_blk && v_blk;
}

static uint8_t pg_sokoban_deadlocked_boxes(const pg_sokoban_state_t *st)
{
    if (!st) return 0u;
    uint8_t count = 0u;
    for (uint8_t i = 0u; i < st->box_count; ++i) {
        if (pg_sokoban_cell_deadlocked(st, st->boxes[i])) ++count;
    }
    return count;
}

static void pg_sokoban_init_live(pg_sokoban_state_t *st, uint8_t level_index)
{
    if (!st) return;
    memset(st, 0, sizeof(*st));
    if (level_index >= PG_SOKOBAN_LEVEL_COUNT) level_index = 0u;
    st->phase = PG_PHASE_PLAYING;
    st->outcome = PG_OUTCOME_NONE;
    st->level_index = level_index;
    for (uint8_t y = 0u; y < PG_SOKOBAN_SIZE; ++y) {
        for (uint8_t x = 0u; x < PG_SOKOBAN_SIZE; ++x) {
            const char cell = k_sokoban_levels[level_index][y][x];
            const uint8_t idx = soko_xy(x, y);
            if (cell == '#') st->walls[idx] = true;
            if (cell == '.' || cell == '*' || cell == '+') {
                st->goals[idx] = true;
                st->goal_count++;
            }
            if ((cell == '$' || cell == '*') && st->box_count < PG_SOKOBAN_MAX_BOXES) {
                st->boxes[st->box_count++] = idx;
            }
            if (cell == '@' || cell == '+') st->player = idx;
        }
    }
    st->facing = soko_nearest_facing(st);
}

static void soko_save_snap(const pg_sokoban_state_t *st, pg_sokoban_snapshot_t *snap)
{
    snap->player = st->player;
    snap->moves = st->moves;
    snap->pushes = st->pushes;
    snap->facing = st->facing;
    snap->pushing = st->pushing;
    memset(snap->boxes, 0, sizeof(snap->boxes));
    for (uint8_t i = 0u; i < st->box_count; ++i) snap->boxes[i] = st->boxes[i];
}

static bool pg_sokoban_move(pg_sokoban_state_t *st, pg_direction_t dir)
{
    if (!st || st->phase != PG_PHASE_PLAYING || dir > PG_DIR_DOWN) return false;
    static const int k_dx[4] = {-1, 1, 0, 0};
    static const int k_dy[4] = {0, 0, -1, 1};
    st->facing = dir;
    st->pushing = false;
    const int nx = (int)soko_x(st->player) + k_dx[dir];
    const int ny = (int)soko_y(st->player) + k_dy[dir];
    if (nx < 0 || ny < 0 || nx >= PG_SOKOBAN_SIZE || ny >= PG_SOKOBAN_SIZE) return false;
    const uint8_t next = soko_xy((uint8_t)nx, (uint8_t)ny);
    if (st->walls[next]) return false;
    const uint8_t bi = soko_box_at(st, next);
    if (bi != UINT8_MAX) {
        const int bx = nx + k_dx[dir];
        const int by = ny + k_dy[dir];
        if (bx < 0 || by < 0 || bx >= PG_SOKOBAN_SIZE || by >= PG_SOKOBAN_SIZE) return false;
        const uint8_t beyond = soko_xy((uint8_t)bx, (uint8_t)by);
        if (st->walls[beyond] || soko_box_at(st, beyond) != UINT8_MAX) return false;
    }
    if (st->history_count < PG_SOKOBAN_HISTORY_LIMIT) {
        soko_save_snap(st, &st->history[st->history_count++]);
    } else {
        memmove(&st->history[0], &st->history[1],
                sizeof(st->history[0]) * (PG_SOKOBAN_HISTORY_LIMIT - 1u));
        soko_save_snap(st, &st->history[PG_SOKOBAN_HISTORY_LIMIT - 1u]);
    }
    st->player = next;
    if (bi != UINT8_MAX) {
        st->boxes[bi] = soko_xy((uint8_t)(nx + k_dx[dir]), (uint8_t)(ny + k_dy[dir]));
        st->pushes++;
        st->pushing = true;
    }
    st->moves++;
    if (pg_sokoban_goals_filled(st) == st->goal_count) {
        st->phase = PG_PHASE_RESULT;
        st->outcome = PG_OUTCOME_CLEAR;
    }
    return true;
}

static bool pg_sokoban_undo(pg_sokoban_state_t *st)
{
    if (!st || st->history_count == 0u) return false;
    const pg_sokoban_snapshot_t *prev = &st->history[--st->history_count];
    st->player = prev->player;
    for (uint8_t i = 0u; i < st->box_count; ++i) st->boxes[i] = prev->boxes[i];
    st->moves = prev->moves;
    st->pushes = prev->pushes;
    st->facing = prev->facing;
    st->pushing = prev->pushing;
    if (st->phase == PG_PHASE_RESULT) st->phase = PG_PHASE_PLAYING;
    st->outcome = PG_OUTCOME_NONE;
    return true;
}

/* ---------- 1C. Memory Match Model (6 Progressive Levels: 2x3 / 3x4 / 4x4) ---------- */
#define PG_MEMORY_MAX_PAIRS   8
#define PG_MEMORY_MAX_CARDS   (PG_MEMORY_MAX_PAIRS * 2)
#define PG_MEMORY_LEVEL_COUNT 6

typedef enum {
    PG_MEMORY_HIDDEN = 0,
    PG_MEMORY_UP,
    PG_MEMORY_MATCHED,
    PG_MEMORY_PREVIEW,
} pg_memory_card_status_t;

typedef struct {
    uint8_t pair;
    pg_memory_card_status_t status;
} pg_memory_card_t;

typedef struct {
    pg_phase_t phase;
    pg_outcome_t outcome;
    uint8_t level_index;
    uint8_t pair_count;
    uint8_t card_count;
    uint8_t cols;
    uint8_t rows;
    uint8_t mistake_limit;
    uint32_t preview_total_ms;
    uint32_t preview_remaining_ms;
    uint32_t mistakes;
    pg_memory_card_t cards[PG_MEMORY_MAX_CARDS];
    uint8_t selected[2];
    uint8_t selected_count;
    bool mismatch_pending;
    uint32_t mismatch_timer_ms;
    uint32_t moves;
    uint8_t pairs;
    uint32_t elapsed_ms;
    uint32_t rng_state;
} pg_memory_state_t;

static const uint8_t  k_mem_pairs[PG_MEMORY_LEVEL_COUNT]   = {3u, 6u, 8u, 8u, 8u, 8u};
static const uint8_t  k_mem_cols[PG_MEMORY_LEVEL_COUNT]    = {3u, 4u, 4u, 4u, 4u, 4u};
static const uint8_t  k_mem_rows[PG_MEMORY_LEVEL_COUNT]    = {2u, 3u, 4u, 4u, 4u, 4u};
static const uint32_t k_mem_preview[PG_MEMORY_LEVEL_COUNT] = {2600u, 3600u, 4500u, 5500u, 4200u, 3200u};
static const uint8_t  k_mem_hearts[PG_MEMORY_LEVEL_COUNT]  = {5u, 6u, 7u, 5u, 4u, 3u};

static bool pg_memory_is_preview(const pg_memory_state_t *st)
{
    return st && st->phase == PG_PHASE_PLAYING && st->preview_remaining_ms > 0u;
}

static void pg_memory_init_live(pg_memory_state_t *st, uint32_t seed, uint8_t level_index)
{
    if (!st) return;
    memset(st, 0, sizeof(*st));
    if (level_index >= PG_MEMORY_LEVEL_COUNT) level_index = 0u;
    st->phase = PG_PHASE_PLAYING;
    st->outcome = PG_OUTCOME_NONE;
    st->level_index = level_index;
    st->pair_count = k_mem_pairs[level_index];
    st->card_count = (uint8_t)(st->pair_count * 2u);
    st->cols = k_mem_cols[level_index];
    st->rows = k_mem_rows[level_index];
    st->mistake_limit = k_mem_hearts[level_index];
    st->preview_total_ms = k_mem_preview[level_index];
    st->preview_remaining_ms = k_mem_preview[level_index];
    st->rng_state = seed ? seed : 0xCAFE1234u;

    /* Offset pair emblems per level so early 2x3/3x4 levels cycle diverse symbols */
    uint8_t sym_off = (uint8_t)((level_index * 2u) % PG_MEMORY_MAX_PAIRS);
    for (uint8_t i = 0u; i < st->card_count; ++i) {
        st->cards[i].pair = (uint8_t)(((i / 2u) + sym_off) % PG_MEMORY_MAX_PAIRS);
        st->cards[i].status = PG_MEMORY_PREVIEW;
    }
    for (int i = (int)st->card_count - 1; i > 0; --i) {
        const uint32_t rv = pg_next_random(&st->rng_state);
        const uint8_t j = (uint8_t)(((uint64_t)rv * (uint32_t)(i + 1)) >> 32);
        const uint8_t tmp = st->cards[i].pair;
        st->cards[i].pair = st->cards[j].pair;
        st->cards[j].pair = tmp;
    }
}

static void pg_memory_end_preview(pg_memory_state_t *st)
{
    if (!st) return;
    st->preview_remaining_ms = 0u;
    for (uint8_t i = 0u; i < st->card_count; ++i) {
        if (st->cards[i].status == PG_MEMORY_PREVIEW) {
            st->cards[i].status = PG_MEMORY_HIDDEN;
        }
    }
    st->selected_count = 0u;
}

static void pg_memory_resolve_mismatch(pg_memory_state_t *st)
{
    if (!st || !st->mismatch_pending) return;
    if (st->selected_count >= 2u) {
        if (st->cards[st->selected[0]].status == PG_MEMORY_UP) {
            st->cards[st->selected[0]].status = PG_MEMORY_HIDDEN;
        }
        if (st->cards[st->selected[1]].status == PG_MEMORY_UP) {
            st->cards[st->selected[1]].status = PG_MEMORY_HIDDEN;
        }
    }
    st->selected_count = 0u;
    st->mismatch_pending = false;
    st->mismatch_timer_ms = 0u;
}

/* Returns: 0=ignored, 1=flipped first, 2=matched pair, 3=mismatch */
static int pg_memory_flip(pg_memory_state_t *st, uint8_t idx)
{
    if (!st || st->phase != PG_PHASE_PLAYING || idx >= st->card_count) return 0;
    if (pg_memory_is_preview(st)) return 0;
    if (st->mismatch_pending) {
        pg_memory_resolve_mismatch(st);
    }
    pg_memory_card_t *card = &st->cards[idx];
    if (card->status != PG_MEMORY_HIDDEN) return 0;

    card->status = PG_MEMORY_UP;
    if (st->selected_count == 0u) {
        st->selected[0] = idx;
        st->selected_count = 1u;
        return 1;
    }
    const uint8_t first = st->selected[0];
    st->moves++;
    if (st->cards[first].pair == card->pair) {
        st->cards[first].status = PG_MEMORY_MATCHED;
        card->status = PG_MEMORY_MATCHED;
        st->selected_count = 0u;
        st->pairs++;
        if (st->pairs >= st->pair_count) {
            st->phase = PG_PHASE_RESULT;
            st->outcome = PG_OUTCOME_MATCHED;
        }
        return 2;
    }
    st->selected[1] = idx;
    st->selected_count = 2u;
    st->mismatch_pending = true;
    st->mismatch_timer_ms = 760u;
    st->mistakes++;
    if (st->mistake_limit > 0u && st->mistakes >= st->mistake_limit) {
        st->phase = PG_PHASE_RESULT;
        st->outcome = PG_OUTCOME_FAILED;
        st->mismatch_pending = false;
        st->mismatch_timer_ms = 0u;
    }
    return 3;
}

static void pg_memory_tick(pg_memory_state_t *st, uint32_t dt_ms)
{
    if (!st || st->phase != PG_PHASE_PLAYING) return;
    if (pg_memory_is_preview(st)) {
        if (dt_ms >= st->preview_remaining_ms) {
            pg_memory_end_preview(st);
        } else {
            st->preview_remaining_ms -= dt_ms;
        }
    } else {
        if (UINT32_MAX - st->elapsed_ms < dt_ms) st->elapsed_ms = UINT32_MAX;
        else st->elapsed_ms += dt_ms;
    }
    if (st->mismatch_pending) {
        if (dt_ms >= st->mismatch_timer_ms) {
            pg_memory_resolve_mismatch(st);
        } else {
            st->mismatch_timer_ms -= dt_ms;
        }
    }
}

/* ---------- 1D. Color Stroop Model (15-Round Challenge) ---------- */
#define PG_COLOR_ROUND_COUNT         15
#define PG_COLOR_CORRECT_FEEDBACK_MS 320u
#define PG_COLOR_WRONG_FEEDBACK_MS   980u

typedef enum {
    PG_COLOR_RED = 0,
    PG_COLOR_BLUE,
    PG_COLOR_GREEN,
    PG_COLOR_YELLOW,
    PG_COLOR_COUNT,
} pg_color_name_t;

typedef struct {
    pg_color_name_t ink;
    pg_color_name_t word;
} pg_color_question_t;

typedef struct {
    bool valid;
    pg_color_name_t answer;
    bool correct;
    pg_color_question_t question;
    uint32_t points;
} pg_color_answer_t;

typedef struct {
    pg_phase_t phase;
    pg_outcome_t outcome;
    pg_outcome_t pending_outcome;
    uint8_t round;
    uint8_t correct_count;
    uint32_t score;
    uint8_t combo;
    uint8_t best_combo;
    uint8_t lives;
    pg_color_question_t questions[PG_COLOR_ROUND_COUNT];
    uint8_t round_hist[PG_COLOR_ROUND_COUNT]; /* 0=pending, 1=ok, 2=wrong */
    pg_color_question_t current;
    pg_color_answer_t last_answer;
    uint32_t feedback_ms;
    uint32_t rng_state;
} pg_color_state_t;

static pg_color_name_t pg_random_color(uint32_t *seed)
{
    return (pg_color_name_t)(((uint64_t)pg_next_random(seed) * PG_COLOR_COUNT) >> 32);
}

static void pg_color_init_live(pg_color_state_t *st, uint32_t seed)
{
    if (!st) return;
    memset(st, 0, sizeof(*st));
    st->phase = PG_PHASE_PLAYING;
    st->outcome = PG_OUTCOME_NONE;
    st->pending_outcome = PG_OUTCOME_NONE;
    st->lives = 3u;
    st->rng_state = seed ? seed : 0x5700B123u;

    pg_color_name_t inks[PG_COLOR_ROUND_COUNT];
    for (uint8_t i = 0u; i < PG_COLOR_ROUND_COUNT; ++i) {
        inks[i] = (pg_color_name_t)(i % PG_COLOR_COUNT);
    }
    for (int i = PG_COLOR_ROUND_COUNT - 1; i > 0; --i) {
        const uint8_t j = (uint8_t)(((uint64_t)pg_next_random(&st->rng_state) * (uint32_t)(i + 1)) >> 32);
        const pg_color_name_t tmp = inks[i];
        inks[i] = inks[j];
        inks[j] = tmp;
    }
    for (uint8_t i = 0u; i < PG_COLOR_ROUND_COUNT; ++i) {
        st->questions[i].ink = inks[i];
        /* First question always conflicts so Stroop twist is obvious on frame 1 */
        if (i > 0u && (i % 5u == 4u)) {
            st->questions[i].word = inks[i];
        } else {
            pg_color_name_t w;
            do { w = pg_random_color(&st->rng_state); } while (w == inks[i]);
            st->questions[i].word = w;
        }
    }
    st->current = st->questions[0];
}

static bool pg_color_answer(pg_color_state_t *st, pg_color_name_t ans)
{
    if (!st || st->phase != PG_PHASE_PLAYING || st->last_answer.valid || ans >= PG_COLOR_COUNT) {
        return false;
    }
    const bool ok = (ans == st->current.ink);
    const uint32_t pts = ok ? (100u + (uint32_t)st->combo * 20u) : 0u;
    if (st->round < PG_COLOR_ROUND_COUNT) {
        st->round_hist[st->round] = ok ? 1u : 2u;
    }
    if (ok) {
        st->combo++;
        st->correct_count++;
    } else {
        st->combo = 0u;
        if (st->lives > 0u) st->lives--;
    }
    if (st->combo > st->best_combo) st->best_combo = st->combo;
    st->score += pts;
    st->round++;
    st->last_answer.valid = true;
    st->last_answer.answer = ans;
    st->last_answer.correct = ok;
    st->last_answer.question = st->current;
    st->last_answer.points = pts;
    st->feedback_ms = ok ? PG_COLOR_CORRECT_FEEDBACK_MS : PG_COLOR_WRONG_FEEDBACK_MS;
    if (st->round >= PG_COLOR_ROUND_COUNT || st->lives == 0u) {
        st->pending_outcome = (st->lives > 0u) ? PG_OUTCOME_CLEAR : PG_OUTCOME_OUT_OF_LIVES;
    }
    return true;
}

static void pg_color_advance(pg_color_state_t *st)
{
    if (!st || !st->last_answer.valid) return;
    st->feedback_ms = 0u;
    if (st->pending_outcome != PG_OUTCOME_NONE) {
        st->phase = PG_PHASE_RESULT;
        st->outcome = st->pending_outcome;
        st->pending_outcome = PG_OUTCOME_NONE;
        st->last_answer.valid = false;
        return;
    }
    const uint8_t idx = (st->round < PG_COLOR_ROUND_COUNT) ? st->round : (PG_COLOR_ROUND_COUNT - 1u);
    st->current = st->questions[idx];
    st->last_answer.valid = false;
}

/* ============================================================================
 * 2. App Arena State & Session High-Score Cache
 * ========================================================================== */

static uint32_t s_best_2048 = 0u;
static uint32_t s_best_color = 0u;
static uint16_t s_cleared_mask = 0u;
static uint8_t  s_soko_level = 0u;
static uint8_t  s_mem_level = 0u;
static uint32_t s_seed_counter = 0x13579BDFu;

typedef struct {
    uint8_t tab; /* 0=2048, 1=Sokoban, 2=Memory, 3=Color Stroop */
    float anim_t;

    /* Pointer tracking for crisp short swipes (26..59px) without clashing with shell */
    bool ptr_down;
    int16_t ptr_sx;
    int16_t ptr_sy;

    /* Anti-accidental-dismissal guard on result overlays, joystick & interact chord */
    uint16_t result_guard_ms;
    int8_t joy_latched_x;
    int8_t joy_latched_y;
    bool ia_chord_latched;
    uint16_t ia_chord_cd_ms;

    /* Tab 0: 2048 */
    pg_2048_state_t g2048;
    pg_2048_state_t g2048_undo;
    bool g2048_can_undo;
    uint32_t best_2048;
    uint16_t pop_ms;
    uint16_t spawn_ms;
    uint16_t hint_ms;
    pg_direction_t hint_dir;

    /* Tab 1: Sokoban */
    pg_sokoban_state_t soko;
    uint16_t soko_step_ms;

    /* Tab 2: Memory */
    pg_memory_state_t mem;
    uint16_t mem_match_fx_ms;

    /* Tab 3: Color Stroop */
    pg_color_state_t color;
    uint32_t best_color;
} puzzles_state_t;

_Static_assert(sizeof(puzzles_state_t) <= MP_APP_STATE_ARENA_BYTES,
               "puzzles_state_t must fit inside MP_APP_STATE_ARENA_BYTES");

static uint32_t pz_make_seed(const mp_ctx_t *ctx, uint32_t salt)
{
    s_seed_counter = s_seed_counter * 1664525u + 1013904223u;
    uint32_t t = ctx ? ctx->now_ms : 0u;
    return (t ^ s_seed_counter ^ salt) | 1u;
}

static void pz_save_progress(mp_ctx_t *ctx, const puzzles_state_t *st)
{
    if (!ctx || !ctx->store) return;
    bool changed = false;
    uint32_t b2048 = (st && st->best_2048 > s_best_2048) ? st->best_2048 : s_best_2048;
    if (b2048 > ctx->store->cipher_daily_date) {
        ctx->store->cipher_daily_date = b2048;
        changed = true;
    }
    uint32_t bclr = (st && st->best_color > s_best_color) ? st->best_color : s_best_color;
    uint16_t bclr16 = (bclr > 65535u) ? 65535u : (uint16_t)bclr;
    if (bclr16 > ctx->store->best_react_vis_ms) {
        ctx->store->best_react_vis_ms = bclr16;
        changed = true;
    }
    if ((ctx->store->pointwork_cleared_mask & s_cleared_mask) != s_cleared_mask) {
        ctx->store->pointwork_cleared_mask |= s_cleared_mask;
        changed = true;
    }
    if (changed && ctx->request_save) {
        ctx->request_save(ctx);
    }
}

static void pz_exit(mp_ctx_t *ctx, void *state)
{
    puzzles_state_t *st = (puzzles_state_t *)state;
    if (st) {
        st->ptr_down = false;
        st->joy_latched_x = 0;
        st->joy_latched_y = 0;
    }
    if (ctx && ctx->haptic_pwm) ctx->haptic_pwm(ctx, 0u);
    pz_save_progress(ctx, st);
}

/* ============================================================================
 * 3. Shared Layout Geometry & Ultra-Compact Chrome (480x480, R60 Safe)
 * ========================================================================== */

/* Single compact top row (y=12..48, center y=30) + slim flat bottom tab line (y=436..474)
 * Frees full y=54..432 (378px vertical canvas) for majestic game boards. */
#define PZ_TOP_CY       30
#define PZ_BACK_CX      32
#define PZ_BACK_CY      30
#define PZ_ACT_Y        16
#define PZ_ACT_H        28
#define PZ_RST_X        394
#define PZ_RST_W        54
#define PZ_UNDO_X       332
#define PZ_UNDO_W       56

#define PZ_TAB_Y        MP_COMPACT_TAB_TOP

/* Tab 0: 2048 Warm Tabletop Paper Board (348x348 @ x=66, y=72, r=18) */
#define PZ_2048_BX      66
#define PZ_2048_BY      72
#define PZ_2048_BSZ     348
#define PZ_2048_PAD     12
#define PZ_2048_TILE    75
#define PZ_2048_STEP    83

/* Tab 1: Full-Scale 7x7 Sokoban Warehouse (350x350 @ x=65, y=68, 50px cells) */
#define PZ_SOKO_CELL    50
#define PZ_SOKO_BSZ     350 /* 7 * 50 */
#define PZ_SOKO_BX      65  /* (480 - 350) / 2 */
#define PZ_SOKO_BY      68

/* Tab 3: Color Stroop 2x2 Tactile Color Blocks (y=276..420) */
#define PZ_CLR_BX0      42
#define PZ_CLR_BX1      246
#define PZ_CLR_BY0      276
#define PZ_CLR_BY1      354
#define PZ_CLR_BW       192
#define PZ_CLR_BH       66

static void pz_draw_scaled_glyph_center(mp_canvas_t *fb, mp_font_id_t fid,
                                        int cx, int cy, float scale,
                                        const char *utf8_ch, uint16_t color, uint8_t alpha)
{
    const mp_font_face_t *face = mp_font_get(fid);
    const char *p = utf8_ch;
    uint32_t cp = mp_utf8_next(&p);
    const mp_glyph_t *g = mp_font_find_glyph(face, cp);
    if (!g || g->w == 0u || g->h == 0u) {
        int lh = mp_font_line_height(fid);
        mp_font_draw_aligned(fb, fid, cx - 60, cy - lh / 2, 120, MP_ALIGN_CENTER, utf8_ch, color, alpha);
        return;
    }
    int w = (int)(g->w * scale + 0.5f);
    int h = (int)(g->h * scale + 0.5f);
    mp_font_blit_glyph(fb, face, g, cx - w / 2, cy - h / 2, scale, color, alpha);
}

/* Exact cap-height vertical centering so digits & CJK align dead-center */
static void pz_draw_text_vcenter(mp_canvas_t *fb, mp_font_id_t fid,
                                 int x, int cy, int max_w, mp_align_t align,
                                 const char *text, uint16_t color, uint8_t alpha)
{
    const mp_font_face_t *face = mp_font_get(fid);
    const mp_glyph_t *g = mp_font_find_glyph(face, '0');
    int draw_y = (g && g->h > 0u)
                     ? (cy - (int)g->yoff - (int)g->h / 2)
                     : (cy - mp_font_line_height(fid) / 2);
    mp_font_draw_aligned(fb, fid, x, draw_y, max_w, align, text, color, alpha);
}

static void pz_draw_heart(mp_canvas_t *fb, float cx, float cy, float r, uint16_t col, uint8_t alpha)
{
    float rr = r * 0.56f;
    mp_gfx_fill_circle(fb, cx - rr * 0.78f, cy - rr * 0.25f, rr, col, alpha);
    mp_gfx_fill_circle(fb, cx + rr * 0.78f, cy - rr * 0.25f, rr, col, alpha);
    mp_gfx_fill_tri(fb, cx - r * 0.96f, cy - rr * 0.02f,
                    cx + r * 0.96f, cy - rr * 0.02f,
                    cx, cy + r * 1.06f, col, alpha);
}

static void pz_format_score(char *out, size_t cap, uint32_t score)
{
    if (score >= 1000u) {
        snprintf(out, cap, "%u,%03u", (unsigned)(score / 1000u), (unsigned)(score % 1000u));
    } else {
        snprintf(out, cap, "%u", (unsigned)score);
    }
}

static void pz_draw_header_btn(mp_canvas_t *fb, int x, int w, const char *label,
                               uint16_t bg, uint16_t lip, uint16_t fg)
{
    mp_gfx_fill_round_rect(fb, x, PZ_ACT_Y + 2, w, PZ_ACT_H - 1, 8, lip);
    mp_gfx_fill_round_rect(fb, x, PZ_ACT_Y, w, PZ_ACT_H - 2, 8, bg);
    pz_draw_text_vcenter(fb, MP_FONT_SM, x, PZ_ACT_Y + (PZ_ACT_H - 2) / 2, w,
                         MP_ALIGN_CENTER, label, fg, 255u);
}

static void pz_draw_top_base(mp_canvas_t *fb, bool light_paper)
{
    uint16_t ink = light_paper ? mp_rgb565(0x3D3229u) : mp_rgb565(0xF0EAE0u);
    uint16_t rule = light_paper ? mp_rgb565(0xDFD3C1u) : mp_rgb565(0x242832u);
    mp_icon_chevron_left(fb, PZ_BACK_CX, PZ_BACK_CY, 18, ink);
    mp_gfx_hline(fb, 24, 52, 432, rule, light_paper ? 225u : 200u);
}

static void pz_draw_bottom_tabs(mp_canvas_t *fb, bool en, uint8_t active_tab, bool light_paper)
{
    const uint16_t bar_bg = light_paper ? mp_rgb565(0xEFE6D8u) : mp_rgb565(0x14161Bu);
    const uint16_t act_fg = light_paper ? mp_rgb565(0x3D3229u) : mp_rgb565(0xF5F0E6u);
    const uint16_t dim_fg = light_paper ? mp_rgb565(0x8D7E6Eu) : mp_rgb565(0x7C8391u);

    static const uint32_t k_tab_accent[4] = {
        0xDF6B3Bu, /* 2048: Warm terracotta */
        0x68C287u, /* Sokoban: Timber emerald */
        0xE889A3u, /* Memory: Rose card */
        0xA991E8u, /* Stroop: Studio violet */
    };

    mp_gfx_fill_rect(fb, 0, PZ_TAB_Y, MP_LCD_W, MP_LCD_H - PZ_TAB_Y, bar_bg);
    const char *labels[4] = {
        en ? "Merge" : "合数方块",
        en ? "Soko" : "推箱子",
        en ? "Flip" : "翻牌",
        en ? "Ink"  : "辨色",
    };

    mp_compact_tabs_ink(fb, labels, 4, active_tab, act_fg, dim_fg,
                        mp_rgb565(k_tab_accent[active_tab & 3u]));
}

static bool pz_hit_back(int x, int y)
{
    return x >= 0 && x < 56 && y >= 0 && y < 56;
}

static bool pz_hit_reset(int x, int y)
{
    return x >= 390 && x < 474 && y >= 0 && y < 56;
}

/* ============================================================================
 * 4. Tab 0 — 2048 Warm Tabletop Paper & Terracotta Renderer
 * ========================================================================== */

static uint16_t pz_2048_tile_bg(uint32_t value)
{
    switch (value) {
    case 2u:    return mp_rgb565(0xEFE7DAu);
    case 4u:    return mp_rgb565(0xEDE0C8u);
    case 8u:    return mp_rgb565(0xF0AE74u);
    case 16u:   return mp_rgb565(0xEE8E57u);
    case 32u:   return mp_rgb565(0xEC6F4Cu);
    case 64u:   return mp_rgb565(0xDF4D32u);
    case 128u:  return mp_rgb565(0xE9C966u);
    case 256u:  return mp_rgb565(0xE8BE4Bu);
    case 512u:  return mp_rgb565(0xE6B232u);
    case 1024u: return mp_rgb565(0xE2A41Cu);
    case 2048u: return mp_rgb565(0xD8920Au);
    default:    return (value > 2048u) ? mp_rgb565(0x3D3229u) : mp_rgb565(0xCFC2B2u);
    }
}

static uint16_t pz_2048_tile_edge(uint32_t value)
{
    switch (value) {
    case 2u:    return mp_rgb565(0xC9BFAEu);
    case 4u:    return mp_rgb565(0xC5B496u);
    case 8u:    return mp_rgb565(0xC67F45u);
    case 16u:   return mp_rgb565(0xC26530u);
    case 32u:   return mp_rgb565(0xBA4827u);
    case 64u:   return mp_rgb565(0xAA2D17u);
    case 128u:  return mp_rgb565(0xBC9A35u);
    case 256u:  return mp_rgb565(0xB88E1Fu);
    case 512u:  return mp_rgb565(0xB38210u);
    case 1024u: return mp_rgb565(0xAA7306u);
    case 2048u: return mp_rgb565(0x9A6200u);
    default:    return mp_rgb565(0x211A14u);
    }
}

static uint16_t pz_2048_tile_fg(uint32_t value)
{
    if (value <= 4u) return mp_rgb565(0x4A3D33u);
    if (value > 2048u) return mp_rgb565(0xFFF0B8u);
    return MP_C_WHITE;
}

static bool pz_2048_was_merged(const pg_2048_state_t *m, uint8_t idx)
{
    for (uint8_t i = 0u; i < m->merged_count; ++i) {
        if (m->merged_cells[i] == idx) return true;
    }
    return false;
}

static void pz_2048_do_move(mp_ctx_t *ctx, puzzles_state_t *st, pg_direction_t dir)
{
    if (st->g2048.phase != PG_PHASE_PLAYING) return;
    pg_2048_state_t prev = st->g2048;
    if (pg_2048_move(&st->g2048, dir)) {
        st->g2048_undo = prev;
        st->g2048_can_undo = true;
        if (st->g2048.score > st->best_2048) {
            st->best_2048 = st->g2048.score;
            s_best_2048 = st->best_2048;
            pz_save_progress(ctx, st);
        }
        st->pop_ms = (st->g2048.merged_count > 0u) ? 260u : 0u;
        st->spawn_ms = 180u;
        if (st->g2048.phase == PG_PHASE_RESULT) {
            st->result_guard_ms = 450u;
            pz_save_progress(ctx, st);
            if (st->g2048.outcome == PG_OUTCOME_REACHED) {
                mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_SUCCESS);
                if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
            } else {
                mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_ERROR);
                if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_HEAVY);
            }
        } else if (st->g2048.merged_count > 0u) {
            mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_POP);
            if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
        } else {
            mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_TAP);
            if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        }
    } else if (st->g2048.phase == PG_PHASE_RESULT) {
        st->result_guard_ms = 450u;
        pz_save_progress(ctx, st);
        mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_ERROR);
        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_HEAVY);
    } else {
        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_SOFT);
    }
}

static void pz_render_2048(mp_canvas_t *fb, const puzzles_state_t *st, bool en)
{
    const pg_2048_state_t *m = &st->g2048;

    /* 1. Full Warm Cream-Parchment Tabletop Backdrop (#F4ECE0) */
    mp_canvas_clear(fb, mp_rgb565(0xF4ECE0u));
    pz_draw_top_base(fb, true);

    /* Inline Clean Header: <  合数方块 / NUMBER MERGE  得分 16 · 最佳 256  [重来] */
    const uint16_t espresso = mp_rgb565(0x3D3229u);
    const uint16_t taupe    = mp_rgb565(0x6E5E4Fu);
    if (en) {
        pz_draw_text_vcenter(fb, MP_FONT_SM, 48, PZ_TOP_CY, 152, MP_ALIGN_LEFT,
                             "NUMBER MERGE", espresso, 255u);
    } else {
        pz_draw_text_vcenter(fb, MP_FONT_BODY, 48, PZ_TOP_CY, 104, MP_ALIGN_LEFT,
                             "合数方块", espresso, 255u);
    }

    const int hx = en ? 202 : 154;
    const int hw = 388 - hx;
    char sc_s[20], bs_s[20], hdr_buf[96];
    pz_format_score(sc_s, sizeof(sc_s), m->score);
    pz_format_score(bs_s, sizeof(bs_s), st->best_2048);
    if (st->hint_ms > 0u) {
        static const char *const k_arrows[4] = {"←", "→", "↑", "↓"};
        snprintf(hdr_buf, sizeof(hdr_buf), en ? "HINT %s · %s" : "提示 %s · 得分 %s",
                 k_arrows[st->hint_dir & 3u], sc_s);
        if (mp_font_measure(MP_FONT_SM, hdr_buf) > hw) {
            snprintf(hdr_buf, sizeof(hdr_buf), en ? "%s %s" : "提示 %s %s",
                     k_arrows[st->hint_dir & 3u], sc_s);
        }
        pz_draw_text_vcenter(fb, MP_FONT_SM, hx, PZ_TOP_CY, hw, MP_ALIGN_CENTER,
                             hdr_buf, mp_rgb565(0xD45A29u), 255u);
    } else {
        snprintf(hdr_buf, sizeof(hdr_buf),
                 en ? "SC %s · HI %s" : "得分 %s · 最佳 %s", sc_s, bs_s);
        if (mp_font_measure(MP_FONT_SM, hdr_buf) > hw) {
            snprintf(hdr_buf, sizeof(hdr_buf), "%s / %s", sc_s, bs_s);
        }
        pz_draw_text_vcenter(fb, MP_FONT_SM, hx, PZ_TOP_CY, hw, MP_ALIGN_CENTER,
                             hdr_buf, taupe, 255u);
    }

    /* Warm amber tactile Reset button */
    pz_draw_header_btn(fb, PZ_RST_X, PZ_RST_W, en ? "NEW" : "重来",
                       mp_rgb565(0xE2923Eu), mp_rgb565(0xB86D22u), MP_C_WHITE);

    /* 2. Bold Generous 348x348 Rounded Board (x=66, y=72, r=18) */
    const uint16_t board_shadow = mp_rgb565(0xD9CBB7u);
    const uint16_t outline_col  = mp_rgb565(0x6E5E4Fu);
    const uint16_t tray_col     = mp_rgb565(0xB8A896u);
    const uint16_t slot_col     = mp_rgb565(0xCFC2B2u);
    const uint16_t slot_shade   = mp_rgb565(0xB4A492u);

    /* Soft tabletop cast shadow + 2px espresso outline + warm walnut tray */
    mp_gfx_fill_round_rect(fb, PZ_2048_BX + 2, PZ_2048_BY + 4,
                           PZ_2048_BSZ, PZ_2048_BSZ, 18, board_shadow);
    mp_gfx_fill_round_rect(fb, PZ_2048_BX, PZ_2048_BY,
                           PZ_2048_BSZ, PZ_2048_BSZ, 18, outline_col);
    mp_gfx_fill_round_rect(fb, PZ_2048_BX + 2, PZ_2048_BY + 2,
                           PZ_2048_BSZ - 4, PZ_2048_BSZ - 4, 16, tray_col);

    const float pop_k = (float)st->pop_ms / 260.0f;

    for (uint8_t idx = 0u; idx < 16u; ++idx) {
        const int col = (int)(idx % PG_2048_SIZE);
        const int row = (int)(idx / PG_2048_SIZE);
        const int tx = PZ_2048_BX + PZ_2048_PAD + col * PZ_2048_STEP;
        const int ty = PZ_2048_BY + PZ_2048_PAD + row * PZ_2048_STEP;
        const uint32_t val = m->board[idx];

        /* Carved recessed empty slot */
        mp_gfx_fill_round_rect(fb, tx, ty, PZ_2048_TILE, PZ_2048_TILE, 12, slot_col);
        mp_gfx_hline(fb, tx + 10, ty + 1, PZ_2048_TILE - 20, slot_shade, 145u);
        if (val == 0u) continue;

        const uint16_t body = pz_2048_tile_bg(val);
        const uint16_t edge = pz_2048_tile_edge(val);
        const uint16_t fg   = pz_2048_tile_fg(val);
        const bool merged   = (st->pop_ms > 0u) && pz_2048_was_merged(m, idx);
        const bool spawned  = (st->spawn_ms > 0u) && (m->last_spawn == idx);

        int inset = 0;
        if (spawned) {
            inset = (int)(((float)st->spawn_ms / 180.0f) * 6.0f);
        }
        const int rx = tx + inset;
        const int ry = ty + inset;
        const int rsz = PZ_2048_TILE - inset * 2;

        /* Gold halo on 2048+ blocks */
        if (val >= 2048u) {
            mp_gfx_fill_round_rect_a(fb, rx - 3, ry - 3, rsz + 6, rsz + 6, 14,
                                     mp_rgb565(0xF6D469u), 160u);
        }

        /* Crisp 2px physical ceramic/wood bottom drop edge + main face */
        mp_gfx_fill_round_rect(fb, rx, ry + 2, rsz, rsz - 2, 12, edge);
        mp_gfx_fill_round_rect(fb, rx, ry, rsz, rsz - 2, 12, body);

        /* Subtle 1px dark espresso rim on cream 2/4 blocks so they pop cleanly off walnut tray */
        if (val <= 4u) {
            mp_gfx_stroke_round_rect(fb, rx, ry, rsz, rsz - 2, 12, 1,
                                     mp_rgb565(0x8C7B68u), 115u);
        } else if (val >= 2048u) {
            mp_gfx_stroke_round_rect(fb, rx, ry, rsz, rsz - 2, 12, 2,
                                     mp_rgb565(0xFFE68Au), 245u);
        }

        /* Subtle top sunlit bevel */
        mp_gfx_hline(fb, rx + 10, ry + 1, rsz - 20, MP_C_WHITE, (val <= 4u) ? 140u : 85u);

        if (merged) {
            uint8_t ga = (uint8_t)mp_clampi((int)(pop_k * 235.0f), 0, 235);
            mp_gfx_fill_round_rect_a(fb, rx, ry, rsz, rsz - 2, 12,
                                     mp_rgb565(0xFFF6DBu), (uint8_t)(ga / 3u));
            mp_gfx_stroke_round_rect(fb, rx - 1, ry - 1, rsz + 2, rsz, 13, 2,
                                     mp_rgb565(0xFFF4CEu), ga);
        }

        char vstr[16];
        snprintf(vstr, sizeof(vstr), "%u", (unsigned)val);
        mp_font_id_t fid = MP_FONT_DISP_48;
        if (mp_font_measure(MP_FONT_DISP_48, vstr) > rsz - 12) {
            fid = MP_FONT_LG;
            if (mp_font_measure(MP_FONT_LG, vstr) > rsz - 10) {
                fid = MP_FONT_BODY;
                if (mp_font_measure(MP_FONT_BODY, vstr) > rsz - 8) fid = MP_FONT_SM;
            }
        }
        const int cy_num = ry + (rsz - 2) / 2;
        /* Subtle depth shadow behind white text on warm gold tiles (128..2048) */
        if (val >= 128u && val <= 2048u) {
            pz_draw_text_vcenter(fb, fid, rx, cy_num + 1, rsz, MP_ALIGN_CENTER,
                                 vstr, mp_rgb565(0x9C6B14u), 125u);
        }
        pz_draw_text_vcenter(fb, fid, rx, cy_num, rsz, MP_ALIGN_CENTER, vstr, fg, 255u);
    }

    /* 3. Warm Tabletop Result Modal (matching 02-2048-flow.png) */
    if (m->phase == PG_PHASE_RESULT) {
        const bool win = (m->outcome == PG_OUTCOME_REACHED);
        mp_gfx_fill_rect_a(fb, 0, 53, 480, PZ_TAB_Y - 53, mp_rgb565(0x2B231Bu), 150u);
        mp_gfx_fill_round_rect(fb, 94, 162, 296, 174, 20, mp_rgb565(0x3D3229u));
        mp_gfx_fill_round_rect(fb, 90, 158, 296, 174, 20, mp_rgb565(0xFFFDF8u));
        mp_gfx_stroke_round_rect(fb, 90, 158, 296, 174, 20, 2, espresso, 255u);

        pz_draw_text_vcenter(fb, MP_FONT_LG, 90, 194, 296, MP_ALIGN_CENTER,
                             win ? (en ? "TARGET REACHED!" : "合数通关！")
                                 : (en ? "NO MOVES LEFT" : "棋盘已满"),
                             win ? mp_rgb565(0xC9840Au) : mp_rgb565(0xC94528u), 255u);

        char res_buf[96];
        snprintf(res_buf, sizeof(res_buf),
                 en ? "SCORE %s  ·  BEST %s" : "得分 %s  ·  最佳 %s", sc_s, bs_s);
        pz_draw_text_vcenter(fb, MP_FONT_SM, 90, 232, 296, MP_ALIGN_CENTER,
                             res_buf, taupe, 255u);

        if (win) {
            mp_gfx_fill_round_rect(fb, 110, 268, 122, 44, 12, mp_rgb565(0x3D3229u));
            mp_gfx_fill_round_rect(fb, 108, 266, 122, 44, 12, mp_rgb565(0x52A86Du));
            mp_gfx_stroke_round_rect(fb, 108, 266, 122, 44, 12, 2, espresso, 235u);
            pz_draw_text_vcenter(fb, MP_FONT_BODY, 108, 288, 122, MP_ALIGN_CENTER,
                                 en ? "KEEP ON" : "继续", MP_C_WHITE, 255u);

            mp_gfx_fill_round_rect(fb, 248, 268, 122, 44, 12, mp_rgb565(0x3D3229u));
            mp_gfx_fill_round_rect(fb, 246, 266, 122, 44, 12, mp_rgb565(0xF4C64Du));
            mp_gfx_stroke_round_rect(fb, 246, 266, 122, 44, 12, 2, espresso, 235u);
            pz_draw_text_vcenter(fb, MP_FONT_BODY, 246, 288, 122, MP_ALIGN_CENTER,
                                 en ? "NEW" : "重来", espresso, 255u);
        } else {
            mp_gfx_fill_round_rect(fb, 144, 268, 192, 44, 12, mp_rgb565(0x3D3229u));
            mp_gfx_fill_round_rect(fb, 142, 266, 192, 44, 12, mp_rgb565(0xF4C64Du));
            mp_gfx_stroke_round_rect(fb, 142, 266, 192, 44, 12, 2, espresso, 235u);
            pz_draw_text_vcenter(fb, MP_FONT_BODY, 142, 288, 192, MP_ALIGN_CENTER,
                                 en ? "PLAY AGAIN" : "再来一局", espresso, 255u);
        }
    }

    pz_draw_bottom_tabs(fb, en, st->tab, true);
}

/* ============================================================================
 * 5. Tab 1 — Sokoban Full-Scale 350x350 Masonry & Timber Warehouse
 * ========================================================================== */

static void pz_soko_draw_wall(mp_canvas_t *fb, int px, int py, int cs, uint8_t gx, uint8_t gy)
{
    const uint16_t stone_a  = mp_rgb565(0x242F33u);
    const uint16_t stone_b  = mp_rgb565(0x2B383Du);
    const uint16_t stone_c  = mp_rgb565(0x1E272Bu);
    const uint16_t stone_hi = mp_rgb565(0x4A5E62u);
    const uint16_t mortar   = mp_rgb565(0x101517u);

    mp_gfx_fill_rect(fb, px, py, cs, cs, stone_a);

    /* 3 staggered horizontal masonry courses */
    const int r1 = py + 17;
    const int r2 = py + 34;
    const int h0 = 17;
    const int h1 = 17;
    const int h2 = cs - 34;

    const int j0 = ((gx + gy) & 1u) ? 16 : 33;
    const int j1 = ((gx + gy) & 1u) ? 31 : 18;
    const int j2 = ((gx + gy) & 1u) ? 22 : 36;

    /* Subtle natural tonal variation across individual dressed stones */
    mp_gfx_fill_rect(fb, px + 1, py + 1, j0 - 2, h0 - 2, (((gx * 3u + gy) & 1u) ? stone_b : stone_a));
    mp_gfx_fill_rect(fb, px + j0 + 1, py + 1, cs - j0 - 2, h0 - 2, (((gx + gy * 2u) & 1u) ? stone_c : stone_b));
    mp_gfx_fill_rect(fb, px + 1, r1 + 1, j1 - 2, h1 - 2, (((gx + gy) & 1u) ? stone_c : stone_b));
    mp_gfx_fill_rect(fb, px + j1 + 1, r1 + 1, cs - j1 - 2, h1 - 2, stone_a);
    mp_gfx_fill_rect(fb, px + 1, r2 + 1, j2 - 2, h2 - 2, stone_b);
    mp_gfx_fill_rect(fb, px + j2 + 1, r2 + 1, cs - j2 - 2, h2 - 2, stone_c);

    /* Crisp top stone bevel highlights inside each course */
    mp_gfx_hline(fb, px + 1, py + 1, cs - 2, stone_hi, 175u);
    mp_gfx_hline(fb, px + 1, r1 + 1, cs - 2, stone_hi, 105u);
    mp_gfx_hline(fb, px + 1, r2 + 1, cs - 2, stone_hi, 105u);
    mp_gfx_vline(fb, px + 1, py + 1, cs - 2, stone_hi, 85u);

    /* Deep mortar courses & staggered vertical joints */
    mp_gfx_fill_rect(fb, px, r1 - 1, cs, 2, mortar);
    mp_gfx_fill_rect(fb, px, r2 - 1, cs, 2, mortar);
    mp_gfx_fill_rect(fb, px + j0 - 1, py, 2, h0, mortar);
    mp_gfx_fill_rect(fb, px + j1 - 1, r1, 2, h1, mortar);
    mp_gfx_fill_rect(fb, px + j2 - 1, r2, 2, h2, mortar);

    /* Cell perimeter mortar seam */
    mp_gfx_hline(fb, px, py + cs - 1, cs, mortar, 225u);
    mp_gfx_vline(fb, px + cs - 1, py, cs, mortar, 225u);
}

static void pz_soko_draw_floor(mp_canvas_t *fb, int px, int py, int cs,
                               uint8_t gx, uint8_t gy, bool wall_up, bool wall_left)
{
    /* Warm oak wood-plank floor tiles */
    const bool alt = ((gx + gy) & 1u) != 0u;
    const uint16_t oak_base  = alt ? mp_rgb565(0x4C3929u) : mp_rgb565(0x443324u);
    const uint16_t oak_grain = alt ? mp_rgb565(0x574230u) : mp_rgb565(0x4E3B2Au);
    const uint16_t seam      = mp_rgb565(0x2B1F16u);
    const uint16_t hi_edge   = mp_rgb565(0x634B36u);

    mp_gfx_fill_rect(fb, px, py, cs, cs, oak_base);

    /* 3 horizontal timber floorboards per 50px cell */
    const int p1 = py + 16;
    const int p2 = py + 33;
    mp_gfx_hline(fb, px + 2, py + 6, cs - 6, oak_grain, 120u);
    mp_gfx_hline(fb, px + 4, p1 + 7, cs - 8, oak_grain, 110u);
    mp_gfx_hline(fb, px + 2, p2 + 8, cs - 5, oak_grain, 115u);

    mp_gfx_hline(fb, px, p1, cs, seam, 210u);
    mp_gfx_hline(fb, px, p2, cs, seam, 210u);
    mp_gfx_hline(fb, px, p1 + 1, cs, hi_edge, 75u);
    mp_gfx_hline(fb, px, p2 + 1, cs, hi_edge, 75u);

    /* Staggered plank end-butt joints & tiny nail pegs */
    const int b0 = ((gx + gy) & 1u) ? 14 : 34;
    const int b1 = ((gx + gy) & 1u) ? 36 : 16;
    mp_gfx_vline(fb, px + b0, py, 16, seam, 180u);
    mp_gfx_vline(fb, px + b1, p1, 17, seam, 180u);
    mp_gfx_pixel(fb, px + b0 - 3, py + 4, seam, 190u);
    mp_gfx_pixel(fb, px + b0 - 3, py + 12, seam, 190u);
    mp_gfx_pixel(fb, px + b1 + 3, p1 + 5, seam, 190u);
    mp_gfx_pixel(fb, px + b1 + 3, p1 + 12, seam, 190u);

    /* Architectural cast shadow from adjacent stone walls above/left */
    if (wall_up) {
        mp_gfx_fill_rect_a(fb, px, py, cs, 4, mp_rgb565(0x0B0907u), 120u);
    }
    if (wall_left) {
        mp_gfx_fill_rect_a(fb, px, py, 4, cs, mp_rgb565(0x0B0907u), 100u);
    }
}

static void pz_soko_draw_goal(mp_canvas_t *fb, int px, int py, int cs, float pulse)
{
    const float cx = (float)px + (float)cs * 0.5f;
    const float cy = (float)py + (float)cs * 0.5f;

    /* Recessed dark socket + warm orange halo + crisp glowing target pad */
    mp_gfx_fill_circle(fb, cx, cy, 17.5f, mp_rgb565(0x1E150Eu), 230u);
    mp_gfx_fill_circle(fb, cx, cy, 15.5f + pulse * 1.2f, mp_rgb565(0xFF6A1Au), 52u);
    mp_gfx_stroke_circle(fb, cx, cy, 14.0f + pulse * 0.8f, 2.6f, mp_rgb565(0xFF7D24u), 240u);
    mp_gfx_stroke_circle(fb, cx, cy, 9.5f, 1.4f, mp_rgb565(0xFFB547u), 190u);
    mp_gfx_fill_circle(fb, cx, cy, 5.8f + pulse * 0.6f, mp_rgb565(0xFF8C2Eu), 255u);
    mp_gfx_fill_circle(fb, cx - 1.5f, cy - 1.5f, 2.2f, mp_rgb565(0xFFE6A3u), 245u);
}

static void pz_soko_draw_crate(mp_canvas_t *fb, int px, int py, int cs,
                               bool on_goal, bool deadlocked, float pulse)
{
    const int m = 3;
    const int x = px + m;
    const int y = py + m;
    const int sz = cs - m * 2; /* 44x44 chunky crate */

    const uint16_t rim      = on_goal ? mp_rgb565(0xF6C844u) : mp_rgb565(0x5E3312u);
    const uint16_t body     = on_goal ? mp_rgb565(0x289E60u) : mp_rgb565(0xDA8A36u);
    const uint16_t plank_hi = on_goal ? mp_rgb565(0x3DC27Au) : mp_rgb565(0xEC9F4Bu);
    const uint16_t brace_dk = on_goal ? mp_rgb565(0x145E38u) : mp_rgb565(0x47230Au);
    const uint16_t brace_in = on_goal ? mp_rgb565(0x217F4Eu) : mp_rgb565(0x703A14u);

    /* Subtle outer emerald-gold aura when seated on target */
    if (on_goal) {
        mp_gfx_fill_round_rect_a(fb, x - 2, y - 2, sz + 4, sz + 4, 9,
                                 mp_rgb565(0x63DC90u), 85u);
    }

    /* Ground cast shadow + heavy outer timber frame + amber-oak inner face */
    mp_gfx_fill_round_rect_a(fb, x + 2, y + 3, sz, sz - 1, 7, mp_rgb565(0x0D0906u), 190u);
    mp_gfx_fill_round_rect(fb, x, y, sz, sz - 2, 7, rim);
    mp_gfx_fill_round_rect(fb, x + 3, y + 3, sz - 6, sz - 8, 5, body);

    /* Warm horizontal timber slat highlight + seam */
    mp_gfx_fill_rect(fb, x + 5, y + 4, sz - 10, (sz - 12) / 2, plank_hi);
    mp_gfx_hline(fb, x + 4, y + sz / 2 - 1, sz - 8, brace_dk, 95u);

    /* Bold dark-brown X timber cross-braces (matching sokoban-crate.png) */
    const float x0 = (float)(x + 6);
    const float y0 = (float)(y + 6);
    const float x1 = (float)(x + sz - 7);
    const float y1 = (float)(y + sz - 9);
    mp_gfx_line(fb, x0, y0, x1, y1, 5.2f, brace_dk, 245u);
    mp_gfx_line(fb, x1, y0, x0, y1, 5.2f, brace_dk, 245u);
    mp_gfx_line(fb, x0 + 0.5f, y0 + 0.5f, x1 - 0.5f, y1 - 0.5f, 2.2f, brace_in, 235u);
    mp_gfx_line(fb, x1 - 0.5f, y0 + 0.5f, x0 + 0.5f, y1 - 0.5f, 2.2f, brace_in, 235u);

    /* Crisp inner wood frame outline + sunlit top specular */
    mp_gfx_stroke_round_rect(fb, x + 3, y + 3, sz - 6, sz - 8, 5, 1, brace_dk, 170u);
    mp_gfx_hline(fb, x + 6, y + 1, sz - 12, on_goal ? mp_rgb565(0xFFF3B8u) : mp_rgb565(0xF5B971u), 125u);

    /* 4 iron/brass corner rivets */
    const uint16_t rivet = on_goal ? mp_rgb565(0xFFF0A6u) : mp_rgb565(0x2E1707u);
    mp_gfx_fill_circle(fb, (float)(x + 6), (float)(y + 6), 1.9f, rivet, 245u);
    mp_gfx_fill_circle(fb, (float)(x + sz - 7), (float)(y + 6), 1.9f, rivet, 245u);
    mp_gfx_fill_circle(fb, (float)(x + 6), (float)(y + sz - 9), 1.9f, rivet, 245u);
    mp_gfx_fill_circle(fb, (float)(x + sz - 7), (float)(y + sz - 9), 1.9f, rivet, 245u);

    if (on_goal) {
        /* Glowing emerald-gold locked centerpiece diamond */
        const float cx = (float)px + (float)cs * 0.5f;
        const float cy = (float)py + (float)cs * 0.5f - 1.0f;
        mp_gfx_fill_tri(fb, cx, cy - 8.0f, cx - 8.0f, cy, cx + 8.0f, cy, mp_rgb565(0xFFE484u), 255u);
        mp_gfx_fill_tri(fb, cx, cy + 8.0f, cx - 8.0f, cy, cx + 8.0f, cy, mp_rgb565(0xE09C1Fu), 255u);
        mp_gfx_fill_circle(fb, cx, cy, 2.4f, MP_C_WHITE, 235u);
    } else if (deadlocked) {
        /* Pulsing crimson deadlock outline + warning badge */
        const uint8_t da = (uint8_t)(190 + (int)(pulse * 65.0f));
        mp_gfx_stroke_round_rect(fb, px + 1, py + 1, cs - 2, cs - 2, 8, 3, mp_rgb565(0xF04438u), da);
        mp_gfx_fill_circle(fb, (float)(px + cs - 10), (float)(py + 10), 6.5f, mp_rgb565(0xE8362Du), 255u);
        mp_gfx_vline(fb, px + cs - 10, py + 6, 5, MP_C_WHITE, 255u);
        mp_gfx_pixel(fb, px + cs - 10, py + 13, MP_C_WHITE, 255u);
    }
}

static void pz_soko_draw_worker(mp_canvas_t *fb, int px, int py, int cs,
                                pg_direction_t facing, bool pushing)
{
    const float cx = (float)px + (float)cs * 0.5f;
    const float cy = (float)py + (float)cs * 0.5f;
    const float fx = (facing == PG_DIR_RIGHT) ? 1.0f : ((facing == PG_DIR_LEFT) ? -1.0f : 0.0f);
    const float fy = (facing == PG_DIR_DOWN)  ? 1.0f : ((facing == PG_DIR_UP)   ? -1.0f : 0.0f);
    const float pxv = -fy;
    const float pyv = fx;

    const uint16_t ink     = mp_rgb565(0x14161Bu);
    const uint16_t jacket  = mp_rgb565(0x2F6096u);
    const uint16_t jack_hi = mp_rgb565(0x477DB8u);
    const uint16_t glove   = mp_rgb565(0xF8D8A6u);
    const uint16_t hat_col = mp_rgb565(0xFF6A1Au);
    const uint16_t brim    = mp_rgb565(0xFFF1C2u);

    /* Soft ground shadow */
    mp_gfx_fill_circle(fb, cx + 1.0f, cy + 3.5f, 17.5f, mp_rgb565(0x0D0A08u), 155u);

    /* Work gloves reaching eagerly forward when pushing or resting cleanly at sides */
    const float reach = pushing ? 17.5f : 11.5f;
    const float spread = pushing ? 8.5f : 13.5f;
    const float gx1 = cx + fx * reach + pxv * spread;
    const float gy1 = cy + fy * reach + pyv * spread;
    const float gx2 = cx + fx * reach - pxv * spread;
    const float gy2 = cy + fy * reach - pyv * spread;
    mp_gfx_fill_circle(fb, gx1, gy1, 5.4f, ink, 235u);
    mp_gfx_fill_circle(fb, gx2, gy2, 5.4f, ink, 235u);
    mp_gfx_fill_circle(fb, gx1, gy1, 4.1f, glove, 255u);
    mp_gfx_fill_circle(fb, gx2, gy2, 4.1f, glove, 255u);

    /* Cobalt-blue engineer jacket shoulders */
    const float sx1 = cx + pxv * 8.0f - fx * 2.0f;
    const float sy1 = cy + pyv * 8.0f - fy * 2.0f;
    const float sx2 = cx - pxv * 8.0f - fx * 2.0f;
    const float sy2 = cy - pyv * 8.0f - fy * 2.0f;
    mp_gfx_fill_circle(fb, sx1, sy1, 9.2f, ink, 240u);
    mp_gfx_fill_circle(fb, sx2, sy2, 9.2f, ink, 240u);
    mp_gfx_fill_circle(fb, sx1, sy1, 7.6f, jacket, 255u);
    mp_gfx_fill_circle(fb, sx2, sy2, 7.6f, jacket, 255u);
    mp_gfx_fill_circle(fb, sx1 - 1.0f, sy1 - 1.5f, 3.2f, jack_hi, 170u);
    mp_gfx_fill_circle(fb, sx2 - 1.0f, sy2 - 1.5f, 3.2f, jack_hi, 170u);

    /* Directional hard-hat visor brim projecting forward under dome */
    mp_gfx_fill_circle(fb, cx + fx * 7.2f, cy + fy * 7.2f, 7.8f, ink, 245u);
    mp_gfx_fill_circle(fb, cx + fx * 7.2f, cy + fy * 7.2f, 6.4f, brim, 255u);

    /* Safety-orange hard-hat dome slightly shifted back so directional bill reads instantly */
    const float hx = cx - fx * 1.4f;
    const float hy = cy - fy * 1.4f;
    mp_gfx_fill_circle(fb, hx, hy, 11.8f, ink, 255u);
    mp_gfx_fill_circle(fb, hx, hy, 10.2f, hat_col, 255u);
    /* Hard-hat center ridge + glossy crown specular */
    mp_gfx_line(fb, hx - fx * 6.5f, hy - fy * 6.5f, hx + fx * 6.5f, hy + fy * 6.5f,
                3.0f, mp_rgb565(0xFF974Du), 245u);
    mp_gfx_fill_circle(fb, hx - 2.6f, hy - 2.8f, 2.4f, MP_C_WHITE, 190u);

    /* Adorable bright expressive goggles/eyes on front of helmet facing travel direction */
    const float ex1 = cx + fx * 5.8f + pxv * 3.8f;
    const float ey1 = cy + fy * 5.8f + pyv * 3.8f;
    const float ex2 = cx + fx * 5.8f - pxv * 3.8f;
    const float ey2 = cy + fy * 5.8f - pyv * 3.8f;
    mp_gfx_fill_circle(fb, ex1, ey1, 2.7f, MP_C_WHITE, 255u);
    mp_gfx_fill_circle(fb, ex2, ey2, 2.7f, MP_C_WHITE, 255u);
    mp_gfx_fill_circle(fb, ex1 + fx * 0.7f, ey1 + fy * 0.7f, 1.4f, ink, 255u);
    mp_gfx_fill_circle(fb, ex2 + fx * 0.7f, ey2 + fy * 0.7f, 1.4f, ink, 255u);
}

static bool pz_soko_do_move(mp_ctx_t *ctx, puzzles_state_t *st, pg_direction_t dir, bool haptic_on_fail)
{
    if (st->soko.phase != PG_PHASE_PLAYING) return false;
    if (pg_sokoban_move(&st->soko, dir)) {
        st->soko_step_ms = 140u;
        if (st->soko.phase == PG_PHASE_RESULT) {
            st->result_guard_ms = 450u;
            if (st->soko.level_index < PG_SOKOBAN_LEVEL_COUNT) {
                s_cleared_mask |= (uint16_t)(1u << st->soko.level_index);
                pz_save_progress(ctx, st);
            }
            mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_SUCCESS);
            if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
        } else if (st->soko.pushing) {
            bool dl = pg_sokoban_deadlocked_boxes(&st->soko) > 0u;
            mp_audio_sfx(ctx ? ctx->audio : NULL, dl ? MP_SFX_ERROR : MP_SFX_CLICK);
            if (ctx && ctx->haptic) ctx->haptic(ctx, dl ? MP_HAPTIC_HEAVY : MP_HAPTIC_CLICK);
        } else {
            mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_TAP);
            if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        }
        return true;
    }
    if (haptic_on_fail && ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_SOFT);
    return false;
}

static void pz_render_sokoban(mp_canvas_t *fb, const puzzles_state_t *st, bool en)
{
    const pg_sokoban_state_t *m = &st->soko;
    const uint8_t deadlocked_n = (m->phase == PG_PHASE_PLAYING) ? pg_sokoban_deadlocked_boxes(m) : 0u;
    const float pulse = 0.5f + 0.5f * mp_sinf(st->anim_t * 6.5f);

    /* 1. Warm Dark-Slate Warehouse Backdrop + Single Compact Top Row (ZERO extra sub-bar!) */
    mp_canvas_clear(fb, mp_rgb565(0x14171Au));
    pz_draw_top_base(fb, false);

    /* Header combines: <  推箱子  L1/8 · 步数 0  [撤回] [重来] */
    pz_draw_text_vcenter(fb, MP_FONT_BODY, 50, PZ_TOP_CY, 76, MP_ALIGN_LEFT,
                         en ? "Soko" : "推箱子", mp_rgb565(0xF5EFE4u), 255u);

    char stat_s[64];
    if (deadlocked_n > 0u) {
        snprintf(stat_s, sizeof(stat_s),
                 en ? "STUCK L%u/8" : "死锁! L%u/8",
                 (unsigned)m->level_index + 1u);
    } else {
        snprintf(stat_s, sizeof(stat_s),
                 en ? "L%u/8 · %u" : "L%u/8 · 步数 %u",
                 (unsigned)m->level_index + 1u, (unsigned)m->moves);
    }
    pz_draw_text_vcenter(fb, MP_FONT_SM, 128, PZ_TOP_CY, 198, MP_ALIGN_LEFT,
                         stat_s,
                         deadlocked_n ? mp_rgb565(0xFF6B63u) : mp_rgb565(0xC9BFA9u), 255u);

    const bool can_undo = (m->history_count > 0u);
    const uint16_t undo_bg  = deadlocked_n ? mp_rgb565(0xB8322Cu)
                                           : (can_undo ? mp_rgb565(0x364147u) : mp_rgb565(0x1F2429u));
    const uint16_t undo_lip = deadlocked_n ? mp_rgb565(0x781C18u)
                                           : (can_undo ? mp_rgb565(0x20272Bu) : mp_rgb565(0x14181Cu));
    const uint16_t undo_fg  = (deadlocked_n || can_undo) ? mp_rgb565(0xF5EFE4u) : mp_rgb565(0x636C74u);
    pz_draw_header_btn(fb, PZ_UNDO_X, PZ_UNDO_W, en ? "UNDO" : "撤回", undo_bg, undo_lip, undo_fg);
    pz_draw_header_btn(fb, PZ_RST_X, PZ_RST_W, en ? "NEW" : "重来",
                       mp_rgb565(0x2B3238u), mp_rgb565(0x191E22u), mp_rgb565(0xEAE3D6u));

    /* 2. Full-Scale 350x350 Warehouse Board (x=65, y=68, 7x7 cells at 50x50px) */
    mp_gfx_fill_round_rect(fb, PZ_SOKO_BX - 6, PZ_SOKO_BY - 6,
                           PZ_SOKO_BSZ + 12, PZ_SOKO_BSZ + 12, 12, mp_rgb565(0x1B2125u));
    mp_gfx_stroke_round_rect(fb, PZ_SOKO_BX - 6, PZ_SOKO_BY - 6,
                             PZ_SOKO_BSZ + 12, PZ_SOKO_BSZ + 12, 12, 2,
                             deadlocked_n ? mp_rgb565(0xE0463Cu) : mp_rgb565(0x415254u), 240u);

    for (uint8_t gy = 0u; gy < PG_SOKOBAN_SIZE; ++gy) {
        for (uint8_t gx = 0u; gx < PG_SOKOBAN_SIZE; ++gx) {
            const uint8_t idx = soko_xy(gx, gy);
            const int px = PZ_SOKO_BX + (int)gx * PZ_SOKO_CELL;
            const int py = PZ_SOKO_BY + (int)gy * PZ_SOKO_CELL;
            if (m->walls[idx]) {
                pz_soko_draw_wall(fb, px, py, PZ_SOKO_CELL, gx, gy);
            } else {
                const bool w_up = (gy > 0u) && m->walls[soko_xy(gx, (uint8_t)(gy - 1u))];
                const bool w_lt = (gx > 0u) && m->walls[soko_xy((uint8_t)(gx - 1u), gy)];
                pz_soko_draw_floor(fb, px, py, PZ_SOKO_CELL, gx, gy, w_up, w_lt);
                if (m->goals[idx]) {
                    pz_soko_draw_goal(fb, px, py, PZ_SOKO_CELL, pulse);
                }
            }
            if (soko_box_at(m, idx) != UINT8_MAX) {
                const bool on_g = m->goals[idx];
                const bool dl = !on_g && pg_sokoban_cell_deadlocked(m, idx);
                pz_soko_draw_crate(fb, px, py, PZ_SOKO_CELL, on_g, dl, pulse);
            }
            if (m->player == idx) {
                pz_soko_draw_worker(fb, px, py, PZ_SOKO_CELL, m->facing, m->pushing);
            }
        }
    }

    /* 3. Level Clear Overlay */
    if (m->phase == PG_PHASE_RESULT) {
        const bool last = (m->level_index + 1u >= PG_SOKOBAN_LEVEL_COUNT);
        mp_gfx_fill_rect_a(fb, 0, 53, 480, PZ_TAB_Y - 53, mp_rgb565(0x0A0E0Cu), 165u);
        mp_gfx_fill_round_rect(fb, 94, 166, 296, 166, 20, mp_rgb565(0x0A0D0Cu));
        mp_gfx_fill_round_rect(fb, 90, 162, 296, 166, 20, mp_rgb565(0x16211Bu));
        mp_gfx_stroke_round_rect(fb, 90, 162, 296, 166, 20, 2, mp_rgb565(0x68C287u), 245u);
        pz_draw_text_vcenter(fb, MP_FONT_LG, 90, 198, 296, MP_ALIGN_CENTER,
                             last ? (en ? "ALL 8 CLEAR!" : "全部 8 关通关！")
                                  : (en ? "LEVEL CLEAR!" : "本关通关！"),
                             mp_rgb565(0x78D99Au), 255u);
        char info[64];
        snprintf(info, sizeof(info),
                 en ? "%u MOVES · %u PUSHES" : "步数 %u · 推箱 %u",
                 (unsigned)m->moves, (unsigned)m->pushes);
        pz_draw_text_vcenter(fb, MP_FONT_SM, 90, 236, 296, MP_ALIGN_CENTER,
                             info, mp_rgb565(0xC9D6CEu), 255u);
        mp_ui_pill_btn(fb, 108, 268, 120, 42, en ? "RETRY" : "重玩",
                       mp_rgb565(0x313C37u), MP_C_WHITE);
        mp_ui_pill_btn(fb, 240, 268, 128, 42,
                       last ? (en ? "LV 1" : "回第1关") : (en ? "NEXT" : "下一关"),
                       mp_rgb565(0x68C287u), mp_rgb565(0x0E1A13u));
    }

    pz_draw_bottom_tabs(fb, en, st->tab, false);
}

/* ============================================================================
 * 6. Tab 2 — Memory Match Spacious Card Table & 8 Bold Geometric Emblems
 * ========================================================================== */

static uint16_t pz_mem_pair_color(uint8_t pair)
{
    static const uint32_t k_rgb[8] = {
        0xE6A100u, /* 0 Star    - Golden Amber */
        0xF25C05u, /* 1 Bolt    - Safety Orange */
        0x2E7DF6u, /* 2 Diamond - Cobalt Blue */
        0x7E4FD6u, /* 3 Moon    - Deep Violet */
        0xDE3544u, /* 4 Heart   - Crimson Coral */
        0xD9820Bu, /* 5 Sun     - Solar Ochre */
        0x219B58u, /* 6 Leaf    - Emerald Green */
        0xC82E7Eu, /* 7 Crown   - Royal Magenta */
    };
    return mp_rgb565(k_rgb[pair & 7u]);
}

static void pz_mem_draw_emblem(mp_canvas_t *fb, float cx, float cy, float r, uint8_t pair, uint16_t card_bg)
{
    const uint16_t col = pz_mem_pair_color(pair);
    const uint16_t hi  = mp_rgb565(0xFFF6D6u);

    switch (pair & 7u) {
    case 0u: {
        /* 5-Point Star */
        for (int i = 0; i < 5; ++i) {
            float a0 = -1.5707963f + (float)i * 1.2566371f;
            float a1 = a0 + 0.6283185f;
            float a2 = a0 - 0.6283185f;
            float ox = cx + mp_cosf(a0) * r;
            float oy = cy + mp_sinf(a0) * r;
            float ix1 = cx + mp_cosf(a1) * (r * 0.42f);
            float iy1 = cy + mp_sinf(a1) * (r * 0.42f);
            float ix2 = cx + mp_cosf(a2) * (r * 0.42f);
            float iy2 = cy + mp_sinf(a2) * (r * 0.42f);
            mp_gfx_fill_tri(fb, cx, cy, ox, oy, ix1, iy1, col, 255u);
            mp_gfx_fill_tri(fb, cx, cy, ox, oy, ix2, iy2, col, 255u);
        }
        mp_gfx_fill_circle(fb, cx, cy, r * 0.24f, hi, 220u);
        break;
    }
    case 1u: {
        /* Lightning Bolt */
        mp_gfx_fill_tri(fb, cx + r * 0.16f, cy - r * 0.98f,
                        cx - r * 0.62f, cy + r * 0.10f,
                        cx + r * 0.12f, cy + r * 0.10f, col, 255u);
        mp_gfx_fill_tri(fb, cx - r * 0.12f, cy - r * 0.10f,
                        cx + r * 0.62f, cy - r * 0.10f,
                        cx - r * 0.16f, cy + r * 0.98f, col, 255u);
        mp_gfx_line(fb, cx + r * 0.04f, cy - r * 0.56f, cx - r * 0.22f, cy, 2.0f, hi, 210u);
        break;
    }
    case 2u: {
        /* Faceted Diamond */
        mp_gfx_fill_tri(fb, cx, cy - r * 0.96f, cx - r * 0.80f, cy, cx + r * 0.80f, cy, col, 255u);
        mp_gfx_fill_tri(fb, cx, cy + r * 0.96f, cx - r * 0.80f, cy, cx + r * 0.80f, cy,
                        mp_rgb565(0x1A59C4u), 255u);
        mp_gfx_fill_tri(fb, cx, cy - r * 0.62f, cx - r * 0.36f, cy, cx + r * 0.36f, cy,
                        mp_rgb565(0x7AB6FFu), 235u);
        break;
    }
    case 3u: {
        /* Crescent Moon + Sparkle */
        mp_gfx_fill_circle(fb, cx - r * 0.10f, cy, r * 0.82f, col, 255u);
        mp_gfx_fill_circle(fb, cx + r * 0.36f, cy - r * 0.18f, r * 0.68f, card_bg, 255u);
        mp_gfx_fill_circle(fb, cx + r * 0.44f, cy - r * 0.42f, r * 0.16f, col, 240u);
        break;
    }
    case 4u: {
        /* Bold Heart */
        pz_draw_heart(fb, cx, cy, r * 0.88f, col, 255u);
        mp_gfx_fill_circle(fb, cx - r * 0.32f, cy - r * 0.26f, r * 0.16f, hi, 200u);
        break;
    }
    case 5u: {
        /* Radiating Sun */
        for (int i = 0; i < 8; ++i) {
            float a = (float)i * 0.7853982f;
            float ca = mp_cosf(a);
            float sa = mp_sinf(a);
            mp_gfx_line(fb, cx + ca * (r * 0.56f), cy + sa * (r * 0.56f),
                        cx + ca * (r * 0.96f), cy + sa * (r * 0.96f), 2.8f, col, 255u);
        }
        mp_gfx_fill_circle(fb, cx, cy, r * 0.48f, col, 255u);
        mp_gfx_fill_circle(fb, cx, cy, r * 0.26f, mp_rgb565(0xFFD659u), 255u);
        break;
    }
    case 6u: {
        /* Botanical Leaf with crisp stem & midrib vein */
        mp_gfx_line(fb, cx - r * 0.86f, cy + r * 0.86f, cx - r * 0.42f, cy + r * 0.42f,
                    3.2f, mp_rgb565(0x165E35u), 255u);
        mp_gfx_fill_tri(fb, cx + r * 0.80f, cy - r * 0.80f,
                        cx - r * 0.72f, cy - r * 0.08f,
                        cx + r * 0.08f, cy + r * 0.72f, col, 255u);
        mp_gfx_fill_tri(fb, cx - r * 0.68f, cy + r * 0.68f,
                        cx - r * 0.72f, cy - r * 0.08f,
                        cx + r * 0.08f, cy + r * 0.72f, mp_rgb565(0x197542u), 255u);
        mp_gfx_fill_circle(fb, cx - r * 0.12f, cy + r * 0.12f, r * 0.50f, col, 255u);
        mp_gfx_line(fb, cx - r * 0.56f, cy + r * 0.56f, cx + r * 0.54f, cy - r * 0.54f,
                    2.2f, hi, 230u);
        break;
    }
    default: {
        /* 3-Peak Royal Crown */
        float base_y = cy + r * 0.58f;
        float top_y  = cy - r * 0.48f;
        mp_gfx_fill_round_rect(fb, (int)(cx - r * 0.78f), (int)(cy + r * 0.24f),
                               (int)(r * 1.56f), (int)(r * 0.42f), 4, col);
        mp_gfx_fill_tri(fb, cx - r * 0.76f, base_y - r * 0.22f,
                        cx - r * 0.76f, top_y,
                        cx - r * 0.18f, cy + r * 0.28f, col, 255u);
        mp_gfx_fill_tri(fb, cx - r * 0.42f, cy + r * 0.30f,
                        cx, cy - r * 0.72f,
                        cx + r * 0.42f, cy + r * 0.30f, col, 255u);
        mp_gfx_fill_tri(fb, cx + r * 0.76f, base_y - r * 0.22f,
                        cx + r * 0.76f, top_y,
                        cx + r * 0.18f, cy + r * 0.28f, col, 255u);
        mp_gfx_fill_circle(fb, cx - r * 0.74f, top_y - 2.0f, 3.0f, mp_rgb565(0xF6D265u), 255u);
        mp_gfx_fill_circle(fb, cx, cy - r * 0.74f, 3.4f, mp_rgb565(0xF6D265u), 255u);
        mp_gfx_fill_circle(fb, cx + r * 0.74f, top_y - 2.0f, 3.0f, mp_rgb565(0xF6D265u), 255u);
        break;
    }
    }
}

static void pz_mem_layout(const pg_memory_state_t *m, int *out_x0, int *out_y0,
                          int *out_cw, int *out_ch, int *out_gap)
{
    int cw, ch, gap;
    if (m->cols == 3u && m->rows == 2u) {
        cw = 114; ch = 148; gap = 16;
    } else if (m->rows == 3u) {
        cw = 88; ch = 104; gap = 12;
    } else {
        cw = 86; ch = 82; gap = 10;
    }
    int tot_w = (int)m->cols * cw + ((int)m->cols - 1) * gap;
    int tot_h = (int)m->rows * ch + ((int)m->rows - 1) * gap;
    *out_x0 = (480 - tot_w) / 2;
    *out_y0 = 64 + (360 - tot_h) / 2;
    *out_cw = cw;
    *out_ch = ch;
    *out_gap = gap;
}

static void pz_render_memory(mp_canvas_t *fb, const puzzles_state_t *st, bool en)
{
    const pg_memory_state_t *m = &st->mem;
    const bool preview = pg_memory_is_preview(m);

    /* 1. Deep Midnight-Slate Backdrop + Single Compact Top Row (ZERO extra pill bar!) */
    mp_canvas_clear(fb, mp_rgb565(0x12141Au));
    pz_draw_top_base(fb, false);

    pz_draw_text_vcenter(fb, MP_FONT_BODY, 50, PZ_TOP_CY, 56, MP_ALIGN_LEFT,
                         en ? "Flip" : "翻牌", mp_rgb565(0xF5F0E6u), 255u);

    char lv_buf[64];
    snprintf(lv_buf, sizeof(lv_buf), "L%u/6 · %u/%u",
             (unsigned)m->level_index + 1u, (unsigned)m->pairs, (unsigned)m->pair_count);
    pz_draw_text_vcenter(fb, MP_FONT_SM, 108, PZ_TOP_CY, 126, MP_ALIGN_LEFT,
                         lv_buf, mp_rgb565(0xBFC6D4u), 255u);

    /* Clean top hearts or slim golden peek countdown (NO bordered pills!) */
    if (preview) {
        uint32_t sec = (m->preview_remaining_ms + 999u) / 1000u;
        char ps[48];
        snprintf(ps, sizeof(ps), en ? "PEEK %us" : "记忆 %us", (unsigned)sec);
        pz_draw_text_vcenter(fb, MP_FONT_SM, 240, 24, 144, MP_ALIGN_RIGHT,
                             ps, mp_rgb565(0xF6D265u), 255u);
        const int bar_w = 128;
        const int bar_x = 384 - bar_w;
        mp_gfx_fill_round_rect(fb, bar_x, 38, bar_w, 4, 2, mp_rgb565(0x2B2820u));
        int fill_w = (m->preview_total_ms > 0u)
                         ? mp_clampi((int)((m->preview_remaining_ms * (uint32_t)bar_w) / m->preview_total_ms), 0, bar_w)
                         : 0;
        if (fill_w > 2) {
            mp_gfx_fill_round_rect(fb, bar_x, 38, fill_w, 4, 2, mp_rgb565(0xF2BF4Au));
        }
    } else {
        int lives_rem = (m->mistake_limit > m->mistakes)
                            ? (int)(m->mistake_limit - m->mistakes)
                            : 0;
        int lim = (int)m->mistake_limit;
        int pitch = (lim > 5) ? 18 : 21;
        int hx_end = 378;
        for (int i = 0; i < lim; ++i) {
            float hx = (float)(hx_end - (lim - 1 - i) * pitch);
            bool alive = (i < lives_rem);
            pz_draw_heart(fb, hx, (float)PZ_TOP_CY, 6.4f,
                          alive ? mp_rgb565(0xF04438u) : mp_rgb565(0x363A46u),
                          alive ? 255u : 185u);
        }
    }

    pz_draw_header_btn(fb, PZ_RST_X, PZ_RST_W, en ? "NEW" : "重来",
                       mp_rgb565(0x252934u), mp_rgb565(0x161922u), mp_rgb565(0xEAE6DDu));

    /* 2. Spacious Vibrant Memory Cards Filling y=64..424 */
    int x0, y0, cw, ch, gap;
    pz_mem_layout(m, &x0, &y0, &cw, &ch, &gap);
    const uint16_t cream     = mp_rgb565(0xF7F1E5u);
    const uint16_t cream_mat = mp_rgb565(0xDCEADFu);
    const uint16_t navy      = mp_rgb565(0x192746u);
    const uint16_t navy_dark = mp_rgb565(0x101A30u);
    const uint16_t gold      = mp_rgb565(0xE0B046u);

    for (uint8_t i = 0u; i < m->card_count && i < PG_MEMORY_MAX_CARDS; ++i) {
        const int col = (int)(i % m->cols);
        const int row = (int)(i / m->cols);
        const int cx = x0 + col * (cw + gap);
        const int cy = y0 + row * (ch + gap);
        const pg_memory_card_status_t cst = m->cards[i].status;
        const bool face_up = (cst == PG_MEMORY_UP || cst == PG_MEMORY_MATCHED || cst == PG_MEMORY_PREVIEW);
        const bool mismatch = m->mismatch_pending && m->selected_count == 2u &&
                              (m->selected[0] == i || m->selected[1] == i);

        /* Soft card drop shadow */
        mp_gfx_fill_round_rect(fb, cx + 1, cy + 3, cw, ch - 1, 14, mp_rgb565(0x07080Cu));

        if (face_up) {
            const bool matched = (cst == PG_MEMORY_MATCHED);
            const uint16_t bg = matched ? cream_mat : cream;
            const uint16_t edge = mismatch ? mp_rgb565(0xF04438u)
                                           : (matched ? MP_C_OK
                                                      : (cst == PG_MEMORY_PREVIEW ? gold : mp_rgb565(0x5292F5u)));
            mp_gfx_fill_round_rect(fb, cx, cy, cw, ch - 2, 14, bg);
            mp_gfx_stroke_round_rect(fb, cx, cy, cw, ch - 2, 14, mismatch ? 3 : 2, edge, 255u);
            const int min_d = (cw < ch) ? cw : ch;
            const float er = (float)(min_d * 34) / 100.0f;
            pz_mem_draw_emblem(fb, (float)cx + (float)cw * 0.5f,
                               (float)cy + (float)(ch - 2) * 0.5f,
                               er, m->cards[i].pair, bg);
            if (matched) {
                const float bx = (float)(cx + cw - 13);
                const float by = (float)(cy + ch - 15);
                mp_gfx_fill_circle(fb, bx, by, 8.0f, MP_C_OK, 255u);
                mp_gfx_line(fb, bx - 3.4f, by + 0.2f, bx - 0.8f, by + 3.0f, 1.9f, MP_C_WHITE, 255u);
                mp_gfx_line(fb, bx - 0.8f, by + 3.0f, bx + 3.8f, by - 2.8f, 1.9f, MP_C_WHITE, 255u);
            }
        } else {
            /* Rich tactile moon-card navy-and-gold back (matching pg_memory_view.c) */
            mp_gfx_fill_round_rect(fb, cx, cy, cw, ch - 2, 14, navy_dark);
            mp_gfx_stroke_round_rect(fb, cx, cy, cw, ch - 2, 14, 2, gold, 225u);
            mp_gfx_fill_round_rect(fb, cx + 6, cy + 6, cw - 12, ch - 14, 9, navy);
            mp_gfx_stroke_round_rect(fb, cx + 6, cy + 6, cw - 12, ch - 14, 9, 1,
                                     mp_rgb565(0x40547Au), 210u);
            const float mx = (float)cx + (float)cw * 0.5f;
            const float my = (float)cy + (float)(ch - 2) * 0.5f;
            const float mr = (cw > 96) ? 18.0f : 14.0f;
            mp_gfx_fill_circle(fb, mx - 2.0f, my, mr, gold, 235u);
            mp_gfx_fill_circle(fb, mx + mr * 0.38f, my - mr * 0.22f, mr * 0.86f, navy, 255u);
            mp_gfx_fill_circle(fb, mx + mr * 0.45f, my - mr * 0.42f, 2.4f, gold, 240u);
            mp_gfx_fill_circle(fb, mx - mr * 0.95f, my - mr * 0.95f, 1.8f, gold, 180u);
            mp_gfx_fill_circle(fb, mx + mr * 0.95f, my + mr * 0.95f, 1.8f, gold, 180u);
        }
    }

    /* 3. Level Result Modal */
    if (m->phase == PG_PHASE_RESULT) {
        const bool ok = (m->outcome == PG_OUTCOME_MATCHED);
        const bool last = ok && (m->level_index + 1u >= PG_MEMORY_LEVEL_COUNT);
        mp_gfx_fill_rect_a(fb, 0, 53, 480, PZ_TAB_Y - 53, mp_rgb565(0x090B10u), 165u);
        mp_gfx_fill_round_rect(fb, 92, 166, 304, 168, 20, mp_rgb565(0x07080Cu));
        mp_gfx_fill_round_rect(fb, 88, 162, 304, 168, 20, mp_rgb565(0x161A26u));
        mp_gfx_stroke_round_rect(fb, 88, 162, 304, 168, 20, 2,
                                 ok ? MP_C_OK : mp_rgb565(0xF04438u), 245u);
        const char *res_title = !ok ? (en ? "OUT OF HEARTS" : "心数耗尽")
                                    : (last ? (en ? "ALL 6 CLEAR!" : "六关全通！")
                                            : (en ? "LEVEL CLEAR!" : "配对成功！"));
        pz_draw_text_vcenter(fb, MP_FONT_LG, 88, 198, 304, MP_ALIGN_CENTER,
                             res_title, ok ? MP_C_OK : mp_rgb565(0xFF6B63u), 255u);
        char info[80];
        uint32_t sec = m->elapsed_ms / 1000u;
        snprintf(info, sizeof(info),
                 en ? "%u PAIRS · %u MOVES · %02u:%02u" : "%u 对 · %u 步 · %02u:%02u",
                 (unsigned)m->pairs, (unsigned)m->moves, (unsigned)(sec / 60u), (unsigned)(sec % 60u));
        pz_draw_text_vcenter(fb, MP_FONT_SM, 88, 236, 304, MP_ALIGN_CENTER,
                             info, mp_rgb565(0xC6CCD9u), 255u);
        if (ok && !last) {
            mp_ui_pill_btn(fb, 108, 268, 120, 44, en ? "RETRY" : "重玩",
                           mp_rgb565(0x323746u), MP_C_WHITE);
            mp_ui_pill_btn(fb, 240, 268, 132, 44, en ? "NEXT" : "下一关",
                           MP_C_OK, mp_rgb565(0x0D1A12u));
        } else {
            mp_ui_pill_btn(fb, 146, 268, 188, 44,
                           ok ? (en ? "PLAY AGAIN" : "从第1关开始") : (en ? "TRY AGAIN" : "重试本关"),
                           mp_rgb565(0xE889A3u), mp_rgb565(0x1E0D14u));
        }
    }

    pz_draw_bottom_tabs(fb, en, st->tab, false);
}

/* ============================================================================
 * 7. Tab 3 — Color Stroop Ivory Specimen Card & 2x2 Tactile Color Blocks
 * ========================================================================== */

/* High-contrast vivid ink colors tuned for warm ivory #F4ECE0 specimen card */
static uint16_t pz_stroop_ink(pg_color_name_t c)
{
    switch (c) {
    case PG_COLOR_RED:    return mp_rgb565(0xD9322Bu);
    case PG_COLOR_BLUE:   return mp_rgb565(0x1D6AE5u);
    case PG_COLOR_GREEN:  return mp_rgb565(0x1A9E52u);
    case PG_COLOR_YELLOW: return mp_rgb565(0xE09A04u);
    default:              return mp_rgb565(0x3D3229u);
    }
}

/* Tactile button block fill colors on #121316 dark slate */
static uint16_t pz_stroop_btn_rgb(pg_color_name_t c)
{
    switch (c) {
    case PG_COLOR_RED:    return mp_rgb565(0xE5453Bu);
    case PG_COLOR_BLUE:   return mp_rgb565(0x2D7CF0u);
    case PG_COLOR_GREEN:  return mp_rgb565(0x26B362u);
    case PG_COLOR_YELLOW: return mp_rgb565(0xF2BE22u);
    default:              return MP_C_WHITE;
    }
}

static uint16_t pz_stroop_btn_lip(pg_color_name_t c)
{
    switch (c) {
    case PG_COLOR_RED:    return mp_rgb565(0x9C221Bu);
    case PG_COLOR_BLUE:   return mp_rgb565(0x184C9Eu);
    case PG_COLOR_GREEN:  return mp_rgb565(0x156E3Au);
    case PG_COLOR_YELLOW: return mp_rgb565(0xA87B06u);
    default:              return MP_C_GRAY5;
    }
}

static const char *pz_stroop_label(pg_color_name_t c, bool en)
{
    static const char *const k_zh[4] = {"红", "蓝", "绿", "黄"};
    static const char *const k_en[4] = {"RED", "BLUE", "GREEN", "YELLOW"};
    if (c >= PG_COLOR_COUNT) return "?";
    return en ? k_en[c] : k_zh[c];
}

static void pz_render_color(mp_canvas_t *fb, const puzzles_state_t *st, bool en)
{
    const pg_color_state_t *m = &st->color;

    /* 1. Dark Slate Backdrop (#121316) + Single Compact Top Row */
    mp_canvas_clear(fb, mp_rgb565(0x121316u));
    pz_draw_top_base(fb, false);

    pz_draw_text_vcenter(fb, MP_FONT_BODY, 50, PZ_TOP_CY, 56, MP_ALIGN_LEFT,
                         en ? "Ink" : "辨色", mp_rgb565(0xF5F0E6u), 255u);

    char sc_s[20], hdr_s[64];
    pz_format_score(sc_s, sizeof(sc_s), m->score);
    if (m->combo >= 2u) {
        snprintf(hdr_s, sizeof(hdr_s), en ? "SC %s · ×%u" : "得分 %s · ×%u",
                 sc_s, (unsigned)m->combo);
        pz_draw_text_vcenter(fb, MP_FONT_SM, 108, PZ_TOP_CY, 206, MP_ALIGN_LEFT,
                             hdr_s, mp_rgb565(0xF6C948u), 255u);
    } else {
        snprintf(hdr_s, sizeof(hdr_s), en ? "SC %s" : "得分 %s", sc_s);
        pz_draw_text_vcenter(fb, MP_FONT_SM, 108, PZ_TOP_CY, 206, MP_ALIGN_LEFT,
                             hdr_s, mp_rgb565(0xC2C5CEu), 255u);
    }

    /* 3 crisp life hearts right-aligned before Reset */
    for (uint8_t i = 0u; i < 3u; ++i) {
        const float hx = 330.0f + (float)i * 22.0f;
        const bool alive = (i < m->lives);
        pz_draw_heart(fb, hx, (float)PZ_TOP_CY, 6.6f,
                      alive ? mp_rgb565(0xF04438u) : mp_rgb565(0x363840u),
                      alive ? 255u : 180u);
    }

    pz_draw_header_btn(fb, PZ_RST_X, PZ_RST_W, en ? "NEW" : "重来",
                       mp_rgb565(0x25272Eu), mp_rgb565(0x16181Du), mp_rgb565(0xEAE6DDu));

    /* 2. Ultra-Slim 15-Round Progress Track (y=59..63, flush x=42..438) */
    const uint8_t cur_r = (m->last_answer.valid && m->round > 0u) ? (uint8_t)(m->round - 1u) : m->round;
    for (uint8_t i = 0u; i < PG_COLOR_ROUND_COUNT; ++i) {
        const int sw = 22;
        const int sx = 42 + ((int)i * (396 - sw)) / (PG_COLOR_ROUND_COUNT - 1);
        uint16_t scol = mp_rgb565(0x2B2D34u);
        if (m->round_hist[i] == 1u) scol = mp_rgb565(0x4DC778u);
        else if (m->round_hist[i] == 2u) scol = mp_rgb565(0xE84840u);
        else if (i == cur_r && m->phase == PG_PHASE_PLAYING) scol = mp_rgb565(0xF4ECE0u);
        mp_gfx_fill_round_rect(fb, sx, 59, sw, 4, 2, scol);
    }

    if (m->phase == PG_PHASE_RESULT) {
        /* Warm Ivory Specimen Result Card on #121316 Dark Slate */
        const bool win = (m->outcome == PG_OUTCOME_CLEAR);
        const uint16_t ivory = mp_rgb565(0xF4ECE0u);
        const uint16_t ink   = mp_rgb565(0x2D241Eu);
        const uint16_t taupe = mp_rgb565(0x74685Du);

        mp_gfx_fill_round_rect(fb, 45, 77, 396, 342, 20, mp_rgb565(0x060709u));
        mp_gfx_fill_round_rect(fb, 42, 74, 396, 342, 20, ivory);
        mp_gfx_stroke_round_rect(fb, 42, 74, 396, 342, 20, 2,
                                 win ? mp_rgb565(0x4DC778u) : mp_rgb565(0xE5453Bu), 240u);

        pz_draw_text_vcenter(fb, MP_FONT_LG, 42, 108, 396, MP_ALIGN_CENTER,
                             win ? (en ? "STROOP COMPLETE!" : "15 轮挑战完成！")
                                 : (en ? "OUT OF LIVES" : "生命耗尽"),
                             win ? mp_rgb565(0x1B8F4Cu) : mp_rgb565(0xD1332Cu), 255u);

        pz_draw_text_vcenter(fb, MP_FONT_DISP_48, 42, 166, 396, MP_ALIGN_CENTER,
                             sc_s, ink, 255u);

        char bs_s[64], bs_num[20];
        pz_format_score(bs_num, sizeof(bs_num), st->best_color);
        snprintf(bs_s, sizeof(bs_s), en ? "BEST %s" : "最佳得分 %s", bs_num);
        pz_draw_text_vcenter(fb, MP_FONT_SM, 42, 208, 396, MP_ALIGN_CENTER,
                             bs_s, mp_rgb565(0xC2780Au), 255u);

        uint32_t acc = (m->round > 0u) ? ((uint32_t)m->correct_count * 100u + m->round / 2u) / m->round : 0u;
        const char *k_hdr[3] = {
            en ? "ACCURACY" : "准确率",
            en ? "STREAK"   : "最高连击",
            en ? "ROUNDS"   : "完成题数",
        };
        char k_val[3][24];
        snprintf(k_val[0], sizeof(k_val[0]), "%u%%", (unsigned)acc);
        snprintf(k_val[1], sizeof(k_val[1]), "×%u", (unsigned)m->best_combo);
        snprintf(k_val[2], sizeof(k_val[2]), "%u/%u", (unsigned)m->round, (unsigned)PG_COLOR_ROUND_COUNT);

        for (int i = 0; i < 3; ++i) {
            int bx = 58 + i * 124;
            mp_gfx_fill_round_rect(fb, bx, 232, 114, 72, 12, mp_rgb565(0xE8DECBu));
            pz_draw_text_vcenter(fb, MP_FONT_SM, bx, 250, 114, MP_ALIGN_CENTER,
                                 k_hdr[i], taupe, 255u);
            pz_draw_text_vcenter(fb, MP_TYPE_LABEL, bx, 282, 114, MP_ALIGN_CENTER,
                                 k_val[i], (i == 0) ? mp_rgb565(0x1B8F4Cu) : ink, 255u);
        }

        mp_gfx_fill_round_rect(fb, 128, 336, 224, 52, 14, mp_rgb565(0x2D241Eu));
        mp_gfx_fill_round_rect(fb, 128, 332, 224, 52, 14, mp_rgb565(0xA991E8u));
        pz_draw_text_vcenter(fb, MP_FONT_BODY, 128, 358, 224, MP_ALIGN_CENTER,
                             en ? "PLAY AGAIN" : "再来一局", mp_rgb565(0x1A1328u), 255u);

        pz_draw_bottom_tabs(fb, en, st->tab, false);
        return;
    }

    /* 3. Bold Crisp Full-Canvas Warm Ivory Specimen Card (#F4ECE0 on #121316) */
    const uint16_t ivory = mp_rgb565(0xF4ECE0u);
    const uint16_t tick  = mp_rgb565(0xC5B8A5u);
    const uint16_t taupe = mp_rgb565(0x786B5Eu);
    uint16_t card_rim = mp_rgb565(0xD6C9B6u);
    if (m->last_answer.valid) {
        card_rim = m->last_answer.correct ? mp_rgb565(0x36BA6Bu) : mp_rgb565(0xE5453Bu);
    }

    mp_gfx_fill_round_rect(fb, 45, 78, 396, 186, 20, mp_rgb565(0x060709u));
    mp_gfx_fill_round_rect(fb, 42, 74, 396, 186, 20, ivory);
    mp_gfx_stroke_round_rect(fb, 42, 74, 396, 186, 20, m->last_answer.valid ? 3 : 2, card_rim, 255u);

    /* Crisp print-specimen corner registration marks */
    mp_gfx_hline(fb, 54, 86, 12, tick, 220u);
    mp_gfx_vline(fb, 54, 86, 12, tick, 220u);
    mp_gfx_hline(fb, 414, 86, 12, tick, 220u);
    mp_gfx_vline(fb, 425, 86, 12, tick, 220u);
    mp_gfx_hline(fb, 54, 247, 12, tick, 220u);
    mp_gfx_vline(fb, 54, 236, 12, tick, 220u);
    mp_gfx_hline(fb, 414, 247, 12, tick, 220u);
    mp_gfx_vline(fb, 425, 236, 12, tick, 220u);

    /* Quiet editorial prompt (NO bordered pill!) */
    pz_draw_text_vcenter(fb, MP_FONT_SM, 60, 96, 360, MP_ALIGN_CENTER,
                         en ? "PICK INK COLOR" : "选字体颜色", taupe, 255u);

    /* Giant conflicting-ink specimen word centered in ivory card */
    const pg_color_question_t q = m->last_answer.valid ? m->last_answer.question : m->current;
    const uint16_t ink_col = pz_stroop_ink(q.ink);
    const char *word_str = pz_stroop_label(q.word, en);
    if (en) {
        if (q.ink == PG_COLOR_YELLOW) {
            pz_draw_text_vcenter(fb, MP_FONT_DISP_48, 56, 168, 368, MP_ALIGN_CENTER,
                                 word_str, mp_rgb565(0x8C5D00u), 130u);
        }
        pz_draw_text_vcenter(fb, MP_FONT_DISP_48, 56, 166, 368, MP_ALIGN_CENTER,
                             word_str, ink_col, 255u);
    } else {
        /* 2.6x bilinear scaled MP_FONT_LG (~76px tall) giant specimen Chinese glyph */
        uint16_t sh_col = (q.ink == PG_COLOR_YELLOW) ? mp_rgb565(0x8C5D00u) : mp_rgb565(0xD6C9B6u);
        pz_draw_scaled_glyph_center(fb, MP_FONT_LG, 241, 168, 2.6f, word_str, sh_col,
                                    (q.ink == PG_COLOR_YELLOW) ? 135u : 150u);
        pz_draw_scaled_glyph_center(fb, MP_FONT_LG, 240, 165, 2.6f, word_str, ink_col, 255u);
    }

    /* Specimen footer caption / feedback */
    char fbuf[64];
    uint16_t fcol = taupe;
    if (m->last_answer.valid) {
        if (m->last_answer.correct) {
            if (m->combo >= 2u) {
                snprintf(fbuf, sizeof(fbuf),
                         en ? "NICE! +%u · STREAK ×%u" : "答对 +%u · 连击 ×%u",
                         (unsigned)m->last_answer.points, (unsigned)m->combo);
            } else {
                snprintf(fbuf, sizeof(fbuf), en ? "CORRECT! +%u" : "答对 +%u",
                         (unsigned)m->last_answer.points);
            }
            fcol = mp_rgb565(0x1B8F4Cu);
        } else {
            snprintf(fbuf, sizeof(fbuf), en ? "INK WAS %s" : "正确答案：%s色",
                     pz_stroop_label(m->last_answer.question.ink, en));
            fcol = mp_rgb565(0xD1332Cu);
        }
    } else {
        uint8_t disp_r = (m->round < PG_COLOR_ROUND_COUNT) ? (uint8_t)(m->round + 1u) : PG_COLOR_ROUND_COUNT;
        snprintf(fbuf, sizeof(fbuf),
                 en ? "ROUND %u/15 · IGNORE THE WORD" : "第 %u/15 题 · 忽略字义看颜色",
                 (unsigned)disp_r);
    }
    pz_draw_text_vcenter(fb, MP_FONT_SM, 56, 236, 368, MP_ALIGN_CENTER, fbuf, fcol, 255u);

    /* 4. Crisp 2x2 Tactile Color Blocks (y=276..420) */
    const int btn_x[2] = {PZ_CLR_BX0, PZ_CLR_BX1};
    const int btn_y[2] = {PZ_CLR_BY0, PZ_CLR_BY1};

    for (uint8_t idx = 0u; idx < PG_COLOR_COUNT; ++idx) {
        const pg_color_name_t cn = (pg_color_name_t)idx;
        const int bx = btn_x[idx & 1u];
        const int by = btn_y[idx >> 1u];
        const uint16_t fill = pz_stroop_btn_rgb(cn);
        const uint16_t lip  = pz_stroop_btn_lip(cn);
        const uint16_t txt  = (cn == PG_COLOR_YELLOW) ? mp_rgb565(0x261D06u) : MP_C_WHITE;

        /* Tactile 4px keycap lip + main vibrant face + subtle specular edge */
        mp_gfx_fill_round_rect(fb, bx, by + 4, PZ_CLR_BW, PZ_CLR_BH - 4, 14, lip);
        mp_gfx_fill_round_rect(fb, bx, by, PZ_CLR_BW, PZ_CLR_BH - 4, 14, fill);
        mp_gfx_hline(fb, bx + 16, by + 2, PZ_CLR_BW - 32, MP_C_WHITE, 105u);

        if (m->last_answer.valid) {
            if (cn == m->last_answer.question.ink) {
                mp_gfx_stroke_round_rect(fb, bx - 2, by - 2, PZ_CLR_BW + 4, PZ_CLR_BH + 2,
                                         16, 3, MP_C_WHITE, 255u);
            } else if (cn == m->last_answer.answer && !m->last_answer.correct) {
                mp_gfx_fill_round_rect_a(fb, bx, by, PZ_CLR_BW, PZ_CLR_BH - 4, 14, MP_C_BG, 145u);
                mp_gfx_stroke_round_rect(fb, bx, by, PZ_CLR_BW, PZ_CLR_BH - 4, 14, 2,
                                         mp_rgb565(0xFF6B63u), 240u);
            }
        }

        pz_draw_text_vcenter(fb, MP_FONT_LG, bx, by + (PZ_CLR_BH - 4) / 2, PZ_CLR_BW,
                             MP_ALIGN_CENTER, pz_stroop_label(cn, en), txt, 255u);
    }

    pz_draw_bottom_tabs(fb, en, st->tab, false);
}

/* ============================================================================
 * 8. Unified Lifecycle: Enter, Tick, Input & Render
 * ========================================================================== */

static void pz_color_advance_and_check(mp_ctx_t *ctx, puzzles_state_t *st)
{
    pg_color_advance(&st->color);
    if (st->color.phase == PG_PHASE_RESULT) {
        st->result_guard_ms = 450u;
        pz_save_progress(ctx, st);
    }
}

static void pz_reset_active_tab(mp_ctx_t *ctx, puzzles_state_t *st)
{
    st->result_guard_ms = 0u;
    if (st->tab == 0u) {
        pg_2048_init_live(&st->g2048, pz_make_seed(ctx, 0x2048u));
        st->g2048_can_undo = false;
        st->pop_ms = 0u;
        st->spawn_ms = 180u;
        st->hint_ms = 0u;
    } else if (st->tab == 1u) {
        pg_sokoban_init_live(&st->soko, st->soko.level_index);
    } else if (st->tab == 2u) {
        pg_memory_init_live(&st->mem, pz_make_seed(ctx, 0x4D454Du), st->mem.level_index);
    } else {
        pg_color_init_live(&st->color, pz_make_seed(ctx, 0xC010Au));
    }
}

static void pz_enter(mp_ctx_t *ctx, void *state, uint8_t tab)
{
    puzzles_state_t *st = (puzzles_state_t *)state;
    if (!st) return;
    memset(st, 0, sizeof(*st));

    if (ctx && ctx->store) {
        if (ctx->store->cipher_daily_date > s_best_2048) {
            s_best_2048 = ctx->store->cipher_daily_date;
        }
        if ((uint32_t)ctx->store->best_react_vis_ms > s_best_color) {
            s_best_color = (uint32_t)ctx->store->best_react_vis_ms;
        }
        s_cleared_mask |= ctx->store->pointwork_cleared_mask;
    }

    uint8_t init_t = (tab < 4u) ? tab : ((ctx && ctx->initial_tab < 4u) ? ctx->initial_tab : 0u);
    st->tab = init_t;
    st->best_2048 = s_best_2048;
    st->best_color = s_best_color;

    /* Populate ALL 4 games immediately in PLAYING state (zero empty Ready wall!) */
    pg_2048_init_live(&st->g2048, pz_make_seed(ctx, 0x2048u));
    pg_sokoban_init_live(&st->soko, (s_soko_level < PG_SOKOBAN_LEVEL_COUNT) ? s_soko_level : 0u);
    pg_memory_init_live(&st->mem, pz_make_seed(ctx, 0x4D454Du),
                        (s_mem_level < PG_MEMORY_LEVEL_COUNT) ? s_mem_level : 0u);
    pg_color_init_live(&st->color, pz_make_seed(ctx, 0xC010Au));
}

static void pz_handle_swipe(mp_ctx_t *ctx, puzzles_state_t *st, pg_direction_t dir)
{
    if (st->tab == 0u) {
        pz_2048_do_move(ctx, st, dir);
    } else if (st->tab == 1u) {
        (void)pz_soko_do_move(ctx, st, dir, true);
    }
}

static bool pz_2048_undo(mp_ctx_t *ctx, puzzles_state_t *st)
{
    if (!st || !st->g2048_can_undo) return false;
    st->g2048 = st->g2048_undo;
    st->g2048_can_undo = false;
    st->result_guard_ms = 0u;
    st->pop_ms = 0u;
    st->spawn_ms = 0u;
    mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_SWITCH);
    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
    return true;
}

static void pz_handle_boot(mp_ctx_t *ctx, puzzles_state_t *st);

static void pz_tick(mp_ctx_t *ctx, void *state, uint32_t dt_ms)
{
    puzzles_state_t *st = (puzzles_state_t *)state;
    if (!st || dt_ms == 0u) return;
    if (dt_ms > 50u) dt_ms = 50u;

    st->anim_t += (float)dt_ms * 0.001f;
    if (st->anim_t > 6283.0f) st->anim_t -= 6283.0f;

    if (st->result_guard_ms > 0u) {
        st->result_guard_ms = (dt_ms >= st->result_guard_ms) ? 0u : (uint16_t)(st->result_guard_ms - dt_ms);
    }
    if (st->ia_chord_cd_ms > 0u) {
        st->ia_chord_cd_ms = (dt_ms >= st->ia_chord_cd_ms) ? 0u : (uint16_t)(st->ia_chord_cd_ms - dt_ms);
    }
    if (st->pop_ms > 0u) st->pop_ms = (dt_ms >= st->pop_ms) ? 0u : (uint16_t)(st->pop_ms - dt_ms);
    if (st->spawn_ms > 0u) st->spawn_ms = (dt_ms >= st->spawn_ms) ? 0u : (uint16_t)(st->spawn_ms - dt_ms);
    if (st->hint_ms > 0u) st->hint_ms = (dt_ms >= st->hint_ms) ? 0u : (uint16_t)(st->hint_ms - dt_ms);
    if (st->soko_step_ms > 0u) st->soko_step_ms = (dt_ms >= st->soko_step_ms) ? 0u : (uint16_t)(st->soko_step_ms - dt_ms);
    if (st->mem_match_fx_ms > 0u) st->mem_match_fx_ms = (dt_ms >= st->mem_match_fx_ms) ? 0u : (uint16_t)(st->mem_match_fx_ms - dt_ms);

    /* Interaction subboard L+R simultaneous press: Undo (2048/Sokoban) or Confirm/Restart on result */
    const mp_sensors_t *sen = ctx ? ctx->sensors : NULL;
    if (sen && sen->interact_ready) {
        if (sen->interact_key_l && sen->interact_key_r) {
            if (!st->ia_chord_latched && st->ia_chord_cd_ms == 0u) {
                st->ia_chord_latched = true;
                st->ia_chord_cd_ms = 320u;
                if (st->tab == 0u) {
                    if (st->g2048.phase == PG_PHASE_RESULT) pz_handle_boot(ctx, st);
                    else if (!pz_2048_undo(ctx, st) && ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_SOFT);
                } else if (st->tab == 1u) {
                    if (st->soko.phase == PG_PHASE_RESULT) pz_handle_boot(ctx, st);
                    else if (pg_sokoban_undo(&st->soko)) {
                        mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_SWITCH);
                        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                    } else if (ctx && ctx->haptic) {
                        ctx->haptic(ctx, MP_HAPTIC_SOFT);
                    }
                } else {
                    pz_handle_boot(ctx, st);
                }
            }
        } else {
            st->ia_chord_latched = false;
        }
    } else {
        st->ia_chord_latched = false;
    }

    /* Optional Joystick 4-way edge navigation for 2048 & Sokoban */
    if (sen && sen->joystick_ready && (st->tab == 0u || st->tab == 1u)) {
        if (abs((int)sen->joy_x) <= 25 && abs((int)sen->joy_y) <= 25) {
            st->joy_latched_x = 0;
            st->joy_latched_y = 0;
        } else if (st->joy_latched_x == 0 && st->joy_latched_y == 0) {
            int jx = (sen->joy_x >= 45) ? 1 : ((sen->joy_x <= -45) ? -1 : 0);
            int jy = (sen->joy_y >= 45) ? 1 : ((sen->joy_y <= -45) ? -1 : 0);
            if (jx != 0 || jy != 0) {
                if (abs((int)sen->joy_x) >= abs((int)sen->joy_y) && jx != 0) {
                    st->joy_latched_x = (int8_t)jx;
                    pz_handle_swipe(ctx, st, (jx < 0) ? PG_DIR_LEFT : PG_DIR_RIGHT);
                } else if (jy != 0) {
                    st->joy_latched_y = (int8_t)jy;
                    pz_handle_swipe(ctx, st, (jy < 0) ? PG_DIR_UP : PG_DIR_DOWN);
                }
            }
        }
    }

    /* Only advance timers for active tab so inactive games stay cleanly paused */
    if (st->tab == 2u) {
        pg_memory_tick(&st->mem, dt_ms);
    } else if (st->tab == 3u && st->color.last_answer.valid) {
        if (dt_ms >= st->color.feedback_ms) {
            pz_color_advance_and_check(ctx, st);
        } else {
            st->color.feedback_ms -= dt_ms;
        }
    }
}

static void pz_handle_boot(mp_ctx_t *ctx, puzzles_state_t *st)
{
    if (st->tab == 0u) {
        if (st->g2048.phase == PG_PHASE_RESULT) {
            if (st->result_guard_ms > 0u) return;
            if (st->g2048.outcome == PG_OUTCOME_REACHED) {
                pg_2048_continue(&st->g2048);
                mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_CLICK);
            } else {
                pz_reset_active_tab(ctx, st);
                mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_SWITCH);
            }
            if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
            return;
        }
        pg_direction_t best_dir = PG_DIR_LEFT;
        if (pg_2048_find_best_move(&st->g2048, &best_dir)) {
            st->hint_dir = best_dir;
            st->hint_ms = 1200u;
            pz_2048_do_move(ctx, st, best_dir);
        }
    } else if (st->tab == 1u) {
        if (st->soko.phase == PG_PHASE_RESULT) {
            if (st->result_guard_ms > 0u) return;
            uint8_t nxt = (uint8_t)((st->soko.level_index + 1u) % PG_SOKOBAN_LEVEL_COUNT);
            s_soko_level = nxt;
            pg_sokoban_init_live(&st->soko, nxt);
            mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_SWITCH);
            if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
        } else if (pg_sokoban_undo(&st->soko)) {
            mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_SWITCH);
            if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        } else {
            if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_SOFT);
        }
    } else if (st->tab == 2u) {
        if (st->mem.phase == PG_PHASE_RESULT) {
            if (st->result_guard_ms > 0u) return;
            uint8_t nxt = (st->mem.outcome == PG_OUTCOME_MATCHED)
                              ? (uint8_t)((st->mem.level_index + 1u) % PG_MEMORY_LEVEL_COUNT)
                              : st->mem.level_index;
            s_mem_level = nxt;
            pg_memory_init_live(&st->mem, pz_make_seed(ctx, 0x4D454Du), nxt);
            mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_SWITCH);
            if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
        } else if (pg_memory_is_preview(&st->mem)) {
            pg_memory_end_preview(&st->mem);
            mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_TAP);
            if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        }
    } else {
        if (st->color.phase == PG_PHASE_RESULT) {
            if (st->result_guard_ms > 0u) return;
            pg_color_init_live(&st->color, pz_make_seed(ctx, 0xC010Au));
            mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_SWITCH);
            if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
        } else if (st->color.last_answer.valid) {
            pz_color_advance_and_check(ctx, st);
            if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        }
    }
}

static void pz_input(mp_ctx_t *ctx, void *state, const mp_input_evt_t *ev)
{
    puzzles_state_t *st = (puzzles_state_t *)state;
    if (!st || !ev) return;

    if (ev->type == MP_INP_BOOT_CLICK) {
        pz_handle_boot(ctx, st);
        return;
    }

    if (ev->type == MP_INP_INTERACT_LEFT || ev->type == MP_INP_INTERACT_RIGHT) {
        const mp_sensors_t *sen = ctx ? ctx->sensors : NULL;
        /* If both L & R are pressed simultaneously, defer cleanly to L+R chord (Undo/Restart) in pz_tick */
        if (sen && sen->interact_ready && sen->interact_key_l && sen->interact_key_r) {
            return;
        }
        bool right = (ev->type == MP_INP_INTERACT_RIGHT);
        if (st->tab == 0u) {
            if (st->g2048.phase == PG_PHASE_RESULT) pz_handle_boot(ctx, st);
            else pz_2048_do_move(ctx, st, right ? PG_DIR_RIGHT : PG_DIR_LEFT);
        } else if (st->tab == 1u) {
            if (st->soko.phase == PG_PHASE_RESULT) pz_handle_boot(ctx, st);
            else (void)pz_soko_do_move(ctx, st, right ? PG_DIR_RIGHT : PG_DIR_LEFT, true);
        } else if (st->tab == 2u) {
            if (st->mem.phase == PG_PHASE_RESULT || pg_memory_is_preview(&st->mem)) {
                pz_handle_boot(ctx, st);
            }
        } else {
            if (st->color.phase == PG_PHASE_RESULT || st->color.last_answer.valid) {
                pz_handle_boot(ctx, st);
            }
        }
        return;
    }

    /* One-handed undo without reaching for the top controls. */
    if (ev->type == MP_INP_LONG_PRESS && ev->y >= 56 && ev->y < PZ_TAB_Y - 2) {
        st->ptr_down = false;
        if (st->tab == 0u && st->g2048.phase != PG_PHASE_RESULT) {
            if (!pz_2048_undo(ctx, st) && ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_SOFT);
        } else if (st->tab == 1u && st->soko.phase != PG_PHASE_RESULT) {
            pz_handle_boot(ctx, st);
        }
        return;
    }

    /* Full swipes from shell (>= 60px) */
    if (ev->type == MP_INP_SWIPE_LEFT)  { pz_handle_swipe(ctx, st, PG_DIR_LEFT);  return; }
    if (ev->type == MP_INP_SWIPE_RIGHT) { pz_handle_swipe(ctx, st, PG_DIR_RIGHT); return; }
    if (ev->type == MP_INP_SWIPE_UP)    { pz_handle_swipe(ctx, st, PG_DIR_UP);    return; }
    if (ev->type == MP_INP_SWIPE_DOWN)  { pz_handle_swipe(ctx, st, PG_DIR_DOWN);  return; }

    /* Short swipes (20..59px) on 2048 & Sokoban playfields for crisp portrait thumb flicks */
    if (ev->type == MP_INP_DOWN) {
        st->ptr_down = true;
        st->ptr_sx = ev->x;
        st->ptr_sy = ev->y;
        return;
    }
    if (ev->type == MP_INP_UP) {
        if (st->ptr_down && (st->tab == 0u || st->tab == 1u) &&
            st->ptr_sy >= 56 && st->ptr_sy < PZ_TAB_Y - 2) {
            int adx = abs((int)ev->dx);
            int ady = abs((int)ev->dy);
            int mag = (adx >= ady) ? adx : ady;
            if (mag >= 20 && mag < MP_GESTURE_SWIPE_MIN) {
                pg_direction_t dir = (adx >= ady)
                                         ? ((ev->dx < 0) ? PG_DIR_LEFT : PG_DIR_RIGHT)
                                         : ((ev->dy < 0) ? PG_DIR_UP : PG_DIR_DOWN);
                pz_handle_swipe(ctx, st, dir);
            }
        }
        st->ptr_down = false;
        return;
    }

    /* Treat both TAP and rapid DOUBLE_TAP uniformly so fast taps never drop */
    if (ev->type != MP_INP_TAP && ev->type != MP_INP_DOUBLE_TAP) return;

    /* 1. Shared Compact Top Row Back/Reset & Bottom Tab Line */
    if (pz_hit_back(ev->x, ev->y)) {
        st->ptr_down = false;
        if (ctx && ctx->pause_app) ctx->pause_app(ctx);
        else if (ctx && ctx->go_home) ctx->go_home(ctx);
        return;
    }
    if (pz_hit_reset(ev->x, ev->y)) {
        pz_reset_active_tab(ctx, st);
        mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_SWITCH);
        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
        return;
    }
    int nt = mp_compact_tab_at(ev->x, ev->y, 4);
    if (nt >= 0) {
        if (st->tab != (uint8_t)nt) {
            st->tab = (uint8_t)nt;
            st->ptr_down = false;
            st->result_guard_ms = 0u;
            mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_SWITCH);
            if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        }
        return;
    }

    /* 2. Tab 0 — 2048 taps */
    if (st->tab == 0u) {
        if (st->g2048.phase == PG_PHASE_RESULT) {
            if (st->result_guard_ms > 0u) return;
            if (st->g2048.outcome == PG_OUTCOME_REACHED) {
                if (mp_ui_hit_rect(ev->x, ev->y, 104, 258, 130, 58)) {
                    pg_2048_continue(&st->g2048);
                    mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_CLICK);
                    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
                    return;
                }
                if (mp_ui_hit_rect(ev->x, ev->y, 242, 258, 130, 58)) {
                    pz_reset_active_tab(ctx, st);
                    mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_SWITCH);
                    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
                    return;
                }
            } else if (mp_ui_hit_rect(ev->x, ev->y, 134, 258, 208, 60)) {
                pz_reset_active_tab(ctx, st);
                mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_SWITCH);
                if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
            }
            return;
        }
        /* Tap board edges / outer quadrants to slide in that direction */
        if (ev->y >= 56 && ev->y < PZ_TAB_Y && ev->x >= 16 && ev->x < 464) {
            int dx = (int)ev->x - (PZ_2048_BX + PZ_2048_BSZ / 2);
            int dy = (int)ev->y - (PZ_2048_BY + PZ_2048_BSZ / 2);
            int adx = abs(dx);
            int ady = abs(dy);
            if (adx >= 46 || ady >= 46) {
                pg_direction_t dir = (adx >= ady)
                                         ? ((dx < 0) ? PG_DIR_LEFT : PG_DIR_RIGHT)
                                         : ((dy < 0) ? PG_DIR_UP : PG_DIR_DOWN);
                pz_2048_do_move(ctx, st, dir);
            }
        }
        return;
    }

    /* 3. Tab 1 — Sokoban taps */
    if (st->tab == 1u) {
        /* Header Undo button (x=326..390, y=0..56) */
        if (mp_ui_hit_rect(ev->x, ev->y, PZ_UNDO_X - 6, 0, PZ_UNDO_W + 8, 56)) {
            if (pg_sokoban_undo(&st->soko)) {
                st->result_guard_ms = 0u;
                mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_SWITCH);
                if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            } else {
                if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_SOFT);
            }
            return;
        }
        /* Tap inline L1/8 indicator in top row to cycle through all 8 levels */
        if (mp_ui_hit_rect(ev->x, ev->y, 122, 0, 204, 56)) {
            s_soko_level = (uint8_t)((st->soko.level_index + 1u) % PG_SOKOBAN_LEVEL_COUNT);
            st->result_guard_ms = 0u;
            pg_sokoban_init_live(&st->soko, s_soko_level);
            mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_SWITCH);
            if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            return;
        }
        if (st->soko.phase == PG_PHASE_RESULT) {
            if (st->result_guard_ms > 0u) return;
            if (mp_ui_hit_rect(ev->x, ev->y, 104, 260, 128, 56)) {
                st->result_guard_ms = 0u;
                pg_sokoban_init_live(&st->soko, st->soko.level_index);
                mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_SWITCH);
                if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
            } else if (mp_ui_hit_rect(ev->x, ev->y, 236, 260, 138, 56)) {
                uint8_t nxt = (uint8_t)((st->soko.level_index + 1u) % PG_SOKOBAN_LEVEL_COUNT);
                s_soko_level = nxt;
                st->result_guard_ms = 0u;
                pg_sokoban_init_live(&st->soko, nxt);
                mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_SWITCH);
                if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
            }
            return;
        }
        /* Tap-toward-player movement on 7x7 warehouse grid */
        if (ev->x >= PZ_SOKO_BX - 14 && ev->x < PZ_SOKO_BX + PZ_SOKO_BSZ + 14 &&
            ev->y >= PZ_SOKO_BY - 10 && ev->y < PZ_SOKO_BY + PZ_SOKO_BSZ + 14) {
            const int pcx = PZ_SOKO_BX + (int)soko_x(st->soko.player) * PZ_SOKO_CELL + PZ_SOKO_CELL / 2;
            const int pcy = PZ_SOKO_BY + (int)soko_y(st->soko.player) * PZ_SOKO_CELL + PZ_SOKO_CELL / 2;
            const int dx = (int)ev->x - pcx;
            const int dy = (int)ev->y - pcy;
            const int adx = abs(dx);
            const int ady = abs(dy);
            if (adx < 16 && ady < 16) return;

            pg_direction_t primary = (adx >= ady)
                                         ? ((dx < 0) ? PG_DIR_LEFT : PG_DIR_RIGHT)
                                         : ((dy < 0) ? PG_DIR_UP : PG_DIR_DOWN);
            bool has_sec = (((adx >= ady) ? ady : adx) >= 20);
            if (pz_soko_do_move(ctx, st, primary, !has_sec)) return;
            if (has_sec) {
                pg_direction_t secondary = (adx >= ady)
                                               ? ((dy < 0) ? PG_DIR_UP : PG_DIR_DOWN)
                                               : ((dx < 0) ? PG_DIR_LEFT : PG_DIR_RIGHT);
                (void)pz_soko_do_move(ctx, st, secondary, true);
            }
        }
        return;
    }

    /* 4. Tab 2 — Memory Match taps */
    if (st->tab == 2u) {
        /* Tap inline L1/6 indicator in header to cycle levels */
        if (mp_ui_hit_rect(ev->x, ev->y, 102, 0, 128, 56)) {
            s_mem_level = (uint8_t)((st->mem.level_index + 1u) % PG_MEMORY_LEVEL_COUNT);
            st->result_guard_ms = 0u;
            pg_memory_init_live(&st->mem, pz_make_seed(ctx, 0x4D454Du), s_mem_level);
            mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_SWITCH);
            if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            return;
        }
        /* Tap peek countdown in header to end preview early */
        if (pg_memory_is_preview(&st->mem) && mp_ui_hit_rect(ev->x, ev->y, 232, 0, 156, 56)) {
            pg_memory_end_preview(&st->mem);
            mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_TAP);
            if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            return;
        }
        if (st->mem.phase == PG_PHASE_RESULT) {
            if (st->result_guard_ms > 0u) return;
            bool ok = (st->mem.outcome == PG_OUTCOME_MATCHED);
            bool last = ok && (st->mem.level_index + 1u >= PG_MEMORY_LEVEL_COUNT);
            if (ok && !last) {
                if (mp_ui_hit_rect(ev->x, ev->y, 104, 260, 128, 58)) {
                    st->result_guard_ms = 0u;
                    pg_memory_init_live(&st->mem, pz_make_seed(ctx, 0x4D454Du), st->mem.level_index);
                    mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_SWITCH);
                    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
                } else if (mp_ui_hit_rect(ev->x, ev->y, 236, 260, 140, 58)) {
                    s_mem_level = (uint8_t)(st->mem.level_index + 1u);
                    st->result_guard_ms = 0u;
                    pg_memory_init_live(&st->mem, pz_make_seed(ctx, 0x4D454Du), s_mem_level);
                    mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_SWITCH);
                    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
                }
            } else if (mp_ui_hit_rect(ev->x, ev->y, 138, 260, 204, 60)) {
                uint8_t nxt = ok ? 0u : st->mem.level_index;
                s_mem_level = nxt;
                st->result_guard_ms = 0u;
                pg_memory_init_live(&st->mem, pz_make_seed(ctx, 0x4D454Du), nxt);
                mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_SWITCH);
                if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
            }
            return;
        }
        /* Hit test spacious card grid */
        int x0, y0, cw, ch, gap;
        pz_mem_layout(&st->mem, &x0, &y0, &cw, &ch, &gap);
        int gx = (int)ev->x - x0;
        int gy = (int)ev->y - y0;
        if (gx >= 0 && gy >= 0) {
            int col = gx / (cw + gap);
            int row = gy / (ch + gap);
            int lx = gx % (cw + gap);
            int ly = gy % (ch + gap);
            if (col < (int)st->mem.cols && row < (int)st->mem.rows && lx < cw && ly < ch) {
                uint8_t idx = (uint8_t)(row * (int)st->mem.cols + col);
                if (pg_memory_is_preview(&st->mem)) {
                    pg_memory_end_preview(&st->mem);
                }
                int res = pg_memory_flip(&st->mem, idx);
                if (res == 1) {
                    mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_CLICK);
                    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                } else if (res == 2) {
                    st->mem_match_fx_ms = 240u;
                    if (st->mem.phase == PG_PHASE_RESULT) {
                        st->result_guard_ms = 450u;
                        if (st->mem.level_index < PG_MEMORY_LEVEL_COUNT) {
                            s_cleared_mask |= (uint16_t)(1u << (8u + st->mem.level_index));
                            pz_save_progress(ctx, st);
                        }
                        mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_SUCCESS);
                        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
                    } else {
                        mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_COIN);
                        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
                    }
                } else if (res == 3) {
                    if (st->mem.phase == PG_PHASE_RESULT) {
                        st->result_guard_ms = 450u;
                    }
                    mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_ERROR);
                    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_HEAVY);
                }
            }
        }
        return;
    }

    /* 5. Tab 3 — Color Stroop taps */
    if (st->color.phase == PG_PHASE_RESULT) {
        if (st->result_guard_ms > 0u) return;
        if (mp_ui_hit_rect(ev->x, ev->y, 122, 326, 236, 64)) {
            st->result_guard_ms = 0u;
            pg_color_init_live(&st->color, pz_make_seed(ctx, 0xC010Au));
            mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_SWITCH);
            if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
        }
        return;
    }
    const int btn_x[2] = {PZ_CLR_BX0, PZ_CLR_BX1};
    const int btn_y[2] = {PZ_CLR_BY0, PZ_CLR_BY1};
    for (uint8_t idx = 0u; idx < PG_COLOR_COUNT; ++idx) {
        if (mp_ui_hit_rect(ev->x, ev->y, btn_x[idx & 1u], btn_y[idx >> 1u], PZ_CLR_BW, PZ_CLR_BH)) {
            if (st->color.last_answer.valid) {
                pz_color_advance_and_check(ctx, st);
                if (st->color.phase != PG_PHASE_PLAYING) return;
            }
            if (pg_color_answer(&st->color, (pg_color_name_t)idx)) {
                if (st->color.score > st->best_color) {
                    st->best_color = st->color.score;
                    s_best_color = st->best_color;
                    pz_save_progress(ctx, st);
                }
                if (st->color.last_answer.correct) {
                    mp_audio_sfx(ctx ? ctx->audio : NULL,
                                 (st->color.combo >= 3u) ? MP_SFX_COIN : MP_SFX_SUCCESS);
                    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                } else {
                    mp_audio_sfx(ctx ? ctx->audio : NULL, MP_SFX_ERROR);
                    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_HEAVY);
                }
            }
            return;
        }
    }
}

static void pz_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb)
{
    const puzzles_state_t *st = (const puzzles_state_t *)state;
    if (!st || !fb) return;
    const bool en = ctx && ctx->lang_en;

    if (st->tab == 0u)      pz_render_2048(fb, st, en);
    else if (st->tab == 1u) pz_render_sokoban(fb, st, en);
    else if (st->tab == 2u) pz_render_memory(fb, st, en);
    else                    pz_render_color(fb, st, en);

    /* Restrained micro L/R hardware key dots in R60-safe left margin (Tab 0 & Tab 1) */
    if ((st->tab == 0u || st->tab == 1u) && ctx && ctx->sensors && ctx->sensors->interact_ready) {
        const bool kl = ctx->sensors->interact_key_l;
        const bool kr = ctx->sensors->interact_key_r;
        const bool light = (st->tab == 0u);
        const uint16_t idle_bg = light ? mp_rgb565(0xE0D4C2u) : mp_rgb565(0x23262Eu);
        const uint16_t idle_fg = light ? mp_rgb565(0x6E5E4Fu) : mp_rgb565(0xA6AEBCu);
        const uint16_t idle_bd = light ? mp_rgb565(0xC2B29Bu) : mp_rgb565(0x3B414Eu);
        mp_gfx_fill_round_rect(fb, 18, 398, 16, 16, 4, kl ? MP_C_ORANGE : idle_bg);
        mp_gfx_stroke_round_rect(fb, 18, 398, 16, 16, 4, 1, kl ? MP_C_WHITE : idle_bd, 210u);
        mp_font_draw_aligned(fb, MP_FONT_SM, 18, 397, 16, MP_ALIGN_CENTER, "L", kl ? MP_C_WHITE : idle_fg, 240u);
        mp_gfx_fill_round_rect(fb, 38, 398, 16, 16, 4, kr ? MP_C_ORANGE : idle_bg);
        mp_gfx_stroke_round_rect(fb, 38, 398, 16, 16, 4, 1, kr ? MP_C_WHITE : idle_bd, 210u);
        mp_font_draw_aligned(fb, MP_FONT_SM, 38, 397, 16, MP_ALIGN_CENTER, "R", kr ? MP_C_WHITE : idle_fg, 240u);
    }
}

static void save_session(void *dst, const void *state)
{
    puzzles_state_t *v = dst;
    memcpy(dst, state, sizeof(puzzles_state_t));
    v->ptr_down = false;
}

static void restore_session(void *state, const void *src)
{
    memcpy(state, src, sizeof(puzzles_state_t));
}

const mp_app_desc_t mp_app_strategy = {
    .id = MP_APP_STRATEGY,
    .slug = "puzzles",
    .name_zh = "益智合集",
    .name_en = "Puzzles",
    .icon = MP_ICO_STRATEGY,
    .page = 5,
    .slot = 2,
    .flags = MP_APP_FLAG_GAME_PAUSE_ON_ALERT | MP_APP_FLAG_NO_EDGE_BACK,
    .save_session = save_session,
    .restore_session = restore_session,
    .state_size = sizeof(puzzles_state_t),
    .on_enter = pz_enter,
    .on_exit = pz_exit,
    .on_input = pz_input,
    .on_tick = pz_tick,
    .on_render = pz_render,
};
