// SPDX-License-Identifier: Apache-2.0
#include "mp_transfer_ble.h"
#include "mp_storage_nand.h"
#include "mp_transfer_http.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(ESP_PLATFORM) && defined(CONFIG_BT_NIMBLE_ENABLED)
#include <stdatomic.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

void ble_store_config_init(void);

static const char *TAG = "mp_ble_xfer";
#define MP_BLE_DEVICE_NAME "Mosaico-Pocket"
#define MP_BLE_PUMP_STACK  10240u
#endif

#if defined(ESP_PLATFORM) && defined(CONFIG_BT_NIMBLE_ENABLED)
static mp_transfer_ble_echo_del_cb_t s_ble_echo_del_cb = NULL;
#endif

void mp_transfer_ble_set_echo_delete_cb(mp_transfer_ble_echo_del_cb_t cb)
{
#if defined(ESP_PLATFORM) && defined(CONFIG_BT_NIMBLE_ENABLED)
    s_ble_echo_del_cb = cb;
#else
    (void)cb;
#endif
}

bool mp_ble_proto_parse_cmd(const char *raw, size_t len, mp_ble_cmd_t *out)
{
    if (!raw || len == 0u || !out) return false;
    memset(out, 0, sizeof(*out));
    char buf[64];
    while (len > 0u && (raw[len - 1u] == '\r' || raw[len - 1u] == '\n' || raw[len - 1u] == ' ')) {
        len--;
    }
    if (len == 0u || len >= sizeof(buf)) return false;
    memcpy(buf, raw, len);
    buf[len] = '\0';

    if (strcmp(buf, "LIST") == 0) {
        out->kind = MP_BLE_CMD_LIST;
        return true;
    }
    if (strcmp(buf, "STATUS") == 0) {
        out->kind = MP_BLE_CMD_STATUS;
        return true;
    }
    if (strcmp(buf, "STOP") == 0) {
        out->kind = MP_BLE_CMD_STOP;
        return true;
    }
    if (strncmp(buf, "GET P:", 6) == 0) {
        if (!mp_storage_valid_filename(buf + 6, ".jpg")) return false;
        out->kind = MP_BLE_CMD_GET_PHOTO;
        snprintf(out->filename, sizeof(out->filename), "%.35s", buf + 6);
        return true;
    }
    if (strncmp(buf, "GET E:", 6) == 0) {
        if (!mp_storage_valid_filename(buf + 6, ".wav")) return false;
        out->kind = MP_BLE_CMD_GET_ECHO;
        snprintf(out->filename, sizeof(out->filename), "%.35s", buf + 6);
        return true;
    }
    if (strncmp(buf, "DEL P:", 6) == 0) {
        if (!mp_storage_valid_filename(buf + 6, ".jpg")) return false;
        out->kind = MP_BLE_CMD_DEL_PHOTO;
        snprintf(out->filename, sizeof(out->filename), "%.35s", buf + 6);
        return true;
    }
    if (strncmp(buf, "DEL E:", 6) == 0) {
        if (!mp_storage_valid_filename(buf + 6, ".wav")) return false;
        out->kind = MP_BLE_CMD_DEL_ECHO;
        snprintf(out->filename, sizeof(out->filename), "%.35s", buf + 6);
        return true;
    }
    return false;
}

void mp_ble_parse_ad_name(const uint8_t *ad, size_t len, char *out, size_t cap)
{
    if (!out || cap == 0u) return;
    out[0] = '\0';
    if (!ad || len == 0u) return;
    const uint8_t *best = NULL;
    size_t best_len = 0u;
    for (size_t i = 0u; i < len;) {
        uint8_t n = ad[i];
        if (n == 0u || i + 1u + (size_t)n > len) break;
        uint8_t type = ad[i + 1u];
        if ((type == 0x08u && !best) || type == 0x09u) {
            best = ad + i + 2u;
            best_len = (size_t)(n - 1u);
            if (type == 0x09u) break;
        }
        i += (size_t)n + 1u;
    }
    if (!best || best_len == 0u) return;
    size_t w = 0u;
    for (size_t i = 0u; i < best_len && w + 1u < cap; ++i) {
        uint8_t ch = best[i];
        if (ch < 0x20u || ch == 0x7Fu) ch = (uint8_t)' ';
        if (w == 0u && ch == (uint8_t)' ') continue;
        out[w++] = (char)ch;
    }
    while (w > 0u && out[w - 1u] == ' ') --w;
    out[w] = '\0';
}

#if defined(ESP_PLATFORM) && defined(CONFIG_BT_NIMBLE_ENABLED)

/* 4D500001-504F-434B-4554-5452414E5346 (little-endian) */
static const ble_uuid128_t k_svc_uuid = BLE_UUID128_INIT(
    0x46, 0x53, 0x4E, 0x41, 0x52, 0x54, 0x54, 0x45,
    0x4B, 0x43, 0x4F, 0x50, 0x01, 0x00, 0x50, 0x4D);
