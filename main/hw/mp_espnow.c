// SPDX-License-Identifier: Apache-2.0
#ifndef ESP_PLATFORM
#define _POSIX_C_SOURCE 200809L
#endif
#include "mp_espnow.h"
#include "mp_assets.h"
#include "mp_transfer_http.h"

#include <string.h>

#ifdef ESP_PLATFORM
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_now.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"
#include "freertos/task.h"
#include "mosaico_board_product.h"

static const char *TAG = "mp_espnow";
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
#define EN_LOCK()   portENTER_CRITICAL(&s_mux)
#define EN_UNLOCK() portEXIT_CRITICAL(&s_mux)
#else
#include <pthread.h>
#include <time.h>

static pthread_mutex_t s_mux = PTHREAD_MUTEX_INITIALIZER;
#define EN_LOCK()   pthread_mutex_lock(&s_mux)
#define EN_UNLOCK() pthread_mutex_unlock(&s_mux)
#endif

#define EN_MAX_HANDLERS 4u
#define EN_RX_RING_CAP  16u
#define EN_DEDUP_CAP    32u
#define EN_DEDUP_MS     2000u

typedef struct __attribute__((packed)) {
    uint32_t magic;
    uint8_t version;
    uint8_t app_id;
    uint8_t msg_type;
    uint8_t flags;
    uint16_t seq;
    uint8_t room;
    uint8_t payload_len;
    uint8_t target[6];
} en_wire_hdr_t;

_Static_assert(sizeof(en_wire_hdr_t) == 18u, "en_wire_hdr_t wire size");

typedef struct {
    uint8_t app_id;
    mp_espnow_rx_cb_t cb;
    void *ctx;
} en_handler_t;

typedef struct {
    uint8_t mac[6];
    uint16_t seq;
    uint32_t ms;
    bool used;
} en_dedup_t;

#ifdef ESP_PLATFORM
static const uint8_t k_bcast[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
#endif

static en_handler_t s_handlers[EN_MAX_HANDLERS];
static uint8_t s_handler_count = 0u;
static bool s_active = false;
static uint8_t s_offline_ch = MP_ESPNOW_DEFAULT_CHANNEL;
static uint8_t s_cur_ch = MP_ESPNOW_DEFAULT_CHANNEL;
static bool s_sta_bound = false;
static uint8_t s_self_mac[6] = {0x02, 0x4D, 0x50, 0x00, 0x00, 0x01};
static uint16_t s_seq = 1u;

static mp_espnow_rx_t *s_ring = NULL;
static uint8_t s_ring_head = 0u;
static uint8_t s_ring_tail = 0u;

static en_dedup_t *s_dedup = NULL;
static uint8_t s_dedup_pos = 0u;

static uint32_t s_tx_ok, s_tx_err, s_rx_ok, s_rx_dup;

#ifdef ESP_PLATFORM
static mosaico_board_network_realtime_lease_t s_lease =
    MOSAICO_BOARD_NETWORK_REALTIME_LEASE_INVALID;
#else
static mp_espnow_sim_tx_cb_t s_sim_tx_cb = NULL;
static void *s_sim_tx_ctx = NULL;
#endif

static uint32_t now_ms(void)
{
#ifdef ESP_PLATFORM
    return (uint32_t)(esp_timer_get_time() / 1000LL);
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)((uint64_t)ts.tv_sec * 1000ULL + (uint64_t)ts.tv_nsec / 1000000ULL);
#endif
}

static uint16_t rd16(const uint8_t *p) { return (uint16_t)p[0] | ((uint16_t)p[1] << 8); }
static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static void wr16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void wr32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

static bool is_duplicate_locked(const uint8_t mac[6], uint16_t seq, uint32_t t)
{
    if (!s_dedup) return false;
    for (uint8_t i = 0u; i < EN_DEDUP_CAP; ++i) {
        if (s_dedup[i].used && s_dedup[i].seq == seq &&
            memcmp(s_dedup[i].mac, mac, 6) == 0 &&
            (uint32_t)(t - s_dedup[i].ms) <= EN_DEDUP_MS) {
            return true;
        }
    }
    en_dedup_t *slot = &s_dedup[s_dedup_pos];
    memcpy(slot->mac, mac, 6);
    slot->seq = seq;
    slot->ms = t;
    slot->used = true;
    s_dedup_pos = (uint8_t)((s_dedup_pos + 1u) % EN_DEDUP_CAP);
    return false;
}

