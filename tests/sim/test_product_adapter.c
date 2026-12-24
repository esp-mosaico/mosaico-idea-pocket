// SPDX-License-Identifier: Apache-2.0
/* Exercise the actual ABI v3 Mosaico Pocket adapter and manifest contract on host. */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "mosaico_product_contract.h"
#include "mosaico_product_manifest.h"
#include "mosaico_runtime.h"
#include "mp_store.h"
#include "product_content_adapter.h"

static mosaico_state_t s_state;
static uint32_t s_now_ms = 1000u;
static unsigned s_cues = 0u;
static unsigned s_saves = 0u;
static bool s_modal = false;
static bool s_managed_startup = false;
static bool s_status_bar_visible = true;
static unsigned s_wifi_setup_opens = 0u;
static bool s_wifi_setup_allow = true;

bool mosaico_board_product_state_save(void)
{
    ++s_saves;
    const mosaico_board_product_state_t *state = product_state_descriptor_get();
    assert(state->validate(state->data, state->size, state->user_context));
    return true;
}

const mosaico_state_t *mosaico_rt_state(void) { return &s_state; }
bool mosaico_rt_setup_active(void) { return false; }
uint32_t mosaico_rt_now_ms(void) { return s_now_ms; }
bool mosaico_rt_pointer_sample(int16_t *x, int16_t *y) { (void)x; (void)y; return false; }
void mosaico_rt_toast(const char *text) { (void)text; }
void mosaico_rt_ui_cue(mosaico_ui_cue_t cue) { (void)cue; ++s_cues; }
void mosaico_rt_set_product_managed_startup(bool en) { s_managed_startup = en; }
void mosaico_rt_set_status_bar_visible(bool vis) { s_status_bar_visible = vis; }
bool mosaico_rt_set_rounded_glass_layout(bool en) { (void)en; return true; }
void mosaico_rt_set_product_modal(bool vis) { s_modal = vis; }
void mosaico_rt_set_off(bool off) { s_state.off = off; }
bool mosaico_rt_set_brightness(uint8_t pct) { s_state.bri = pct; return true; }
bool mosaico_rt_set_volume(uint8_t pct) { s_state.vol = pct; return true; }
bool mosaico_rt_set_speaker_muted(bool muted) { s_state.speaker_muted = muted; return true; }
bool mosaico_rt_set_haptic_feedback(bool on) { s_state.haptic_feedback = on; return true; }
void mosaico_rt_set_ui_sounds(bool on) { s_state.sounds = on; }
bool mosaico_rt_set_idle_sleep_option(mosaico_idle_sleep_option_t opt) { (void)opt; return true; }
bool mosaico_rt_open_wifi_setup(void)
{
    if (!s_wifi_setup_allow || s_modal) return false;
    ++s_wifi_setup_opens;
    s_state.boot_stage = 2u;
    return true;
}
bool mosaico_rt_open_control_center(void) { return !s_modal; }
bool mosaico_rt_product_voice_toggle(void) { return true; }

static void touch_edge(const mosaico_product_descriptor_t *product, int16_t x, int16_t y,
                       bool pressed, uint32_t ts)
{
    const mosaico_product_activity_payload_t activity = {
        .x = x,
        .y = y,
        .source = MOSAICO_PRODUCT_ACTIVITY_TOUCH,
        .pressed = pressed ? 1u : 0u,
    };
    mosaico_product_event_t event = {
        .type = MOSAICO_PRODUCT_EVENT_ACTIVITY,
        .timestamp_ms = ts,
        .payload_size = sizeof(activity),
    };
    memcpy(event.payload, &activity, sizeof(activity));
    product->ops->on_event(product->context, &event);
}

static void key_edge(const mosaico_product_descriptor_t *product, int16_t key, bool pressed, uint32_t ts)
{
    const mosaico_product_activity_payload_t activity = {
        .x = key,
        .y = -1,
        .source = MOSAICO_PRODUCT_ACTIVITY_KEY,
        .pressed = pressed ? 1u : 0u,
    };
    mosaico_product_event_t event = {
        .type = MOSAICO_PRODUCT_EVENT_ACTIVITY,
        .timestamp_ms = ts,
        .payload_size = sizeof(activity),
    };
    memcpy(event.payload, &activity, sizeof(activity));
    product->ops->on_event(product->context, &event);
}

static void test_save_migration(const mosaico_board_product_state_t *state)
{
    assert(state->schema_version == MP_STORE_VERSION && state->size == sizeof(mp_store_t));
    assert(state->migrate && state->defaults);
    for (unsigned version = 1; version <= 3; ++version) {
        mp_store_t save;
        mp_store_defaults(&save);
        save.version = version;
        save.size = version == 1 ? 1120 : version == 2 ? 1192 : 1220;
        save.alarms[0].minute = 23;
        save.flower_album = 0x3ff;
        save.fish_meals[0] = 99;
        if (version >= 2) assert(mp_layout_remove(&save, MP_APP_LIQUID));

        /* A corrupt header must not leak a partial save into the current state. */
        mp_store_t fallback;
        save.magic ^= 1;
        assert(state->migrate(version, &save, save.size, &fallback, sizeof(fallback), state->user_context));
        assert(memcmp(&fallback, state->defaults, sizeof(fallback)) == 0);
        save.magic ^= 1;

        /* In-place migration preserves the old prefix and clears fields added later. */
        assert(state->migrate(version, &save, save.size, &save, sizeof(save), state->user_context));
        assert(state->validate(&save, sizeof(save), state->user_context));
        assert(save.alarms[0].minute == 23);
        assert(save.flower_album == (version == 3 ? 0x3ff : 0));
        assert(save.fish_meals[0] == (version == 3 ? 99 : 0));
        assert(mp_layout_count(&save, true) == (version >= 2 ? 1u : 0u));
    }
}

