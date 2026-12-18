// SPDX-License-Identifier: Apache-2.0
#include "mp_bg.h"
#include "mp_care_events.h"

#include <stdio.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "mosaico_runtime.h"
#include "mosaico_scheduler.h"
#endif

void mp_bg_init(mp_bg_t *bg)
{
    if (!bg) return;
    memset(bg, 0, sizeof(*bg));
    bg->alarm_last_min[0] = -1;
    bg->alarm_last_min[1] = -1;
    for (int i = 0; i < MP_ECHO_SLOTS; ++i) bg->echo_last_min[i] = -1;
    bg->timer_total_ms = 5u * 60u * 1000u;
    bg->timer_rem_ms = bg->timer_total_ms;
    bg->pomo_round = 1;
}

bool mp_bg_is_dnd_now(const mp_store_t *store, uint8_t hour)
{
    if (!store || !store->dnd_enabled) return false;
    uint8_t s = store->dnd_start_hr;
    uint8_t e = store->dnd_end_hr;
    if (s == e) return false;
    if (s < e) return (hour >= s && hour < e);
    return (hour >= s || hour < e);
}

bool mp_bg_any_active(const mp_bg_t *bg)
{
    if (!bg) return false;
    return bg->timer_running || bg->timer_paused || bg->sw_running || bg->sw_elapsed_ms ||
           bg->pomo_phase != MP_POMO_IDLE || bg->noise_playing || bg->noise_paused ||
           bg->radio_playing || bg->radio_paused || bg->ncm_playing || bg->ncm_paused;
}

void mp_bg_push_alert(mp_bg_t *bg, const mp_store_t *store, const mp_sensors_t *sensors,
                      mp_alert_kind_t kind, int8_t slot, const char *title, const char *detail,
                      uint16_t active_app_flags, bool *out_request_pause)
{
    if (!bg) return;
    if (!mp_notify_alert(bg, store, sensors, kind, slot, title, detail)) return;
    mp_alert_t al;
    memset(&al, 0, sizeof(al));
    al.kind = kind;
    al.slot = slot;
    snprintf(al.title, sizeof(al.title), "%s", title ? title : "提醒");
    snprintf(al.detail, sizeof(al.detail), "%s", detail ? detail : "点按或按键关闭");

    if (bg->has_active_alert || bg->pending_count || bg->system_notice ||
        (active_app_flags & MP_APP_FLAG_DEFER_ALERT)) {
        /* Bound the queue by unique sources. A repeated wellness notice cannot
         * evict a pending alarm or voice reminder. */
        for (unsigned i = 0; i < bg->pending_count; ++i) {
            if (bg->pending[i].kind == kind && bg->pending[i].slot == slot) return;
        }
        if (bg->pending_count < sizeof(bg->pending) / sizeof(bg->pending[0])) {
            bg->pending[bg->pending_count++] = al;
            bg->has_deferred_alert = true;
        }
        return;
    }
    ++bg->alert_serial;
    if ((active_app_flags & MP_APP_FLAG_GAME_PAUSE_ON_ALERT) != 0u && out_request_pause) {
        *out_request_pause = true;
    }
    bg->active_alert = al;
    bg->has_active_alert = true;
}

void mp_bg_dismiss_alert(mp_bg_t *bg)
{
    if (!bg) return;
    bg->has_active_alert = false;
    bg->active_alert.kind = MP_ALERT_NONE;
}

void mp_bg_snooze_alarm(mp_bg_t *bg)
{
    if (!bg || !bg->has_active_alert) return;
    if (bg->active_alert.kind == MP_ALERT_ALARM &&
        bg->active_alert.slot >= 0 && bg->active_alert.slot < 2) {
        bg->alarm_snooze_ms[bg->active_alert.slot] = 5u * 60u * 1000u;
    }
    mp_bg_dismiss_alert(bg);
}

