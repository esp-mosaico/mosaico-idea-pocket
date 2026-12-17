// SPDX-License-Identifier: Apache-2.0
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

/* Exercise the exact SDK hook with a single-threaded fake connection. */
#define CONFIG_XIAOZHI_VISION_ENABLE 1
#define portENTER_CRITICAL(lock) ((void)0)
#define portEXIT_CRITICAL(lock) ((void)0)
typedef struct {
    bool started, chat_connected;
    uint32_t pocket_vision_ticket;
    char connection_id[32], vision_connection_id[32];
    struct { char explain_url[64], explain_token[64]; } vision;
} esp_xiaozhi_chat_t;
static esp_xiaozhi_chat_t *s_xiaozhi_chat;
#include "../../tools/build_patches/camera_session.inc"

void test_camera_session(void)
{
    char url[64] = {0}, token[64] = {0};
    esp_xiaozhi_chat_t chat = {
        .started = true, .chat_connected = true,
        .connection_id = "route1", .vision_connection_id = "route1",
    };
    assert(!mosaico_pocket_vision_session(0, NULL, NULL, 0));
    s_xiaozhi_chat = &chat;
    pocket_vision_publish(&chat);
    assert(!mosaico_pocket_vision_session(0, NULL, NULL, 0));
    strcpy(chat.vision.explain_url, "https://example.invalid/vision");
    strcpy(chat.vision.explain_token, "fixture");
    pocket_vision_publish(&chat);
    uint32_t first = mosaico_pocket_vision_session(0, NULL, NULL, 0);
    assert(first && !mosaico_pocket_vision_session(0, url, token, sizeof url));
    assert(!mosaico_pocket_vision_session(first, url, token, sizeof url - 1));
    assert(!*url && !*token);
    assert(mosaico_pocket_vision_session(first, url, token, sizeof url) == first);
    assert(!strcmp(url, chat.vision.explain_url) && !strcmp(token, "fixture"));

    /* Even a refresh on the same connection must retire staged work. */
    pocket_vision_invalidate(&chat);
    assert(!mosaico_pocket_vision_session(first, url, token, sizeof url));
    pocket_vision_publish(&chat);
    uint32_t next = mosaico_pocket_vision_session(0, NULL, NULL, 0);
    assert(next && next != first);
    assert(!mosaico_pocket_vision_session(first, url, token, sizeof url));
    chat.chat_connected = false;
    assert(!mosaico_pocket_vision_session(next, url, token, sizeof url));
    strcpy(chat.connection_id, "route2");
    chat.chat_connected = true;
    assert(!mosaico_pocket_vision_session(0, NULL, NULL, 0));
    assert(!mosaico_pocket_vision_session(next, url, token, sizeof url));
    s_xiaozhi_chat = NULL;
}
