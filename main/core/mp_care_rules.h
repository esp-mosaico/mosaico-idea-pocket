// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "mp_care_events.h"
#include <stdbool.h>

#if MP_CARE_RULES
struct mp_shell;
bool mp_care_bind(void);
bool mp_care_deliver(struct mp_shell *sh);
#endif