void mp_bg_flush_deferred(mp_bg_t *bg, uint16_t active_app_flags, bool *out_request_pause)
{
    if (!bg || !bg->pending_count || bg->system_notice || bg->has_active_alert) return;
    if ((active_app_flags & MP_APP_FLAG_DEFER_ALERT) != 0u) return;
    if ((active_app_flags & MP_APP_FLAG_GAME_PAUSE_ON_ALERT) != 0u && out_request_pause) {
        *out_request_pause = true;
    }
    bg->active_alert = bg->pending[0];
    --bg->pending_count;
    memmove(bg->pending, bg->pending + 1, bg->pending_count * sizeof(bg->pending[0]));
    bg->has_active_alert = true;
    ++bg->alert_serial;
    bg->has_deferred_alert = bg->pending_count != 0;
}

/* Proleptic Gregorian day number. Local wall time is used only for calendar
 * events. Monotonic timers never depend on SNTP or on the animation rate. */
static int32_t wall_minute(const mp_sensors_t *s)
{
    int y = s->year - (s->month <= 2);
    int m = s->month + (s->month <= 2 ? 9 : -3);
    int days = 365 * y + y / 4 - y / 100 + y / 400 + (153 * m + 2) / 5 + s->day;
    return days * 1440 + s->hour * 60 + s->minute;
}

static void calendar_tick(mp_bg_t *bg, mp_store_t *store, const mp_sensors_t *s,
                          uint32_t dt, uint16_t flags, bool *pause)
{
    bool en = store->lang_en;
    for (int i = 0; i < 2; ++i) {
        if (memcmp(&store->alarms[i], &bg->fired_alarm[i], sizeof(mp_alarm_cfg_t))) {
            bg->alarm_snooze_ms[i] = 0;
        }
        uint32_t rem = bg->alarm_snooze_ms[i];
        if (!rem) continue;
        bg->alarm_snooze_ms[i] = rem > dt ? rem - dt : 0;
        if (rem <= dt) mp_bg_push_alert(bg, store, s, MP_ALERT_ALARM, i,
            en ? "Snooze" : "贪睡闹钟", en ? "Shake to snooze / Tap to stop" : "摇一摇贪睡 · 点按关闭", flags, pause);
    }
    if (!s || !bg->clock_valid || s->year < 2024 || !s->month || !s->day) return;
    int32_t now = wall_minute(s);
    int32_t delta = now - bg->wall_minute;
    int back = bg->wall_minute && delta > 0 ? (delta > 5 ? 5 : delta - 1) : 0;
    bg->wall_minute = now;
    for (; back >= 0; --back) {
        int32_t stamp = now - back;
        int minute = stamp % 1440;
        int wd = (s->weekday + 7 - (stamp / 1440 != now / 1440)) % 7;
        for (int i = 0; i < 2; ++i) {
            mp_alarm_cfg_t *a = &store->alarms[i];
            if (!a->enabled || (a->repeat_mask && !(a->repeat_mask & (1 << wd))) ||
                a->hour * 60 + a->minute != minute || bg->alarm_last_min[i] == stamp) continue;
            bg->alarm_last_min[i] = stamp;
            if (!a->repeat_mask) {
                a->enabled = 0;
                bg->save_pending = true;
            }
            bg->fired_alarm[i] = *a;
            char title[32];
            snprintf(title, sizeof(title), "%02u:%02u %s", a->hour, a->minute, en ? "Alarm" : "闹钟");
            mp_bg_push_alert(bg, store, s, MP_ALERT_ALARM, i, title,
                en ? "Shake to snooze / Tap to stop" : "摇一摇贪睡 · 点按关闭", flags, pause);
        }
        for (int i = 0; i < MP_ECHO_SLOTS; ++i) {
            const mp_echo_meta_t *e = &store->echo_slots[i];
            if (!e->valid || !e->repeat_daily || e->hour * 60 + e->minute != minute ||
                bg->echo_last_min[i] == stamp) continue;
            bg->echo_last_min[i] = stamp;
            mp_bg_push_alert(bg, store, s, MP_ALERT_ECHO, i,
                e->label[0] ? e->label : (en ? "Voice Reminder" : "留声提醒"),
                en ? "Tap to play voice" : "点按播放原声提醒", flags, pause);
        }
    }
}

