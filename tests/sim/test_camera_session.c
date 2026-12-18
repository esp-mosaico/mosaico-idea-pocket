// SPDX-License-Identifier: Apache-2.0
/* Verify the XiaoZhi vision session ticket contract consumed by mp_camera_vision.c. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

typedef struct {
    bool started;
    bool chat_connected;
    uint32_t vision_ticket;
    char connection_id[32];
    char vision_connection_id[32];
    struct {
        char explain_url[64];
        char explain_token[64];
    } vision;
} sim_chat_t;

static sim_chat_t *s_chat;
static uint32_t s_next_ticket;

static void sim_vision_invalidate(sim_chat_t *chat)
{
    chat->vision_ticket = 0u;
}

static void sim_vision_publish(sim_chat_t *chat)
{
    if (chat->vision.explain_url[0] && chat->started && chat->chat_connected &&
        strcmp(chat->connection_id, chat->vision_connection_id) == 0) {
        if (++s_next_ticket == 0u) ++s_next_ticket;
        chat->vision_ticket = s_next_ticket;
    }
}

static uint32_t sim_get_vision_session(uint32_t ticket, char *url, char *token, size_t cap)
{
    uint32_t active = 0u;
    sim_chat_t *chat = s_chat;
    if (chat && chat->vision_ticket && chat->started && chat->chat_connected &&
        strcmp(chat->connection_id, chat->vision_connection_id) == 0) {
        if (!ticket && !url && !token) {
            active = chat->vision_ticket;
        } else if (ticket == chat->vision_ticket && url && token &&
                   cap >= sizeof(chat->vision.explain_url) &&
                   cap >= sizeof(chat->vision.explain_token)) {
            memcpy(url, chat->vision.explain_url, sizeof(chat->vision.explain_url));
            memcpy(token, chat->vision.explain_token, sizeof(chat->vision.explain_token));
            active = ticket;
        }
    }
    return active;
}

void test_camera_session(void)
{
    char url[64] = {0}, token[64] = {0};
    sim_chat_t chat = {
        .started = true,
        .chat_connected = true,
        .connection_id = "route1",
        .vision_connection_id = "route1",
    };
    assert(!sim_get_vision_session(0, NULL, NULL, 0));
    s_chat = &chat;
    sim_vision_publish(&chat);
    assert(!sim_get_vision_session(0, NULL, NULL, 0));

    strcpy(chat.vision.explain_url, "https://example.invalid/vision");
    strcpy(chat.vision.explain_token, "fixture");
    sim_vision_publish(&chat);
    uint32_t first = sim_get_vision_session(0, NULL, NULL, 0);
    assert(first && !sim_get_vision_session(0, url, token, sizeof url));
    assert(!sim_get_vision_session(first, url, token, sizeof url - 1));
    assert(!*url && !*token);
    assert(sim_get_vision_session(first, url, token, sizeof url) == first);
    assert(!strcmp(url, chat.vision.explain_url) && !strcmp(token, "fixture"));

    /* Even a refresh on the same connection must retire staged work. */
    sim_vision_invalidate(&chat);
    assert(!sim_get_vision_session(first, url, token, sizeof url));
    sim_vision_publish(&chat);
    uint32_t next = sim_get_vision_session(0, NULL, NULL, 0);
    assert(next && next != first);
    assert(!sim_get_vision_session(first, url, token, sizeof url));

    chat.chat_connected = false;
    assert(!sim_get_vision_session(next, url, token, sizeof url));
    strcpy(chat.connection_id, "route2");
    chat.chat_connected = true;
    assert(!sim_get_vision_session(0, NULL, NULL, 0));
    assert(!sim_get_vision_session(next, url, token, sizeof url));
    s_chat = NULL;
}
