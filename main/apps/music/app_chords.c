// SPDX-License-Identifier: Apache-2.0
/**
 * Page 4 Slot 3: OCTAVE Harmonic Wheel & Staggered Studio Keyboard (和弦钢琴).
 *  - Teenage Engineering OP-1 inspired 12-Pitch Harmonic Wheel (Chromatic / Fifths)
 *    with glowing #FF4C01 geometric interval polygon & live arpeggio beam.
 *  - Crisp pure-OLED studio readout: MP_FONT_DISP_48 hero symbol, interval formula,
 *    dynamic note spellings, flat inline selectors (zero grey pills), and arpeggio play.
 *  - Full-width R60-inset staggered 7-white / 5-black studio piano keyboard playable
 *    with glissando on both Scale and Chord tabs.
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
 * Palette & Geometry Tokens (Pure #000000 OLED, Braun / TE OP-1 Aesthetic)
 * ========================================================================== */
#define CH_TWO_PI_F      6.28318531f
#define CH_HALF_PI_F     1.57079633f

#define CH_C_BG          MP_C_BG
#define CH_C_WELL        mp_rgb565(0x0B0C10u)
#define CH_C_BEZEL       mp_rgb565(0x242832u)
#define CH_C_RULE        mp_rgb565(0x22252Eu)
#define CH_C_RULE_SUB    mp_rgb565(0x171920u)
#define CH_C_RING        mp_rgb565(0x262B36u)
#define CH_C_RING_IN     mp_rgb565(0x161920u)
#define CH_C_SILVER      mp_rgb565(0xA4ACBAu)
#define CH_C_DIM         mp_rgb565(0x666C7Au)
#define CH_C_MUTED       mp_rgb565(0x474C58u)
#define CH_C_ORANGE_HI   mp_rgb565(0xFF8347u)
#define CH_C_INK_DARK    mp_rgb565(0x141519u)

enum {
    /* Harmonic wheel geometry (upper-left stage y=52..246) */
    WH_CX          = 134,
    WH_CY          = 148,
    WH_R_RING      = 61,
    WH_R_LABEL     = 78,
    WH_R_INNER     = 34,

    /* Right studio readout column */
    RD_X           = 232,
    RD_W           = 224, /* 232..456 */

    /* Staggered 7-white / 5-black studio piano (x=26..454, y=256..424) */
    KB_FRAME_X     = 26,
    KB_FRAME_Y     = 256,
    KB_FRAME_W     = 428,
    KB_FRAME_H     = 168,
    KB_X0          = 31,  /* 5px left/right symmetric bezel padding */
    KB_Y0          = 260,
    KB_W_W         = 58,
    KB_W_GAP       = 2,
    KB_W_STEP      = 60,  /* 7*58 + 6*2 = 418px -> 31..449 */
    KB_W_H         = 160, /* 260..420 */
    KB_B_W         = 36,
    KB_B_H         = 94,  /* 59% natural key height -> 260..354 */
};

static const uint8_t k_white_pc[7]   = {0u, 2u, 4u, 5u, 7u, 9u, 11u}; /* C D E F G A B */
static const uint8_t k_black_pc[5]   = {1u, 3u, 6u, 8u, 10u};         /* C# D# F# G# A# */
static const uint8_t k_black_seam[5] = {1u, 2u, 4u, 5u, 6u};
static const uint8_t k_fifths_pc[12] = {0u, 7u, 2u, 9u, 4u, 11u, 6u, 1u, 8u, 3u, 10u, 5u};

/* Concise scale short labels for compact hero display */
static const char *const k_scale_short_zh[MP_SCALE_COUNT] = {
    "大调", "小调", "和声小", "旋律小", "多利亚", "弗里吉", "利底亚",
    "混合利", "洛克利", "大五声", "小五声", "布鲁斯", "全音阶", "半音阶"
};

static const char *const k_scale_short_en[MP_SCALE_COUNT] = {
    "Maj", "Min", "Harm", "Melo", "Dor", "Phr", "Lyd",
    "Mix", "Loc", "MPent", "mPent", "Blues", "Whole", "Chrom"
};

static const char *const k_scale_formula[MP_SCALE_COUNT] = {
    "1 · 2 · 3 · 4 · 5 · 6 · 7",
    "1 · 2 · b3 · 4 · 5 · b6 · b7",
    "1 · 2 · b3 · 4 · 5 · b6 · 7",
    "1 · 2 · b3 · 4 · 5 · 6 · 7",
    "1 · 2 · b3 · 4 · 5 · 6 · b7",
    "1 · b2 · b3 · 4 · 5 · b6 · b7",
    "1 · 2 · 3 · #4 · 5 · 6 · 7",
    "1 · 2 · 3 · 4 · 5 · 6 · b7",
    "1 · b2 · b3 · 4 · b5 · b6 · b7",
    "1 · 2 · 3 · 5 · 6",
    "1 · b3 · 4 · 5 · b7",
    "1 · b3 · 4 · b5 · 5 · b7",
    "1 · 2 · 3 · #4 · #5 · b7",
    "12-TONE · 半音全阶"
};

static const char *const k_chord_formula[MP_CHORD_COUNT] = {
    "1 · 3 · 5",
    "1 · b3 · 5",
    "1 · b3 · b5",
    "1 · 3 · #5",
    "1 · 2 · 5",
    "1 · 4 · 5",
    "1 · 5 · 8",
    "1 · 3 · 5 · 6",
    "1 · b3 · 5 · 6",
    "1 · 3 · 5 · b7",
    "1 · 3 · 5 · 7",
    "1 · b3 · 5 · b7",
    "1 · b3 · b5 · bb7",
    "1 · b3 · b5 · b7",
    "1 · 3 · 5 · 9"
};

