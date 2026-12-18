// SPDX-License-Identifier: Apache-2.0
/* Standalone host shim: UI sound cue vocabulary. */
#ifndef MOSAICO_UI_CUE_H
#define MOSAICO_UI_CUE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    MOSAICO_UI_CUE_TAP = 0,
    MOSAICO_UI_CUE_KEY,
    MOSAICO_UI_CUE_MODE_NEXT,
    MOSAICO_UI_CUE_MODE_PREV,
    MOSAICO_UI_CUE_STYLE,
    MOSAICO_UI_CUE_PANEL_OPEN,
    MOSAICO_UI_CUE_PANEL_CLOSE,
    MOSAICO_UI_CUE_VOL,
    MOSAICO_UI_CUE_CONFIRM,
    MOSAICO_UI_CUE_ERROR,
    MOSAICO_UI_CUE_VOICE_BEGIN,
    MOSAICO_UI_CUE_VOICE_END,
    MOSAICO_UI_CUE_WAKE,
    MOSAICO_UI_CUE_BOOT,
    MOSAICO_UI_CUE_COUNT,
} mosaico_ui_cue_t;

#define MOSAICO_UI_CUE_SAMPLE_RATE_HZ 16000u

#ifdef __cplusplus
}
#endif
#endif /* MOSAICO_UI_CUE_H */
