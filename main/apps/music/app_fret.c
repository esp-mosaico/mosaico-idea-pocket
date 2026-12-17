// SPDX-License-Identifier: Apache-2.0
/**
 * Page 4 Slot 4: OCTAVE Luthier Rosewood & Mother-of-Pearl Fretboard (吉他指板).
 *  - Pure #000000 OLED chassis with zero heavy gray pill buttons.
 *  - Inline compact chord telemetry bar with flat steppers (< Root >, < Type >,
 *    Position 1/3) and staggered strum trigger (BOOT strums!).
 *  - Sculpted Indian rosewood fingerboard with bone ivory nut, gleaming nickel-silver
 *    fret wires, mother-of-pearl position inlays (3/5/7/9/12), graduated-gauge
 *    vibrating metallic strings, barre bridges, and 1-2-3-4 fingerings.
 *  - Single-string tap pluck, finger-swipe strum, and realistic staggered strum audio.
 */
#include "mp_apps_decl.h"
#include "mp_compact_ui.h"
#include "mp_audio.h"
#include "mp_dsp.h"
#include "mp_font.h"
#include "mp_icons.h"
#include "mp_music_theory.h"
#include "mp_store.h"
#include "mp_theme.h"
#include "mp_ui.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* ============================================================================
 * Palette & Luthier Fretboard Geometry (Pure #000000 OLED, R60 Safe)
 * ========================================================================== */
#define FR_PI_F            3.14159265f

#define FR_C_BG            MP_C_BG
#define FR_C_RULE          mp_rgb565(0x22252Eu)
#define FR_C_SILVER        mp_rgb565(0xA4ACBAu)
#define FR_C_DIM           mp_rgb565(0x666C7Au)
#define FR_C_MUTED         mp_rgb565(0x4A4F5Cu)
#define FR_C_ORANGE_HI     mp_rgb565(0xFF864Au)
#define FR_C_ORANGE_RIM    mp_rgb565(0xFFCBB0u)
#define FR_C_INK_DARK      mp_rgb565(0x131418u)

/* Luthier Rosewood, Bone Nut, Nickel-Silver Frets, Mother-of-Pearl, Strings */
#define FR_RGB_WOOD_TOP    0x271912u
#define FR_RGB_WOOD_BOT    0x1A100Cu
#define FR_C_WOOD_GRAIN_HI mp_rgb565(0x362319u)
#define FR_C_WOOD_GRAIN_LO mp_rgb565(0x130B08u)
#define FR_C_WOOD_BIND     mp_rgb565(0x5B4333u)
#define FR_C_WOOD_SHADOW   mp_rgb565(0x0D0705u)

#define FR_C_NUT_TOP       mp_rgb565(0xF6F0E2u)
#define FR_C_NUT_BODY      mp_rgb565(0xEFE8D8u)
#define FR_C_NUT_BOT       mp_rgb565(0xA49880u)
#define FR_C_NUT_SLOT      mp_rgb565(0x6E6250u)

#define FR_C_FRET_SPEC     mp_rgb565(0xDCE1E8u)
#define FR_C_FRET_BODY     mp_rgb565(0xA6ACB4u)
#define FR_C_FRET_BOT      mp_rgb565(0x60656Eu)

#define FR_C_PEARL_BASE    mp_rgb565(0xD5D2C9u)
#define FR_C_PEARL_COOL    mp_rgb565(0xE4F0F2u)

#define FR_C_STR_BRONZE    mp_rgb565(0xC69566u)
#define FR_C_STR_BRONZE_HI mp_rgb565(0xF0D4B4u)
#define FR_C_STR_STEEL     mp_rgb565(0xB8C0CCu)
#define FR_C_STR_STEEL_HI  mp_rgb565(0xEEF3F8u)
#define FR_C_STR_NYLON     mp_rgb565(0xDBD6CCu)
#define FR_C_STR_NYLON_HI  mp_rgb565(0xFFFFFFu)

enum {
    /* Inline compact chord bar (y=50..96) */
    BAR_Y          = 50,
    BAR_H          = 46,
    BAR_RULE_Y     = 97,

    /* Sculpted rosewood fretboard (x=46..434, y=106..418) */
    FB_MARK_CY     = 117, /* O / x markers above nut */
    FB_NUT_Y       = 130,
    FB_NUT_H       = 8,
    FB_FRET_Y0     = 138, /* y=138..414 (4 frets x 69px = 276px) */
    FB_FRET_H      = 69,
    FB_BOARD_TOP   = 132,
    FB_BOARD_BOT   = 418,

    /* Guitar 6-string geometry (x=46..434) */
    FB_GTR_BX      = 46,
    FB_GTR_BW      = 388,
    FB_GTR_X0      = 80,
    FB_GTR_STEP    = 64,  /* 80, 144, 208, 272, 336, 400 */

    /* Ukulele 4-string geometry (narrower sculpted neck) */
    FB_UKU_BX      = 86,
    FB_UKU_BW      = 308,
    FB_UKU_X0      = 123,
    FB_UKU_STEP    = 78,  /* 123, 201, 279, 357 */
};

static const char *const k_gtr_open_names[6] = {"E", "A", "D", "G", "B", "e"};
static const char *const k_uku_open_names[4] = {"G", "C", "E", "A"};
static const float k_gtr_gauge[6] = {3.8f, 3.2f, 2.6f, 2.1f, 1.6f, 1.2f};
static const float k_uku_gauge[4] = {2.2f, 2.8f, 2.1f, 1.7f};

typedef struct {
    bool initialized;
    int root_pc;            /* 0..11 */
    int chord_idx;          /* 0..MP_CHORD_COUNT-1 */
    uint8_t voicing_idx;    /* 0..2 (3 selectable neck positions) */
    int last_strum_str;     /* drag-pluck deduplication */
    uint8_t drag_mask;      /* strings plucked during current touch gesture */
    mp_voicing_t voicing;
    uint8_t fingers[6];     /* 0=none/open, 1..4=finger number */
    int8_t barre_fret;      /* >0 if finger 1 forms a multi-string barre */

    /* Live string shimmer/vibration & staggered strum scheduler */
    float str_vib[6];       /* 0..1 amplitude per string */
    float str_phase[6];     /* radians phase per string */
    bool strum_active;
    int8_t strum_dir;       /* +1 low->high, -1 high->low */
    int8_t strum_cursor;
    uint32_t strum_timer_ms;

    /* Control tap feedback */
    uint8_t flash_ctrl;     /* 1=root<, 2=root>, 3=qual<, 4=qual>, 5=pos, 6=strum */
    uint32_t flash_ms;
} fret_state_t;

_Static_assert(sizeof(fret_state_t) <= MP_APP_STATE_ARENA_BYTES,
               "fret_state_t must fit MP_APP_STATE_ARENA_BYTES");

/* ============================================================================
 * Multi-Position Voicing & Textbook 1-2-3-4 Finger Numbering Engine
 * ========================================================================== */
static void compute_voicing_at_min_pos(int root_pc, int chord_idx, bool is_uku,
                                       int min_pos, mp_voicing_t *out)
{
    memset(out, 0, sizeof(*out));
    root_pc = ((root_pc % 12) + 12) % 12;
    const mp_chord_def_t *ch = mp_chord_get(chord_idx);
    uint16_t mask = 0u;
    for (int i = 0; i < (int)ch->count; i++) {
        mask |= (uint16_t)(1u << ((root_pc + (int)ch->intervals[i]) % 12));
    }

    int nstr = is_uku ? 4 : 6;
    out->string_count = (uint8_t)nstr;

    int best_score = -99999;
    int8_t best_frets[6] = {-1, -1, -1, -1, -1, -1};
    int best_base = min_pos > 0 ? min_pos : 1;

    int pos_lo = mp_clampi(min_pos, 1, 11);
    int pos_hi = mp_clampi(pos_lo + 4, pos_lo, 12);

    for (int pos = pos_lo; pos <= pos_hi; pos++) {
        int8_t cand[6] = {-1, -1, -1, -1, -1, -1};
        uint16_t covered = 0u;
        int played = 0;
        int min_nz = 99;
        int max_f = 0;
        bool has_root_bass = false;

        for (int s = 0; s < nstr; s++) {
            int open_pc = mp_string_open_midi(is_uku, s) % 12;
            int best_f = -1;
            int lo = pos;
            int hi = pos + 3;
            for (int f = lo; f <= hi; f++) {
                int pc = (open_pc + f) % 12;
                if ((mask & (uint16_t)(1u << pc)) != 0u) {
                    if (played == 0 && pc == root_pc) { best_f = f; break; }
                    if (best_f < 0) best_f = f;
                }
            }
            if (best_f >= 0) {
                int pc = (open_pc + best_f) % 12;
                if (played == 0 && pc == root_pc) has_root_bass = true;
                cand[s] = (int8_t)best_f;
                covered |= (uint16_t)(1u << pc);
                played++;
                if (best_f < min_nz) min_nz = best_f;
                if (best_f > max_f) max_f = best_f;
            }
        }
        int uniq = 0;
        for (int b = 0; b < 12; b++) {
            if ((covered & (uint16_t)(1u << b)) != 0u) uniq++;
        }
        int score = uniq * 48 + played * 15 + (played >= 3 ? 40 : 0) +
                    (has_root_bass ? 20 : 0) - (pos - pos_lo) * 4;
        if (score > best_score && played >= 3) {
            best_score = score;
            memcpy(best_frets, cand, sizeof(best_frets));
            best_base = (max_f <= 4) ? 1 : min_nz;
        }
    }
    if (best_score <= -99990) {
        mp_chord_voicing(root_pc, chord_idx, is_uku, out);
        return;
    }
    memcpy(out->frets, best_frets, sizeof(out->frets));
    out->base_fret = (uint8_t)mp_clampi(best_base, 1, 12);
}

static void assign_finger_numbers(fret_state_t *st)
{
    memset(st->fingers, 0, sizeof(st->fingers));
    st->barre_fret = 0;

    int n = (int)st->voicing.string_count;
    int fretted_s[6];
    int fretted_f[6];
    int nf = 0;
    int min_f = 99;

    for (int s = 0; s < n; s++) {
        int8_t f = st->voicing.frets[s];
        if (f > 0) {
            fretted_s[nf] = s;
            fretted_f[nf] = (int)f;
            if ((int)f < min_f) min_f = (int)f;
            nf++;
        }
    }
    if (nf == 0) return;

    /* Count notes on lowest fretted fret to detect index barre */
    int min_cnt = 0;
    int min_s_lo = 99, min_s_hi = -1;
    for (int i = 0; i < nf; i++) {
        if (fretted_f[i] == min_f) {
            min_cnt++;
            if (fretted_s[i] < min_s_lo) min_s_lo = fretted_s[i];
            if (fretted_s[i] > min_s_hi) min_s_hi = fretted_s[i];
        }
    }

    /* Sort fretted notes by (fret ascending, string ascending) */
    for (int i = 0; i < nf - 1; i++) {
        for (int j = i + 1; j < nf; j++) {
            if (fretted_f[j] < fretted_f[i] ||
                (fretted_f[j] == fretted_f[i] && fretted_s[j] < fretted_s[i])) {
                int tf = fretted_f[i]; fretted_f[i] = fretted_f[j]; fretted_f[j] = tf;
                int ts = fretted_s[i]; fretted_s[i] = fretted_s[j]; fretted_s[j] = ts;
            }
        }
    }

    bool use_barre = (nf > 4 && min_cnt >= 2) ||
                     (min_cnt >= 2 && (min_s_hi - min_s_lo) >= 2 && nf >= 4);
    if (use_barre) {
        st->barre_fret = (int8_t)min_f;
        uint8_t next_f = 2u;
        for (int i = 0; i < nf; i++) {
            if (fretted_f[i] == min_f) {
                st->fingers[fretted_s[i]] = 1u;
            } else {
                st->fingers[fretted_s[i]] = (next_f <= 4u) ? next_f++ : 4u;
            }
        }
    } else {
        uint8_t next_f = 1u;
        for (int i = 0; i < nf; i++) {
            st->fingers[fretted_s[i]] = (next_f <= 4u) ? next_f++ : 4u;
        }
    }
}

static void rebuild_voicing(mp_ctx_t *ctx, fret_state_t *st)
{
    bool is_uku = (ctx && ctx->store && ctx->store->octave_instr != 0u);
    mp_voicing_t v0;
    mp_chord_voicing(st->root_pc, st->chord_idx, is_uku, &v0);

    if (st->voicing_idx == 0u) {
        st->voicing = v0;
    } else if (st->voicing_idx == 1u) {
        int start = (v0.base_fret <= 2u) ? 3 : ((int)v0.base_fret + 3);
        if (start > 9) start = 2;
        compute_voicing_at_min_pos(st->root_pc, st->chord_idx, is_uku, start, &st->voicing);
        if (memcmp(st->voicing.frets, v0.frets, sizeof(v0.frets)) == 0) {
            int alt = (start + 2 <= 10) ? (start + 2) : 2;
            compute_voicing_at_min_pos(st->root_pc, st->chord_idx, is_uku, alt, &st->voicing);
        }
    } else {
        int start = (v0.base_fret <= 2u) ? 7 : ((int)v0.base_fret + 6);
        if (start > 10) start = 5;
        compute_voicing_at_min_pos(st->root_pc, st->chord_idx, is_uku, start, &st->voicing);
        if (memcmp(st->voicing.frets, v0.frets, sizeof(v0.frets)) == 0) {
            int alt = (start + 2 <= 11) ? (start + 2) : 6;
            compute_voicing_at_min_pos(st->root_pc, st->chord_idx, is_uku, alt, &st->voicing);
        }
    }
    assign_finger_numbers(st);
}

/* ============================================================================
 * Audio Plucking & Realistic Staggered Strum
 * ========================================================================== */
static bool pluck_string(mp_ctx_t *ctx, fret_state_t *st, int s, mp_haptic_t hap, bool do_hap)
{
    if (!ctx || !st || s < 0 || s >= (int)st->voicing.string_count) return false;
    int8_t fret = st->voicing.frets[s];
    if (fret < 0) return false;
    bool uku = (ctx->store && ctx->store->octave_instr != 0u);
    uint16_t a4 = (ctx->store && ctx->store->octave_a4_hz >= 415u && ctx->store->octave_a4_hz <= 446u)
                ? ctx->store->octave_a4_hz : 440u;
    int midi = mp_string_open_midi(uku, s) + (int)fret;
    float hz = mp_dsp_midi_to_hz((float)midi, a4);
    if (ctx->audio) {
        mp_audio_note(ctx->audio, MP_WAVE_PLUCK, hz, 0.0f, 1180u, 0.44f);
    }
    st->str_vib[s] = 1.0f;
    st->str_phase[s] = 0.0f;
    if (do_hap && ctx->haptic) ctx->haptic(ctx, hap);
    return true;
}

static void start_strum(mp_ctx_t *ctx, fret_state_t *st, int8_t dir)
{
    int n = (int)st->voicing.string_count;
    if (n <= 0) return;
    st->strum_dir = (dir < 0) ? -1 : 1;
    int cur = (st->strum_dir > 0) ? 0 : (n - 1);

    /* Immediately pluck first playable string for zero-latency feel & host audio test */
    bool fired = false;
    while (cur >= 0 && cur < n) {
        if (pluck_string(ctx, st, cur, MP_HAPTIC_TICK, true)) {
            cur += st->strum_dir;
            fired = true;
            break;
        }
        cur += st->strum_dir;
    }
    st->strum_cursor = (int8_t)cur;
    st->strum_active = fired && (cur >= 0 && cur < n);
    st->strum_timer_ms = 32u;
}

/* ============================================================================
 * Lifecycle: on_enter, on_tick, on_input
 * ========================================================================== */
static void fr_enter(mp_ctx_t *ctx, void *state, uint8_t tab)
{
    fret_state_t *st = (fret_state_t *)state;
    if (!st) return;
    if (!st->initialized) {
        st->initialized = true;
        st->root_pc = 0;
        st->chord_idx = 0;
        st->voicing_idx = 0u;
    }
    if (ctx && ctx->store && tab <= 1u) {
        ctx->store->octave_instr = tab;
    }
    st->last_strum_str = -1;
    st->drag_mask = 0u;
    st->strum_active = false;
    st->flash_ctrl = 0u;
    st->flash_ms = 0u;
    for (int i = 0; i < 6; i++) {
        st->str_vib[i] = 0.0f;
        st->str_phase[i] = 0.0f;
    }
    rebuild_voicing(ctx, st);
}

static void fr_exit(mp_ctx_t *ctx, void *state)
{
    fret_state_t *st = (fret_state_t *)state;
    if (st) {
        st->strum_active = false;
        st->last_strum_str = -1;
        st->drag_mask = 0u;
    }
    if (ctx && ctx->audio) {
        mp_audio_set_drone(ctx->audio, false, ctx->audio->drone_root_hz, ctx->audio->drone_timbre);
    }
    if (ctx && ctx->haptic_pwm) ctx->haptic_pwm(ctx, 0u);
}

static void fr_tick(mp_ctx_t *ctx, void *state, uint32_t dt_ms)
{
    fret_state_t *st = (fret_state_t *)state;
    if (!st) return;
    float dt_s = mp_clampf((float)dt_ms * 0.001f, 0.0f, 0.05f);

    /* Smooth physical standing-wave string decay */
    for (int s = 0; s < 6; s++) {
        if (st->str_vib[s] > 0.0f) {
            st->str_phase[s] += dt_s * (36.0f + (float)s * 7.5f);
            if (st->str_phase[s] > 62.83185f) st->str_phase[s] -= 62.83185f;
            st->str_vib[s] -= dt_s * 1.75f;
            if (st->str_vib[s] < 0.0f) st->str_vib[s] = 0.0f;
        }
    }

    if (st->flash_ms > 0u) {
        if (dt_ms >= st->flash_ms) {
            st->flash_ms = 0u;
            st->flash_ctrl = 0u;
        } else {
            st->flash_ms -= dt_ms;
        }
    }

    /* Staggered realistic strum progression (~32ms per string) */
    if (st->strum_active) {
        if (dt_ms >= st->strum_timer_ms) {
            int n = (int)st->voicing.string_count;
            int cur = (int)st->strum_cursor;
            while (cur >= 0 && cur < n) {
                bool is_end = (st->strum_dir > 0) ? (cur == n - 1) : (cur == 0);
                if (pluck_string(ctx, st, cur, MP_HAPTIC_SOFT, is_end)) {
                    cur += st->strum_dir;
                    break;
                }
                cur += st->strum_dir;
            }
            st->strum_cursor = (int8_t)cur;
            if (cur < 0 || cur >= n) {
                st->strum_active = false;
            } else {
                st->strum_timer_ms = 32u;
            }
        } else {
            st->strum_timer_ms -= dt_ms;
        }
    }
}

static void fr_switch_instr(mp_ctx_t *ctx, fret_state_t *st, uint8_t instr)
{
    if (!ctx || !ctx->store) return;
    ctx->store->octave_instr = instr ? 1u : 0u;
    st->voicing_idx = 0u;
    st->strum_active = false;
    rebuild_voicing(ctx, st);
    if (ctx->request_save) ctx->request_save(ctx);
    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
}

static void fr_input(mp_ctx_t *ctx, void *state, const mp_input_evt_t *ev)
{
    fret_state_t *st = (fret_state_t *)state;
    if (!ctx || !st || !ev) return;

    if (ev->type == MP_INP_BOOT_CLICK) {
        st->flash_ctrl = 6u;
        st->flash_ms = 220u;
        start_strum(ctx, st, 1);
        return;
    }

    if (ev->type == MP_INP_DOWN) {
        st->drag_mask = 0u;
        st->last_strum_str = -1;
    }
    /* A sweep that missed the strings falls back to a full strum. */
    if ((ev->type == MP_INP_SWIPE_RIGHT || ev->type == MP_INP_SWIPE_LEFT) &&
        ev->y >= 104 && ev->y <= 428) {
        if (!st->drag_mask) {
            bool forward = ev->type == MP_INP_SWIPE_RIGHT;
            if (ctx->store && ctx->store->octave_left_hand) forward = !forward;
            start_strum(ctx, st, forward ? 1 : -1);
        }
        st->drag_mask = 0u;
        return;
    }

    /* Direct string pluck & finger-swipe strum inside fretboard */
    if (ev->type == MP_INP_DOWN || ev->type == MP_INP_MOVE) {
        if (ev->y >= 104 && ev->y <= 424 && ev->x >= 44 && ev->x <= 436) {
            bool uku = (ctx->store && ctx->store->octave_instr != 0u);
            bool lh = (ctx->store && ctx->store->octave_left_hand != 0u);
            int n = (int)st->voicing.string_count;
            int x0 = uku ? FB_UKU_X0 : FB_GTR_X0;
            int step = uku ? FB_UKU_STEP : FB_GTR_STEP;
            int x_min = x0 - step / 2;
            if (ev->x >= x_min && ev->x < x_min + n * step) {
                int vis_i = (ev->x - x_min) / step;
                if (vis_i >= 0 && vis_i < n) {
                    int s = lh ? (n - 1 - vis_i) : vis_i;
                    if (s != st->last_strum_str) {
                        st->strum_active = false;
                        /* Pluck crossed strings even between sparse touch samples. */
                        int prev = st->last_strum_str;
                        if (prev >= 0 && prev < n) {
                            int step_dir = s > prev ? 1 : -1;
                            for (int k = prev + step_dir; k != s; k += step_dir)
                                pluck_string(ctx, st, k, MP_HAPTIC_TICK, false);
                        }
                        st->last_strum_str = s;
                        st->drag_mask |= (uint8_t)(1u << s);
                        if (!pluck_string(ctx, st, s, MP_HAPTIC_TICK, true) &&
                            ev->type == MP_INP_DOWN) {
                            /* Muted string: subtle percussive damp thud instead of silent dead zone */
                            if (ctx->audio) {
                                mp_audio_note(ctx->audio, MP_WAVE_CLICK, 140.0f, 90.0f, 18u, 0.16f);
                            }
                            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_SOFT);
                        }
                    }
                }
            }
        } else {
            st->last_strum_str = -1;
        }
        return;
    }
    if (ev->type == MP_INP_UP) {
        st->last_strum_str = -1;
        return;
    }

    if (ev->type != MP_INP_TAP && ev->type != MP_INP_DOUBLE_TAP) return;
    st->drag_mask = 0u;

    /* Slim Top Row: back (<) left, Guitar 6 / Ukulele 4 toggle right */
    if (mp_compact_hit_back(ev->x, ev->y)) {
        if (ctx->go_home) ctx->go_home(ctx);
        return;
    }
    if (ev->x >= 244 && ev->y < 50) {
        uint8_t want = ev->x < 352 ? 0u : 1u;
        bool current = ctx->store && ctx->store->octave_instr != 0u;
        if (want != (uint8_t)current) fr_switch_instr(ctx, st, want);
        return;
    }

    /* Slim Flat Bottom Tabs */
    int nt = mp_compact_tab_at(ev->x, ev->y, 2);
    if (nt >= 0) {
        uint8_t cur_instr = (ctx->store && ctx->store->octave_instr != 0u) ? 1u : 0u;
        if ((uint8_t)nt != cur_instr) {
            fr_switch_instr(ctx, st, (uint8_t)nt);
        }
        return;
    }

    /* Discreet left-margin L/R hand mirror toggle (x=0..bx_edge, y=378..424) */
    int bx_edge = (ctx->store && ctx->store->octave_instr != 0u) ? FB_UKU_BX : FB_GTR_BX;
    if (ev->x < bx_edge && ev->y >= 378 && ev->y <= 424 && ctx->store) {
        ctx->store->octave_left_hand = ctx->store->octave_left_hand ? 0u : 1u;
        if (ctx->request_save) ctx->request_save(ctx);
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
        return;
    }

    /* Inline Compact Chord Bar (y=50..98) */
    if (ev->y >= BAR_Y - 2 && ev->y <= BAR_RULE_Y + 2) {
        if (ev->x < 120) {
            /* Tap hero chord name -> strum */
            st->flash_ctrl = 6u;
            st->flash_ms = 220u;
            start_strum(ctx, st, 1);
        } else if (ev->x < 200) {
            /* < Root > stepper */
            bool dec = (ev->x < 160);
            st->root_pc = (st->root_pc + (dec ? 11 : 1)) % 12;
            st->voicing_idx = 0u;
            st->flash_ctrl = dec ? 1u : 2u;
            st->flash_ms = 180u;
            rebuild_voicing(ctx, st);
            start_strum(ctx, st, 1);
        } else if (ev->x < 290) {
            /* < Quality > stepper */
            bool dec = (ev->x < 245);
            st->chord_idx = (st->chord_idx + (dec ? (MP_CHORD_COUNT - 1) : 1)) % MP_CHORD_COUNT;
            st->voicing_idx = 0u;
            st->flash_ctrl = dec ? 3u : 4u;
            st->flash_ms = 180u;
            rebuild_voicing(ctx, st);
            start_strum(ctx, st, 1);
        } else if (ev->x < 376) {
            /* Position 1/3 cycle */
            st->voicing_idx = (uint8_t)((st->voicing_idx + 1u) % 3u);
            st->flash_ctrl = 5u;
            st->flash_ms = 180u;
            rebuild_voicing(ctx, st);
            start_strum(ctx, st, 1);
        } else {
            /* ▶ Strum */
            st->flash_ctrl = 6u;
            st->flash_ms = 220u;
            start_strum(ctx, st, 1);
        }
        return;
    }
}

