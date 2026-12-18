// SPDX-License-Identifier: Apache-2.0
/**
 * Shared ESP-NOW device-to-device local transport for Mosaico Pocket.
 *
 * Follows Mosaico Peer Transport discipline (broadcast-only FF:FF:FF:FF:FF:FF,
 * fixed 6 Mbps 802.11g rate, logical target MAC inside payload, redundant
 * copies for short control frames with (src_mac, seq) dedup, and a realtime
 * Wi-Fi lease while active so modem-sleep does not drop frames).
 *
 * Never overrides the radio channel while Wi-Fi STA is associated or a Session
 * AP is active; callers can read the active channel to display to the user.
 * When disconnected and no AP is active, switches to a selectable offline
 * channel (default 6).
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MP_ESPNOW_MAGIC           0x4D504E31u /* "MPN1" */
#define MP_ESPNOW_VERSION         1u
#define MP_ESPNOW_MAX_PAYLOAD     220u /* 18 B hdr + 220 B <= 250 B ESP-NOW v1 */
#define MP_ESPNOW_DEFAULT_CHANNEL 6u

#define MP_ESPNOW_APP_BADGE       1u
#define MP_ESPNOW_APP_UNDERCOVER  2u
#define MP_ESPNOW_APP_WALKIE      3u

#define MP_ESPNOW_FLAG_TARGETED   (1u << 0)

typedef struct {
    uint8_t src_mac[6];
    int8_t rssi;
    uint8_t app_id;
    uint8_t msg_type;
    uint8_t flags;
    uint16_t seq;
    uint8_t room;
    uint8_t len;
    uint8_t payload[MP_ESPNOW_MAX_PAYLOAD];
} mp_espnow_rx_t;

typedef void (*mp_espnow_rx_cb_t)(const mp_espnow_rx_t *msg, void *user_ctx);

typedef struct {
    bool active;
    bool sta_bound; /* True when channel is locked to associated Wi-Fi AP */
    uint8_t channel;
    uint8_t offline_channel;
    uint32_t tx_ok;
    uint32_t tx_err;
    uint32_t rx_ok;
    uint32_t rx_dup;
} mp_espnow_status_t;

/* Acquire/release ESP-NOW for a logical app_id (refcounted, on-demand init). */
bool mp_espnow_acquire(uint8_t app_id, mp_espnow_rx_cb_t cb, void *user_ctx);
void mp_espnow_release(uint8_t app_id);
void mp_espnow_stop_all(void);

/* Drain queued RX frames and invoke registered callbacks on the caller's thread. */
void mp_espnow_poll(void);

/* Send a broadcast (target == NULL) or logically targeted payload.
 * copies = 1..3 repeats the same seq with a short gap for control reliability. */
bool mp_espnow_send(uint8_t app_id, uint8_t msg_type, uint8_t room,
                    const uint8_t target[6], const void *payload, size_t len,
                    uint8_t copies);

/* Configure offline channel (1..13, applied immediately when not STA-bound). */
void mp_espnow_set_offline_channel(uint8_t channel);
void mp_espnow_get_status(mp_espnow_status_t *out);
void mp_espnow_get_mac(uint8_t mac[6]);

#ifndef ESP_PLATFORM
typedef void (*mp_espnow_sim_tx_cb_t)(const uint8_t src_mac[6], const uint8_t *raw,
                                      size_t len, void *user_ctx);
void mp_espnow_sim_set_mac(const uint8_t mac[6]);
void mp_espnow_sim_set_tx_hook(mp_espnow_sim_tx_cb_t cb, void *user_ctx);
void mp_espnow_sim_set_channel(uint8_t channel, bool sta_bound);
bool mp_espnow_sim_inject(const uint8_t src_mac[6], int8_t rssi,
                          const uint8_t *raw, size_t len);
#endif

#ifdef __cplusplus
}
#endif
