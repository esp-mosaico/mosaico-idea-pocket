// SPDX-License-Identifier: Apache-2.0
#include "mp_music_theory.h"

#include <string.h>

static const char *const k_sharp[12] = {"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};
static const char *const k_flat[12]  = {"C","Db","D","Eb","E","F","Gb","G","Ab","A","Bb","B"};

static const mp_scale_def_t k_scales[MP_SCALE_COUNT] = {
    {"自然大调",   "Major",        0x0AB5u}, /* 0,2,4,5,7,9,11 */
    {"自然小调",   "Natural Min",  0x05ADu}, /* 0,2,3,5,7,8,10 */
    {"和声小调",   "Harmonic Min", 0x09ADu}, /* 0,2,3,5,7,8,11 */
    {"旋律小调",   "Melodic Min",  0x0AADu}, /* 0,2,3,5,7,9,11 */
    {"多利亚",     "Dorian",       0x06ADu}, /* 0,2,3,5,7,9,10 */
    {"弗里吉亚",   "Phrygian",     0x05ABu}, /* 0,1,3,5,7,8,10 */
    {"利底亚",     "Lydian",       0x0AD5u}, /* 0,2,4,6,7,9,11 */
    {"混合利底亚", "Mixolydian",   0x06B5u}, /* 0,2,4,5,7,9,10 */
    {"洛克利亚",   "Locrian",      0x056Bu}, /* 0,1,3,5,6,8,10 */
    {"大调五声",   "Maj Penta",    0x0295u}, /* 0,2,4,7,9 */
    {"小调五声",   "Min Penta",    0x04A9u}, /* 0,3,5,7,10 */
    {"布鲁斯",     "Blues",        0x04E9u}, /* 0,3,5,6,7,10 */
    {"全音阶",     "Whole Tone",   0x0555u}, /* 0,2,4,6,8,10 */
    {"半音阶",     "Chromatic",    0x0FFFu},
};

static const mp_chord_def_t k_chords[MP_CHORD_COUNT] = {
    {"",      "大三",   {0, 4, 7, 255, 255}, 3},
    {"m",     "小三",   {0, 3, 7, 255, 255}, 3},
    {"dim",   "减三",   {0, 3, 6, 255, 255}, 3},
    {"aug",   "增三",   {0, 4, 8, 255, 255}, 3},
    {"sus2",  "挂二",   {0, 2, 7, 255, 255}, 3},
    {"sus4",  "挂四",   {0, 5, 7, 255, 255}, 3},
    {"5",     "强力五", {0, 7, 12, 255, 255}, 3},
    {"6",     "大六",   {0, 4, 7, 9, 255}, 4},
    {"m6",    "小六",   {0, 3, 7, 9, 255}, 4},
    {"7",     "属七",   {0, 4, 7, 10, 255}, 4},
    {"maj7",  "大七",   {0, 4, 7, 11, 255}, 4},
    {"m7",    "小七",   {0, 3, 7, 10, 255}, 4},
    {"dim7",  "减七",   {0, 3, 6, 9, 255}, 4},
    {"m7b5",  "半减七", {0, 3, 6, 10, 255}, 4},
    {"add9",  "加九",   {0, 4, 7, 14, 255}, 4},
};

static const mp_prog_def_t k_progs[MP_PROG_COUNT] = {
    {"I - V - vi - IV",    {0, 7, 9, 5},  {0, 0, 1, 0}},
    {"ii - V - I - vi",    {2, 7, 0, 9},  {11, 9, 10, 11}},
    {"I - vi - IV - V",    {0, 9, 5, 7},  {0, 1, 0, 9}},
    {"I - IV - V - I",     {0, 5, 7, 0},  {0, 0, 0, 0}},
    {"i - VI - III - VII", {0, 8, 3, 10}, {1, 0, 0, 0}},
    {"I7 - IV7 - V7 - I7", {0, 5, 7, 0},  {9, 9, 9, 9}},
};

const char *mp_note_name(int pc, bool use_flat)
{
    int i = ((pc % 12) + 12) % 12;
    return use_flat ? k_flat[i] : k_sharp[i];
}

const mp_scale_def_t *mp_scale_get(int idx)
{
    if (idx < 0 || idx >= MP_SCALE_COUNT) return &k_scales[0];
    return &k_scales[idx];
}

const mp_chord_def_t *mp_chord_get(int idx)
{
    if (idx < 0 || idx >= MP_CHORD_COUNT) return &k_chords[0];
    return &k_chords[idx];
}

const mp_prog_def_t *mp_prog_get(int idx)
{
    if (idx < 0 || idx >= MP_PROG_COUNT) return &k_progs[0];
    return &k_progs[idx];
}

int mp_string_open_midi(bool is_uku, int string_idx)
{
    static const int k_gtr[6] = {40, 45, 50, 55, 59, 64}; /* E2 A2 D3 G3 B3 E4 */
    static const int k_uku[4] = {67, 60, 64, 69};         /* G4 C4 E4 A4 */
    if (is_uku) return k_uku[(string_idx >= 0 && string_idx < 4) ? string_idx : 0];
    return k_gtr[(string_idx >= 0 && string_idx < 6) ? string_idx : 0];
}

void mp_chord_voicing(int root_pc, int chord_idx, bool is_uku, mp_voicing_t *out)
{
    if (!out) return;
    memset(out, 0, sizeof(*out));
    root_pc = ((root_pc % 12) + 12) % 12;
    const mp_chord_def_t *ch = mp_chord_get(chord_idx);
    uint16_t mask = 0;
    for (int i = 0; i < ch->count; i++) {
        mask |= (uint16_t)(1u << ((root_pc + ch->intervals[i]) % 12));
    }

    int nstr = is_uku ? 4 : 6;
    out->string_count = (uint8_t)nstr;

    /* Find lowest-position playable fingering within a 4-fret hand window */
    int best_score = -9999;
    int8_t best_frets[6] = {-1,-1,-1,-1,-1,-1};
    int best_base = 1;

    for (int pos = 0; pos <= 9; pos++) {
        int8_t cand[6] = {-1,-1,-1,-1,-1,-1};
        uint16_t covered = 0;
        int played = 0;
        int min_nz = 99;
        int max_f = 0;
        bool has_root_bass = false;

        for (int s = 0; s < nstr; s++) {
            int open_pc = mp_string_open_midi(is_uku, s) % 12;
            int best_f = -1;
            /* Check open string first if pos == 0 */
            if (pos == 0 && (mask & (1u << open_pc))) {
                best_f = 0;
            }
            if (best_f < 0) {
                int lo = (pos == 0) ? 1 : pos;
                int hi = lo + 3;
                for (int f = lo; f <= hi; f++) {
                    int pc = (open_pc + f) % 12;
                    if (mask & (1u << pc)) {
                        /* Prefer root on lowest played string */
                        if (played == 0 && pc == root_pc) { best_f = f; break; }
                        if (best_f < 0) best_f = f;
                    }
                }
            }
            if (best_f >= 0) {
                int pc = (open_pc + best_f) % 12;
                if (played == 0 && pc == root_pc) has_root_bass = true;
                cand[s] = (int8_t)best_f;
                covered |= (uint16_t)(1u << pc);
                played++;
                if (best_f > 0 && best_f < min_nz) min_nz = best_f;
                if (best_f > max_f) max_f = best_f;
            }
        }
        int uniq = 0;
        for (int b = 0; b < 12; b++) if (covered & (1u << b)) uniq++;
        int score = uniq * 45 + played * 16 + (played >= 3 ? 40 : 0) + (has_root_bass ? 18 : 0) - pos * 3;
        if (score > best_score) {
            best_score = score;
            memcpy(best_frets, cand, sizeof(best_frets));
            best_base = (max_f <= 4) ? 1 : min_nz;
        }
    }
    memcpy(out->frets, best_frets, sizeof(out->frets));
    out->base_fret = (uint8_t)best_base;
}

const char *mp_classify_voice_type(int lo_midi, int hi_midi, bool en)
{
    if (lo_midi <= 0 || hi_midi <= lo_midi) return en ? "Sing to Detect" : "发声以检测音域";
    int mid = (lo_midi + hi_midi) / 2;
    if (mid < 49) return en ? "Bass" : "男低音 Bass";
    if (mid < 54) return en ? "Baritone" : "男中音 Baritone";
    if (mid < 59) return en ? "Tenor" : "男高音 Tenor";
    if (mid < 64) return en ? "Alto" : "女低音 Alto";
    if (mid < 69) return en ? "Mezzo-Soprano" : "女中音 Mezzo";
    return en ? "Soprano" : "女高音 Soprano";
}
