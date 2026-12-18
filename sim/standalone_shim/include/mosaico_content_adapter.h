// SPDX-License-Identifier: Apache-2.0
/* Standalone host shim: content-adapter contract types (ABI v3). */
#ifndef MOSAICO_CONTENT_ADAPTER_H
#define MOSAICO_CONTENT_ADAPTER_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MOSAICO_SPEC_MAX_MODES       6
#define MOSAICO_SPEC_MAX_STYLES      8
#define MOSAICO_SPEC_MAX_GUIDE_LINES 3

typedef struct {
    uint8_t blue;
    uint8_t green;
    uint8_t red;
} mosaico_adapter_color_t;

typedef struct {
    const char *key;
    const char *zh;
    const char *en;
    mosaico_adapter_color_t acc;
    const char *tag_zh;
    const char *tag_en;
} mosaico_theme_t;

typedef struct {
    const char *zh;
    const char *en;
} mosaico_style_name_t;

typedef struct {
    const char *zh;
    const char *en;
    uint8_t styles;
    const mosaico_style_name_t *style_names;
    uint8_t style_name_count;
} mosaico_mode_t;

typedef enum {
    MOSAICO_SENSE_SHAKE = 0,
    MOSAICO_SENSE_TILT,
    MOSAICO_SENSE_KNOCK,
    MOSAICO_SENSE_CLAP,
    MOSAICO_SENSE_BLOW,
    MOSAICO_SENSE_PICKUP,
} mosaico_sense_evt_t;

typedef struct {
    uint8_t mode;
    uint8_t style;
    bool lang_en;
    mosaico_adapter_color_t acc;
} mosaico_ctx_t;

typedef struct {
    const char *zh;
    const char *en;
    const char *sub_zh;
    const char *sub_en;
} mosaico_guide_line_t;

typedef struct {
    const char *id;
    const char *version;
    const mosaico_theme_t *themes;
    uint8_t theme_count;
    uint8_t default_theme;
    const mosaico_mode_t *modes;
    uint8_t mode_count;
    const mosaico_adapter_color_t *style_accents;
    uint8_t style_accent_count;
    void (*content_update)(const mosaico_ctx_t *ctx);
    void (*on_center_tap)(const mosaico_ctx_t *ctx);
    void (*on_sense)(mosaico_sense_evt_t evt, const mosaico_ctx_t *ctx);
    const char *guide_title_zh;
    const char *guide_title_en;
    const mosaico_guide_line_t *guide_lines;
    uint8_t guide_line_count;
} mosaico_content_adapter_t;

bool mosaico_content_adapter_validate(const mosaico_content_adapter_t *adapter,
                                      const char **reason);

#ifdef __cplusplus
}
#endif
#endif /* MOSAICO_CONTENT_ADAPTER_H */
