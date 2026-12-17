// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MP_VISION_TIMEOUT_MS 18000u

typedef enum {
    MP_VISION_IDLE, MP_VISION_BUSY, MP_VISION_DONE, MP_VISION_ERR,
    MP_VISION_NO_SERVICE, MP_VISION_TIMEOUT,
} mp_vision_state_t;

/* The UI stages one frame. A nonzero session binds it to the tap's
 * initialized connection. Only an unbound frame can be claimed by MCP. */
typedef struct {
    uint32_t id, session;
    int w, h;
    bool mirror, en;
    uint16_t pixels[];
} mp_vision_frame_t;

uint32_t mp_vision_session(void);
uint32_t mp_vision_stage(const uint16_t *pixels, int w, int h, bool mirror, bool en,
                         uint32_t now, uint32_t session);
mp_vision_frame_t *mp_vision_bind_local(uint32_t id, uint32_t session);
const char *mp_vision_question(bool en);
void mp_vision_cancel(void);
void mp_vision_voice_failed(void);
mp_vision_state_t mp_vision_poll(uint32_t id, char *text, size_t cap);

/* A successful claim transfers ownership to the worker until finish().
 * NULL + blocked means a cancelled, expired, duplicate or mismatched call. */
mp_vision_frame_t *mp_vision_claim(uint32_t id, uint32_t now, bool *blocked);
bool mp_vision_finish(mp_vision_frame_t *frame, mp_vision_state_t status, const char *reply);
bool mp_vision_https(char *url, size_t cap);
#ifdef ESP_PLATFORM
#include "esp_mcp_tool.h"
mp_vision_state_t mp_vision_query(const esp_mcp_request_context_t *request,
                                uint32_t context, const mp_vision_frame_t *staged,
                                const uint16_t *pixels, int w, int h, bool mirror,
                                const char *question, char *text, size_t cap);
#endif