/* ============================================================================
 * Luthier Rendering Helpers
 * ========================================================================== */
static void draw_inline_chord_bar(mp_canvas_t *fb, const fret_state_t *st, bool en, bool flat)
{
    const mp_chord_def_t *ch = mp_chord_get(st->chord_idx);
    const char *rname = mp_note_name(st->root_pc, flat);
    const char *qsym = (ch->sym[0] != '\0') ? ch->sym : "Maj";

    char rbuf[32], full[48];
    snprintf(rbuf, sizeof(rbuf), "%s%s", rname, (ch->sym[0] == '\0') ? " " : "");
    snprintf(full, sizeof(full), "%s%s", rbuf, qsym);

    /* Chord symbol (x=20..118) */
    mp_font_id_t cfont = mp_ui_label_font(full, 96);
    int clh = mp_font_line_height(cfont);
    int cy_sym = BAR_Y + (BAR_H - clh) / 2;
    int rw = mp_font_measure(cfont, rbuf);
    mp_font_draw(fb, cfont, 20, cy_sym, rbuf, MP_C_ORANGE, 255u);
    if (rw < 98) {
        mp_font_draw_aligned(fb, cfont, 20 + rw, cy_sym, 98 - rw, MP_ALIGN_LEFT,
                             qsym, MP_C_TEXT, 255u);
    }

    int sm_lh = mp_font_line_height(MP_FONT_SM);
    int ty = BAR_Y + (BAR_H - sm_lh) / 2;

    /* Vertical micro-hairlines separating inline controls */
    mp_gfx_vline(fb, 120, BAR_Y + 11, 24, FR_C_RULE, 220u);
    mp_gfx_vline(fb, 200, BAR_Y + 11, 24, FR_C_RULE, 220u);
    mp_gfx_vline(fb, 290, BAR_Y + 11, 24, FR_C_RULE, 220u);
    mp_gfx_vline(fb, 376, BAR_Y + 11, 24, FR_C_RULE, 220u);

    /* 2. Flat < Root > stepper (x=122..198) */
    mp_font_draw(fb, MP_FONT_SM, 126, ty, "<",
                 (st->flash_ctrl == 1u) ? MP_C_ORANGE : FR_C_DIM, 255u);
    mp_font_draw_aligned(fb, MP_FONT_SM, 138, ty, 42, MP_ALIGN_CENTER,
                         en ? "KEY" : "根音", FR_C_SILVER, 255u);
    mp_font_draw_aligned(fb, MP_FONT_SM, 179, ty, 14, MP_ALIGN_RIGHT, ">",
                 (st->flash_ctrl == 2u) ? MP_C_ORANGE : FR_C_DIM, 255u);

    /* 3. Flat < Quality > stepper (x=202..288) */
    mp_font_draw(fb, MP_FONT_SM, 207, ty, "<",
                 (st->flash_ctrl == 3u) ? MP_C_ORANGE : FR_C_DIM, 255u);
    mp_font_draw_aligned(fb, MP_FONT_SM, 219, ty, 52, MP_ALIGN_CENTER,
                         en ? "TYPE" : "色彩", FR_C_SILVER, 255u);
    mp_font_draw_aligned(fb, MP_FONT_SM, 271, ty, 14, MP_ALIGN_RIGHT, ">",
                 (st->flash_ctrl == 4u) ? MP_C_ORANGE : FR_C_DIM, 255u);

    /* 4. Flat Position 1/3 stepper (x=292..374) */
    char pbuf[32];
    snprintf(pbuf, sizeof(pbuf), en ? "POS %u/3" : "把位 %u/3",
             (unsigned)((st->voicing_idx % 3u) + 1u));
    mp_font_draw_aligned(fb, MP_FONT_SM, 292, ty, 82, MP_ALIGN_CENTER,
                         pbuf, (st->flash_ctrl == 5u) ? MP_C_ORANGE : MP_C_TEXT, 255u);

    /* 5. Flat ▶ Strum trigger (x=378..458) */
    bool strum_hot = st->strum_active || (st->flash_ctrl == 6u);
    mp_gfx_fill_tri(fb, 386.0f, (float)(BAR_Y + 16),
                    386.0f, (float)(BAR_Y + 30),
                    397.0f, (float)(BAR_Y + 23),
                    strum_hot ? FR_C_ORANGE_HI : MP_C_ORANGE, 255u);
    mp_font_draw(fb, MP_FONT_SM, 403, ty, en ? "PLAY" : "扫弦",
                 strum_hot ? MP_C_ORANGE : MP_C_TEXT, 255u);
    if (strum_hot) {
        mp_gfx_fill_rect(fb, 384, BAR_RULE_Y - 2, 70, 2, MP_C_ORANGE);
    }

    mp_gfx_hline(fb, 24, BAR_RULE_Y, 432, FR_C_RULE, 255u);
}