static bool ingest_frame(const uint8_t src_mac[6], int8_t rssi, const uint8_t *raw, size_t len)
{
    if (!src_mac || !raw || len < sizeof(en_wire_hdr_t)) return false;
    if (rd32(raw) != MP_ESPNOW_MAGIC || raw[4] != MP_ESPNOW_VERSION) return false;
    uint8_t app_id = raw[5];
    uint8_t msg_type = raw[6];
    uint8_t flags = raw[7];
    uint16_t seq = rd16(raw + 8);
    uint8_t room = raw[10];
    uint8_t plen = raw[11];
    if (plen > MP_ESPNOW_MAX_PAYLOAD || sizeof(en_wire_hdr_t) + plen > len) return false;

    uint32_t t = now_ms();
    bool accepted = false;
    EN_LOCK();
    if (!s_active || !s_ring) {
        EN_UNLOCK();
        return false;
    }
    if (memcmp(src_mac, s_self_mac, 6) == 0) {
        EN_UNLOCK();
        return false;
    }
    if ((flags & MP_ESPNOW_FLAG_TARGETED) && memcmp(raw + 12, s_self_mac, 6) != 0) {
        EN_UNLOCK();
        return false;
    }
    if (is_duplicate_locked(src_mac, seq, t)) {
        s_rx_dup++;
        EN_UNLOCK();
        return false;
    }
    uint8_t next = (uint8_t)((s_ring_head + 1u) % EN_RX_RING_CAP);
    if (next == s_ring_tail) {
        /* Drop oldest unread frame when the app falls behind. */
        s_ring_tail = (uint8_t)((s_ring_tail + 1u) % EN_RX_RING_CAP);
    }
    mp_espnow_rx_t *dst = &s_ring[s_ring_head];
    memcpy(dst->src_mac, src_mac, 6);
    dst->rssi = rssi;
    dst->app_id = app_id;
    dst->msg_type = msg_type;
    dst->flags = flags;
    dst->seq = seq;
    dst->room = room;
    dst->len = plen;
    if (plen) memcpy(dst->payload, raw + sizeof(en_wire_hdr_t), plen);
    s_ring_head = next;
    s_rx_ok++;
    accepted = true;
    EN_UNLOCK();
    return accepted;
}

#ifdef ESP_PLATFORM
static void recv_cb(const esp_now_recv_info_t *info, const uint8_t *data, int data_len)
{
    if (!info || !info->src_addr || !data || data_len <= 0) return;
    int8_t rssi = info->rx_ctrl ? (int8_t)info->rx_ctrl->rssi : -70;
    (void)ingest_frame(info->src_addr, rssi, data, (size_t)data_len);
}

static void refresh_channel_esp(bool allow_switch)
{
    wifi_ap_record_t ap;
    bool associated = (esp_wifi_sta_get_ap_info(&ap) == ESP_OK);
    mp_transfer_http_status_t hs;
    mp_transfer_http_get_status(&hs);
    bool locked = associated || (hs.running && hs.ap_active);
    if (!locked && allow_switch) {
        (void)esp_wifi_set_channel(s_offline_ch, WIFI_SECOND_CHAN_NONE);
    }
    uint8_t ch = s_offline_ch;
    wifi_second_chan_t sec = WIFI_SECOND_CHAN_NONE;
    if (esp_wifi_get_channel(&ch, &sec) == ESP_OK && ch >= 1u && ch <= 13u) {
        EN_LOCK();
        s_cur_ch = ch;
        s_sta_bound = locked;
        EN_UNLOCK();
    } else {
        EN_LOCK();
        s_sta_bound = locked;
        EN_UNLOCK();
    }
}
#endif

static bool hw_start(void)
{
    mp_espnow_rx_t *ring = mp_asset_alloc_psram(sizeof(mp_espnow_rx_t) * EN_RX_RING_CAP);
    en_dedup_t *dedup = mp_asset_alloc_psram(sizeof(en_dedup_t) * EN_DEDUP_CAP);
    if (!ring || !dedup) {
        mp_asset_free(ring);
        mp_asset_free(dedup);
        return false;
    }
    memset(ring, 0, sizeof(mp_espnow_rx_t) * EN_RX_RING_CAP);
    memset(dedup, 0, sizeof(en_dedup_t) * EN_DEDUP_CAP);

#ifdef ESP_PLATFORM
    uint8_t mac[6] = {0};
    if (esp_wifi_get_mac(WIFI_IF_STA, mac) == ESP_OK ||
        esp_read_mac(mac, ESP_MAC_WIFI_STA) == ESP_OK) {
        memcpy(s_self_mac, mac, 6);
    }
    if (s_lease == MOSAICO_BOARD_NETWORK_REALTIME_LEASE_INVALID) {
        s_lease = mosaico_board_network_realtime_lease_acquire();
    }
    refresh_channel_esp(true);

    esp_err_t err = esp_now_init();
    if (err != ESP_OK && err != ESP_ERR_ESPNOW_EXIST) {
        ESP_LOGW(TAG, "esp_now_init failed: %s", esp_err_to_name(err));
        goto fail_esp;
    }
    err = esp_now_register_recv_cb(recv_cb);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "esp_now_register_recv_cb failed: %s", esp_err_to_name(err));
        (void)esp_now_deinit();
        goto fail_esp;
    }
    if (!esp_now_is_peer_exist(k_bcast)) {
        esp_now_peer_info_t peer;
        memset(&peer, 0, sizeof(peer));
        memcpy(peer.peer_addr, k_bcast, 6);
        wifi_mode_t wm = WIFI_MODE_STA;
        (void)esp_wifi_get_mode(&wm);
        peer.channel = 0; /* Follow active interface channel */
        peer.ifidx = (wm == WIFI_MODE_AP) ? WIFI_IF_AP : WIFI_IF_STA;
        peer.encrypt = false;
        err = esp_now_add_peer(&peer);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "esp_now_add_peer(bcast) failed: %s", esp_err_to_name(err));
            (void)esp_now_unregister_recv_cb();
            (void)esp_now_deinit();
            goto fail_esp;
        }
    }
    esp_now_rate_config_t rate = {
        .phymode = WIFI_PHY_MODE_11G,
        .rate = WIFI_PHY_RATE_6M,
        .ersu = false,
        .dcm = false,
    };
    (void)esp_now_set_peer_rate_config(k_bcast, &rate);
    ESP_LOGW(TAG, "ESP-NOW ready ch=%u locked=%d", (unsigned)s_cur_ch, (int)s_sta_bound);
    goto ok;

