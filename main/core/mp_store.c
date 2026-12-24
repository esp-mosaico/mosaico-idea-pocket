// SPDX-License-Identifier: Apache-2.0
#include "mp_store.h"
#include "mp_tz.h"

#include <stdio.h>
#include <string.h>

static const mp_lucky_preset_t k_default_lucky[11] = {
    {"学号抽签",   1, 1,  45, 0, 1, 0},
    {"随机3人",    3, 1,  45, 0, 1, 0},
    {"发言顺序",   5, 1,   5, 0, 0, 0},
    {"双色选号",   6, 1,  33, 0, 1, 1},
    {"随机座位",   2, 1,  30, 0, 0, 0},
    {"6位验证码",  6, 0,   9, 1, 0, 0},
    {"题目编号",   1, 1,  20, 0, 1, 0},
    {"扑克点",     1, 1,  13, 0, 1, 0},
    {"百内抽数",   4, 1, 100, 0, 1, 0},
    {"人+题组合",  2, 1,  30, 0, 0, 1},
    {"今日幸运",   1, 1,  99, 0, 1, 0},
};

static const mp_workout_ex_t k_default_workout[10] = {
    {4, 15, 60, 0}, /* Push-ups */
    {4, 20, 60, 0}, /* Squats */
    {3, 45, 45, 0}, /* Plank (sec) */
    {3, 45, 45, 0}, /* Wall Sit (sec) */
    {4, 20, 45, 0}, /* Crunches */
    {3, 30, 40, 0}, /* Jumping Jacks */
    {3, 12, 60, 0}, /* Lunges */
    {3, 15, 45, 0}, /* Glute Bridge */
    {3, 10, 75, 0}, /* Burpees */
    {4,  8, 90, 0}, /* Pull-ups */
};

void mp_store_defaults(mp_store_t *s)
{
    if (!s) return;
    memset(s, 0, sizeof(*s));
    s->magic = MP_STORE_MAGIC;
    s->version = MP_STORE_VERSION;
    s->size = (uint16_t)sizeof(*s);

    s->lang_en = 0;
    s->watch_skin = MP_WATCH_CLASSIC;
    s->desktop_list_mode = 0;
    s->brightness_pct = 80;
    s->volume_pct = 75;
    s->muted = 0;
    s->haptics_on = 1;
    s->flip_mute_on = 1;
    s->aod_enabled = 0;
    s->dnd_enabled = 1;
    s->dnd_start_hr = 23;
    s->dnd_end_hr = 8;
    s->auto_lux_bri = 0;
    s->home_quick[0] = MP_APP_XIAOZHI;
    s->home_quick[1] = MP_APP_CAMERA;
    s->home_quick[2] = MP_APP_SETTINGS;
    s->ui_sounds_on = 1;
    s->idle_sleep_opt = 0; /* Match Vibe Mode for new profiles. */
    s->auto_rotate_on = 0;
    s->screen_rot_lock = 0;
    s->interact_swap_lr = 0;
    s->last_epoch_s = 1796990400u; /* 2026-12-11 12:00 CST fallback */

    s->alarms[0] = (mp_alarm_cfg_t){7, 30, 0, 0x3Eu};
    s->alarms[1] = (mp_alarm_cfg_t){9, 0, 0, 0x7Fu};
    s->world_cities[0] = 1; /* Tokyo */
    s->world_cities[1] = 5; /* London */
    s->world_cities[2] = 8; /* New York */

    s->countdowns[0] = (mp_countdown_cfg_t){2027, 1, 1, 1, "元旦"};
    s->countdowns[1] = (mp_countdown_cfg_t){2027, 2, 6, 1, "春节"};

    s->pomo_focus_min = 25;
    s->pomo_short_min = 5;
    s->pomo_long_min = 15;
    s->eye_rest_on = 0;
    s->sit_remind_min = 45;
    s->water_remind_min = 60;
    s->water_cups_today = 2;
    s->water_goal_cups = 8;

    snprintf(s->habit_names[0], sizeof(s->habit_names[0]), "阅读");
    snprintf(s->habit_names[1], sizeof(s->habit_names[1]), "运动");
    snprintf(s->habit_names[2], sizeof(s->habit_names[2]), "早睡");
    snprintf(s->habit_names[3], sizeof(s->habit_names[3]), "练琴");
    s->habit_bits[0] = 0x0000001Du;
    s->habit_bits[1] = 0x0000000Bu;

    s->noise_layer_a = 3; /* Rain */
    s->noise_layer_b = 1; /* Pink */
    s->noise_mix_a = 72;
    s->noise_mix_b = 28;
    s->noise_timer_min = 30;

    memcpy(s->workout, k_default_workout, sizeof(k_default_workout));
    s->interval_work_s = 20;
    s->interval_rest_s = 10;
    s->interval_rounds = 8;

    memcpy(s->lucky_presets, k_default_lucky, sizeof(k_default_lucky));

    s->plant_stage = 0;
    s->plant_xp = 0;

    s->octave_a4_hz = 440;
    s->octave_instr = 0;
    s->octave_left_hand = 0;
    s->octave_note_spell = 0;
    s->octave_beat_bpm = 120;
    s->octave_ear_level[0] = 4;
    s->octave_ear_level[1] = 4;
    s->octave_ear_level[2] = 3;
    s->octave_ear_level[3] = 5;
    s->octave_ear_level[4] = 3;

    s->morse_koch_level = 4;
    s->morse_wpm = 14;
    for (unsigned i = 0u; i < MP_MAG_TAG_MAX; ++i) {
        s->mag_tags[i].icon_id = (uint8_t)(i % MP_MAG_ICON_COUNT);
    }
    mp_layout_init(s);
}