#ifdef ESP_PLATFORM
static void sync_timer(mp_bg_t *bg)
{
    mosaico_scheduler_snapshot_t ss;
    if (!mosaico_rt_scheduler_snapshot(&ss) || !ss.ready) return;
    bg->system_notice = ss.notice_active;
    if (ss.timer.running || ss.timer.paused) {
        bg->timer_total_ms = ss.timer.duration_ms;
        bg->timer_rem_ms = mosaico_countdown_remaining(&ss.timer, ss.now_ms);
    } else if (bg->timer_running || bg->timer_paused) {
        bg->timer_rem_ms = 0;
    }
    bg->timer_running = ss.timer.running;
    bg->timer_paused = ss.timer.paused;
}
#endif

void mp_bg_tick(mp_bg_t *bg, mp_store_t *store, const mp_sensors_t *sensors,
                uint32_t dt_ms, uint16_t active_app_flags, bool *out_request_pause)
{
    if (!bg || !store || dt_ms == 0u) return;
    bool en = store->lang_en != 0u;

#ifdef ESP_PLATFORM
    /* The framework also owns expiry delivery and reboot restoration. */
    sync_timer(bg);
#else
    /* Portable timer backend for the host simulator. */
    if (bg->timer_running) {
        if (dt_ms >= bg->timer_rem_ms) {
            bg->timer_rem_ms = 0;
            bg->timer_running = false;
            mp_bg_push_alert(bg, store, sensors, MP_ALERT_TIMER, 0,
                             mp_bg_timer_title(en),
                             en ? "Tap or press key to dismiss" : "点按或按任意键关闭",
                             active_app_flags, out_request_pause);
        } else {
            bg->timer_rem_ms -= dt_ms;
        }
    }

#endif
    mp_notify_filter_pending(bg, store, sensors);
    mp_bg_flush_deferred(bg, active_app_flags, out_request_pause);
    /* Stopwatch */
    if (bg->sw_running) {
        bg->sw_elapsed_ms += dt_ms;
    }

    /* Consume all elapsed time, including time spent asleep. Collapse missed
     * transitions to the latest notice instead of replaying obsolete phases. */
    if (bg->pomo_running && bg->pomo_phase != MP_POMO_IDLE) {
        uint32_t left = dt_ms;
        bool changed = false;
        while (bg->pomo_rem_ms && left >= bg->pomo_rem_ms) {
            left -= bg->pomo_rem_ms;
            if (bg->pomo_phase == MP_POMO_FOCUS) mp_care_event(MP_FOCUS_DONE);
            mp_bg_pomo_skip(bg, store);
            changed = true;
            /* An override applies to the first focus period only. */
            uint32_t cycle = (4u * store->pomo_focus_min + 3u * store->pomo_short_min +
                              store->pomo_long_min) * 60000u;
            if (cycle && left >= cycle) left %= cycle;
        }
        if (bg->pomo_rem_ms) bg->pomo_rem_ms -= left;
        if (changed) {
            bool focus = bg->pomo_phase == MP_POMO_FOCUS;
            mp_bg_push_alert(bg, store, sensors, MP_ALERT_POMO, focus ? 1 : 0,
                focus ? (en ? "Break Over" : "休息结束") : (en ? "Focus Complete" : "专注完成"),
                focus ? (en ? "Next focus round started" : "进入下一轮专注") :
                        (en ? "Time for a break" : "休息一下再继续"), active_app_flags, out_request_pause);
        }
    }

    /* Wellness: 20-20-20 Eye Rest, Sit-Stand (PIR-aware!), Hydration */
    bool present = (!sensors || !sensors->interact_ready) ? true : sensors->interact_pir_present;
    if (store->eye_rest_on && present) {
        bg->eye_elapsed_ms += dt_ms;
        if (bg->eye_elapsed_ms >= 20u * 60000u) {
            bg->eye_elapsed_ms = 0;
            mp_bg_push_alert(bg, store, sensors, MP_ALERT_EYE_REST, 0,
                             en ? "Eye Rest 20-20-20" : "护眼远眺提醒",
                             en ? "Look 6m away for 20s" : "请远眺 20 秒放松双眼",
                             active_app_flags, out_request_pause);
        }
    }
    if (store->sit_remind_min > 0u) {
        if (present) {
            bg->sit_elapsed_ms += dt_ms;
            if (bg->sit_elapsed_ms >= (uint32_t)store->sit_remind_min * 60000u) {
                bg->sit_elapsed_ms = 0;
                mp_bg_push_alert(bg, store, sensors, MP_ALERT_SIT, 0,
                                 en ? "Stand & Stretch" : "久坐起身提醒",
                                 en ? "Move around for a minute" : "起来活动一下吧",
                                 active_app_flags, out_request_pause);
            }
        } else {
            /* User left desk (PIR): reset sit counter gently */
            bg->sit_elapsed_ms = 0;
        }
    }
    if (store->water_remind_min > 0u) {
        bg->water_elapsed_ms += dt_ms;
        if (bg->water_elapsed_ms >= (uint32_t)store->water_remind_min * 60000u) {
            bg->water_elapsed_ms = 0;
            mp_bg_push_alert(bg, store, sensors, MP_ALERT_WATER, 0,
                             en ? "Drink Water" : "喝水提醒",
                             en ? "Stay hydrated" : "记得补充水分",
                             active_app_flags, out_request_pause);
        }
    }

    /* White noise sleep fade-out timer */
    if (bg->noise_playing && bg->noise_rem_ms > 0u) {
        if (dt_ms >= bg->noise_rem_ms) {
            bg->noise_rem_ms = 0;
            bg->noise_playing = false;
        } else {
            bg->noise_rem_ms -= dt_ms;
        }
    }

    /* Midnight rollover for habits / hydration / workout 7-day rolling log */
    if (sensors && sensors->time_synced) bg->clock_valid = true;
    if (sensors && bg->clock_valid && sensors->year >= 2024u && sensors->month >= 1u && sensors->day >= 1u) {
        uint32_t ymd = (uint32_t)sensors->year * 10000u + (uint32_t)sensors->month * 100u + (uint32_t)sensors->day;
        if (store->last_ymd == 0u) {
            store->last_ymd = ymd;
        } else if (ymd > store->last_ymd) {
            for (int h = 0; h < MP_HABIT_COUNT; ++h) {
                store->habit_bits[h] = (store->habit_bits[h] << 1) & 0x0FFFFFFFu;
            }
            store->water_cups_today = 0u;
            for (int d = 0; d < 6; ++d) store->workout_7d[d] = store->workout_7d[d + 1];
            store->workout_7d[6] = 0u;
            for (int w = 0; w < 10; ++w) store->workout[w].done_today = 0u;
            store->last_ymd = ymd;
        }
    }

    calendar_tick(bg, store, sensors, dt_ms, active_app_flags, out_request_pause);
}

