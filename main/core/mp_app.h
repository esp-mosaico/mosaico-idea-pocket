// SPDX-License-Identifier: Apache-2.0
/**
 * Unified Mosaico Pocket application contract, legacy 36-slot registry IDs (38 apps total with components),
 * events, live sensor/subboard snapshots, and shared runtime context.
 */
#pragma once

#include "mp_gfx.h"
#include "mp_icons.h"
#include "mp_ui.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MP_APP_STATE_ARENA_BYTES (64u * 1024u)
#define MP_DESKTOP_PAGES         6   /* Built-in pages */
#define MP_PAGE_CAP              8
#define MP_APP_LIMIT             (MP_PAGE_CAP * MP_APPS_PER_PAGE)
#define MP_APPS_PER_PAGE         6
#define MP_ECHO_SLOTS            8
#define MP_COUNTDOWN_MAX         6
#define MP_HABIT_COUNT           4
#define MP_SW_LAP_MAX            20
#define MP_SWATCH_MAX            8

typedef enum {
    /* Page 1: AI Vision & Core */
    MP_APP_XIAOZHI = 0,
    MP_APP_CAMERA,
    MP_APP_VAULT,
    MP_APP_CLOCK,
    MP_APP_CALENDAR,
    MP_APP_ECHO,
    /* Page 2: Focus & Wellness */
    MP_APP_FOCUS,
    MP_APP_WELLNESS,
    MP_APP_BREATHE,
    MP_APP_NOISE,
    MP_APP_STREAK,
    MP_APP_LIGHT,
    /* Page 3: Sensors & Utility */
    MP_APP_LEVEL,
    MP_APP_METERS,
    MP_APP_REMOTE,
    MP_APP_WORKOUT,
    MP_APP_LUCKY,
    MP_APP_SCORE,
    /* Page 4: OCTAVE Music Workstation */
    MP_APP_TUNER,
    MP_APP_BEAT,
    MP_APP_CHORDS,
    MP_APP_FRET,
    MP_APP_SCOPE,
    MP_APP_EAR,
    /* Page 5: Physics Desk & Fidget */
    MP_APP_LIQUID,
    MP_APP_SILK,
    MP_APP_KINETIC,
    MP_APP_PLANT,
    MP_APP_FIDGET,
    MP_APP_MORSE,
    /* Page 6: Games & System */
    MP_APP_NEON_RAIN,
    MP_APP_COPYCAT,
    MP_APP_STRATEGY,
    MP_APP_REFLEX,
    MP_APP_ARCADE,
    MP_APP_SETTINGS,
    MP_APP_COUNT, /* Frozen legacy ID boundary, not the size of the catalog. */
    MP_APP_NONE = 0xFF
} mp_app_id_t;

typedef enum {
    MP_APP_FLAG_NONE                = 0,
    MP_APP_FLAG_GAME_PAUSE_ON_ALERT = 1u << 0,
    MP_APP_FLAG_DEFER_ALERT         = 1u << 1, /* Copycat waits until track end */
    MP_APP_FLAG_KEEP_AWAKE          = 1u << 2,
    MP_APP_FLAG_NEEDS_MIC           = 1u << 3,
    MP_APP_FLAG_NEEDS_IMU           = 1u << 4,
    MP_APP_FLAG_NEEDS_MAG           = 1u << 5,
    MP_APP_FLAG_NEEDS_CAMERA        = 1u << 6,
    MP_APP_FLAG_NO_EDGE_BACK        = 1u << 7, /* Fullscreen canvas owns left edge */
    MP_APP_FLAG_BOOT_HOLD_OWNED     = 1u << 8, /* App owns continuous BOOT hold (Morse/Hop) */
    MP_APP_FLAG_PINCH               = 1u << 9, /* Receive two-contact scaling and contact cancellation */
} mp_app_flags_t;