/* 4D500002-... Control (READ | WRITE | WRITE_NO_RSP | NOTIFY) */
static const ble_uuid128_t k_ctl_uuid = BLE_UUID128_INIT(
    0x46, 0x53, 0x4E, 0x41, 0x52, 0x54, 0x54, 0x45,
    0x4B, 0x43, 0x4F, 0x50, 0x02, 0x00, 0x50, 0x4D);
/* 4D500003-... Data stream (NOTIFY) */
static const ble_uuid128_t k_dat_uuid = BLE_UUID128_INIT(
    0x46, 0x53, 0x4E, 0x41, 0x52, 0x54, 0x54, 0x45,
    0x4B, 0x43, 0x4F, 0x50, 0x03, 0x00, 0x50, 0x4D);

static portMUX_TYPE s_ble_mux = portMUX_INITIALIZER_UNLOCKED;
static bool s_nimble_inited = false;
static _Atomic bool s_hs_synced = false;
static uint8_t s_own_addr_type = BLE_OWN_ADDR_PUBLIC;
static _Atomic bool s_ble_wanted = false;
static _Atomic bool s_abort_req = false;
static uint16_t s_conn_handle = BLE_HS_CONN_HANDLE_NONE;
static uint16_t s_ctl_val_handle = 0u;
static uint16_t s_dat_val_handle = 0u;
static bool s_ctl_sub = false;
static bool s_dat_sub = false;
static mp_transfer_ble_status_t s_ble_st = {
    .supported = true,
    .mtu = 23u,
    .name = MP_BLE_DEVICE_NAME,
};

/* Single-slot command handoff to Core-0 PSRAM pump worker */
static SemaphoreHandle_t s_pump_sem = NULL;
static StaticSemaphore_t s_pump_sem_buf;
static TaskHandle_t s_pump_task = NULL;
static mp_ble_cmd_t s_pending_cmd;
static bool s_has_pending_cmd = false;

#if defined(CONFIG_BT_NIMBLE_ROLE_OBSERVER)
#define MP_BLE_SCAN_CAP      32u
#define MP_BLE_SCAN_STALE_MS 15000u
static mp_ble_peer_t *s_scan_cache = NULL;
static uint32_t s_scan_seq = 0u;
static _Atomic bool s_scan_wanted = false;
static bool s_scan_active = false;
#endif

static int ble_gap_event_cb(struct ble_gap_event *event, void *arg);
static void ble_scan_update_locked_check(void);