const char *mp_bg_timer_title(bool lang_en)
{
    return lang_en ? "Timer finished" : "倒计时结束";
}

void mp_bg_timer_start(mp_bg_t *bg, uint32_t seconds)
{
    if (!bg || !seconds || seconds > 604800u) return;
#ifdef ESP_PLATFORM
    const mosaico_state_t *runtime = mosaico_rt_state();
    if (!mosaico_rt_timer_start(seconds * 1000u, mp_bg_timer_title(runtime && runtime->lang_en))) {
        bg->timer_error = true;
        return;
    }
#endif
    bg->timer_error = false;
    bg->timer_paused = false;
    bg->timer_total_ms = seconds * 1000u;
    bg->timer_rem_ms = bg->timer_total_ms;
    bg->timer_running = true;
}

void mp_bg_timer_add_min(mp_bg_t *bg, int delta_min)
{
    if (!bg) return;
    int64_t next = (int64_t)bg->timer_rem_ms + (int64_t)delta_min * 60000LL;
    if (next < 60000LL) next = 60000LL;
    if (next > 604800000LL) next = 604800000LL;
    if (bg->timer_running || bg->timer_paused) {
        bool pause = bg->timer_paused;
        mp_bg_timer_start(bg, (uint32_t)(next + 999) / 1000);
        if (pause && !bg->timer_error) mp_bg_timer_toggle(bg);
        return;
    }
    bg->timer_rem_ms = (uint32_t)next;
    if (bg->timer_rem_ms > bg->timer_total_ms || !bg->timer_running) {
        bg->timer_total_ms = bg->timer_rem_ms;
    }
}