fail_esp:
    if (s_lease != MOSAICO_BOARD_NETWORK_REALTIME_LEASE_INVALID) {
        (void)mosaico_board_network_realtime_lease_release(s_lease);
        s_lease = MOSAICO_BOARD_NETWORK_REALTIME_LEASE_INVALID;
    }
    mp_asset_free(ring);
    mp_asset_free(dedup);
    return false;
ok:
#endif
    EN_LOCK();
    s_ring = ring;
    s_dedup = dedup;
    s_ring_head = s_ring_tail = 0u;
    s_dedup_pos = 0u;
    s_active = true;
    EN_UNLOCK();
    return true;
}

static void hw_stop(void)
{
#ifdef ESP_PLATFORM
    (void)esp_now_unregister_recv_cb();
    (void)esp_now_del_peer(k_bcast);
    (void)esp_now_deinit();
    if (s_lease != MOSAICO_BOARD_NETWORK_REALTIME_LEASE_INVALID) {
        (void)mosaico_board_network_realtime_lease_release(s_lease);
        s_lease = MOSAICO_BOARD_NETWORK_REALTIME_LEASE_INVALID;
    }
#endif
    EN_LOCK();
    s_active = false;
    mp_espnow_rx_t *ring = s_ring;
    en_dedup_t *dedup = s_dedup;
    s_ring = NULL;
    s_dedup = NULL;
    s_ring_head = s_ring_tail = 0u;
    s_dedup_pos = 0u;
    EN_UNLOCK();
    mp_asset_free(ring);
    mp_asset_free(dedup);
}

bool mp_espnow_acquire(uint8_t app_id, mp_espnow_rx_cb_t cb, void *user_ctx)
{
    if (!app_id || !cb) return false;
    for (uint8_t i = 0u; i < s_handler_count; ++i) {
        if (s_handlers[i].app_id == app_id) {
            s_handlers[i].cb = cb;
            s_handlers[i].ctx = user_ctx;
            return s_active;
        }
    }
    if (s_handler_count >= EN_MAX_HANDLERS) return false;
    bool need_start = !s_active;
    if (need_start && !hw_start()) return false;
    s_handlers[s_handler_count++] = (en_handler_t){app_id, cb, user_ctx};
    return true;
}

void mp_espnow_release(uint8_t app_id)
{
    for (uint8_t i = 0u; i < s_handler_count; ++i) {
        if (s_handlers[i].app_id == app_id) {
            for (uint8_t j = i + 1u; j < s_handler_count; ++j) s_handlers[j - 1u] = s_handlers[j];
            s_handler_count--;
            break;
        }
    }
    if (s_handler_count == 0u && s_active) hw_stop();
}

void mp_espnow_stop_all(void)
{
    s_handler_count = 0u;
    if (s_active) hw_stop();
}

void mp_espnow_poll(void)
{
    for (unsigned i = 0u; i < EN_RX_RING_CAP; ++i) {
        mp_espnow_rx_t msg;
        bool has = false;
        EN_LOCK();
        if (s_ring && s_ring_tail != s_ring_head) {
            msg = s_ring[s_ring_tail];
            s_ring_tail = (uint8_t)((s_ring_tail + 1u) % EN_RX_RING_CAP);
            has = true;
        }
        EN_UNLOCK();
        if (!has) break;
        for (uint8_t h = 0u; h < s_handler_count; ++h) {
            if (s_handlers[h].app_id == msg.app_id && s_handlers[h].cb) {
                s_handlers[h].cb(&msg, s_handlers[h].ctx);
            }
        }
    }
}

