// SPDX-License-Identifier: Apache-2.0
/**
 * Background services (timer, stopwatch, Pomodoro, alarms, wellness, Echo
 * schedules, white-noise sleep fade) and the "提醒不坑局" alert queue.
 */
#pragma once

#include "mp_app.h"
#include "mp_bfans.h"
#include "mp_store.h"
#include "mp_notify.h"

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    MP_ALERT_NONE = 0,
    MP_ALERT_TIMER,
    MP_ALERT_ALARM,
    MP_ALERT_POMO,
    MP_ALERT_EYE_REST,
    MP_ALERT_SIT,
    MP_ALERT_WATER,
    MP_ALERT_ECHO,
    MP_ALERT_BATTERY,
} mp_alert_kind_t;

typedef struct {
    mp_alert_kind_t kind;
    int8_t slot;
    char title[48];
    char detail[64];
} mp_alert_t;

typedef enum {
    MP_POMO_IDLE = 0,
    MP_POMO_FOCUS,
    MP_POMO_SHORT_BREAK,
    MP_POMO_LONG_BREAK,
} mp_pomo_phase_t;

typedef struct mp_bg {
    /* Countdown Timer */
    bool timer_running, timer_paused, timer_error;
    bool system_notice;
    bool save_pending, clock_valid;
    uint32_t timer_total_ms;
    uint32_t timer_rem_ms;

    /* Stopwatch (0.01s, up to 20 laps) */
    bool sw_running;
    uint32_t sw_elapsed_ms;
    uint32_t sw_laps[MP_SW_LAP_MAX];
    uint8_t sw_lap_count;

    /* Pomodoro */
    mp_pomo_phase_t pomo_phase;
    bool pomo_running;
    uint8_t pomo_round;       /* 1..4 */
    uint32_t pomo_total_ms;
    uint32_t pomo_rem_ms;

    /* Wellness background timers */
    uint32_t eye_elapsed_ms;
    uint32_t sit_elapsed_ms;
    uint32_t water_elapsed_ms;

    /* White noise background playback */
    bool noise_playing, noise_paused;
    uint32_t noise_rem_ms;
    uint32_t noise_total_ms;

    /* Online radio background playback (mutually exclusive with white noise & NetEase) */
    bool radio_playing, radio_paused;
    uint8_t radio_cmd; /* 0=none, 1=toggle/resume, 2=pause, 3=stop (consumed by radio service) */
    char radio_station[40];

    /* NetEase Cloud Music Wi-Fi background playback */
    bool ncm_playing, ncm_paused;
    uint8_t ncm_cmd; /* 0=none, 1=toggle/resume, 2=pause, 3=stop (consumed by netease service) */
    char ncm_title[40];

    /* Alarm trigger guard (last minute fired) */
    int32_t alarm_last_min[2];
    uint32_t alarm_snooze_ms[2];
    int32_t echo_last_min[MP_ECHO_SLOTS];

    /* Pending & active "提醒不坑局" alerts */
    mp_alert_t active_alert;
    mp_alert_t pending[MP_ECHO_SLOTS + 10];
    uint8_t pending_count;
    uint32_t alert_serial;
    int32_t wall_minute;
    mp_alarm_cfg_t fired_alarm[2];
    bool has_active_alert;
    bool has_deferred_alert;
    mp_fans_service_t fans;
    mp_notifications_t notifications;
} mp_bg_t;

void mp_bg_init(mp_bg_t *bg);
void mp_bg_tick(mp_bg_t *bg, mp_store_t *store, const mp_sensors_t *sensors,
                uint32_t dt_ms, uint16_t active_app_flags, bool *out_request_pause);

/* Helpers for apps & MCP */
const char *mp_bg_timer_title(bool lang_en);
void mp_bg_timer_start(mp_bg_t *bg, uint32_t seconds);
void mp_bg_timer_add_min(mp_bg_t *bg, int delta_min);
void mp_bg_timer_toggle(mp_bg_t *bg);
void mp_bg_timer_reset(mp_bg_t *bg);

void mp_bg_sw_toggle(mp_bg_t *bg);
void mp_bg_sw_lap(mp_bg_t *bg);
void mp_bg_sw_reset(mp_bg_t *bg);

void mp_bg_pomo_start(mp_bg_t *bg, const mp_store_t *store, uint8_t focus_min_override);
void mp_bg_pomo_toggle(mp_bg_t *bg);
void mp_bg_pomo_skip(mp_bg_t *bg, const mp_store_t *store);
void mp_bg_pomo_reset(mp_bg_t *bg);

void mp_bg_noise_start(mp_bg_t *bg, uint8_t minutes);
void mp_bg_noise_toggle(mp_bg_t *bg);
void mp_bg_noise_stop(mp_bg_t *bg);

void mp_bg_radio_set(mp_bg_t *bg, bool playing, bool paused, const char *station);
void mp_bg_radio_toggle(mp_bg_t *bg);
void mp_bg_radio_stop(mp_bg_t *bg);

void mp_bg_ncm_set(mp_bg_t *bg, bool playing, bool paused, const char *title);
void mp_bg_ncm_toggle(mp_bg_t *bg);
void mp_bg_ncm_stop(mp_bg_t *bg);

bool mp_bg_is_dnd_now(const mp_store_t *store, uint8_t hour);
bool mp_bg_any_active(const mp_bg_t *bg);
void mp_bg_push_alert(mp_bg_t *bg, const mp_store_t *store, const mp_sensors_t *sensors,
                      mp_alert_kind_t kind, int8_t slot, const char *title, const char *detail,
                      uint16_t active_app_flags, bool *out_request_pause);
void mp_bg_dismiss_alert(mp_bg_t *bg);
void mp_bg_snooze_alarm(mp_bg_t *bg);
void mp_bg_flush_deferred(mp_bg_t *bg, uint16_t active_app_flags, bool *out_request_pause);

#ifdef __cplusplus
}
#endif
