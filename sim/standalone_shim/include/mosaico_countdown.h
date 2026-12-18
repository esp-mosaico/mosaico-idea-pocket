// SPDX-License-Identifier: Apache-2.0
/* Standalone host shim: monotonic countdown structure. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint32_t deadline;
    uint32_t paused_ms;
    uint32_t duration_ms;
    bool running;
    bool paused;
    bool completed;
} mosaico_countdown_t;

bool mosaico_countdown_start(mosaico_countdown_t *timer, uint32_t now_ms, uint32_t duration_ms);
void mosaico_countdown_pause(mosaico_countdown_t *timer, uint32_t now_ms);
void mosaico_countdown_resume(mosaico_countdown_t *timer, uint32_t now_ms);
void mosaico_countdown_stop(mosaico_countdown_t *timer);
uint32_t mosaico_countdown_remaining(const mosaico_countdown_t *timer, uint32_t now_ms);
bool mosaico_countdown_tick(mosaico_countdown_t *timer, uint32_t now_ms);

#ifdef __cplusplus
}
#endif
