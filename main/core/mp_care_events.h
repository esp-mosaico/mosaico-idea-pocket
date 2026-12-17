// SPDX-License-Identifier: Apache-2.0
#pragma once

#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif
#if defined(CONFIG_MOSAICO_AUTOMATIONS) && CONFIG_MOSAICO_AUTOMATIONS && __has_include("mosaico_board_automation.h")
#include "mosaico_board_automation.h"
#define MP_CARE_RULES 1
#define mp_care_event(key) ((void)mosaico_board_automation_signal(key))
#else
#define MP_CARE_RULES 0
#define mp_care_event(key) ((void)0)
#endif

#define MP_FOCUS_DONE "pocket.focus_done"
#define MP_BLOOM "pocket.bloom"
#define MP_NEW_FRY "pocket.new_fry"
