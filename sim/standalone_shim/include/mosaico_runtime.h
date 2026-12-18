// SPDX-License-Identifier: Apache-2.0
/* Standalone host shim: Mosaico runtime state and callback API declarations. */
#ifndef MOSAICO_RUNTIME_H
#define MOSAICO_RUNTIME_H

#include <stdbool.h>
#include <stdint.h>

#include "mosaico_content_adapter.h"
#include "mosaico_haptic.h"
#include "mosaico_product.h"
#include "mosaico_scheduler.h"
#include "mosaico_setup.h"
#include "mosaico_spec.h"
#include "mosaico_ui_cue.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MOSAICO_FW_VERSION "0.9.0-standalone-sim"

typedef enum {
    MOSAICO_OFF_REASON_NONE = 0,
    MOSAICO_OFF_REASON_IDLE,
    MOSAICO_OFF_REASON_LOCK_KEY,
    MOSAICO_OFF_REASON_SYSTEM,
} mosaico_off_reason_t;

typedef enum {
    MOSAICO_IDLE_SLEEP_NEVER = 0,
    MOSAICO_IDLE_SLEEP_1_MIN,
    MOSAICO_IDLE_SLEEP_5_MIN,
    MOSAICO_IDLE_SLEEP_10_MIN,
    MOSAICO_IDLE_SLEEP_15_MIN,
    MOSAICO_IDLE_SLEEP_30_MIN,
    MOSAICO_IDLE_SLEEP_OPTION_COUNT,
} mosaico_idle_sleep_option_t;

typedef struct {
    uint8_t mode;
    uint8_t style[MOSAICO_SPEC_MAX_MODES];
    uint8_t bri;
    uint8_t vol;
    bool off;
    bool panel_open;
    bool ptt;
    bool provisioned;
    uint8_t boot_stage;
    uint8_t prov_step;
    uint32_t suspend_until_ms;
    bool onboarded;
    bool skip_next;
    bool sounds;
    uint8_t off_reason;
    bool speaker_muted;
    bool haptic_feedback;
    bool lang_en;
    uint8_t idle_sleep_minutes;
} mosaico_state_t;

typedef enum {
    MOSAICO_RT_BACK_NONE = 0,
    MOSAICO_RT_BACK_OVERLAY,
    MOSAICO_RT_BACK_PRODUCT,
    MOSAICO_RT_BACK_VOICE,
    MOSAICO_RT_BACK_STYLE,
    MOSAICO_RT_BACK_MODE,
} mosaico_rt_back_t;

const mosaico_state_t *mosaico_rt_state(void);
bool mosaico_rt_setup_active(void);
uint32_t mosaico_rt_now_ms(void);
bool mosaico_rt_pointer_sample(int16_t *x, int16_t *y);
bool mosaico_rt_swipe_render_active(void);
void mosaico_rt_toast(const char *utf8_1line);
void mosaico_rt_go_home(void);
bool mosaico_rt_open_control_center(void);
mosaico_rt_back_t mosaico_rt_back(void);
void mosaico_rt_set_off(bool off);
void mosaico_rt_product_invalidate(void);
void mosaico_rt_product_content_changed(void);
bool mosaico_rt_navigate(uint8_t mode, uint8_t style);
bool mosaico_rt_set_home_style(uint8_t style);
bool mosaico_rt_set_theme(uint8_t theme);
bool mosaico_rt_set_brightness(uint8_t pct);
bool mosaico_rt_set_volume(uint8_t pct);
bool mosaico_rt_set_speaker_muted(bool muted);
bool mosaico_rt_set_idle_sleep_option(mosaico_idle_sleep_option_t option);
bool mosaico_rt_set_idle_sleep_minutes(uint8_t minutes);
bool mosaico_rt_external_power(bool *external);
void mosaico_rt_set_language(bool lang_en);
void mosaico_rt_factory_reset(void);
void mosaico_rt_set_ui_sounds(bool on);
bool mosaico_rt_set_status_bar_safe_inset(uint8_t inset_px);
bool mosaico_rt_set_rounded_glass_layout(bool enabled);
bool mosaico_rt_set_haptic_feedback(bool enabled);
void mosaico_rt_ui_cue(mosaico_ui_cue_t cue);
void mosaico_rt_haptic(mosaico_haptic_t pattern);
void mosaico_rt_set_status_bar_transparent(bool transparent);
void mosaico_rt_set_status_bar_visible(bool visible);
void mosaico_rt_set_product_modal(bool visible);
bool mosaico_rt_product_voice_toggle(void);
bool mosaico_rt_product_voice_press(void);
bool mosaico_rt_product_voice_release(void);
bool mosaico_rt_product_voice_interrupt(void);
bool mosaico_rt_voice_start_handsfree(void);
bool mosaico_rt_voice_overlay_active(void);
bool mosaico_rt_voice_cancel(void);
void mosaico_rt_product_voice_answer(const char *utf8_text);
void mosaico_rt_refresh_voice_policy(void);
void mosaico_rt_set_product_managed_startup(bool enabled);
bool mosaico_rt_open_wifi_setup(void);
void mosaico_rt_show_guide(void);

#ifdef __cplusplus
}
#endif
#endif /* MOSAICO_RUNTIME_H */