bool mp_espnow_send(uint8_t app_id, uint8_t msg_type, uint8_t room,
                    const uint8_t target[6], const void *payload, size_t len,
                    uint8_t copies)
{
    if (!s_active || !app_id || len > MP_ESPNOW_MAX_PAYLOAD) return false;
    if (len > 0u && !payload) return false;
    if (copies == 0u) copies = 1u;
    if (copies > 3u) copies = 3u;

    uint8_t buf[sizeof(en_wire_hdr_t) + MP_ESPNOW_MAX_PAYLOAD];
    uint16_t seq = s_seq++;
    if (seq == 0u) seq = s_seq++;
    wr32(buf + 0, MP_ESPNOW_MAGIC);
    buf[4] = MP_ESPNOW_VERSION;
    buf[5] = app_id;
    buf[6] = msg_type;
    buf[7] = target ? MP_ESPNOW_FLAG_TARGETED : 0u;
    wr16(buf + 8, seq);
    buf[10] = room;
    buf[11] = (uint8_t)len;
    if (target) memcpy(buf + 12, target, 6);
    else memset(buf + 12, 0, 6);
    if (len) memcpy(buf + sizeof(en_wire_hdr_t), payload, len);
    size_t total = sizeof(en_wire_hdr_t) + len;

    bool any_ok = false;
#ifdef ESP_PLATFORM
    for (uint8_t c = 0u; c < copies; ++c) {
        if (c > 0u) vTaskDelay(pdMS_TO_TICKS(6));
        if (esp_now_send(k_bcast, buf, total) == ESP_OK) {
            any_ok = true;
        }
    }
#else
    mp_espnow_sim_tx_cb_t hook = s_sim_tx_cb;
    void *ctx = s_sim_tx_ctx;
    for (uint8_t c = 0u; c < copies; ++c) {
        if (hook) hook(s_self_mac, buf, total, ctx);
    }
    any_ok = true;
#endif
    EN_LOCK();
    if (any_ok) s_tx_ok++;
    else s_tx_err++;
    EN_UNLOCK();
    return any_ok;
}

void mp_espnow_set_offline_channel(uint8_t channel)
{
    if (channel < 1u || channel > 13u) return;
    s_offline_ch = channel;
#ifdef ESP_PLATFORM
    if (s_active) refresh_channel_esp(true);
    else s_cur_ch = channel;
#else
    if (!s_sta_bound) s_cur_ch = channel;
#endif
}

void mp_espnow_get_status(mp_espnow_status_t *out)
{
    if (!out) return;
#ifdef ESP_PLATFORM
    if (s_active) refresh_channel_esp(false);
#endif
    EN_LOCK();
    out->active = s_active;
    out->sta_bound = s_sta_bound;
    out->channel = s_cur_ch;
    out->offline_channel = s_offline_ch;
    out->tx_ok = s_tx_ok;
    out->tx_err = s_tx_err;
    out->rx_ok = s_rx_ok;
    out->rx_dup = s_rx_dup;
    EN_UNLOCK();
}

void mp_espnow_get_mac(uint8_t mac[6])
{
    if (!mac) return;
#ifdef ESP_PLATFORM
    if (!s_active) {
        uint8_t m[6] = {0};
        if (esp_wifi_get_mac(WIFI_IF_STA, m) == ESP_OK ||
            esp_read_mac(m, ESP_MAC_WIFI_STA) == ESP_OK) {
            memcpy(s_self_mac, m, 6);
        }
    }
#endif
    EN_LOCK();
    memcpy(mac, s_self_mac, 6);
    EN_UNLOCK();
}

#ifndef ESP_PLATFORM
void mp_espnow_sim_set_mac(const uint8_t mac[6])
{
    if (!mac) return;
    EN_LOCK();
    memcpy(s_self_mac, mac, 6);
    EN_UNLOCK();
}

void mp_espnow_sim_set_tx_hook(mp_espnow_sim_tx_cb_t cb, void *user_ctx)
{
    s_sim_tx_cb = cb;
    s_sim_tx_ctx = user_ctx;
}

void mp_espnow_sim_set_channel(uint8_t channel, bool sta_bound)
{
    EN_LOCK();
    if (channel >= 1u && channel <= 13u) s_cur_ch = channel;
    s_sta_bound = sta_bound;
    EN_UNLOCK();
}

bool mp_espnow_sim_inject(const uint8_t src_mac[6], int8_t rssi,
                          const uint8_t *raw, size_t len)
{
    return ingest_frame(src_mac, rssi, raw, len);
}
#endif