static void draw_mother_of_pearl_dot(mp_canvas_t *fb, float cx, float cy)
{
    mp_gfx_fill_circle(fb, cx, cy, 8.2f, FR_C_WOOD_GRAIN_LO, 190u);
    mp_gfx_fill_circle(fb, cx, cy, 7.2f, FR_C_PEARL_BASE, 96u);
    mp_gfx_fill_circle(fb, cx - 1.4f, cy - 1.4f, 4.8f, FR_C_PEARL_COOL, 88u);
    mp_gfx_fill_circle(fb, cx - 2.0f, cy - 2.0f, 1.9f, MP_C_WHITE, 120u);
}

static void draw_rosewood_board(mp_canvas_t *fb, int bx, int bw, int base_fret)
{
    int bh = FB_BOARD_BOT - FB_BOARD_TOP;

    /* Rich dark Indian rosewood vertical gradient (#271912 -> #1A100C) */
    mp_gfx_fill_vgrad_round_rect(fb, bx, FB_BOARD_TOP, bw, bh, 8, FR_RGB_WOOD_TOP, FR_RGB_WOOD_BOT);

    /* Subtle cylindrical neck-radius lighting (brighter warm crown along center) */
    mp_gfx_fill_rect_a(fb, bx + bw / 4, FB_BOARD_TOP + 6, bw / 2, bh - 12,
                       FR_C_WOOD_GRAIN_HI, 30u);
    mp_gfx_fill_rect_a(fb, bx + 4, FB_BOARD_TOP + 4, 18, bh - 8, FR_C_WOOD_GRAIN_LO, 70u);
    mp_gfx_fill_rect_a(fb, bx + bw - 22, FB_BOARD_TOP + 4, 18, bh - 8, FR_C_WOOD_GRAIN_LO, 70u);

    /* Deterministic organic rosewood woodgrain filaments */
    uint32_t h = 0x51A7E3u;
    for (int gx = bx + 5; gx < bx + bw - 5; gx += 3) {
        h = h * 1664525u + 1013904223u;
        uint8_t sel = (uint8_t)((h >> 24) & 3u);
        uint16_t gcol = (sel == 0u) ? FR_C_WOOD_GRAIN_HI : FR_C_WOOD_GRAIN_LO;
        uint8_t ga = (uint8_t)(16u + ((h >> 16) & 27u));
        int y_off = (int)((h >> 8) & 15u);
        mp_gfx_vline(fb, gx, FB_BOARD_TOP + 6 + y_off, bh - 12 - y_off, gcol, ga);
    }

    /* Luthier warm wood side binding + crisp outer bezel */
    mp_gfx_stroke_round_rect(fb, bx, FB_BOARD_TOP, bw, bh, 8, 1, FR_C_WOOD_BIND, 210u);
    mp_gfx_hline(fb, bx + 6, FB_BOARD_BOT - 2, bw - 12, FR_C_WOOD_SHADOW, 220u);

    /* Mother-of-Pearl position inlays at 3rd, 5th, 7th, 9th, 12th frets */
    for (int bay = 0; bay < 4; bay++) {
        int abs_f = base_fret + bay;
        float bay_cy = (float)(FB_FRET_Y0 + bay * FB_FRET_H + FB_FRET_H / 2);
        if (abs_f == 3 || abs_f == 5 || abs_f == 7 || abs_f == 9) {
            draw_mother_of_pearl_dot(fb, (float)(bx + bw / 2), bay_cy);
        } else if (abs_f == 12) {
            float off = (float)bw * 0.22f;
            draw_mother_of_pearl_dot(fb, (float)(bx + bw / 2) - off, bay_cy);
            draw_mother_of_pearl_dot(fb, (float)(bx + bw / 2) + off, bay_cy);
        }
    }

    /* Gleaming nickel-silver horizontal fret wires with top specular & cast shadow */
    int f_start = (base_fret <= 1) ? 1 : 0;
    for (int f = f_start; f <= 4; f++) {
        int fy = FB_FRET_Y0 + f * FB_FRET_H;
        mp_gfx_hline(fb, bx + 3, fy - 1, bw - 6, FR_C_WOOD_SHADOW, 170u);
        mp_gfx_hline(fb, bx + 3, fy,     bw - 6, FR_C_FRET_SPEC,   235u);
        mp_gfx_hline(fb, bx + 3, fy + 1, bw - 6, FR_C_FRET_BODY,   255u);
        mp_gfx_hline(fb, bx + 3, fy + 2, bw - 6, FR_C_FRET_BOT,    235u);
        if (fy + 3 < FB_BOARD_BOT - 2) {
            mp_gfx_hline(fb, bx + 3, fy + 3, bw - 6, FR_C_WOOD_SHADOW, 145u);
        }
    }
}