typedef struct {
    bool initialized;
    uint8_t tab;           /* 0=SCALE keyboard, 1=CHORD library */
    uint8_t octave;        /* 3, 4, or 5 (default 4 -> C4 = MIDI 60) */
    bool wheel_dragging;
    bool wheel_changed;
    bool wheel_fifths;     /* false=Chromatic ring, true=Circle of Fifths */
    int root_pc;           /* 0..11 */
    int scale_idx;         /* 0..MP_SCALE_COUNT-1 */
    int chord_idx;         /* 0..MP_CHORD_COUNT-1 */
    int prog_idx;          /* 0..MP_PROG_COUNT-1 */
    int prog_step;         /* 0..3 */
    int prog_key;          /* anchor key 0..11 for progression stepping */
    int last_key_midi;     /* live touched MIDI note, -1=none */
    int lit_pc;            /* glowing pitch class on wheel & keys, -1=none */
    uint32_t lit_ms;       /* remaining glow time for lit_pc */
    float wheel_pulse;     /* 0..1 polygon glow impulse */

    /* Staggered arpeggiator (BOOT / PLAY trigger) */
    bool arp_active;
    uint8_t arp_count;
    uint8_t arp_idx;
    uint8_t arp_midis[12];
    uint32_t arp_timer_ms;

    /* Selector chevron tap feedback */
    uint8_t flash_ctrl;    /* 1=root<, 2=root>, 3=type<, 4=type>, 5=play, 6=oct */
    uint32_t flash_ms;
} chords_state_t;

_Static_assert(sizeof(chords_state_t) <= MP_APP_STATE_ARENA_BYTES,
               "chords_state_t must fit MP_APP_STATE_ARENA_BYTES");

/* ============================================================================
 * Helpers & Audio Synthesis
 * ========================================================================== */
static int ch_octave_base_midi(const chords_state_t *st)
{
    int oct = (st->octave >= 3u && st->octave <= 5u) ? (int)st->octave : 4;
    return (oct + 1) * 12; /* oct 3 -> 48 (C3), oct 4 -> 60 (C4), oct 5 -> 72 (C5) */
}

static int ch_ring_pc(const chords_state_t *st, int ring_pos)
{
    int idx = ((ring_pos % 12) + 12) % 12;
    return st->wheel_fifths ? (int)k_fifths_pc[idx] : idx;
}

static uint16_t ch_active_pc_mask(const chords_state_t *st)
{
    uint16_t mask = 0u;
    int root = ((st->root_pc % 12) + 12) % 12;
    if (st->tab == 0u) {
        const mp_scale_def_t *sc = mp_scale_get(st->scale_idx);
        for (int i = 0; i < 12; i++) {
            if ((sc->mask12 & (uint16_t)(1u << i)) != 0u) {
                mask |= (uint16_t)(1u << ((root + i) % 12));
            }
        }
    } else {
        const mp_chord_def_t *ch = mp_chord_get(st->chord_idx);
        for (int i = 0; i < (int)ch->count; i++) {
            mask |= (uint16_t)(1u << ((root + (int)ch->intervals[i]) % 12));
        }
    }
    return mask;
}

static void ch_play_midi(mp_ctx_t *ctx, chords_state_t *st, int midi, mp_wave_t wave,
                         uint16_t dur_ms, float gain)
{
    if (!ctx || !st || !ctx->audio) return;
    midi = mp_clampi(midi, 36, 96);
    uint16_t a4 = (ctx->store && ctx->store->octave_a4_hz >= 415u && ctx->store->octave_a4_hz <= 446u)
                ? ctx->store->octave_a4_hz : 440u;
    float hz = mp_dsp_midi_to_hz((float)midi, a4);
    mp_audio_note(ctx->audio, wave, hz, 0.0f, dur_ms, gain);
    st->lit_pc = ((midi % 12) + 12) % 12;
    st->lit_ms = 360u;
    st->wheel_pulse = 1.0f;
}

static void ch_start_arpeggio(mp_ctx_t *ctx, chords_state_t *st)
{
    int base = ch_octave_base_midi(st);
    int root = ((st->root_pc % 12) + 12) % 12;
    uint8_t n = 0u;

    if (st->tab == 0u) {
        const mp_scale_def_t *sc = mp_scale_get(st->scale_idx);
        for (int i = 0; i < 12 && n < 8u; i++) {
            if ((sc->mask12 & (uint16_t)(1u << i)) != 0u) {
                st->arp_midis[n++] = (uint8_t)(base + root + i);
            }
        }
        if (n < 12u) {
            st->arp_midis[n++] = (uint8_t)(base + root + 12); /* resolve to octave */
        }
    } else {
        const mp_chord_def_t *ch = mp_chord_get(st->chord_idx);
        for (int i = 0; i < (int)ch->count && n < 8u; i++) {
            st->arp_midis[n++] = (uint8_t)(base + root + (int)ch->intervals[i]);
        }
    }

    if (n == 0u) return;
    st->arp_count = n;
    st->arp_idx = 1u;
    st->arp_active = (n > 1u);
    st->arp_timer_ms = (st->tab == 0u) ? 105u : 78u;

    /* Fire note 0 immediately for zero-latency feel & host audio verification */
    ch_play_midi(ctx, st, (int)st->arp_midis[0], MP_WAVE_PLUCK,
                 (st->tab == 0u) ? 520u : 1050u, 0.45f);
    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
}

static int black_key_x(int bi)
{
    int seam_cx = KB_X0 + (int)k_black_seam[bi] * KB_W_STEP - (KB_W_GAP / 2);
    return seam_cx - (KB_B_W / 2);
}

static int piano_hit_pc(int x, int y)
{
    if (x < KB_FRAME_X || x >= KB_FRAME_X + KB_FRAME_W ||
        y < KB_FRAME_Y || y >= KB_FRAME_Y + KB_FRAME_H) {
        return -1;
    }
    if (y < KB_Y0 + KB_B_H + 3) {
        for (int bi = 0; bi < 5; bi++) {
            int bx = black_key_x(bi);
            if (x >= bx - 2 && x < bx + KB_B_W + 2) {
                return (int)k_black_pc[bi];
            }
        }
    }
    int wi = mp_clampi((x - KB_X0) / KB_W_STEP, 0, 6);
    return (int)k_white_pc[wi];
}

static void handle_piano_touch(mp_ctx_t *ctx, chords_state_t *st, int x, int y)
{
    int pc = piano_hit_pc(x, y);
    if (pc < 0) {
        st->last_key_midi = -1;
        return;
    }
    int midi = ch_octave_base_midi(st) + pc;
    if (midi != st->last_key_midi) {
        st->arp_active = false;
        st->last_key_midi = midi;
        mp_wave_t w = (st->tab == 0u) ? MP_WAVE_ORGAN : MP_WAVE_PLUCK;
        uint16_t dur = (st->tab == 0u) ? 460u : 880u;
        ch_play_midi(ctx, st, midi, w, dur, 0.48f);
        if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
    }
}

/* ============================================================================
 * Lifecycle: on_enter, on_tick, on_input
 * ========================================================================== */
