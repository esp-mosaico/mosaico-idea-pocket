// SPDX-License-Identifier: Apache-2.0
/* Standalone host shim: product descriptor contract (ABI v3). */
#ifndef MOSAICO_PRODUCT_H
#define MOSAICO_PRODUCT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "mosaico_content_adapter.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MOSAICO_PRODUCT_ABI_VERSION                 3u
#define MOSAICO_PRODUCT_EVENT_PAYLOAD_CAPACITY      96u
#define MOSAICO_PRODUCT_VOICE_TEXT_CAPACITY         88u
#define MOSAICO_PRODUCT_FRAME_INTERVAL_DEFAULT_MS   1000u
#define MOSAICO_PRODUCT_FRAME_INTERVAL_MIN_MS       16u
#define MOSAICO_PRODUCT_FRAME_INTERVAL_MAX_MS       60000u

typedef enum {
    MOSAICO_PRODUCT_CAP_EVENTS             = 1u << 0,
    MOSAICO_PRODUCT_CAP_TAP                = 1u << 1,
    MOSAICO_PRODUCT_CAP_GESTURE            = 1u << 2,
    MOSAICO_PRODUCT_CAP_FRAME              = 1u << 3,
    MOSAICO_PRODUCT_CAP_VOICE              = 1u << 4,
    MOSAICO_PRODUCT_CAP_MODAL              = 1u << 5,
    MOSAICO_PRODUCT_CAP_SCENE              = 1u << 6,
    MOSAICO_PRODUCT_CAP_BOUNDED_NAVIGATION = 1u << 7,
} mosaico_product_capability_t;

#define MOSAICO_PRODUCT_CAPABILITY_MASK \
    (MOSAICO_PRODUCT_CAP_EVENTS | MOSAICO_PRODUCT_CAP_TAP | \
     MOSAICO_PRODUCT_CAP_GESTURE | MOSAICO_PRODUCT_CAP_FRAME | \
     MOSAICO_PRODUCT_CAP_VOICE | MOSAICO_PRODUCT_CAP_MODAL | \
     MOSAICO_PRODUCT_CAP_SCENE | MOSAICO_PRODUCT_CAP_BOUNDED_NAVIGATION)

typedef enum {
    MOSAICO_PRODUCT_EVENT_NONE = 0,
    MOSAICO_PRODUCT_EVENT_INVALIDATE = 1,
    MOSAICO_PRODUCT_EVENT_NETWORK = 2,
    MOSAICO_PRODUCT_EVENT_TIME_SYNC = 3,
    MOSAICO_PRODUCT_EVENT_SENSOR = 4,
    MOSAICO_PRODUCT_EVENT_MODE = 5,
    MOSAICO_PRODUCT_EVENT_STYLE = 6,
    MOSAICO_PRODUCT_EVENT_THEME = 7,
    MOSAICO_PRODUCT_EVENT_ACTIVITY = 8,
    MOSAICO_PRODUCT_EVENT_PANEL = 9,
    MOSAICO_PRODUCT_EVENT_POWER = 10,
    MOSAICO_PRODUCT_EVENT_VOICE = 11,
    MOSAICO_PRODUCT_EVENT_BRIGHTNESS = 12,
    MOSAICO_PRODUCT_EVENT_VOLUME = 13,
    MOSAICO_PRODUCT_EVENT_CUSTOM_BASE = 0x8000,
} mosaico_product_event_type_t;

typedef enum {
    MOSAICO_PRODUCT_EVENT_FLAG_NONE = 0,
    MOSAICO_PRODUCT_EVENT_FLAG_INVALIDATE_CONTENT = 1u << 0,
    MOSAICO_PRODUCT_EVENT_FLAG_INVALIDATE_PANEL = 1u << 1,
} mosaico_product_event_flag_t;

typedef struct mosaico_product_event {
    uint16_t type;
    uint16_t flags;
    uint32_t timestamp_ms;
    uint16_t payload_size;
    uint16_t reserved;
    uint8_t payload[MOSAICO_PRODUCT_EVENT_PAYLOAD_CAPACITY];
} mosaico_product_event_t;

typedef struct mosaico_product_navigation_payload {
    uint8_t previous_mode;
    uint8_t mode;
    uint8_t previous_style;
    uint8_t style;
} mosaico_product_navigation_payload_t;