void mp_bg_timer_toggle(mp_bg_t *bg)
{
    if (!bg) return;
    if (!bg->timer_running && !bg->timer_paused) {
        mp_bg_timer_start(bg, (bg->timer_total_ms + 999u) / 1000u);
        return;
    }
#ifdef ESP_PLATFORM
    if (bg->timer_running) mosaico_rt_timer_pause();
    else mosaico_rt_timer_resume();
#endif
    bg->timer_paused = bg->timer_running;
    bg->timer_running = !bg->timer_running;
}

void mp_bg_timer_reset(mp_bg_t *bg)
{
    if (!bg) return;
#ifdef ESP_PLATFORM
    mosaico_rt_timer_stop();
#endif
    bg->timer_paused = false;
    bg->timer_running = false;
    bg->timer_rem_ms = bg->timer_total_ms;
}

void mp_bg_sw_toggle(mp_bg_t *bg)
{
    if (!bg) return;
    bg->sw_running = !bg->sw_running;
}

void mp_bg_sw_lap(mp_bg_t *bg)
{
    if (!bg || bg->sw_lap_count >= MP_SW_LAP_MAX) return;
    bg->sw_laps[bg->sw_lap_count++] = bg->sw_elapsed_ms;
}

void mp_bg_sw_reset(mp_bg_t *bg)
{
    if (!bg) return;
    bg->sw_running = false;
    bg->sw_elapsed_ms = 0;
    bg->sw_lap_count = 0;
}

void mp_bg_pomo_start(mp_bg_t *bg, const mp_store_t *store, uint8_t focus_min_override)
{
    if (!bg || !store) return;
    uint8_t mins = focus_min_override > 0u ? focus_min_override : store->pomo_focus_min;
    bg->pomo_phase = MP_POMO_FOCUS;
    bg->pomo_round = 1;
    bg->pomo_total_ms = (uint32_t)mins * 60000u;
    bg->pomo_rem_ms = bg->pomo_total_ms;
    bg->pomo_running = true;
}

void mp_bg_pomo_toggle(mp_bg_t *bg)
{
    if (!bg) return;
    if (bg->pomo_phase == MP_POMO_IDLE) return;
    bg->pomo_running = !bg->pomo_running;
}

void mp_bg_pomo_skip(mp_bg_t *bg, const mp_store_t *store)
{
    if (!bg || !store || bg->pomo_phase == MP_POMO_IDLE) return;
    if (bg->pomo_phase == MP_POMO_FOCUS) {
        bg->pomo_phase = (bg->pomo_round >= 4u) ? MP_POMO_LONG_BREAK : MP_POMO_SHORT_BREAK;
        bg->pomo_total_ms = (uint32_t)((bg->pomo_round >= 4u) ? store->pomo_long_min : store->pomo_short_min) * 60000u;
    } else {
        bg->pomo_round = (bg->pomo_round >= 4u) ? 1u : (uint8_t)(bg->pomo_round + 1u);
        bg->pomo_phase = MP_POMO_FOCUS;
        bg->pomo_total_ms = (uint32_t)store->pomo_focus_min * 60000u;
    }
    bg->pomo_rem_ms = bg->pomo_total_ms;
}

void mp_bg_pomo_reset(mp_bg_t *bg)
{
    if (!bg) return;
    bg->pomo_phase = MP_POMO_IDLE;
    bg->pomo_running = false;
    bg->pomo_round = 1;
    bg->pomo_rem_ms = 0;
}

void mp_bg_noise_start(mp_bg_t *bg, uint8_t minutes)
{
    if (!bg) return;
    if (bg->radio_playing) { bg->radio_playing = false; bg->radio_paused = true; bg->radio_cmd = 2u; }
    if (bg->ncm_playing) { bg->ncm_playing = false; bg->ncm_paused = true; bg->ncm_cmd = 2u; }
    bg->noise_playing = true;
    bg->noise_paused = false;
    bg->noise_total_ms = (uint32_t)minutes * 60000u;
    bg->noise_rem_ms = bg->noise_total_ms;
}