static void ch_enter(mp_ctx_t *ctx, void *state, uint8_t tab)
{
    (void)ctx;
    chords_state_t *st = (chords_state_t *)state;
    if (!st) return;
    if (!st->initialized) {
        st->initialized = true;
        st->octave = 4u;
        st->root_pc = 0;
        st->scale_idx = 0;
        st->chord_idx = 0;
        st->prog_idx = 0;
        st->prog_step = 0;
        st->prog_key = 0;
        st->wheel_fifths = false;
    }
    if (st->octave < 3u || st->octave > 5u) st->octave = 4u;
    st->tab = (tab <= 1u) ? tab : 0u;
    st->last_key_midi = -1;
    st->lit_pc = -1;
    st->lit_ms = 0u;
    st->arp_active = false;
    st->wheel_pulse = 0.55f;
    st->flash_ctrl = 0u;
    st->flash_ms = 0u;
}

static void ch_exit(mp_ctx_t *ctx, void *state)
{
    chords_state_t *st = (chords_state_t *)state;
    if (st) {
        st->arp_active = false;
        st->last_key_midi = -1;
        st->lit_pc = -1;
        st->lit_ms = 0u;
    }
    if (ctx && ctx->audio) {
        mp_audio_set_drone(ctx->audio, false, ctx->audio->drone_root_hz, ctx->audio->drone_timbre);
    }
    if (ctx && ctx->haptic_pwm) ctx->haptic_pwm(ctx, 0u);
}