static void draw_string_line(mp_canvas_t *fb, int sx, int y_top, int y_pin, int y_bot,
                             float gauge, uint16_t core_col, uint16_t hi_col,
                             bool wound, float vib, float phase)
{
    /* Upper un-vibrating segment above fretted dot (nut -> finger dot) */
    if (y_pin > y_top) {
        mp_gfx_line(fb, (float)sx + 1.8f, (float)y_top, (float)sx + 1.8f, (float)y_pin,
                    gauge + 0.6f, FR_C_WOOD_SHADOW, 120u);
        mp_gfx_line(fb, (float)sx, (float)y_top, (float)sx, (float)y_pin,
                    gauge, core_col, 240u);
        mp_gfx_line(fb, (float)sx - gauge * 0.22f, (float)y_top,
                    (float)sx - gauge * 0.22f, (float)y_pin,
                    0.9f, hi_col, 165u);
    }

    /* Vibrating or still segment below pin (finger dot / nut -> bottom edge) */
    if (vib > 0.025f) {
        const int segs = 14;
        float amp = vib * (3.2f + gauge * 0.45f) * mp_sinf(phase);
        float px = (float)sx;
        float py = (float)y_pin;
        uint8_t glow_a = (uint8_t)mp_clampi((int)(vib * 115.0f), 18, 120);
        for (int k = 1; k <= segs; k++) {
            float u = (float)k / (float)segs;
            float env = mp_sinf(u * FR_PI_F);
            float nx = (float)sx + amp * env;
            float ny = (float)y_pin + u * (float)(y_bot - y_pin);
            /* Warm resonant vibration blur + bright core */
            mp_gfx_line(fb, px, py, nx, ny, gauge + 3.4f, MP_C_ORANGE, glow_a);
            mp_gfx_line(fb, px, py, nx, ny, gauge + 0.4f, hi_col, 250u);
            px = nx;
            py = ny;
        }
    } else {
        /* Cast drop shadow onto rosewood */
        mp_gfx_line(fb, (float)sx + 1.8f, (float)y_pin, (float)sx + 1.8f, (float)y_bot,
                    gauge + 0.6f, FR_C_WOOD_SHADOW, 130u);
        /* Core metallic string */
        mp_gfx_line(fb, (float)sx, (float)y_pin, (float)sx, (float)y_bot,
                    gauge, core_col, 245u);
        /* Specular highlight filament */
        mp_gfx_line(fb, (float)sx - gauge * 0.22f, (float)y_pin,
                    (float)sx - gauge * 0.22f, (float)y_bot,
                    0.9f, hi_col, 185u);
        /* Subtle phosphor-bronze winding texture on thick guitar bass strings */
        if (wound) {
            int hw = (int)(gauge * 0.5f);
            if (hw < 1) hw = 1;
            for (int wy = y_pin + 3; wy < y_bot - 2; wy += 4) {
                mp_gfx_hline(fb, sx - hw, wy, hw * 2 + 1, FR_C_WOOD_GRAIN_LO, 72u);
            }
        }
    }
}