void mp_bg_noise_toggle(mp_bg_t *bg)
{
    if (!bg || (!bg->noise_playing && !bg->noise_paused)) return;
    bg->noise_paused = bg->noise_playing;
    bg->noise_playing = !bg->noise_playing;
    if (bg->noise_playing && bg->radio_playing) {
        bg->radio_playing = false;
        bg->radio_paused = true;
        bg->radio_cmd = 2u;
    }
    if (bg->noise_playing && bg->ncm_playing) {
        bg->ncm_playing = false;
        bg->ncm_paused = true;
        bg->ncm_cmd = 2u;
    }
}

void mp_bg_noise_stop(mp_bg_t *bg)
{
    if (!bg) return;
    bg->noise_playing = bg->noise_paused = false;
    bg->noise_rem_ms = 0;
}

void mp_bg_radio_set(mp_bg_t *bg, bool playing, bool paused, const char *station)
{
    if (!bg) return;
    bg->radio_playing = playing;
    bg->radio_paused = !playing && paused;
    if (playing && bg->noise_playing) {
        bg->noise_playing = false;
        bg->noise_paused = true;
    }
    if (playing && (bg->ncm_playing || bg->ncm_paused)) {
        bg->ncm_playing = bg->ncm_paused = false;
        bg->ncm_cmd = 3u;
    }
    if (station) snprintf(bg->radio_station, sizeof(bg->radio_station), "%s", station);
}

void mp_bg_radio_toggle(mp_bg_t *bg)
{
    if (!bg || (!bg->radio_playing && !bg->radio_paused)) return;
    bg->radio_paused = bg->radio_playing;
    bg->radio_playing = !bg->radio_playing;
    bg->radio_cmd = bg->radio_playing ? 1u : 2u;
    if (bg->radio_playing && bg->noise_playing) {
        bg->noise_playing = false;
        bg->noise_paused = true;
    }
    if (bg->radio_playing && (bg->ncm_playing || bg->ncm_paused)) {
        bg->ncm_playing = bg->ncm_paused = false;
        bg->ncm_cmd = 3u;
    }
}

void mp_bg_radio_stop(mp_bg_t *bg)
{
    if (!bg) return;
    bg->radio_playing = bg->radio_paused = false;
    bg->radio_cmd = 3u;
    bg->radio_station[0] = '\0';
}

void mp_bg_ncm_set(mp_bg_t *bg, bool playing, bool paused, const char *title)
{
    if (!bg) return;
    bg->ncm_playing = playing;
    bg->ncm_paused = !playing && paused;
    if (playing && bg->noise_playing) {
        bg->noise_playing = false;
        bg->noise_paused = true;
    }
    if (playing && (bg->radio_playing || bg->radio_paused)) {
        bg->radio_playing = bg->radio_paused = false;
        bg->radio_cmd = 3u;
    }
    if (title) snprintf(bg->ncm_title, sizeof(bg->ncm_title), "%s", title);
}

void mp_bg_ncm_toggle(mp_bg_t *bg)
{
    if (!bg || (!bg->ncm_playing && !bg->ncm_paused)) return;
    bg->ncm_paused = bg->ncm_playing;
    bg->ncm_playing = !bg->ncm_playing;
    bg->ncm_cmd = bg->ncm_playing ? 1u : 2u;
    if (bg->ncm_playing && bg->noise_playing) {
        bg->noise_playing = false;
        bg->noise_paused = true;
    }
    if (bg->ncm_playing && (bg->radio_playing || bg->radio_paused)) {
        bg->radio_playing = bg->radio_paused = false;
        bg->radio_cmd = 3u;
    }
}

void mp_bg_ncm_stop(mp_bg_t *bg)
{
    if (!bg) return;
    bg->ncm_playing = bg->ncm_paused = false;
    bg->ncm_cmd = 3u;
    bg->ncm_title[0] = '\0';
}