typedef enum {
    MP_INP_TAP = 0,
    MP_INP_DOUBLE_TAP,
    MP_INP_LONG_PRESS,
    MP_INP_DOWN,
    MP_INP_MOVE,
    MP_INP_UP,
    MP_INP_SWIPE_LEFT,
    MP_INP_SWIPE_RIGHT,
    MP_INP_SWIPE_UP,
    MP_INP_SWIPE_DOWN,
    MP_INP_BOOT_CLICK,      /* Physical BOOT (GPIO61) action key click */
    MP_INP_BOOT_DOWN,       /* Raw BOOT press (Morse / Hop / Shutter) */
    MP_INP_BOOT_UP,         /* Raw BOOT release */
    MP_INP_BOOT_HOLD,       /* Physical BOOT long-press */
    MP_INP_IMU_SHAKE,       /* BMI270 shake impulse */
    MP_INP_IMU_FLIP_DOWN,   /* Facedown flip (Focus / Mute) */
    MP_INP_IMU_FLIP_UP,     /* Faceup restore */
    MP_INP_INTERACT_LEFT,   /* Right-slot Interaction board left key/touch */
    MP_INP_INTERACT_RIGHT,  /* Right-slot Interaction board right key/touch */
    MP_INP_JOYSTICK,        /* Optional Joystick module x/y/buttons */
    MP_INP_PINCH_BEGIN,
    MP_INP_PINCH_UPDATE,
    MP_INP_PINCH_END,
    MP_INP_CANCEL,
} mp_input_type_t;

typedef struct {
    mp_input_type_t type;
    int16_t x;
    int16_t y;
    int16_t dx;
    int16_t dy;
    uint16_t buttons;
    uint32_t now_ms;
    uint32_t scale_q16;     /* Pinch distance relative to BEGIN (65536 = 1x). */
} mp_input_evt_t;

typedef enum {
    MP_HAPTIC_TICK = 0,     /* Short crisp ratchet detent (18ms) */
    MP_HAPTIC_CLICK,        /* Firm button/switch click (26ms) */
    MP_HAPTIC_DOUBLE,       /* Confirmation / goal reached */
    MP_HAPTIC_ALERT,        /* Alarm / timer due */
    MP_HAPTIC_HEAVY,        /* Hard drop / Boss boom / strong beat */
    MP_HAPTIC_SOFT,         /* Gentle metronome sub-beat / lock-on */
} mp_haptic_t;

typedef enum {
    MP_SUBBOARD_NONE = 0,
    MP_SUBBOARD_CAMERA,
    MP_SUBBOARD_INTERACT,
    MP_SUBBOARD_JOYSTICK,
    MP_SUBBOARD_OTHER,
} mp_subboard_kind_t;

typedef enum {
    MP_XZ_BIND_UNAVAILABLE = 0,
    MP_XZ_BIND_WAITING_WIFI = 1,
    MP_XZ_BIND_CHECKING = 2,
    MP_XZ_BIND_REQUIRED = 3,
    MP_XZ_BIND_READY = 4,
    MP_XZ_BIND_ERROR = 5,
} mp_xz_bind_state_t;

#define MP_XZ_TAB_BIND_QR 3u