typedef struct mosaico_product_value_payload {
    uint8_t previous_value;
    uint8_t value;
    uint8_t reserved[2];
} mosaico_product_value_payload_t;

typedef enum {
    MOSAICO_PRODUCT_ACTIVITY_TOUCH = 0,
    MOSAICO_PRODUCT_ACTIVITY_KEY = 1,
    MOSAICO_PRODUCT_ACTIVITY_SENSOR = 2,
    MOSAICO_PRODUCT_ACTIVITY_VOICE = 3,
} mosaico_product_activity_source_t;

typedef struct mosaico_product_activity_payload {
    int16_t x;
    int16_t y;
    uint8_t source;
    uint8_t pressed;
} mosaico_product_activity_payload_t;

typedef struct mosaico_product_panel_payload {
    uint8_t open;
    uint8_t reserved[3];
} mosaico_product_panel_payload_t;

typedef struct mosaico_product_power_payload {
    uint8_t off;
    uint8_t external_power;
    uint8_t reserved[2];
} mosaico_product_power_payload_t;

typedef enum {
    MOSAICO_PRODUCT_GESTURE_LEFT = 0,
    MOSAICO_PRODUCT_GESTURE_RIGHT = 1,
    MOSAICO_PRODUCT_GESTURE_UP = 2,
    MOSAICO_PRODUCT_GESTURE_DOWN = 3,
} mosaico_product_gesture_direction_t;

typedef enum {
    MOSAICO_PRODUCT_GESTURE_OUTCOME_CONTENT = 0,
    MOSAICO_PRODUCT_GESTURE_OUTCOME_COMMITTED = 1,
    MOSAICO_PRODUCT_GESTURE_OUTCOME_REBOUNDED = 2,
    MOSAICO_PRODUCT_GESTURE_OUTCOME_ADJUSTED = 3,
} mosaico_product_gesture_outcome_t;

typedef struct mosaico_product_gesture_event {
    int16_t start_x;
    int16_t start_y;
    int16_t end_x;
    int16_t end_y;
    int16_t delta_x;
    int16_t delta_y;
    uint8_t direction;
    uint8_t handled_by_system;
    uint8_t outcome;
    uint8_t reserved;
} mosaico_product_gesture_event_t;

typedef enum {
    MOSAICO_PRODUCT_VOICE_OFFLINE = 0,
    MOSAICO_PRODUCT_VOICE_CONNECTING = 1,
    MOSAICO_PRODUCT_VOICE_ACTIVATION = 2,
    MOSAICO_PRODUCT_VOICE_READY = 3,
    MOSAICO_PRODUCT_VOICE_LISTENING = 4,
    MOSAICO_PRODUCT_VOICE_PROCESSING = 5,
    MOSAICO_PRODUCT_VOICE_SPEAKING = 6,
    MOSAICO_PRODUCT_VOICE_USER_TEXT = 7,
    MOSAICO_PRODUCT_VOICE_ASSISTANT_TEXT = 8,
    MOSAICO_PRODUCT_VOICE_ERROR = 9,
    MOSAICO_PRODUCT_VOICE_WAKE = 10,
} mosaico_product_voice_status_t;

typedef enum {
    MOSAICO_PRODUCT_VOICE_SOURCE_MANUAL_PTT = 0,
    MOSAICO_PRODUCT_VOICE_SOURCE_WAKE_WORD = 1,
} mosaico_product_voice_source_t;

typedef struct mosaico_product_voice_event {
    uint8_t status;
    uint8_t reserved[3];
    char text[MOSAICO_PRODUCT_VOICE_TEXT_CAPACITY];
} mosaico_product_voice_event_t;

typedef enum {
    MOSAICO_PRODUCT_MANUAL_PTT_DEFAULT = 0,
    MOSAICO_PRODUCT_MANUAL_PTT_DENY = 1,
    MOSAICO_PRODUCT_MANUAL_PTT_ALLOW = 2,
    MOSAICO_PRODUCT_MANUAL_PTT_PRESS_TO_TALK = 3,
} mosaico_product_manual_ptt_policy_t;