static bool ble_notify_bytes(uint16_t attr_handle, const uint8_t *data, size_t len)
{
    uint16_t conn;
    portENTER_CRITICAL(&s_ble_mux);
    conn = s_conn_handle;
    portEXIT_CRITICAL(&s_ble_mux);
    if (conn == BLE_HS_CONN_HANDLE_NONE) return false;

    for (int retry = 0; retry < 40; ++retry) {
        if (atomic_load_explicit(&s_abort_req, memory_order_acquire)) return false;
        struct os_mbuf *om = ble_hs_mbuf_from_flat(data, (uint16_t)len);
        if (!om) {
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        int rc = ble_gatts_notify_custom(conn, attr_handle, om);
        if (rc == 0) return true;
        if (rc == BLE_HS_ENOMEM || rc == BLE_HS_EBUSY) {
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        return false;
    }
    return false;
}

static void ble_notify_ctl_str(const char *txt)
{
    if (!txt) return;
    (void)ble_notify_bytes(s_ctl_val_handle, (const uint8_t *)txt, strlen(txt));
}

static void ble_scan_update_locked_check(void)
{
#if defined(CONFIG_BT_NIMBLE_ROLE_OBSERVER)
    if (!s_nimble_inited) return;
    portENTER_CRITICAL(&s_ble_mux);
    bool connected = (s_conn_handle != BLE_HS_CONN_HANDLE_NONE);
    portEXIT_CRITICAL(&s_ble_mux);
    bool want = atomic_load_explicit(&s_hs_synced, memory_order_acquire) &&
                atomic_load_explicit(&s_scan_wanted, memory_order_acquire) && !connected;
    if (!want) {
        if (ble_gap_disc_active()) (void)ble_gap_disc_cancel();
        portENTER_CRITICAL(&s_ble_mux);
        s_scan_active = false;
        portEXIT_CRITICAL(&s_ble_mux);
        return;
    }
    if (ble_gap_disc_active()) {
        portENTER_CRITICAL(&s_ble_mux);
        s_scan_active = true;
        portEXIT_CRITICAL(&s_ble_mux);
        return;
    }
    struct ble_gap_disc_params p = {0};
    p.passive = 0;
    p.filter_duplicates = 0;
    /* Bounded 60 ms window / 100 ms interval (matching signal-lab RF budget). */
    p.itvl = 160;
    p.window = 96;
    int rc = ble_gap_disc(s_own_addr_type, BLE_HS_FOREVER, &p, ble_gap_event_cb, NULL);
    portENTER_CRITICAL(&s_ble_mux);
    s_scan_active = (rc == 0 || rc == BLE_HS_EALREADY);
    portEXIT_CRITICAL(&s_ble_mux);
    if (rc != 0 && rc != BLE_HS_EALREADY) {
        ESP_LOGW(TAG, "ble_gap_disc rc=%d", rc);
    }
#endif
}

static void ble_start_advertising_locked_check(void)
{
    if (!atomic_load_explicit(&s_hs_synced, memory_order_acquire) ||
        !atomic_load_explicit(&s_ble_wanted, memory_order_acquire)) return;
    portENTER_CRITICAL(&s_ble_mux);
    bool connected = (s_conn_handle != BLE_HS_CONN_HANDLE_NONE);
    portEXIT_CRITICAL(&s_ble_mux);
    if (connected) return;

    struct ble_hs_adv_fields adv = {0};
    adv.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    adv.name = (const uint8_t *)MP_BLE_DEVICE_NAME;
    adv.name_len = (uint8_t)strlen(MP_BLE_DEVICE_NAME);
    adv.name_is_complete = 1;
    (void)ble_gap_adv_set_fields(&adv);

    struct ble_hs_adv_fields rsp = {0};
    rsp.uuids128 = &k_svc_uuid;
    rsp.num_uuids128 = 1;
    rsp.uuids128_is_complete = 1;
    (void)ble_gap_adv_rsp_set_fields(&rsp);

    struct ble_gap_adv_params adv_params = {0};
    adv_params.conn_mode = BLE_GAP_CONN_MODE_UND;
    adv_params.disc_mode = BLE_GAP_DISC_MODE_GEN;
    adv_params.itvl_min = 0x00A0; /* 100 ms */
    adv_params.itvl_max = 0x0100; /* 160 ms */

    int rc = ble_gap_adv_start(s_own_addr_type, NULL, BLE_HS_FOREVER, &adv_params,
                               ble_gap_event_cb, NULL);
    portENTER_CRITICAL(&s_ble_mux);
    s_ble_st.advertising = (rc == 0 || rc == BLE_HS_EALREADY);
    portEXIT_CRITICAL(&s_ble_mux);
    if (rc != 0 && rc != BLE_HS_EALREADY) {
        ESP_LOGW(TAG, "ble_gap_adv_start rc=%d", rc);
    }
}

static void ble_pump_task(void *arg)
{
    (void)arg;
    uint8_t pkt[252];
    for (;;) {
        if (xSemaphoreTake(s_pump_sem, portMAX_DELAY) != pdTRUE) continue;

        mp_ble_cmd_t cmd;
        bool has = false;
        uint16_t conn = BLE_HS_CONN_HANDLE_NONE;
        uint16_t mtu = 23u;
        portENTER_CRITICAL(&s_ble_mux);
        if (s_has_pending_cmd) {
            cmd = s_pending_cmd;
            s_has_pending_cmd = false;
            has = true;
            s_ble_st.busy = true;
            s_ble_st.progress_pct = 0u;
        }
        conn = s_conn_handle;
        mtu = s_ble_st.mtu;
        portEXIT_CRITICAL(&s_ble_mux);
        if (!has) continue;

        if (conn != BLE_HS_CONN_HANDLE_NONE) {
            uint16_t live_mtu = ble_att_mtu(conn);
            if (live_mtu >= 23u) {
                mtu = live_mtu;
                portENTER_CRITICAL(&s_ble_mux);
                if (s_conn_handle == conn) s_ble_st.mtu = live_mtu;
                portEXIT_CRITICAL(&s_ble_mux);
            }
        }

        atomic_store_explicit(&s_abort_req, false, memory_order_release);
        size_t max_notify = (mtu > 23u) ? (size_t)(mtu - 3u) : 20u;
        if (max_notify > 240u) max_notify = 240u;

        if (cmd.kind == MP_BLE_CMD_DEL_PHOTO) {
            bool ok = mp_storage_photo_delete_by_name(cmd.filename);
            ble_notify_ctl_str(ok ? "{\"deleted\":true}" : "{\"deleted\":false}");
        } else if (cmd.kind == MP_BLE_CMD_DEL_ECHO) {
            int slot = -1;
            bool ok = mp_storage_echo_delete_by_name(cmd.filename, &slot);
            if (ok && slot >= 0 && s_ble_echo_del_cb) s_ble_echo_del_cb(slot);
            ble_notify_ctl_str(ok ? "{\"deleted\":true}" : "{\"deleted\":false}");
        } else if (cmd.kind == MP_BLE_CMD_LIST) {
            const size_t jcap = mp_transfer_list_capacity();
            char *jbuf = (char *)heap_caps_malloc(jcap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
            if (jbuf) {
                size_t jlen = mp_transfer_build_list_json(jbuf, jcap);
                size_t off = 0u;
                while (off < jlen && !atomic_load_explicit(&s_abort_req, memory_order_acquire)) {
                    size_t take = jlen - off;
                    if (take > max_notify) take = max_notify;
                    if (!ble_notify_bytes(s_dat_val_handle, (const uint8_t *)jbuf + off, take)) break;
                    off += take;
                    vTaskDelay(pdMS_TO_TICKS(6));
                }
                free(jbuf);
                if (jlen && off == jlen) {
                    char done[64];
                    snprintf(done, sizeof(done), "{\"list_done\":true,\"bytes\":%u}", (unsigned)off);
                    ble_notify_ctl_str(done);
                } else if (!atomic_load_explicit(&s_abort_req, memory_order_acquire)) {
                    ble_notify_ctl_str("{\"err\":\"list_failed\"}");
                }
            } else {
                ble_notify_ctl_str("{\"err\":\"oom\"}");
            }
        } else if (cmd.kind == MP_BLE_CMD_GET_PHOTO || cmd.kind == MP_BLE_CMD_GET_ECHO) {
            bool is_echo = (cmd.kind == MP_BLE_CMD_GET_ECHO);
            uint32_t fsize = 0u;
            uint32_t crc = mp_storage_file_crc32(is_echo, cmd.filename, &fsize);
            if (fsize == 0u) {
                ble_notify_ctl_str("{\"err\":\"not_found\"}");
            } else {
                portENTER_CRITICAL(&s_ble_mux);
                memcpy(s_ble_st.last_file, cmd.filename, sizeof(s_ble_st.last_file));
                s_ble_st.last_file[sizeof(s_ble_st.last_file) - 1u] = '\0';
                portEXIT_CRITICAL(&s_ble_mux);

                mp_storage_file_stream_t stream;
                if (!mp_storage_file_open_read(is_echo, cmd.filename, &stream)) {
                    ble_notify_ctl_str("{\"err\":\"not_found\"}");
                } else {
                    const size_t blk_cap = 4096u;
                    uint8_t *rbuf = (uint8_t *)heap_caps_malloc(blk_cap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
                    uint8_t small_blk[256];
                    uint8_t *blk = rbuf ? rbuf : small_blk;
                    size_t eff_cap = rbuf ? blk_cap : sizeof(small_blk);

                    char hdr[128];
                    snprintf(hdr, sizeof(hdr),
                             "{\"ok\":true,\"kind\":\"%s\",\"name\":\"%s\",\"size\":%u,\"crc32\":\"%08X\"}",
                             is_echo ? "echo" : "photo", cmd.filename, (unsigned)fsize, (unsigned)crc);
                    ble_notify_ctl_str(hdr);
                    vTaskDelay(pdMS_TO_TICKS(15));

                    size_t payload_max = (max_notify > 4u) ? (max_notify - 4u) : 16u;
                    uint32_t off = 0u;
                    bool ok = true;
                    while (off < fsize && !atomic_load_explicit(&s_abort_req, memory_order_acquire)) {
                        size_t blk_want = fsize - off;
                        if (blk_want > eff_cap) blk_want = eff_cap;
                        size_t blk_got = mp_storage_file_read_stream(&stream, off, blk, blk_want);
                        if (blk_got == 0u) { ok = false; break; }
                        size_t pos = 0u;
                        while (pos < blk_got && !atomic_load_explicit(&s_abort_req, memory_order_acquire)) {
                            size_t take = blk_got - pos;
                            if (take > payload_max) take = payload_max;
                            pkt[0] = (uint8_t)(off & 0xFFu);
                            pkt[1] = (uint8_t)((off >> 8) & 0xFFu);
                            pkt[2] = (uint8_t)((off >> 16) & 0xFFu);
                            pkt[3] = (uint8_t)((off >> 24) & 0xFFu);
                            memcpy(pkt + 4, blk + pos, take);
                            if (!ble_notify_bytes(s_dat_val_handle, pkt, 4u + take)) { ok = false; break; }
                            off += (uint32_t)take;
                            pos += take;

                            uint8_t pct = (uint8_t)((uint64_t)off * 100u / fsize);
                            portENTER_CRITICAL(&s_ble_mux);
                            s_ble_st.progress_pct = pct;
                            portEXIT_CRITICAL(&s_ble_mux);
                            vTaskDelay(pdMS_TO_TICKS(5));
                        }
                        if (!ok) break;
                    }
                    mp_storage_file_close(&stream);
                    free(rbuf);
                    if (ok && off == fsize) {
                        char fin[96];
                        snprintf(fin, sizeof(fin), "{\"done\":true,\"size\":%u,\"crc32\":\"%08X\"}",
                                 (unsigned)fsize, (unsigned)crc);
                        ble_notify_ctl_str(fin);
                        portENTER_CRITICAL(&s_ble_mux);
                        s_ble_st.transfers++;
                        s_ble_st.progress_pct = 100u;
                        portEXIT_CRITICAL(&s_ble_mux);
                    } else {
                        portENTER_CRITICAL(&s_ble_mux);
                        bool preempted = s_has_pending_cmd;
                        bool still_conn = (s_conn_handle != BLE_HS_CONN_HANDLE_NONE);
                        portEXIT_CRITICAL(&s_ble_mux);
                        if (!preempted && still_conn) {
                            ble_notify_ctl_str("{\"err\":\"aborted\"}");
                        }
                    }
                }
            }
        }

        portENTER_CRITICAL(&s_ble_mux);
        if (!s_has_pending_cmd) s_ble_st.busy = false;
        portEXIT_CRITICAL(&s_ble_mux);
    }
}

static int ble_gatt_access_cb(uint16_t conn_handle, uint16_t attr_handle,
                              struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle;
    (void)arg;
    if (attr_handle == s_ctl_val_handle) {
        if (ctxt->op == BLE_GATT_ACCESS_OP_READ_CHR) {
            mp_storage_info_t si;
            mp_transfer_http_status_t hs;
            mp_storage_get_info(&si);
            mp_transfer_http_get_status(&hs);
            char status_json[192];
            int n = snprintf(status_json, sizeof(status_json),
                             "{\"ver\":1,\"photos\":%u,\"echos\":%u,\"nand_kb\":%u,\"wifi\":\"%s\"}",
                             (unsigned)si.photo_count, (unsigned)si.echo_count,
                             (unsigned)si.total_kb, hs.wifi_url);
            if (n < 0) return BLE_ATT_ERR_UNLIKELY;
            int rc = os_mbuf_append(ctxt->om, status_json, (uint16_t)n);
            return (rc == 0) ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
        }
        if (ctxt->op == BLE_GATT_ACCESS_OP_WRITE_CHR) {
            char raw[64];
            uint16_t olen = OS_MBUF_PKTLEN(ctxt->om);
            if (olen == 0u || olen >= sizeof(raw)) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
            uint16_t copied = 0u;
            if (ble_hs_mbuf_to_flat(ctxt->om, raw, sizeof(raw) - 1u, &copied) != 0) {
                return BLE_ATT_ERR_UNLIKELY;
            }
            raw[copied] = '\0';

            mp_ble_cmd_t cmd;
            if (!mp_ble_proto_parse_cmd(raw, copied, &cmd)) {
                ble_notify_ctl_str("{\"err\":\"bad_cmd\"}");
                return 0;
            }
            if (cmd.kind == MP_BLE_CMD_STOP) {
                atomic_store_explicit(&s_abort_req, true, memory_order_release);
                ble_notify_ctl_str("{\"stopped\":true}");
                return 0;
            }
            if (cmd.kind == MP_BLE_CMD_STATUS) {
                mp_storage_info_t si;
                mp_storage_get_info(&si);
                char msg[128];
                snprintf(msg, sizeof(msg), "{\"photos\":%u,\"echos\":%u,\"used_kb\":%u,\"total_kb\":%u}",
                         (unsigned)si.photo_count, (unsigned)si.echo_count,
                         (unsigned)si.used_kb, (unsigned)si.total_kb);
                ble_notify_ctl_str(msg);
                return 0;
            }
            /* Async NAND/streaming commands (LIST / GET_* / DEL_*): keep file I/O off
             * the 4 KB nimble_host stack by dispatching to the 10 KB pump worker. */
            atomic_store_explicit(&s_abort_req, true, memory_order_release);
            portENTER_CRITICAL(&s_ble_mux);
            s_pending_cmd = cmd;
            s_has_pending_cmd = true;
            portEXIT_CRITICAL(&s_ble_mux);
            if (s_pump_sem) xSemaphoreGive(s_pump_sem);
            return 0;
        }
    }
    return 0;
}

static const struct ble_gatt_svc_def k_gatt_svcs[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &k_svc_uuid.u,
        .characteristics = (struct ble_gatt_chr_def[]) {
            {
                .uuid = &k_ctl_uuid.u,
                .access_cb = ble_gatt_access_cb,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE |
                         BLE_GATT_CHR_F_WRITE_NO_RSP | BLE_GATT_CHR_F_NOTIFY,
                .val_handle = &s_ctl_val_handle,
            },
            {
                .uuid = &k_dat_uuid.u,
                .access_cb = ble_gatt_access_cb,
                .flags = BLE_GATT_CHR_F_NOTIFY,
                .val_handle = &s_dat_val_handle,
            },
            {0},
        },
    },
    {0},
};

static int ble_gap_event_cb(struct ble_gap_event *event, void *arg)
{
    (void)arg;
    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status == 0) {
            uint16_t mtu = ble_att_mtu(event->connect.conn_handle);
            portENTER_CRITICAL(&s_ble_mux);
            s_conn_handle = event->connect.conn_handle;
            s_ble_st.connected = true;
            s_ble_st.advertising = false;
            s_ble_st.mtu = mtu;
            portEXIT_CRITICAL(&s_ble_mux);
            ESP_LOGW(TAG, "BLE client connected (handle=%u, mtu=%u)",
                     (unsigned)event->connect.conn_handle, (unsigned)mtu);
            ble_scan_update_locked_check();
        } else {
            portENTER_CRITICAL(&s_ble_mux);
            s_ble_st.advertising = false;
            portEXIT_CRITICAL(&s_ble_mux);
            ble_start_advertising_locked_check();
        }
        return 0;

    case BLE_GAP_EVENT_DISCONNECT:
        atomic_store_explicit(&s_abort_req, true, memory_order_release);
        portENTER_CRITICAL(&s_ble_mux);
        s_conn_handle = BLE_HS_CONN_HANDLE_NONE;
        s_ctl_sub = false;
        s_dat_sub = false;
        s_ble_st.connected = false;
        s_ble_st.busy = false;
        s_ble_st.mtu = 23u;
        portEXIT_CRITICAL(&s_ble_mux);
        ble_start_advertising_locked_check();
        ble_scan_update_locked_check();
        return 0;

    case BLE_GAP_EVENT_MTU:
        portENTER_CRITICAL(&s_ble_mux);
        s_ble_st.mtu = event->mtu.value;
        portEXIT_CRITICAL(&s_ble_mux);
        return 0;

    case BLE_GAP_EVENT_SUBSCRIBE:
        portENTER_CRITICAL(&s_ble_mux);
        if (event->subscribe.attr_handle == s_ctl_val_handle) {
            s_ctl_sub = event->subscribe.cur_notify != 0u;
        } else if (event->subscribe.attr_handle == s_dat_val_handle) {
            s_dat_sub = event->subscribe.cur_notify != 0u;
        }
        portEXIT_CRITICAL(&s_ble_mux);
        return 0;

    case BLE_GAP_EVENT_ADV_COMPLETE:
        portENTER_CRITICAL(&s_ble_mux);
        s_ble_st.advertising = false;
        portEXIT_CRITICAL(&s_ble_mux);
        ble_start_advertising_locked_check();
        return 0;

#if defined(CONFIG_BT_NIMBLE_ROLE_OBSERVER)
    case BLE_GAP_EVENT_DISC: {
        const struct ble_gap_disc_desc *d = &event->disc;
        char name[33];
        mp_ble_parse_ad_name(d->data, d->length_data, name, sizeof(name));
        uint8_t addr[6];
        for (size_t i = 0u; i < 6u; ++i) addr[i] = d->addr.val[5u - i];
        uint8_t atype = (uint8_t)(d->addr.type & 1u);
        bool conn_adv = (d->event_type == BLE_HCI_ADV_RPT_EVTYPE_ADV_IND ||
                         d->event_type == BLE_HCI_ADV_RPT_EVTYPE_DIR_IND);
        uint32_t now_ms = (uint32_t)((uint64_t)esp_timer_get_time() / 1000ULL);
        if (now_ms == 0u) now_ms = 1u;

        portENTER_CRITICAL(&s_ble_mux);
        if (s_scan_cache) {
            size_t slot = MP_BLE_SCAN_CAP;
            size_t empty = MP_BLE_SCAN_CAP;
            size_t oldest = 0u;
            uint32_t oldest_age = 0u;
            for (size_t i = 0u; i < MP_BLE_SCAN_CAP; ++i) {
                if (s_scan_cache[i].last_seen_ms == 0u) {
                    if (empty == MP_BLE_SCAN_CAP) empty = i;
                    continue;
                }
                if (s_scan_cache[i].addr_type == atype &&
                    memcmp(s_scan_cache[i].addr, addr, 6u) == 0) {
                    slot = i;
                    break;
                }
                uint32_t age = now_ms - s_scan_cache[i].last_seen_ms;
                if (age >= oldest_age) {
                    oldest_age = age;
                    oldest = i;
                }
            }
            bool matched = (slot < MP_BLE_SCAN_CAP);
            if (!matched) slot = (empty < MP_BLE_SCAN_CAP) ? empty : oldest;
            mp_ble_peer_t *e = &s_scan_cache[slot];
            if (!matched) {
                memset(e, 0, sizeof(*e));
                memcpy(e->addr, addr, 6u);
                e->addr_type = atype;
                e->connectable = conn_adv;
            } else {
                e->connectable = e->connectable || conn_adv;
            }
            if (name[0] != '\0') {
                memcpy(e->name, name, sizeof(e->name));
                e->name[sizeof(e->name) - 1u] = '\0';
            }
            e->rssi = d->rssi;
            e->last_seen_ms = now_ms;
            s_scan_seq++;
            if (s_scan_seq == 0u) s_scan_seq = 1u;
        }
        portEXIT_CRITICAL(&s_ble_mux);
        return 0;
    }

    case BLE_GAP_EVENT_DISC_COMPLETE:
        portENTER_CRITICAL(&s_ble_mux);
        s_scan_active = false;
        portEXIT_CRITICAL(&s_ble_mux);
        ble_scan_update_locked_check();
        return 0;
#endif

    default:
        return 0;
    }
}

static void ble_on_sync(void)
{
    int rc = ble_hs_util_ensure_addr(0);
    if (rc == 0) {
        rc = ble_hs_id_infer_auto(0, &s_own_addr_type);
    }
    bool synced = (rc == 0);
    atomic_store_explicit(&s_hs_synced, synced, memory_order_release);
    if (synced) {
        ESP_LOGW(TAG, "NimBLE synced (addr_type=%u)", (unsigned)s_own_addr_type);
        ble_start_advertising_locked_check();
        ble_scan_update_locked_check();
    }
}

static void ble_on_reset(int reason)
{
    ESP_LOGW(TAG, "NimBLE reset reason=%d", reason);
    atomic_store_explicit(&s_hs_synced, false, memory_order_release);
#if defined(CONFIG_BT_NIMBLE_ROLE_OBSERVER)
    portENTER_CRITICAL(&s_ble_mux);
    s_scan_active = false;
    portEXIT_CRITICAL(&s_ble_mux);
#endif
}

static void ble_host_task(void *param)
{
    (void)param;
    nimble_port_run();
    nimble_port_freertos_deinit();
}

static bool ble_ensure_inited(void)
{
    if (s_nimble_inited) return true;
    esp_err_t err = nimble_port_init();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "nimble_port_init failed: %s", esp_err_to_name(err));
        return false;
    }

    ble_hs_cfg.reset_cb = ble_on_reset;
    ble_hs_cfg.sync_cb = ble_on_sync;
    ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
    ble_hs_cfg.sm_io_cap = BLE_SM_IO_CAP_NO_IO;
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_sc = 1;

    ble_svc_gap_init();
    ble_svc_gatt_init();
    if (ble_gatts_count_cfg(k_gatt_svcs) != 0 || ble_gatts_add_svcs(k_gatt_svcs) != 0) {
        ESP_LOGW(TAG, "NimBLE GATT register failed");
        (void)nimble_port_deinit();
        return false;
    }
    (void)ble_svc_gap_device_name_set(MP_BLE_DEVICE_NAME);
    ble_store_config_init();

    if (!s_pump_sem) {
        s_pump_sem = xSemaphoreCreateBinaryStatic(&s_pump_sem_buf);
    }
    if (!s_pump_task) {
        if (xTaskCreatePinnedToCoreWithCaps(
                ble_pump_task, "mp_ble_pump", MP_BLE_PUMP_STACK, NULL, 3,
                &s_pump_task, 0, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
            s_pump_task = NULL;
            ESP_LOGW(TAG, "Failed to create mp_ble_pump task");
            (void)nimble_port_deinit();
            return false;
        }
    }

    nimble_port_freertos_init(ble_host_task);
    s_nimble_inited = true;
    ESP_LOGW(TAG, "NimBLE BLE GATT transfer initialized (%s)", MP_BLE_DEVICE_NAME);
    return true;
}

