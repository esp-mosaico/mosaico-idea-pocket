// SPDX-License-Identifier: Apache-2.0
/* Build-private addition to esp_xiaozhi_chat.c. The SDK is the only owner
 * of the endpoint. A local tap may use only an initialized connection,
 * never a modern tool request's per-call extension. */
#if CONFIG_XIAOZHI_VISION_ENABLE
static uint32_t pocket_next_ticket;

static void pocket_vision_invalidate(esp_xiaozhi_chat_t *chat)
{
    portENTER_CRITICAL(&s_xiaozhi_chat_lock);
    chat->pocket_vision_ticket = 0;
    portEXIT_CRITICAL(&s_xiaozhi_chat_lock);
}

static void pocket_vision_publish(esp_xiaozhi_chat_t *chat)
{
    portENTER_CRITICAL(&s_xiaozhi_chat_lock);
    if (chat->vision.explain_url[0] && chat->started && chat->chat_connected &&
        !strcmp(chat->connection_id, chat->vision_connection_id)) {
        if (++pocket_next_ticket == 0) ++pocket_next_ticket;
        chat->pocket_vision_ticket = pocket_next_ticket;
    }
    portEXIT_CRITICAL(&s_xiaozhi_chat_lock);
}
#endif

uint32_t mosaico_pocket_vision_session(uint32_t ticket, char *url, char *token, size_t cap);
uint32_t mosaico_pocket_vision_session(uint32_t ticket, char *url, char *token, size_t cap)
{
    uint32_t active = 0;
#if CONFIG_XIAOZHI_VISION_ENABLE
    portENTER_CRITICAL(&s_xiaozhi_chat_lock);
    esp_xiaozhi_chat_t *chat = s_xiaozhi_chat;
    if (chat && chat->pocket_vision_ticket && chat->started && chat->chat_connected &&
        !strcmp(chat->connection_id, chat->vision_connection_id)) {
        if (!ticket && !url && !token) {
            active = chat->pocket_vision_ticket;
        } else if (ticket == chat->pocket_vision_ticket && url && token &&
                   cap >= sizeof chat->vision.explain_url && cap >= sizeof chat->vision.explain_token) {
            memcpy(url, chat->vision.explain_url, sizeof chat->vision.explain_url);
            memcpy(token, chat->vision.explain_token, sizeof chat->vision.explain_token);
            active = ticket;
        }
    }
    portEXIT_CRITICAL(&s_xiaozhi_chat_lock);
#endif
    return active;
}
