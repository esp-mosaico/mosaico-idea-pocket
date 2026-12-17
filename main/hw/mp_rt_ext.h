// SPDX-License-Identifier: Apache-2.0
/**
 * Build-private runtime bridge hooks for Mosaico Pocket.
 *
 * On ESP32-S31, these symbols are provided by Pocket's build-private runtime
 * patches (tools/build_patches/patch_runtime_ux.py) without modifying the
 * external framework repository. On host builds, mp_subboards_sim.c /
 * test_product_adapter.c provide stub implementations.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Open the full-screen native XiaoZhi QR + 6-digit activation card directly. */
bool mosaico_pocket_rt_open_voice_activation(void);

/* Start hands-free XiaoZhi VAD conversation (or auto-open QR activation if unbound). */
bool mosaico_pocket_rt_start_voice_handsfree(void);

/* True when the native framework voice setup dialog covers the screen. */
bool mosaico_pocket_rt_voice_overlay_active(void);

/* Cancel any active voice turn or lingering follow-up window cleanly. */
bool mosaico_pocket_rt_cancel_voice(void);

/* Sync UI language change into framework chrome/voice/provisioning state. */
void mosaico_pocket_rt_set_language(bool lang_en);

/* Returns false before the board reports the initial power source. */
bool mosaico_pocket_rt_power(bool *external);

/* Trigger full NVS wipe (Wi-Fi + XiaoZhi UUID + settings) and device reboot. */
void mosaico_pocket_rt_factory_reset(void);
bool mosaico_pocket_rt_set_two_minutes(void);

#ifdef __cplusplus
}
#endif