int main(void)
{
    const mosaico_product_descriptor_t *product = product_descriptor_get();
    const mosaico_product_contract_t *contract = &mosaico_product_manifest_contract;
    const char *reason = NULL;
    assert(mosaico_product_validate(product, &reason));
    assert(mosaico_product_contract_validate(contract, product, &reason));
    assert(contract->mode_count == 1u);
    assert(product->policy.owns_voice_ui == 1u);

    const mosaico_board_config_t *cfg = product_board_config_get();
    assert(cfg != NULL && cfg->product == product);
    assert(cfg->product_state != NULL && cfg->product_state->size <= 4096u);
    assert(cfg->product_state->validate(cfg->product_state->data, cfg->product_state->size, NULL));
    test_save_migration(cfg->product_state);

    product->ops->on_start(product->context);
    assert(s_managed_startup);
    assert(!s_status_bar_visible);
    assert(s_modal); /* Shell owns Home gestures so framework never steals Home swipes */

    /* BOOT click on Home opens App Launcher (Desktop) */
    mosaico_ctx_t ctx = {.mode = 0, .lang_en = false};
    key_edge(product, 1, true, 1100u);
    key_edge(product, 1, false, 1150u);
    product->ops->on_frame(product->context, &ctx, 1600u, 33u);
    assert(s_cues >= 1u);
    assert(s_modal);

    /* AI click returns from Desktop -> back to Home (screen stays on) */
    key_edge(product, 0, true, 1700u);
    key_edge(product, 0, false, 1750u);
    product->ops->on_frame(product->context, &ctx, 2200u, 33u);
    assert(s_modal);
    assert(!s_state.off);

    /* BOOT hold (>=600ms) opens Vibe Mode System Settings overlay -> modal */
    key_edge(product, 1, true, 2300u);
    product->ops->on_frame(product->context, &ctx, 3000u, 33u);
    key_edge(product, 1, false, 3050u);
    assert(s_modal);

    /* AI click closes System Settings overlay -> back to Home (screen stays on) */
    key_edge(product, 0, true, 3100u);
    key_edge(product, 0, false, 3150u);
    product->ops->on_frame(product->context, &ctx, 3600u, 33u);
    assert(s_modal);
    assert(!s_state.off);

    /* AI click on bare Home sleeps screen cleanly via mosaico_rt_set_off(true) */
    key_edge(product, 0, true, 3700u);
    key_edge(product, 0, false, 3750u);
    product->ops->on_frame(product->context, &ctx, 4200u, 33u);
    assert(s_state.off);
    s_state.off = false;

    /* Opening Wi-Fi setup from Settings must release product_modal and keep it
     * released even immediately after ACTIVITY_TOUCH(UP) returns. */
    key_edge(product, 1, true, 4300u);
    product->ops->on_frame(product->context, &ctx, 5000u, 33u);
    key_edge(product, 1, false, 5050u);
    /* Tap row 0 ("Wi-Fi") in Vibe Mode Settings root (x=240, y=130) */
    touch_edge(product, 240, 130, true, 5100u);
    touch_edge(product, 240, 130, false, 5150u);
    /* Tap primary Wi-Fi setup button right below status card (cy=102..160 -> screen y=198..256, hit y=226) */
    touch_edge(product, 240, 226, true, 5200u);
    touch_edge(product, 240, 226, false, 5250u);
    assert(s_wifi_setup_opens == 1u);
    assert(s_state.boot_stage == 2u);
    assert(!s_modal);
    product->ops->on_frame(product->context, &ctx, 5300u, 33u);
    assert(!s_modal);

    /* Exiting Wi-Fi setup restores product_modal cleanly on the next frame */
    s_state.boot_stage = 0u;
    product->ops->on_frame(product->context, &ctx, 5350u, 33u);
    assert(s_modal);

    /* Voice overlay event arrives cleanly */
    mosaico_product_voice_event_t ve = {.status = MOSAICO_PRODUCT_VOICE_LISTENING};
    snprintf(ve.text, sizeof(ve.text), "打开调音器");
    product->ops->on_voice(product->context, &ve);
    assert(s_modal);

    product->ops->on_stop(product->context);
    assert(!s_modal);
    assert(s_status_bar_visible);

    puts("Product adapter: ABI v3, offline boot, dual AI/BOOT keys, voice UI & state contract passed");
    return 0;
}