static void ch_tick(mp_ctx_t *ctx, void *state, uint32_t dt_ms)
{
    chords_state_t *st = (chords_state_t *)state;
    if (!st) return;
    float dt_s = mp_clampf((float)dt_ms * 0.001f, 0.0f, 0.1f);

    if (st->wheel_pulse > 0.0f) {
        st->wheel_pulse -= dt_s * 2.1f;
        if (st->wheel_pulse < 0.0f) st->wheel_pulse = 0.0f;
    }
    if (st->lit_ms > 0u) {
        if (dt_ms >= st->lit_ms) {
            st->lit_ms = 0u;
            if (st->last_key_midi < 0) st->lit_pc = -1;
        } else {
            st->lit_ms -= dt_ms;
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

    if (st->arp_active) {
        if (dt_ms >= st->arp_timer_ms) {
            if (st->arp_idx < st->arp_count && st->arp_idx < 12u) {
                int midi = (int)st->arp_midis[st->arp_idx];
                ch_play_midi(ctx, st, midi, MP_WAVE_PLUCK,
                             (st->tab == 0u) ? 520u : 1020u, 0.42f);
                if (ctx && ctx->haptic && (st->arp_idx == st->arp_count - 1u)) {
                    ctx->haptic(ctx, MP_HAPTIC_SOFT);
                }
                st->arp_idx++;
                st->arp_timer_ms = (st->tab == 0u) ? 105u : 78u;
            }
            if (st->arp_idx >= st->arp_count) {
                st->arp_active = false;
            }
        } else {
            st->arp_timer_ms -= dt_ms;
        }
    }
}

static void ch_input(mp_ctx_t *ctx, void *state, const mp_input_evt_t *ev)
{
    chords_state_t *st = (chords_state_t *)state;
    if (!ctx || !st || !ev) return;

    if (ev->type == MP_INP_DOWN || ev->type == MP_INP_MOVE) {
        float dx = (float)ev->x - WH_CX, dy = (float)ev->y - WH_CY;
        float r2 = dx * dx + dy * dy;
        bool on_ring = r2 >= 34.0f * 34.0f && r2 <= 92.0f * 92.0f;
        if (ev->type == MP_INP_DOWN) {
            st->wheel_dragging = on_ring;
            st->wheel_changed = false;
        } else if (st->wheel_dragging) {
            if (on_ring) {
                float angle = mp_atan2f(dy, dx) + CH_HALF_PI_F + CH_TWO_PI_F;
                int pc = ch_ring_pc(st, (int)(angle * (12.0f / CH_TWO_PI_F) + 0.5f) % 12);
                if (pc != st->root_pc) {
                    st->wheel_changed = true;
                    st->root_pc = st->prog_key = pc;
                    st->prog_step = 0;
                    st->arp_active = false;
                    ch_play_midi(ctx, st, ch_octave_base_midi(st) + pc, MP_WAVE_PLUCK, 420u, 0.42f);
                    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                }
            }
            return;
        }
    }

    /* Live staggered piano keyboard play & glissando on BOTH tabs */
    if (ev->type == MP_INP_DOWN || ev->type == MP_INP_MOVE) {
        if (ev->y >= KB_FRAME_Y - 2 && ev->y <= KB_FRAME_Y + KB_FRAME_H + 2) {
            handle_piano_touch(ctx, st, ev->x, ev->y);
        } else {
            st->last_key_midi = -1;
        }
        return;
    }
    if (ev->type == MP_INP_UP) {
        st->wheel_dragging = false;
        if (st->last_key_midi >= 0 && !st->lit_ms) st->lit_pc = -1;
        st->last_key_midi = -1;
        return;
    }

    if (ev->type == MP_INP_BOOT_CLICK) {
        st->flash_ctrl = 5u;
        st->flash_ms = 220u;
        ch_start_arpeggio(ctx, st);
        return;
    }

    if (ev->type != MP_INP_TAP && ev->type != MP_INP_DOUBLE_TAP) return;

    if (st->wheel_changed) return;
    /* Ignore taps inside piano keyboard (handled on MP_INP_DOWN) */
    if (ev->y >= KB_FRAME_Y && ev->y < KB_FRAME_Y + KB_FRAME_H) return;

    /* Slim Top Header: back (<) left, Octave cycle right */
    if (mp_compact_hit_back(ev->x, ev->y)) {
        if (ctx->go_home) ctx->go_home(ctx);
        return;
    }
    if (ev->x >= 324 && ev->y < 50) {
        st->octave = (st->octave >= 5u) ? 3u : (uint8_t)(st->octave + 1u);
        st->flash_ctrl = 6u;
        st->flash_ms = 200u;
        ch_play_midi(ctx, st, ch_octave_base_midi(st) + st->root_pc, MP_WAVE_PLUCK, 620u, 0.44f);
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        return;
    }

    /* Slim Flat Bottom Tabs */
    int nt = mp_compact_tab_at(ev->x, ev->y, 2);
    if (nt >= 0) {
        if ((uint8_t)nt != st->tab) {
            st->tab = (uint8_t)nt;
            st->arp_active = false;
            st->wheel_pulse = 0.75f;
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        }
        return;
    }

    /* Left Harmonic Wheel interaction (cx=134, cy=148) */
    if (ev->x >= 24 && ev->x < 228 && ev->y >= 52 && ev->y <= 246) {
        float dx = (float)ev->x - (float)WH_CX;
        float dy = (float)ev->y - (float)WH_CY;
        float dist2 = dx * dx + dy * dy;
        if (dist2 < 34.0f * 34.0f) {
            st->wheel_fifths = !st->wheel_fifths;
            st->wheel_pulse = 0.9f;
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
            return;
        }
        if (dist2 <= 92.0f * 92.0f) {
            int best_i = 0;
            float best_d2 = 1e9f;
            for (int i = 0; i < 12; i++) {
                float a = (float)i * (CH_TWO_PI_F / 12.0f) - CH_HALF_PI_F;
                float nx = (float)WH_CX + mp_cosf(a) * (float)WH_R_RING;
                float ny = (float)WH_CY + mp_sinf(a) * (float)WH_R_RING;
                float ndx = (float)ev->x - nx;
                float ndy = (float)ev->y - ny;
                float nd2 = ndx * ndx + ndy * ndy;
                if (nd2 < best_d2) { best_d2 = nd2; best_i = i; }
            }
            st->root_pc = ch_ring_pc(st, best_i);
            st->prog_key = st->root_pc;
            st->prog_step = 0;
            ch_start_arpeggio(ctx, st);
            return;
        }
    }

    /* Right Studio Readout & Flat Inline Controls (x=228..464) */
    if (ev->x >= 228 && ev->x <= 464) {
        /* Tap hero chord/scale display (y=54..154) -> arpeggiate */
        if (ev->y >= 54 && ev->y < 156) {
            st->flash_ctrl = 5u;
            st->flash_ms = 220u;
            ch_start_arpeggio(ctx, st);
            return;
        }
        /* Row 1: Root stepper (y=156..186) */
        if (ev->y >= 156 && ev->y < 186) {
            bool dec = (ev->x >= 316 && ev->x < 394);
            st->root_pc = (st->root_pc + (dec ? 11 : 1)) % 12;
            st->prog_key = st->root_pc;
            st->prog_step = 0;
            st->flash_ctrl = dec ? 1u : 2u;
            st->flash_ms = 180u;
            ch_start_arpeggio(ctx, st);
            return;
        }
        /* Row 2: Scale / Chord quality stepper (y=186..216) */
        if (ev->y >= 186 && ev->y < 216) {
            bool dec = (ev->x >= 292 && ev->x < 378);
            if (st->tab == 0u) {
                st->scale_idx = (st->scale_idx + (dec ? (MP_SCALE_COUNT - 1) : 1)) % MP_SCALE_COUNT;
            } else {
                st->chord_idx = (st->chord_idx + (dec ? (MP_CHORD_COUNT - 1) : 1)) % MP_CHORD_COUNT;
            }
            st->flash_ctrl = dec ? 3u : 4u;
            st->flash_ms = 180u;
            ch_start_arpeggio(ctx, st);
            return;
        }
        /* Row 3: Inline Play (left) + Progression / Ring-Mode (right) (y=216..250) */
        if (ev->y >= 216 && ev->y <= 250) {
            if (ev->x < 344) {
                st->flash_ctrl = 5u;
                st->flash_ms = 220u;
                ch_start_arpeggio(ctx, st);
            } else if (st->tab == 1u) {
                const mp_prog_def_t *pr = mp_prog_get(st->prog_idx);
                int r = (st->prog_key + (int)pr->deg_semi[st->prog_step]) % 12;
                st->root_pc = r;
                st->chord_idx = (int)pr->chord_idx[st->prog_step];
                st->prog_step = (st->prog_step + 1) % 4;
                if (st->prog_step == 0) {
                    st->prog_idx = (st->prog_idx + 1) % MP_PROG_COUNT;
                }
                ch_start_arpeggio(ctx, st);
            } else {
                st->wheel_fifths = !st->wheel_fifths;
                st->wheel_pulse = 0.85f;
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            }
            return;
        }
    }
}

/* ============================================================================
 * Rendering Helpers
 * ========================================================================== */
static void draw_harmonic_wheel(mp_canvas_t *fb, const chords_state_t *st,
                                uint16_t active_mask, bool flat)
{
    const float cx = (float)WH_CX;
    const float cy = (float)WH_CY;
    const float r_ring = (float)WH_R_RING;
    const float r_lbl = (float)WH_R_LABEL;
    const float r_in = (float)WH_R_INNER;
    int root = ((st->root_pc % 12) + 12) % 12;

    /* Subtle dark studio dial rings & 12 clock spokes */
    mp_gfx_fill_circle(fb, cx, cy, r_ring + 2.0f, CH_C_WELL, 255u);
    mp_gfx_stroke_circle(fb, cx, cy, r_ring, 1.3f, CH_C_RING, 235u);
    mp_gfx_stroke_circle(fb, cx, cy, r_in, 1.0f, CH_C_RING_IN, 220u);

    for (int i = 0; i < 12; i++) {
        float a = (float)i * (CH_TWO_PI_F / 12.0f) - CH_HALF_PI_F;
        float ca = mp_cosf(a), sa = mp_sinf(a);
        mp_gfx_line(fb, cx + ca * (r_in + 4.0f), cy + sa * (r_in + 4.0f),
                    cx + ca * (r_ring - 5.0f), cy + sa * (r_ring - 5.0f),
                    1.0f, CH_C_RING_IN, 190u);
    }

    /* Collect active vertices in clockwise angular order to form clean polygon */
    float vx[12], vy[12];
    int vn = 0;
    for (int i = 0; i < 12; i++) {
        int pc = ch_ring_pc(st, i);
        if ((active_mask & (uint16_t)(1u << pc)) != 0u) {
            float a = (float)i * (CH_TWO_PI_F / 12.0f) - CH_HALF_PI_F;
            vx[vn] = cx + mp_cosf(a) * r_ring;
            vy[vn] = cy + mp_sinf(a) * r_ring;
            vn++;
        }
    }

    /* Translucent OP-1 interior glow fan */
    if (vn >= 3) {
        float mx = 0.0f, my = 0.0f;
        for (int k = 0; k < vn; k++) { mx += vx[k]; my += vy[k]; }
        mx /= (float)vn;
        my /= (float)vn;
        uint8_t fill_a = (uint8_t)mp_clampi(26 + (int)(st->wheel_pulse * 38.0f), 24, 72);
        for (int k = 0; k < vn; k++) {
            int nxt = (k + 1) % vn;
            mp_gfx_fill_tri(fb, mx, my, vx[k], vy[k], vx[nxt], vy[nxt], MP_C_ORANGE, fill_a);
        }
    }

    /* Double-pass glowing #FF4C01 geometric polygon edges */
    if (vn >= 2) {
        uint8_t bloom_a = (uint8_t)mp_clampi(52 + (int)(st->wheel_pulse * 48.0f), 48, 110);
        for (int k = 0; k < vn; k++) {
            int nxt = (k + 1) % vn;
            mp_gfx_line(fb, vx[k], vy[k], vx[nxt], vy[nxt], 5.0f, MP_C_ORANGE, bloom_a);
            mp_gfx_line(fb, vx[k], vy[k], vx[nxt], vy[nxt], 2.1f, MP_C_ORANGE, 245u);
        }
    }

    /* Live radial beam from center to currently sounding note */
    int live_pc = (st->last_key_midi >= 0) ? (st->last_key_midi % 12) : st->lit_pc;
    if (live_pc >= 0) {
        for (int i = 0; i < 12; i++) {
            if (ch_ring_pc(st, i) == live_pc) {
                float a = (float)i * (CH_TWO_PI_F / 12.0f) - CH_HALF_PI_F;
                float tx = cx + mp_cosf(a) * r_ring;
                float ty = cy + mp_sinf(a) * r_ring;
                mp_gfx_line(fb, cx, cy, tx, ty, 3.6f, MP_C_ORANGE, 68u);
                mp_gfx_line(fb, cx, cy, tx, ty, 1.5f, CH_C_ORANGE_HI, 235u);
                break;
            }
        }
    }

    /* Center hub badge ("12" chromatic / "V" fifths) */
    mp_gfx_fill_circle(fb, cx, cy, 13.0f, CH_C_BG, 255u);
    mp_gfx_stroke_circle(fb, cx, cy, 13.0f, 1.0f, CH_C_RING, 210u);
    int sm_lh = mp_font_line_height(MP_FONT_SM);
    mp_font_draw_aligned(fb, MP_FONT_SM, WH_CX - 14, WH_CY - sm_lh / 2, 28,
                         MP_ALIGN_CENTER, st->wheel_fifths ? "V" : "12",
                         (st->wheel_pulse > 0.35f) ? MP_C_ORANGE : CH_C_DIM, 255u);

    /* 12 pitch node beads on r_ring + crisp pitch labels on r_lbl */
    for (int i = 0; i < 12; i++) {
        int pc = ch_ring_pc(st, i);
        float a = (float)i * (CH_TWO_PI_F / 12.0f) - CH_HALF_PI_F;
        float nx = cx + mp_cosf(a) * r_ring;
        float ny = cy + mp_sinf(a) * r_ring;
        float lx = cx + mp_cosf(a) * r_lbl;
        float ly = cy + mp_sinf(a) * r_lbl;

        bool is_root = (pc == root);
        bool is_in = (active_mask & (uint16_t)(1u << pc)) != 0u;
        bool is_live = (pc == live_pc);

        if (is_live) {
            mp_gfx_fill_circle(fb, nx, ny, 10.5f, MP_C_ORANGE, 75u);
        }
        if (is_root) {
            mp_gfx_fill_circle(fb, nx, ny, 6.2f, MP_C_ORANGE, 255u);
            mp_gfx_fill_circle(fb, nx, ny, 2.2f, MP_C_WHITE, 255u);
        } else if (is_live) {
            mp_gfx_fill_circle(fb, nx, ny, 5.5f, CH_C_ORANGE_HI, 255u);
            mp_gfx_fill_circle(fb, nx, ny, 2.0f, MP_C_WHITE, 255u);
        } else if (is_in) {
            mp_gfx_fill_circle(fb, nx, ny, 4.6f, MP_C_TEXT, 255u);
            mp_gfx_stroke_circle(fb, nx, ny, 4.6f, 1.4f, MP_C_ORANGE, 240u);
        } else {
            mp_gfx_fill_circle(fb, nx, ny, 2.0f, CH_C_MUTED, 255u);
        }

        uint16_t lcol = is_root ? MP_C_ORANGE
                      : is_live ? CH_C_ORANGE_HI
                      : is_in   ? MP_C_TEXT
                                : CH_C_MUTED;
        mp_font_draw_aligned(fb, MP_FONT_SM, (int)(lx + 0.5f) - 16,
                             (int)(ly + 0.5f) - sm_lh / 2, 32,
                             MP_ALIGN_CENTER, mp_note_name(pc, flat), lcol, 255u);
    }
}

static void draw_right_readout(mp_canvas_t *fb, const chords_state_t *st, bool en, bool flat)
{
    int root = ((st->root_pc % 12) + 12) % 12;
    const char *rname = mp_note_name(root, flat);
    int sm_lh = mp_font_line_height(MP_FONT_SM);

    /* 1. Hero Active Chord / Scale Name (MP_FONT_DISP_48, auto-fit if ultra-wide) */
    char hero_root[32];
    char hero_qual[32];
    char hero_full[64];
    if (st->tab == 0u) {
        const char *sname = en ? k_scale_short_en[st->scale_idx % MP_SCALE_COUNT]
                               : k_scale_short_zh[st->scale_idx % MP_SCALE_COUNT];
        snprintf(hero_root, sizeof(hero_root), "%s ", rname);
        snprintf(hero_qual, sizeof(hero_qual), "%s", sname);
    } else {
        const mp_chord_def_t *ch = mp_chord_get(st->chord_idx);
        const char *qsym = (ch->sym[0] != '\0') ? ch->sym : "Maj";
        snprintf(hero_root, sizeof(hero_root), "%s%s", rname, (ch->sym[0] == '\0') ? " " : "");
        snprintf(hero_qual, sizeof(hero_qual), "%s", qsym);
    }
    snprintf(hero_full, sizeof(hero_full), "%s%s", hero_root, hero_qual);

    mp_font_id_t hfont = (mp_font_measure(MP_FONT_DISP_48, hero_full) <= RD_W)
                       ? MP_FONT_DISP_48 : MP_FONT_LG;
    int hlh = mp_font_line_height(hfont);
    int hy = 56 + (50 - hlh) / 2;
    int rw = mp_font_measure(hfont, hero_root);
    mp_font_draw(fb, hfont, RD_X, hy, hero_root, MP_C_TEXT, 255u);
    if (rw < RD_W) {
        mp_font_draw_aligned(fb, hfont, RD_X + rw, hy, RD_W - rw, MP_ALIGN_LEFT,
                             hero_qual, MP_C_ORANGE, 255u);
    }

    /* 2. Interval Formula */
    const char *formula = (st->tab == 0u)
                        ? ((st->scale_idx == MP_SCALE_COUNT - 1 && en)
                           ? "12-TONE CHROMATIC"
                           : k_scale_formula[st->scale_idx % MP_SCALE_COUNT])
                        : k_chord_formula[st->chord_idx % MP_CHORD_COUNT];
    mp_font_draw_aligned(fb, MP_FONT_SM, RD_X, 110, RD_W, MP_ALIGN_LEFT,
                         formula, MP_C_ORANGE, 255u);

    /* 3. Dynamic Note Spellings */
    char tones[64];
    tones[0] = '\0';
    if (st->tab == 0u) {
        const mp_scale_def_t *sc = mp_scale_get(st->scale_idx);
        int cnt = 0;
        for (int i = 0; i < 12; i++) {
            if ((sc->mask12 & (uint16_t)(1u << i)) != 0u) {
                char cand[96];
                size_t len = strlen(tones);
                snprintf(cand, sizeof(cand), "%s%s%s",
                         tones, cnt ? " · " : "", mp_note_name((root + i) % 12, flat));
                if (cnt >= 7 || strlen(cand) >= sizeof(tones) ||
                    mp_font_measure(MP_FONT_SM, cand) > RD_W) {
                    char ell[96];
                    snprintf(ell, sizeof(ell), "%s ...", tones);
                    if (strlen(ell) < sizeof(tones) &&
                        mp_font_measure(MP_FONT_SM, ell) <= RD_W &&
                        len + 5u <= sizeof(tones)) {
                        snprintf(tones + len, sizeof(tones) - len, " ...");
                    }
                    break;
                }
                snprintf(tones, sizeof(tones), "%.*s", (int)(sizeof(tones) - 1u), cand);
                cnt++;
            }
        }
    } else {
        const mp_chord_def_t *ch = mp_chord_get(st->chord_idx);
        for (int i = 0; i < (int)ch->count; i++) {
            size_t len = strlen(tones);
            snprintf(tones + len, sizeof(tones) - len, "%s%s",
                     i ? " · " : "", mp_note_name((root + (int)ch->intervals[i]) % 12, flat));
        }
    }
    mp_font_draw_aligned(fb, MP_FONT_SM, RD_X, 132, RD_W, MP_ALIGN_LEFT,
                         tones, CH_C_SILVER, 255u);

    /* 4. Clean Flat Inline Selectors (ZERO grey pills!) */
    mp_gfx_hline(fb, RD_X, 156, RD_W, CH_C_RULE, 255u);

    /* Row 1: Root < C > */
    int r1y = 160 + (24 - sm_lh) / 2;
    mp_font_draw(fb, MP_FONT_SM, RD_X, r1y, en ? "ROOT" : "根音", CH_C_DIM, 255u);
    mp_font_draw(fb, MP_FONT_SM, RD_X + 106, r1y, "<",
                 (st->flash_ctrl == 1u) ? MP_C_ORANGE : CH_C_SILVER, 255u);
    mp_font_draw_aligned(fb, MP_FONT_SM, RD_X + 122, r1y, 78, MP_ALIGN_CENTER,
                         rname, MP_C_TEXT, 255u);
    mp_font_draw_aligned(fb, MP_FONT_SM, RD_X + 202, r1y, 22, MP_ALIGN_RIGHT, ">",
                         (st->flash_ctrl == 2u) ? MP_C_ORANGE : CH_C_SILVER, 255u);

    mp_gfx_hline(fb, RD_X, 186, RD_W, CH_C_RULE_SUB, 255u);

    /* Row 2: Scale / Quality < Maj > */
    int r2y = 190 + (24 - sm_lh) / 2;
    char qval[32];
    if (st->tab == 0u) {
        const mp_scale_def_t *sc = mp_scale_get(st->scale_idx);
        mp_font_draw(fb, MP_FONT_SM, RD_X, r2y, en ? "SCALE" : "调式", CH_C_DIM, 255u);
        snprintf(qval, sizeof(qval), "%s", en ? sc->name_en : sc->name_zh);
    } else {
        const mp_chord_def_t *ch = mp_chord_get(st->chord_idx);
        mp_font_draw(fb, MP_FONT_SM, RD_X, r2y, en ? "TYPE" : "色彩", CH_C_DIM, 255u);
        snprintf(qval, sizeof(qval), "%s", (ch->sym[0] != '\0') ? ch->sym : "Maj");
    }
    mp_font_draw(fb, MP_FONT_SM, RD_X + 68, r2y, "<",
                 (st->flash_ctrl == 3u) ? MP_C_ORANGE : CH_C_SILVER, 255u);
    mp_font_draw_aligned(fb, MP_FONT_SM, RD_X + 82, r2y, 126, MP_ALIGN_CENTER,
                         qval, MP_C_TEXT, 255u);
    mp_font_draw_aligned(fb, MP_FONT_SM, RD_X + 208, r2y, 16, MP_ALIGN_RIGHT, ">",
                 (st->flash_ctrl == 4u) ? MP_C_ORANGE : CH_C_SILVER, 255u);

    mp_gfx_hline(fb, RD_X, 216, RD_W, CH_C_RULE, 255u);

    /* 5. Flat Inline Action Row: ▶ 试听  |  进行 / 五度环 */
    int ay = 221 + (22 - sm_lh) / 2;
    bool play_hot = st->arp_active || (st->flash_ctrl == 5u);
    mp_gfx_fill_tri(fb, (float)(RD_X + 4), (float)(225),
                    (float)(RD_X + 4), (float)(239),
                    (float)(RD_X + 15), (float)(232),
                    play_hot ? CH_C_ORANGE_HI : MP_C_ORANGE, 255u);
    mp_font_draw(fb, MP_FONT_SM, RD_X + 22, ay, en ? "PLAY" : "试听",
                 play_hot ? MP_C_ORANGE : MP_C_TEXT, 255u);
    if (play_hot) {
        mp_gfx_fill_rect(fb, RD_X + 2, 244, 68, 2, MP_C_ORANGE);
    }

    mp_gfx_vline(fb, 344, 223, 18, CH_C_RULE, 220u);

    if (st->tab == 1u) {
        mp_font_draw(fb, MP_FONT_SM, 354, ay, en ? "PROG" : "进行", CH_C_SILVER, 255u);
        for (int i = 0; i < 4; i++) {
            bool is_cur = (i == ((st->prog_step + 3) % 4)) && (st->wheel_pulse > 0.05f);
            bool is_nxt = (i == st->prog_step);
            mp_gfx_fill_circle(fb, (float)(408 + i * 13), 232.0f,
                               is_cur ? 4.0f : 3.0f,
                               is_cur ? MP_C_ORANGE : (is_nxt ? CH_C_SILVER : CH_C_MUTED), 255u);
        }
    } else {
        mp_font_draw_aligned(fb, MP_FONT_SM, 350, ay, 106, MP_ALIGN_RIGHT,
                             st->wheel_fifths ? (en ? "RING · 5THS" : "五度环")
                                              : (en ? "RING · 12-T" : "半音环"),
                             CH_C_SILVER, 255u);
    }
}

static void draw_studio_keyboard(mp_canvas_t *fb, const chords_state_t *st,
                                 uint16_t active_mask, bool flat)
{
    int root = ((st->root_pc % 12) + 12) % 12;
    int live_pc = (st->last_key_midi >= 0) ? (st->last_key_midi % 12) : st->lit_pc;

    /* Recessed dark studio chassis bezel */
    mp_gfx_fill_round_rect(fb, KB_FRAME_X, KB_FRAME_Y, KB_FRAME_W, KB_FRAME_H, 12, CH_C_WELL);
    mp_gfx_stroke_round_rect(fb, KB_FRAME_X, KB_FRAME_Y, KB_FRAME_W, KB_FRAME_H, 12, 1, CH_C_BEZEL, 255u);

    /* Pass 1: 7 Glossy Ivory / Slate Natural Keys (C D E F G A B) */
    for (int wi = 0; wi < 7; wi++) {
        int pc = (int)k_white_pc[wi];
        bool is_root = (pc == root);
        bool is_in = (active_mask & (uint16_t)(1u << pc)) != 0u;
        bool is_live = (pc == live_pc);
        int kx = KB_X0 + wi * KB_W_STEP;

        if (is_live) {
            mp_gfx_fill_vgrad_round_rect(fb, kx, KB_Y0, KB_W_W, KB_W_H, 7, 0xFF6624u, 0xD43800u);
            mp_gfx_stroke_round_rect(fb, kx, KB_Y0, KB_W_W, KB_W_H, 7, 2, MP_C_WHITE, 230u);
        } else if (is_in) {
            mp_gfx_fill_vgrad_round_rect(fb, kx, KB_Y0, KB_W_W, KB_W_H, 7, 0xF4F2ECu, 0xD6D4CCu);
            mp_gfx_hline(fb, kx + 6, KB_Y0 + 1, KB_W_W - 12, MP_C_WHITE, 210u);
            mp_gfx_hline(fb, kx + 6, KB_Y0 + KB_W_H - 2, KB_W_W - 12, mp_rgb565(0x9FA2AAu), 190u);
        } else {
            mp_gfx_fill_vgrad_round_rect(fb, kx, KB_Y0, KB_W_W, KB_W_H, 7, 0x5B606Bu, 0x454953u);
            mp_gfx_hline(fb, kx + 6, KB_Y0 + 1, KB_W_W - 12, mp_rgb565(0x747985u), 140u);
        }

        /* Glowing #FF4C01 chord/scale tone indicator bead */
        float dot_cx = (float)(kx + KB_W_W / 2);
        float dot_cy = (float)(KB_Y0 + KB_W_H - 42);
        if (is_live) {
            mp_gfx_fill_circle(fb, dot_cx, dot_cy, 5.5f, MP_C_WHITE, 245u);
        } else if (is_root) {
            mp_gfx_fill_circle(fb, dot_cx, dot_cy, 10.5f, MP_C_ORANGE, 64u);
            mp_gfx_fill_circle(fb, dot_cx, dot_cy, 6.2f, MP_C_ORANGE, 255u);
            mp_gfx_fill_circle(fb, dot_cx, dot_cy, 2.0f, MP_C_WHITE, 255u);
        } else if (is_in) {
            mp_gfx_fill_circle(fb, dot_cx, dot_cy, 8.0f, MP_C_ORANGE, 44u);
            mp_gfx_fill_circle(fb, dot_cx, dot_cy, 4.6f, MP_C_ORANGE, 255u);
        }

        uint16_t lcol = is_live ? MP_C_WHITE
                      : is_root ? MP_C_ORANGE
                      : is_in   ? CH_C_INK_DARK
                                : mp_rgb565(0x23262Du);
        mp_font_draw_aligned(fb, MP_FONT_SM, kx, KB_Y0 + KB_W_H - 25, KB_W_W, MP_ALIGN_CENTER,
                             mp_note_name(pc, flat), lcol, 255u);
    }

    /* Pass 2: 5 Elevated Glossy Obsidian Accidental Keys (C# D# F# G# A#) */
    for (int bi = 0; bi < 5; bi++) {
        int pc = (int)k_black_pc[bi];
        bool is_root = (pc == root);
        bool is_in = (active_mask & (uint16_t)(1u << pc)) != 0u;
        bool is_live = (pc == live_pc);
        int bx = black_key_x(bi);

        /* Recessed pure-black housing shadow */
        mp_gfx_fill_round_rect(fb, bx - 2, KB_Y0, KB_B_W + 4, KB_B_H + 4, 7, MP_C_BG);

        if (is_live) {
            mp_gfx_fill_vgrad_round_rect(fb, bx, KB_Y0, KB_B_W, KB_B_H, 6, 0xFF6624u, 0xC63400u);
            mp_gfx_stroke_round_rect(fb, bx, KB_Y0, KB_B_W, KB_B_H, 6, 2, MP_C_WHITE, 230u);
        } else {
            uint32_t top_c = is_in ? 0x2B2F39u : 0x1D1F26u;
            uint32_t bot_c = is_in ? 0x14161Bu : 0x0E0F13u;
            mp_gfx_fill_vgrad_round_rect(fb, bx, KB_Y0, KB_B_W, KB_B_H, 6, top_c, bot_c);
            /* Glossy lower-key chamfer sheen */
            mp_gfx_fill_round_rect(fb, bx + 4, KB_Y0 + KB_B_H - 12, KB_B_W - 8, 6, 2,
                                   is_in ? mp_rgb565(0x363B48u) : mp_rgb565(0x22252Eu));
            if (is_root || is_in) {
                mp_gfx_stroke_round_rect(fb, bx, KB_Y0, KB_B_W, KB_B_H, 6,
                                         is_root ? 2 : 1, MP_C_ORANGE, 240u);
            } else {
                mp_gfx_stroke_round_rect(fb, bx, KB_Y0, KB_B_W, KB_B_H, 6, 1,
                                         mp_rgb565(0x2F333Du), 210u);
            }
        }

        /* Glowing #FF4C01 indicator bead on black key */
        float dot_cx = (float)(bx + KB_B_W / 2);
        float dot_cy = (float)(KB_Y0 + 22);
        if (is_live) {
            mp_gfx_fill_circle(fb, dot_cx, dot_cy, 4.5f, MP_C_WHITE, 245u);
        } else if (is_root) {
            mp_gfx_fill_circle(fb, dot_cx, dot_cy, 8.5f, MP_C_ORANGE, 75u);
            mp_gfx_fill_circle(fb, dot_cx, dot_cy, 5.2f, MP_C_ORANGE, 255u);
            mp_gfx_fill_circle(fb, dot_cx, dot_cy, 1.8f, MP_C_WHITE, 255u);
        } else if (is_in) {
            mp_gfx_fill_circle(fb, dot_cx, dot_cy, 4.0f, MP_C_ORANGE, 255u);
        }

        uint16_t lcol = (is_live || is_root || is_in) ? MP_C_TEXT : CH_C_DIM;
        mp_font_draw_aligned(fb, MP_FONT_SM, bx, KB_Y0 + 44, KB_B_W, MP_ALIGN_CENTER,
                             mp_note_name(pc, flat), lcol, 255u);
    }
}

static void draw_slim_bottom_tabs(mp_canvas_t *fb, bool en, uint8_t active_tab)
{
    const char *tabs[] = {en ? "Scale" : "音阶键盘", en ? "Chords" : "和弦库"};
    mp_compact_tabs(fb, tabs, 2, active_tab);
}

static void ch_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb)
{
    if (!ctx || !state || !fb || !fb->pixels) return;
    const chords_state_t *st = (const chords_state_t *)state;
    bool en = ctx->lang_en;
    bool flat = (ctx->store && ctx->store->octave_note_spell == 2u);
    uint8_t oct = (st->octave >= 3u && st->octave <= 5u) ? st->octave : 4u;

    mp_canvas_clear(fb, CH_C_BG);

    int sm_lh = mp_font_line_height(MP_TYPE_CAPTION);
    mp_compact_header_left(fb, en ? "OCTAVE CHORD" : "OCTAVE 和弦", 330, MP_C_TEXT);

    char oct_num[32];
    snprintf(oct_num, sizeof(oct_num), "%u", (unsigned)oct);
    const char *oct_lbl = en ? "OCT " : "八度 ";
    int num_w = mp_font_measure(MP_FONT_SM, oct_num);
    int lbl_w = mp_font_measure(MP_FONT_SM, oct_lbl);
    int ox = 452 - (lbl_w + num_w);
    mp_font_draw(fb, MP_FONT_SM, ox, 28 - sm_lh / 2, oct_lbl, CH_C_SILVER, 255u);
    mp_font_draw(fb, MP_FONT_SM, ox + lbl_w, 28 - sm_lh / 2, oct_num,
                 (st->flash_ctrl == 6u) ? CH_C_ORANGE_HI : MP_C_ORANGE, 255u);
    mp_gfx_hline(fb, 26, 48, 428, CH_C_RULE, 255u);

    /* Upper Harmonic Stage (y=52..246) */
    uint16_t active_mask = ch_active_pc_mask(st);
    draw_harmonic_wheel(fb, st, active_mask, flat);
    draw_right_readout(fb, st, en, flat);

    /* Lower Staggered Studio Piano Keyboard (x=26..454, y=256..424) */
    draw_studio_keyboard(fb, st, active_mask, flat);

    /* Slim Flat Bottom Tab Line */
    draw_slim_bottom_tabs(fb, en, st->tab);
}

static bool ch_mcp_cmd(mp_ctx_t *ctx, void *state, const char *action, int32_t p1, const char *p2, char *reply, size_t cap)
{
    (void)p2;
    chords_state_t *st = (chords_state_t *)state;
    if (!ctx || !st || !action) return false;
    if (strcmp(action, "chord_play") == 0) {
        if (p1 >= 0) {
            st->root_pc = ((int)p1 % 12 + 12) % 12;
        }
        st->tab = 1u;
        ch_start_arpeggio(ctx, st);
        if (reply && cap > 0u) snprintf(reply, cap, "chord played");
        return true;
    }
    if (strcmp(action, "drone_start") == 0) {
        int midi = (p1 >= 24 && p1 <= 96) ? (int)p1 : (ch_octave_base_midi(st) + st->root_pc);
        uint16_t a4 = (ctx->store && ctx->store->octave_a4_hz >= 415u && ctx->store->octave_a4_hz <= 446u)
                    ? ctx->store->octave_a4_hz : 440u;
        float hz = mp_dsp_midi_to_hz((float)midi, a4);
        if (ctx->audio) mp_audio_set_drone(ctx->audio, true, hz, MP_DRONE_TANPURA);
        if (reply && cap > 0u) snprintf(reply, cap, "drone started");
        return true;
    }
    if (strcmp(action, "drone_stop") == 0) {
        if (ctx->audio) {
            mp_audio_set_drone(ctx->audio, false, ctx->audio->drone_root_hz, ctx->audio->drone_timbre);
        }
        if (reply && cap > 0u) snprintf(reply, cap, "drone stopped");
        return true;
    }
    return false;
}

const mp_app_desc_t mp_app_chords = {
    .id = MP_APP_CHORDS,
    .slug = "chords",
    .name_zh = "音阶和弦",
    .name_en = "Chords",
    .icon = MP_ICO_CHORDS,
    .page = 3,
    .slot = 2,
    .flags = MP_APP_FLAG_NO_EDGE_BACK,
    .state_size = sizeof(chords_state_t),
    .on_enter = ch_enter,
    .on_exit = ch_exit,
    .on_input = ch_input,
    .on_tick = ch_tick,
    .on_render = ch_render,
    .on_mcp_cmd = ch_mcp_cmd,
};
