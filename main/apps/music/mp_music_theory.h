// SPDX-License-Identifier: Apache-2.0
/**
 * OCTAVE Music Theory Engine:
 *  - 14 scales, 15 chord qualities, 6 progressions
 *  - Algorithmic + open Guitar (6-string) & Ukulele (4-string) chord voicings
 *  - Voice range classifier & Ear training intervals
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MP_SCALE_COUNT 14
#define MP_CHORD_COUNT 15
#define MP_PROG_COUNT  6

typedef struct {
    const char *name_zh;
    const char *name_en;
    uint16_t mask12; /* bit 0 = root .. bit 11 = maj7 */
} mp_scale_def_t;

typedef struct {
    const char *sym;
    const char *name_zh;
    uint8_t intervals[5]; /* semitones from root; 0xFF = unused */
    uint8_t count;
} mp_chord_def_t;

typedef struct {
    const char *name;
    uint8_t deg_semi[4];   /* root offset in semitones */
    uint8_t chord_idx[4];  /* index into k_chords */
} mp_prog_def_t;

typedef struct {
    int8_t frets[6]; /* -1 = mute, 0 = open, 1..15 = fret */
    uint8_t base_fret;
    uint8_t string_count; /* 6 for guitar, 4 for ukulele */
} mp_voicing_t;

const char *mp_note_name(int pc, bool use_flat);
const mp_scale_def_t *mp_scale_get(int idx);
const mp_chord_def_t *mp_chord_get(int idx);
const mp_prog_def_t *mp_prog_get(int idx);

/* Generate playable chord fingering for Guitar (is_uku=false) or Ukulele (is_uku=true). */
void mp_chord_voicing(int root_pc, int chord_idx, bool is_uku, mp_voicing_t *out);
/* Return open-string MIDI pitches (Guitar: 40,45,50,55,59,64; Ukulele: 67,60,64,69). */
int mp_string_open_midi(bool is_uku, int string_idx);
/* Classify vocal range midpoint/span into Bass/Baritone/Tenor/Alto/Mezzo/Soprano. */
const char *mp_classify_voice_type(int lo_midi, int hi_midi, bool en);

#ifdef __cplusplus
}
#endif