bool mp_transfer_ble_start(void)
{
    atomic_store_explicit(&s_ble_wanted, true, memory_order_release);
    if (!ble_ensure_inited()) return false;
    if (atomic_load_explicit(&s_hs_synced, memory_order_acquire)) {
        ble_start_advertising_locked_check();
    }
    return true;
}

void mp_transfer_ble_stop(void)
{
    atomic_store_explicit(&s_ble_wanted, false, memory_order_release);
    atomic_store_explicit(&s_abort_req, true, memory_order_release);
    if (!s_nimble_inited) return;
    (void)ble_gap_adv_stop();
    uint16_t conn;
    portENTER_CRITICAL(&s_ble_mux);
    conn = s_conn_handle;
    s_ble_st.advertising = false;
    portEXIT_CRITICAL(&s_ble_mux);
    if (conn != BLE_HS_CONN_HANDLE_NONE) {
        (void)ble_gap_terminate(conn, BLE_ERR_REM_USER_CONN_TERM);
    }
}

void mp_transfer_ble_get_status(mp_transfer_ble_status_t *out)
{
    if (!out) return;
    portENTER_CRITICAL(&s_ble_mux);
    *out = s_ble_st;
    portEXIT_CRITICAL(&s_ble_mux);
}

bool mp_ble_scan_supported(void)
{
#if defined(CONFIG_BT_NIMBLE_ROLE_OBSERVER)
    return true;
#else
    return false;
#endif
}