static bool store_header_matches(const void *data, size_t bytes, uint16_t version, size_t expected)
{
    struct { uint32_t magic; uint16_t version, size; } header;
    if (!data || bytes != expected || bytes < sizeof(header)) return false;
    memcpy(&header, data, sizeof(header));
    return header.magic == MP_STORE_MAGIC && header.version == version && header.size == bytes;
}

static bool import_legacy(mp_store_t *dst, const void *data, size_t bytes, uint16_t version)
{
    /* V1 has three bytes of tail padding where the V2 layout now starts. */
    _Static_assert(offsetof(mp_store_t, desktop) == 1117, "V1 fields must not move");
    _Static_assert(offsetof(mp_store_t, flower_album) == 1192, "V2 fields must not move");
    _Static_assert(offsetof(mp_store_t, app_keys) == 1220, "V3 fields must not move");
    _Static_assert(offsetof(mp_store_t, mag_tags) == 2556, "V4 fields must not move");
    size_t prefix = version == 1 ? offsetof(mp_store_t, desktop) :
                    version == 2 ? offsetof(mp_store_t, flower_album) :
                    version == 3 ? offsetof(mp_store_t, app_keys) : offsetof(mp_store_t, mag_tags);
    if (!dst || !store_header_matches(data, bytes, version, version == 1 ? 1120u : prefix)) return false;
    memmove(dst, data, prefix);
    memset((uint8_t *)dst + prefix, 0, sizeof(*dst) - prefix);
    if (version == 1) mp_layout_init(dst);
    else if (version < 4) {
        memset(dst->extra_desktop, MP_APP_NONE, sizeof(dst->extra_desktop));
        memset(dst->extra_removed, MP_APP_NONE, sizeof(dst->extra_removed));
        for (int i = 0; i < MP_APP_COUNT; ++i) {
            unsigned pos = dst->removed_from[i];
            if (pos >= MP_APP_COUNT)
                dst->removed_from[i] = pos < MP_APP_COUNT + 3 ? pos + MP_EXTRA_SLOTS : MP_APP_NONE;
        }
    }
    for (unsigned i = 0u; i < MP_MAG_TAG_MAX; ++i) {
        dst->mag_tags[i].icon_id = (uint8_t)(i % MP_MAG_ICON_COUNT);
    }
    mp_store_sanitize(dst);
    return true;
}

bool mp_store_import_v1(mp_store_t *dst, const void *data, size_t bytes)
{
    return import_legacy(dst, data, bytes, 1);
}

bool mp_store_import_v2(mp_store_t *dst, const void *data, size_t bytes)
{
    return import_legacy(dst, data, bytes, 2);
}

bool mp_store_validate(const void *data, size_t size, void *user_ctx)
{
    (void)user_ctx;
    return store_header_matches(data, size, MP_STORE_VERSION, sizeof(mp_store_t));
}