typedef enum {
    MOSAICO_PRODUCT_NAV_TOAST_DEFAULT = 0,
    MOSAICO_PRODUCT_NAV_TOAST_HIDDEN = 1,
} mosaico_product_nav_toast_policy_t;

typedef struct mosaico_product_policy {
    uint32_t frame_interval_ms;
    uint8_t receive_system_gestures;
    uint8_t manual_ptt_policy;
    uint8_t owns_voice_ui;
    uint8_t nav_toast_policy;
} mosaico_product_policy_t;

typedef enum {
    MOSAICO_PRODUCT_IDLE_SLEEP_DEFAULT = 0,
    MOSAICO_PRODUCT_IDLE_SLEEP_DISABLED = 1,
    MOSAICO_PRODUCT_IDLE_SLEEP_ALWAYS = 2,
    MOSAICO_PRODUCT_IDLE_SLEEP_NEVER = 3,
} mosaico_product_idle_sleep_policy_t;

typedef struct mosaico_product_power_policy {
    uint8_t idle_sleep_policy;
    uint8_t idle_sleep_minutes;
    uint8_t reserved[2];
} mosaico_product_power_policy_t;

typedef enum {
    MOSAICO_PRODUCT_KEY_SYSTEM_DEFAULT = 0,
    MOSAICO_PRODUCT_KEY_CONTENT_EXCLUSIVE = 1,
    MOSAICO_PRODUCT_KEY_CONTENT_CHORD_PTT = 2,
} mosaico_product_key_policy_t;

typedef struct mosaico_product_input_policy {
    uint8_t key_policy;
    uint8_t reserved[3];
} mosaico_product_input_policy_t;

typedef struct mosaico_product_navigation_policy {
    uint8_t default_style[MOSAICO_SPEC_MAX_MODES];
    uint8_t product_owned_style_mode_mask;
    uint8_t reserved[1];
} mosaico_product_navigation_policy_t;

struct esp_gsp_event;

typedef struct mosaico_product_ops {
    void (*on_start)(void *context);
    void (*on_stop)(void *context);
    void (*on_event)(void *context, const mosaico_product_event_t *event);
    bool (*on_tap)(void *context, const mosaico_ctx_t *ctx, int16_t x, int16_t y);
    bool (*on_gesture)(void *context, const mosaico_ctx_t *ctx,
                       const mosaico_product_gesture_event_t *gesture);
    void (*on_frame)(void *context, const mosaico_ctx_t *ctx,
                     uint32_t now_ms, uint32_t elapsed_ms);
    void (*on_voice)(void *context, const mosaico_product_voice_event_t *voice);
    bool (*voice_allowed)(void *context, mosaico_product_voice_source_t source);
    bool (*on_scene_event)(void *context, const mosaico_ctx_t *ctx,
                           const struct esp_gsp_event *event);
} mosaico_product_ops_t;

typedef struct mosaico_product_descriptor {
    uint32_t abi_version;
    uint32_t struct_size;
    const mosaico_content_adapter_t *legacy_ui;
    const mosaico_product_ops_t *ops;
    void *context;
    uint32_t capabilities;
    mosaico_product_policy_t policy;
#ifdef __cplusplus
    alignas(void *) mosaico_product_power_policy_t power;
    alignas(void *) mosaico_product_input_policy_t input;
    alignas(void *) mosaico_product_navigation_policy_t navigation;
#else
    _Alignas(void *) mosaico_product_power_policy_t power;
    _Alignas(void *) mosaico_product_input_policy_t input;
    _Alignas(void *) mosaico_product_navigation_policy_t navigation;
#endif
} mosaico_product_descriptor_t;

bool mosaico_product_validate(const mosaico_product_descriptor_t *product,
                              const char **reason);
void mosaico_product_descriptor_from_legacy(mosaico_product_descriptor_t *out,
                                            const mosaico_content_adapter_t *adapter);
void mosaico_product_event_init(mosaico_product_event_t *event,
                                mosaico_product_event_type_t type,
                                uint32_t timestamp_ms);
bool mosaico_product_event_set_payload(mosaico_product_event_t *event,
                                       const void *payload,
                                       size_t payload_size);
bool mosaico_product_event_set_text(mosaico_product_event_t *event,
                                    const char *text);

#ifdef __cplusplus
}
#endif
#endif /* MOSAICO_PRODUCT_H */