typedef struct {
    /* Time */
    uint16_t year;
    uint8_t month;
    uint8_t day;
    uint8_t weekday;        /* 0=Sun..6=Sat */
    uint8_t hour;
    uint8_t minute;
    uint8_t second;
    uint32_t epoch_s;
    bool time_synced;

    /* Battery (BQ27220) */
    uint8_t battery_pct;
    bool charging;
    bool battery_valid;
    bool usb_connected, usb_suspended;
    int16_t battery_mv;
    int16_t battery_ma;
    int16_t battery_temp_c10; /* tenths of C */
    uint16_t battery_tte_min;
    uint16_t battery_cycles;

    /* IMU (BMI270) */
    bool imu_valid;
    float ax_g, ay_g, az_g;
    float raw_ax_g, raw_ay_g, raw_az_g;
    float gx_dps, gy_dps, gz_dps;
    float pitch_deg, roll_deg;
    bool facedown;
    uint8_t screen_rot;     /* 0=0°, 1=90° CCW, 2=180°, 3=270°/90° CW */

    /* Magnetometers (Dual BMM150: 0x11 left/slot0, 0x12 right/slot1) */
    bool mag_valid;
    float mag_x_ut, mag_y_ut, mag_z_ut;
    float mag_heading_deg;
    float mag_field_ut;
    float mag_hinge_dz_ut;  /* Left-Right Z diff for camera front/rear flip */
    bool mag0_valid;
    bool mag1_valid;
    uint8_t mag_valid_axes;     /* bit0..2: m0 X/Y/Z valid; bit3..5: m1 X/Y/Z valid */
    uint8_t mag_overflow_axes;  /* bit0..2: m0 X/Y/Z overflow; bit3..5: m1 X/Y/Z overflow */
    float mag0_x_ut, mag0_y_ut, mag0_z_ut;
    float mag1_x_ut, mag1_y_ut, mag1_z_ut;

    /* Subboards */
    mp_subboard_kind_t slot_left;
    mp_subboard_kind_t slot_right;
    bool camera_ready;
    bool camera_wrong_slot; /* Camera inserted in Right slot (left slot required) */
    bool camera_streaming;  /* True when live DVP camera frames are arriving */
    bool camera_front_facing;
    bool camera_flash_on;
    bool camera_hinge_flip_event; /* Edge pulse when lens flips front/rear */
    bool interact_ready;
    uint16_t interact_lux;
    bool interact_pir_present;
    bool interact_key_l;
    bool interact_key_r;
    bool raw_interact_key_l;
    bool raw_interact_key_r;
    bool joystick_ready;
    int8_t joy_x, joy_y;    /* -100..100 */
    int8_t raw_joy_x, raw_joy_y;

    /* Network & XiaoZhi */
    bool wifi_online;
    uint8_t wifi_state;     /* 0=offline, 1=connecting, 2=online, 3=provisioning */
    char wifi_ssid[33];
    char wifi_ipv4[20];
    int8_t wifi_rssi;
    uint8_t voice_status;   /* mirrors mosaico_product_voice_status_t */
    uint8_t xiaozhi_binding_state; /* mp_xz_bind_state_t (authoritative binding snapshot) */
    bool xiaozhi_ready;
    char xiaozhi_activation_code[16]; /* validated 6-digit binding code when REQUIRED */
    char xiaozhi_status_msg[48];      /* short status/error hint from binding service */
    char last_user_text[96];
    char last_ai_text[160];
} mp_sensors_t;

/* Forward declarations */
struct mp_store;
struct mp_bg;
struct mosaico_dsp;
struct mosaico_audio;

typedef struct mp_ctx {
    struct mp_store *store;
    struct mp_bg *bg;
    struct mosaico_dsp *dsp;
    struct mosaico_audio *audio;
    mp_sensors_t *sensors;
    uint32_t now_ms;
    uint32_t foreground_ms; /* Unclamped active time since entry, excluding paused and covered ticks. */
    uint8_t initial_tab;
    bool lang_en;

    /* Platform action callbacks implemented by shell/platform */
    void (*haptic)(struct mp_ctx *ctx, mp_haptic_t pat);
    void (*haptic_pwm)(struct mp_ctx *ctx, uint8_t strength_pct); /* continuous motor PWM (0..100) for Breath/Hop/Morse */
    void (*toast)(struct mp_ctx *ctx, const char *msg);
    void (*set_brightness)(struct mp_ctx *ctx, uint8_t pct);
    void (*set_volume)(struct mp_ctx *ctx, uint8_t pct);
    void (*set_muted)(struct mp_ctx *ctx, bool muted);
    void (*set_haptics)(struct mp_ctx *ctx, bool on);
    void (*set_ui_sounds)(struct mp_ctx *ctx, bool on);
    void (*set_idle_sleep)(struct mp_ctx *ctx, uint8_t option);
    void (*set_interact_leds)(struct mp_ctx *ctx, const uint32_t rgb6[6]);
    void (*send_ir_nec)(struct mp_ctx *ctx, uint16_t addr, uint16_t cmd);
    void (*open_wifi_setup)(struct mp_ctx *ctx);
    void (*open_voice_activation)(struct mp_ctx *ctx); /* 1-tap full-screen XiaoZhi QR + 6-digit code */
    void (*open_system_panel)(struct mp_ctx *ctx); /* native framework Control Center */
    void (*set_language)(struct mp_ctx *ctx, bool lang_en);
    void (*factory_reset)(struct mp_ctx *ctx);     /* reset Vibe preferences and restart in Recovery */
    void (*wifi_scan_start)(struct mp_ctx *ctx);
    size_t (*wifi_scan_copy)(struct mp_ctx *ctx, char ssids[][33], int8_t rssis[], bool secured[], size_t cap);
    bool (*trigger_xiaozhi)(struct mp_ctx *ctx, const char *optional_prompt);
    void (*open_app)(struct mp_ctx *ctx, mp_app_id_t id, uint8_t tab);
    void (*go_home)(struct mp_ctx *ctx);
    void (*force_home)(struct mp_ctx *ctx); /* unconditional Home jump (for MCP go_home) */
    void (*pause_app)(struct mp_ctx *ctx);
    bool (*dispatch_app_mcp)(struct mp_ctx *ctx, const char *action, int32_t p1, const char *p2);
    void (*request_save)(struct mp_ctx *ctx);
    /* Camera bridge */
    bool (*camera_grab_frame)(struct mp_ctx *ctx, const uint16_t **out_rgb565, int *out_w, int *out_h, uint32_t *out_seq);
    bool (*camera_save_photo)(struct mp_ctx *ctx, const uint16_t *rgb565, int w, int h, bool is_sentry, char *out_name, size_t cap);
    void (*camera_set_flash)(struct mp_ctx *ctx, bool on);
    struct mp_shell *owner;
} mp_ctx_t;