void mp_store_sanitize(mp_store_t *s)
{
    if (!s) return;
    s->magic = MP_STORE_MAGIC;
    s->version = MP_STORE_VERSION;
    s->size = (uint16_t)sizeof(*s);
    mp_layout_repair(s);
    for (int i = 0; i < MP_APP_LIMIT; ++i)
        if (s->notify_mode[i] > 2) s->notify_mode[i] = 0;
    for (int i = 0; i < MP_REMINDER_SLOTS; ++i) {
        mp_reminder_t *r = &s->reminders[i];
        r->title[sizeof(r->title) - 1] = 0;
        if (!mp_app_get(r->app) || !r->title[0]) r->epoch = 0;
    }
    if (s->watch_skin >= MP_WATCH_SKIN_COUNT) s->watch_skin = MP_WATCH_CLASSIC;
    if (s->brightness_pct < 10) s->brightness_pct = 10;
    if (s->brightness_pct > 100) s->brightness_pct = 100;
    if (s->volume_pct > 100) s->volume_pct = 100;
    if (s->dnd_start_hr > 23) s->dnd_start_hr = 23;
    if (s->dnd_end_hr > 23) s->dnd_end_hr = 8;
    for (int i = 0; i < 3; ++i) {
        if (s->world_cities[i] >= 12u) s->world_cities[i] = (uint8_t)(i + 1);
    }
    for (int i = 0; i < 2; ++i) {
        if (s->alarms[i].hour > 23) s->alarms[i].hour = 7;
        if (s->alarms[i].minute > 59) s->alarms[i].minute = 0;
    }
    for (int i = 0; i < MP_COUNTDOWN_MAX; ++i) {
        s->countdowns[i].label[sizeof(s->countdowns[i].label) - 1u] = '\0';
    }
    for (int i = 0; i < MP_HABIT_COUNT; ++i) {
        s->habit_names[i][sizeof(s->habit_names[i]) - 1u] = '\0';
    }
    for (int i = 0; i < 11; ++i) {
        s->lucky_presets[i].name[sizeof(s->lucky_presets[i].name) - 1u] = '\0';
    }
    for (int i = 0; i < MP_ECHO_SLOTS; ++i) {
        if (s->echo_slots[i].hour > 23) s->echo_slots[i].hour = 8;
        if (s->echo_slots[i].minute > 59) s->echo_slots[i].minute = 0;
        s->echo_slots[i].pitch_mode %= 3u;
        s->echo_slots[i].label[sizeof(s->echo_slots[i].label) - 1u] = '\0';
    }
    for (int i = 0; i < MP_SWATCH_MAX; ++i) {
        s->swatches[i].name[sizeof(s->swatches[i].name) - 1u] = '\0';
    }
    if (s->pomo_focus_min < 1 || s->pomo_focus_min > 90) s->pomo_focus_min = 25;
    if (s->pomo_short_min < 1 || s->pomo_short_min > 30) s->pomo_short_min = 5;
    if (s->pomo_long_min < 5 || s->pomo_long_min > 60) s->pomo_long_min = 15;
    if (s->water_goal_cups < 1 || s->water_goal_cups > 16) s->water_goal_cups = 8;
    if (s->noise_layer_a >= 5u) s->noise_layer_a = 3u;
    if (s->noise_layer_b >= 5u) s->noise_layer_b = 1u;
    if (s->noise_mix_a > 100u) s->noise_mix_a = 72u;
    if (s->noise_mix_b > 100u) s->noise_mix_b = 28u;
    if (s->flower_seed > 10) s->flower_seed = 0;
    s->flower_album &= 0x3ffu;
    for (int i = 0; i < 10; ++i)
        if (s->fish_meals[i] > 999) s->fish_meals[i] = 999;
    if (s->plant_stage == 1 && s->plant_xp == 25 && !s->flower_seed &&
        !s->plant_last_water_s && !s->plant_last_sun_s) {
        s->plant_stage = s->plant_xp = 0; /* Untouched legacy demo plant. */
    }
    if (s->plant_stage > 3u) s->plant_stage = 3u;
    if (s->plant_xp > 9999u) s->plant_xp = 9999u;
    if (s->octave_a4_hz < 415 || s->octave_a4_hz > 446) s->octave_a4_hz = 440;
    if (s->octave_hold_count > 12u) s->octave_hold_count = 12u;
    if (s->octave_beat_bpm < 20 || s->octave_beat_bpm > 300) s->octave_beat_bpm = 120;
    if (s->morse_koch_level < 2 || s->morse_koch_level > 40) s->morse_koch_level = 4;
    if (s->morse_wpm < 5 || s->morse_wpm > 35) s->morse_wpm = 14;
    if (s->swatch_count > MP_SWATCH_MAX) s->swatch_count = MP_SWATCH_MAX;
    if (s->idle_sleep_opt > MP_SLEEP_2_MIN) s->idle_sleep_opt = 0u;
    s->ui_sounds_on = s->ui_sounds_on ? 1u : 0u;
    s->auto_rotate_on = s->auto_rotate_on ? 1u : 0u;
    if (s->screen_rot_lock > 3u) s->screen_rot_lock = 0u;
    s->interact_swap_lr = s->interact_swap_lr ? 1u : 0u;
    mp_tz_sanitize(s);
    s->app_data[MP_APP_SETTINGS][6] &= (uint8_t)(MP_PRIV_FLAG_PIN_ON | MP_PRIV_FLAG_HIDE_LOC | MP_PRIV_FLAG_LOCK_ON_BOOT);
    for (unsigned i = 0u; i < MP_MAG_TAG_MAX; ++i) {
        mp_mag_tag_t *t = &s->mag_tags[i];
        t->valid = t->valid ? 1u : 0u;
        if (t->icon_id >= MP_MAG_ICON_COUNT) t->icon_id = (uint8_t)(i % MP_MAG_ICON_COUNT);
        t->mask &= 0x3Fu;
        t->sat_mask &= 0x3Fu;
        t->unclip_mask &= 0x3Fu;
        if (t->tol_ut < 24u) t->tol_ut = 48u;
        if (t->tol_ut > 600u) t->tol_ut = 600u;
        for (int a = 0; a < 6; ++a) {
            if (t->vec[a] < -3000) t->vec[a] = -3000;
            if (t->vec[a] > 3000) t->vec[a] = 3000;
        }
        if (t->valid && ((t->mask | t->sat_mask | t->unclip_mask) == 0u)) {
            t->valid = 0u;
        }
    }
}