bool mp_ble_scan_start(void)
{
#if defined(CONFIG_BT_NIMBLE_ROLE_OBSERVER)
    portENTER_CRITICAL(&s_ble_mux);
    bool have_cache = (s_scan_cache != NULL);
    portEXIT_CRITICAL(&s_ble_mux);
    if (!have_cache) {
        mp_ble_peer_t *buf = (mp_ble_peer_t *)heap_caps_calloc(
            MP_BLE_SCAN_CAP, sizeof(mp_ble_peer_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!buf) return false;
        portENTER_CRITICAL(&s_ble_mux);
        if (!s_scan_cache) {
            s_scan_cache = buf;
            buf = NULL;
        }
        portEXIT_CRITICAL(&s_ble_mux);
        if (buf) free(buf);
    }
    atomic_store_explicit(&s_scan_wanted, true, memory_order_release);
    if (!ble_ensure_inited()) return false;
    if (atomic_load_explicit(&s_hs_synced, memory_order_acquire)) ble_scan_update_locked_check();
    return true;
#else
    return false;
#endif
}

void mp_ble_scan_stop(void)
{
#if defined(CONFIG_BT_NIMBLE_ROLE_OBSERVER)
    atomic_store_explicit(&s_scan_wanted, false, memory_order_release);
    if (s_nimble_inited && ble_gap_disc_active()) {
        (void)ble_gap_disc_cancel();
    }
    portENTER_CRITICAL(&s_ble_mux);
    s_scan_active = false;
    portEXIT_CRITICAL(&s_ble_mux);
#endif
}

size_t mp_ble_scan_copy(mp_ble_peer_t *out, size_t cap, uint32_t *out_seq, bool *out_active)
{
#if defined(CONFIG_BT_NIMBLE_ROLE_OBSERVER)
    uint32_t now_ms = (uint32_t)((uint64_t)esp_timer_get_time() / 1000ULL);
    if (now_ms == 0u) now_ms = 1u;
    uint8_t order[MP_BLE_SCAN_CAP];
    size_t live = 0u;

    portENTER_CRITICAL(&s_ble_mux);
    uint32_t seq = s_scan_seq;
    bool active = s_scan_active;
    if (s_scan_cache) {
        for (size_t i = 0u; i < MP_BLE_SCAN_CAP; ++i) {
            uint32_t ts = s_scan_cache[i].last_seen_ms;
            if (ts == 0u || (now_ms - ts) > MP_BLE_SCAN_STALE_MS) continue;
            size_t pos = live++;
            int8_t rssi = s_scan_cache[i].rssi;
            while (pos > 0u && s_scan_cache[order[pos - 1u]].rssi < rssi) {
                order[pos] = order[pos - 1u];
                --pos;
            }
            order[pos] = (uint8_t)i;
        }
    }
    size_t take = (out && cap > 0u) ? ((live < cap) ? live : cap) : 0u;
    for (size_t i = 0u; i < take; ++i) {
        out[i] = s_scan_cache[order[i]];
    }
    portEXIT_CRITICAL(&s_ble_mux);

    if (out_seq) *out_seq = seq;
    if (out_active) *out_active = active;
    return take;
#else
    (void)out;
    (void)cap;
    if (out_seq) *out_seq = 0u;
    if (out_active) *out_active = false;
    return 0u;
#endif
}

#else /* Host simulator or BT-disabled stub */

static mp_transfer_ble_status_t s_sim_ble = {
    .supported = true,
    .mtu = 256u,
    .name = "Mosaico-Pocket",
};

bool mp_transfer_ble_start(void)
{
    s_sim_ble.advertising = true;
    return true;
}

void mp_transfer_ble_stop(void)
{
    s_sim_ble.advertising = false;
    s_sim_ble.connected = false;
    s_sim_ble.busy = false;
}

void mp_transfer_ble_get_status(mp_transfer_ble_status_t *out)
{
    if (out) *out = s_sim_ble;
}

static bool s_sim_ble_scan = false;

bool mp_ble_scan_supported(void)
{
    return true;
}

bool mp_ble_scan_start(void)
{
    s_sim_ble_scan = true;
    return true;
}

void mp_ble_scan_stop(void)
{
    s_sim_ble_scan = false;
}

size_t mp_ble_scan_copy(mp_ble_peer_t *out, size_t cap, uint32_t *out_seq, bool *out_active)
{
    (void)out;
    (void)cap;
    if (out_seq) *out_seq = 0u;
    if (out_active) *out_active = s_sim_ble_scan;
    return 0u;
}
#endif