/* Services run on the shell thread and never borrow foreground arena memory. */
typedef struct {
    void (*start)(mp_ctx_t *ctx);
    void (*tick)(mp_ctx_t *ctx, bool visible);
    void (*stop)(mp_ctx_t *ctx);
} mp_service_t;
void mp_services_start(mp_ctx_t *ctx);
void mp_services_tick(mp_ctx_t *ctx, mp_app_id_t visible);
void mp_services_stop(mp_ctx_t *ctx);

typedef struct mp_app_desc {
    mp_app_id_t id;
    const char *slug;       /* Stable MCP/URL id, e.g. "tuner" */
    const char *name_zh;
    const char *name_en;
    mp_icon_id_t icon;
    uint8_t page;           /* 0..5 */
    uint8_t slot;           /* 0..5 */
    uint16_t flags;
    size_t state_size;
    void (*on_enter)(mp_ctx_t *ctx, void *state, uint8_t tab);
    void (*on_exit)(mp_ctx_t *ctx, void *state);
    void (*on_input)(mp_ctx_t *ctx, void *state, const mp_input_evt_t *ev);
    void (*on_tick)(mp_ctx_t *ctx, void *state, uint32_t dt_ms);
    void (*on_render)(mp_ctx_t *ctx, void *state, mp_canvas_t *fb);
    bool (*on_back)(mp_ctx_t *ctx, void *state); /* true=handled internally */
    bool (*on_mcp_cmd)(mp_ctx_t *ctx, void *state, const char *action, int32_t p1, const char *p2, char *reply, size_t cap);
    /* Opt in only when both hooks can round-trip a value-only checkpoint.
     * Buffers are state_size bytes. Never retain arena or resource pointers. */
    void (*save_session)(void *dst, const void *state);
    void (*restore_session)(void *state, const void *src);
    /* Optional compact route passed to on_enter when resuming without a checkpoint. */
    uint8_t (*session_tab)(const void *state);
    void (*on_dialog)(mp_ctx_t *ctx, void *state, uint16_t token, bool confirmed);
} mp_app_desc_t;

const mp_app_desc_t *mp_app_get(mp_app_id_t id);
const mp_app_desc_t *mp_app_at(int page, int slot);
/* Fuzzy resolver for MCP & voice (accepts slug, Chinese name, English name, synonyms). */
bool mp_app_resolve_alias(const char *query, mp_app_id_t *out_app, uint8_t *out_tab);

#ifdef __cplusplus
}
#endif