static uint32_t priv_hash_pin(const char pin[4], uint32_t salt)
{
    /* Portable 4096-round keyed ARX/FNV mix (identical on ESP32-S31 and host tests). */
    uint32_t h = 0x811C9DC5u ^ salt ^ 0x4D505049u;
    for (int r = 0; r < 4096; ++r) {
        h ^= (uint32_t)(uint8_t)pin[0]; h *= 0x01000193u;
        h ^= (uint32_t)(uint8_t)pin[1]; h *= 0x01000193u;
        h ^= (uint32_t)(uint8_t)pin[2]; h *= 0x01000193u;
        h ^= (uint32_t)(uint8_t)pin[3]; h *= 0x01000193u;
        h ^= (salt >> (r & 15)) ^ (uint32_t)r;
        h = (h << 13) | (h >> 19);
    }
    h ^= h >> 16; h *= 0x7FEB352Du; h ^= h >> 15; h *= 0x846CA68Bu; h ^= h >> 16;
    return h;
}

void mp_privacy_set_pin(mp_store_t *s, const char pin[4], uint32_t salt)
{
    if (!s || !pin) return;
    if (salt == 0u) salt = 0xA55A1337u;
    uint32_t h = priv_hash_pin(pin, salt);
    uint8_t *d = s->app_data[MP_APP_SETTINGS];
    memcpy(d + 7, &salt, 4u);
    memcpy(d + 11, &h, 4u);
    d[6] |= MP_PRIV_FLAG_PIN_ON;
}

void mp_privacy_clear_pin(mp_store_t *s)
{
    if (!s) return;
    uint8_t *d = s->app_data[MP_APP_SETTINGS];
    d[6] &= (uint8_t)~(MP_PRIV_FLAG_PIN_ON | MP_PRIV_FLAG_LOCK_ON_BOOT);
    memset(d + 7, 0, 8u);
}

bool mp_privacy_verify_pin(const mp_store_t *s, const char pin[4])
{
    if (!mp_privacy_pin_on(s) || !pin) return false;
    const uint8_t *d = s->app_data[MP_APP_SETTINGS];
    uint32_t salt = 0u, want = 0u;
    memcpy(&salt, d + 7, 4u);
    memcpy(&want, d + 11, 4u);
    uint32_t got = priv_hash_pin(pin, salt);
    return (got ^ want) == 0u;
}

bool mp_store_import_v4(mp_store_t *dst, const void *data, size_t bytes)
{
    return import_legacy(dst, data, bytes, 4);
}

bool mp_store_import_v3(mp_store_t *dst, const void *data, size_t bytes)
{
    return import_legacy(dst, data, bytes, 3);
}

bool mp_app_read(const mp_ctx_t *ctx, mp_app_id_t id, void *value, size_t size)
{
    if (!ctx || !ctx->store || !mp_app_get(id) || !value || size > MP_APP_DATA_BYTES) return false;
    memcpy(value, ctx->store->app_data[id], size);
    return true;
}

bool mp_app_save(mp_ctx_t *ctx, mp_app_id_t id, const void *value, size_t size)
{
    if (!ctx || !ctx->store || !mp_app_get(id) || !value || size > MP_APP_DATA_BYTES) return false;
    if (memcmp(ctx->store->app_data[id], value, size)) {
        memcpy(ctx->store->app_data[id], value, size);
        if (ctx->request_save) ctx->request_save(ctx);
    }
    return true;
}