static void draw_slim_bottom_tabs(mp_canvas_t *fb, bool en, bool uku)
{
    const char *tabs[] = {en ? "Guitar" : "吉他 6弦", en ? "Ukulele" : "尤克里里"};
    mp_compact_tabs(fb, tabs, 2, uku);
}

static void fr_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb)
{
    if (!ctx || !state || !fb || !fb->pixels) return;
    const fret_state_t *st = (const fret_state_t *)state;
    bool en = ctx->lang_en;
    bool uku = (ctx->store && ctx->store->octave_instr != 0u);
    bool lh = (ctx->store && ctx->store->octave_left_hand != 0u);
    bool flat = (ctx->store && ctx->store->octave_note_spell == 2u);

    mp_canvas_clear(fb, FR_C_BG);

    int body_lh = mp_font_line_height(MP_TYPE_LABEL);
    int sm_lh = mp_font_line_height(MP_TYPE_CAPTION);
    mp_compact_header_left(fb, en ? "FRETBOARD" : "指板和弦", 244, MP_C_TEXT);

    int top_ty = 28 - sm_lh / 2;
    mp_font_draw_aligned(fb, MP_FONT_SM, 244, top_ty, 102, MP_ALIGN_RIGHT,
                         en ? "GTR 6" : "吉他 6弦", uku ? FR_C_DIM : MP_C_ORANGE, 255u);
    mp_gfx_vline(fb, 352, 20, 16, FR_C_MUTED, 220u);
    mp_font_draw_aligned(fb, MP_FONT_SM, 360, top_ty, 92, MP_ALIGN_LEFT,
                         en ? "UKU 4" : "尤克 4弦", uku ? MP_C_ORANGE : FR_C_DIM, 255u);
    mp_gfx_hline(fb, 24, 48, 432, FR_C_RULE, 255u);

    /* 2. Inline Compact Chord Bar (y=50..96, 1px bottom hairline) */
    draw_inline_chord_bar(fb, st, en, flat);

    /* 3. Hero Sculpted Rosewood Fretboard (x=46..434, y=106..418) */
    int n = (int)st->voicing.string_count;
    if (n != 4 && n != 6) n = uku ? 4 : 6;
    int bx = uku ? FB_UKU_BX : FB_GTR_BX;
    int bw = uku ? FB_UKU_BW : FB_GTR_BW;
    int x0 = uku ? FB_UKU_X0 : FB_GTR_X0;
    int step = uku ? FB_UKU_STEP : FB_GTR_STEP;
    int base = (st->voicing.base_fret > 0u) ? (int)st->voicing.base_fret : 1;

    draw_rosewood_board(fb, bx, bw, base);

    /* Bone Ivory Nut (base <= 1) or High-Position Fret Indicator */
    if (base <= 1) {
        mp_gfx_fill_round_rect(fb, bx - 2, FB_NUT_Y, bw + 4, FB_NUT_H, 2, FR_C_NUT_BODY);
        mp_gfx_hline(fb, bx, FB_NUT_Y, bw, FR_C_NUT_TOP, 255u);
        mp_gfx_hline(fb, bx - 1, FB_NUT_Y + FB_NUT_H - 1, bw + 2, FR_C_NUT_BOT, 255u);
        /* String nut slots */
        for (int i = 0; i < n; i++) {
            int sx = x0 + i * step;
            mp_gfx_fill_rect(fb, sx - 1, FB_NUT_Y + 1, 2, FB_NUT_H - 2, FR_C_NUT_SLOT);
        }
    } else {
        char fpos[32];
        snprintf(fpos, sizeof(fpos), en ? "%dfr" : "%d品", base);
        mp_font_draw_aligned(fb, MP_FONT_SM, 4, FB_FRET_Y0 + FB_FRET_H / 2 - sm_lh / 2,
                             bx - 10, MP_ALIGN_RIGHT, fpos, MP_C_ORANGE, 255u);
    }

    /* Subtle fret bay numbers along left margin */
    for (int bay = 0; bay < 4; bay++) {
        if (base > 1 && bay == 0) continue;
        char fn[32];
        snprintf(fn, sizeof(fn), "%d", base + bay);
        int fy = FB_FRET_Y0 + bay * FB_FRET_H + FB_FRET_H / 2 - sm_lh / 2;
        mp_font_draw_aligned(fb, MP_FONT_SM, 6, fy, bx - 14, MP_ALIGN_RIGHT,
                             fn, FR_C_MUTED, 255u);
    }

    /* Discreet left-margin L/R hand mirror toggle */
    mp_font_draw_aligned(fb, MP_FONT_SM, 6, 392, bx - 14, MP_ALIGN_RIGHT,
                         lh ? (en ? "L" : "左") : (en ? "R" : "右"),
                         lh ? MP_C_ORANGE : FR_C_MUTED, 255u);

    /* Graduated-gauge metallic strings + open/mute nut markers */
    for (int i = 0; i < n; i++) {
        int s = lh ? (n - 1 - i) : i;
        int sx = x0 + i * step;
        int8_t fret = st->voicing.frets[s];
        float vib = st->str_vib[s];
        float phase = st->str_phase[s];

        int y_pin = FB_FRET_Y0;
        if (fret > 0) {
            int rel = (int)fret - base;
            if (rel >= 0 && rel < 4) {
                y_pin = FB_FRET_Y0 + rel * FB_FRET_H + FB_FRET_H / 2;
            }
        }

        float gauge = uku ? k_uku_gauge[s % 4] : k_gtr_gauge[s % 6];
        bool wound = (!uku && s < 3);
        uint16_t core_c = uku ? FR_C_STR_NYLON : (wound ? FR_C_STR_BRONZE : FR_C_STR_STEEL);
        uint16_t hi_c = uku ? FR_C_STR_NYLON_HI : (wound ? FR_C_STR_BRONZE_HI : FR_C_STR_STEEL_HI);
        draw_string_line(fb, sx, FB_BOARD_TOP + 2, y_pin, FB_BOARD_BOT - 3,
                         gauge, core_c, hi_c, wound, vib, phase);

        /* Above-nut markers (O open / × muted / subtle open string name) */
        if (fret < 0) {
            mp_gfx_line(fb, (float)(sx - 6), (float)(FB_MARK_CY - 6),
                        (float)(sx + 6), (float)(FB_MARK_CY + 6), 2.0f, FR_C_DIM, 240u);
            mp_gfx_line(fb, (float)(sx + 6), (float)(FB_MARK_CY - 6),
                        (float)(sx - 6), (float)(FB_MARK_CY + 6), 2.0f, FR_C_DIM, 240u);
        } else if (fret == 0) {
            int pc = mp_string_open_midi(uku, s) % 12;
            bool is_root = (pc == (st->root_pc % 12));
            if (vib > 0.1f) {
                mp_gfx_fill_circle(fb, (float)sx, (float)FB_MARK_CY, 10.5f,
                                   MP_C_ORANGE, (uint8_t)(vib * 90.0f));
            }
            mp_gfx_stroke_circle(fb, (float)sx, (float)FB_MARK_CY, 7.2f, 2.2f,
                                 is_root ? MP_C_ORANGE : MP_C_TEXT, 255u);
        } else {
            const char *sn = uku ? k_uku_open_names[s % 4] : k_gtr_open_names[s % 6];
            mp_font_draw_aligned(fb, MP_FONT_SM, sx - 14, FB_MARK_CY - sm_lh / 2, 28,
                                 MP_ALIGN_CENTER, sn, FR_C_MUTED, 255u);
        }

        /* Below-board sounded pitch name per string */
        if (fret >= 0) {
            int pc = (mp_string_open_midi(uku, s) + (int)fret) % 12;
            bool is_root = (pc == (st->root_pc % 12));
            mp_font_draw_aligned(fb, MP_FONT_SM, sx - 18, 419, 36, MP_ALIGN_CENTER,
                                 mp_note_name(pc, flat),
                                 (vib > 0.15f) ? FR_C_ORANGE_HI : (is_root ? MP_C_ORANGE : FR_C_DIM),
                                 255u);
        } else {
            mp_font_draw_aligned(fb, MP_FONT_SM, sx - 14, 419, 28, MP_ALIGN_CENTER,
                                 "-", FR_C_MUTED, 180u);
        }
    }

    /* Optional Sleek Barre Bridge for Index Finger (finger 1 spanning multiple strings) */
    if (st->barre_fret > 0) {
        int rel = (int)st->barre_fret - base;
        if (rel >= 0 && rel < 4) {
            int x_lo = 9999, x_hi = -1;
            for (int i = 0; i < n; i++) {
                int s = lh ? (n - 1 - i) : i;
                if (st->voicing.frets[s] == st->barre_fret && st->fingers[s] == 1u) {
                    int sx = x0 + i * step;
                    if (sx < x_lo) x_lo = sx;
                    if (sx > x_hi) x_hi = sx;
                }
            }
            if (x_hi > x_lo) {
                int cy = FB_FRET_Y0 + rel * FB_FRET_H + FB_FRET_H / 2;
                mp_gfx_fill_round_rect_a(fb, x_lo - 10, cy - 11, (x_hi - x_lo) + 20, 22, 11,
                                         MP_C_WHITE, 52u);
                mp_gfx_stroke_round_rect(fb, x_lo - 10, cy - 11, (x_hi - x_lo) + 20, 22, 11,
                                         1, MP_C_TEXT, 115u);
            }
        }
    }

    /* Bold Tactile Finger Dots (#FF4C01 Root / Pure White Chord Tone) with Finger Numbers 1-4 */
    for (int i = 0; i < n; i++) {
        int s = lh ? (n - 1 - i) : i;
        int8_t fret = st->voicing.frets[s];
        if (fret <= 0) continue;
        int rel = (int)fret - base;
        if (rel < 0 || rel >= 4) continue;

        int sx = x0 + i * step;
        int cy = FB_FRET_Y0 + rel * FB_FRET_H + FB_FRET_H / 2;
        int pc = (mp_string_open_midi(uku, s) + (int)fret) % 12;
        bool is_root = (pc == (st->root_pc % 12));
        float vib = st->str_vib[s];
        float rad = is_root ? 16.5f : 15.5f;

        /* Vibrating halo ring when plucked */
        if (vib > 0.08f) {
            mp_gfx_stroke_circle(fb, (float)sx, (float)cy,
                                 rad + 2.0f + (1.0f - vib) * 7.0f,
                                 2.0f, MP_C_ORANGE, (uint8_t)(vib * 200.0f));
        }

        /* Soft shadow on rosewood */
        mp_gfx_fill_circle(fb, (float)sx + 1.5f, (float)cy + 2.5f, rad + 1.0f,
                           FR_C_WOOD_SHADOW, 155u);

        if (is_root) {
            mp_gfx_fill_circle(fb, (float)sx, (float)cy, rad, MP_C_ORANGE, 255u);
            mp_gfx_stroke_circle(fb, (float)sx, (float)cy, rad - 0.8f, 1.4f, FR_C_ORANGE_RIM, 175u);
        } else {
            mp_gfx_fill_circle(fb, (float)sx, (float)cy, rad, MP_C_TEXT, 255u);
            mp_gfx_stroke_circle(fb, (float)sx, (float)cy, rad - 0.8f, 1.2f, FR_C_SILVER, 190u);
        }

        uint8_t fnum = st->fingers[s];
        char fbuf[32];
        if (fnum >= 1u && fnum <= 4u) {
            snprintf(fbuf, sizeof(fbuf), "%u", (unsigned)fnum);
        } else {
            snprintf(fbuf, sizeof(fbuf), "%s", mp_note_name(pc, flat));
        }
        mp_font_draw_aligned(fb, MP_FONT_BODY, sx - 16, cy - body_lh / 2, 32, MP_ALIGN_CENTER,
                             fbuf, is_root ? MP_C_WHITE : FR_C_INK_DARK, 255u);
    }

    /* 4. Slim Flat Bottom Tab Line */
    draw_slim_bottom_tabs(fb, en, uku);
}

const mp_app_desc_t mp_app_fret = {
    .id = MP_APP_FRET,
    .slug = "fret",
    .name_zh = "指板",
    .name_en = "Fret",
    .icon = MP_ICO_FRET,
    .page = 3,
    .slot = 3,
    .flags = MP_APP_FLAG_NO_EDGE_BACK,
    .state_size = sizeof(fret_state_t),
    .on_enter = fr_enter,
    .on_exit = fr_exit,
    .on_input = fr_input,
    .on_tick = fr_tick,
    .on_render = fr_render,
};
