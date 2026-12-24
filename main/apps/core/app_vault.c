// SPDX-License-Identifier: Apache-2.0
/**
 * Page 1 Slot 3: Vault (留声相册) — 35mm Backlit Light-Table
 * & Microcassette Tape Rack (`CH 01–08`).
 *
 * Pure #000000 OLED chassis + #FCFCFF ink + restrained #FF4C01 orange &
 * #E8362D vermilion red accents; zero double symbols, zero %f formatting.
 */
#include "mp_apps_decl.h"
#include "mp_compact_ui.h"
#include "mp_audio.h"
#include "mp_transfer_media.h"
#include "mp_font.h"
#include "mp_hw_bridge.h"
#include "mp_icons.h"
#include "mp_photo_save.h"
#include "mp_store.h"
#include "mp_theme.h"
#include "mp_transfer_http.h"
#include "mp_tz.h"
#include "mp_ui.h"
#include "mp_vault_entry.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define THUMB_W          160
#define THUMB_H          120
#define VLT_QR_SIZE      152
#define VLT_SEND_QR_SIZE 224
#define VLT_QR_STRIDE    ((VLT_SEND_QR_SIZE + 7) / 8)

/* Palette tokens (35mm darkroom + true-black OLED) */
#define VLT_C_BG         MP_C_BG                  /* #000000 pure OLED */
#define VLT_C_RULE       mp_rgb565(0x24262Au)     /* 1px hairline divider */
#define VLT_C_BORDER     mp_rgb565(0x2E3138u)     /* anodized chassis rim */
#define VLT_C_MUTED      mp_rgb565(0x7A7E86u)     /* calm inactive tab / label */
#define VLT_C_DIM        mp_rgb565(0x525660u)     /* quiet empty slot text */
#define VLT_C_FILM_BASE  mp_rgb565(0x0A0B0Du)     /* 35mm acetate strip */
#define VLT_C_RAIL       mp_rgb565(0x060708u)     /* sprocket rail deep black */
#define VLT_C_SPROCKET   mp_rgb565(0x2C2A26u)     /* warm backlit perforation */
#define VLT_C_SPROCK_HI  mp_rgb565(0x47433Cu)     /* backlit perforation bevel */
#define VLT_C_REBATE     mp_rgb565(0xE86A24u)     /* vintage orange film code */
#define VLT_C_RED        mp_rgb565(0xE8362Du)     /* vermilion red / sentry / delete */
#define VLT_C_TAPE_BAY   mp_rgb565(0x0E0F12u)     /* empty cassette bay */
#define VLT_C_TAPE_ACT   mp_rgb565(0x16171Bu)     /* recorded cassette bay */
#define VLT_C_TAPE_PLAY  mp_rgb565(0x1F1712u)     /* playing cassette bay */
#define VLT_C_TAPE_PACK  mp_rgb565(0x595248u)     /* ferric oxide tape reel */

/* Light-table & chrome layout geometry (480x480 R60-safe) */
#define VLT_TABLE_X      24
#define VLT_TABLE_Y      58
#define VLT_TABLE_W      432
#define VLT_TABLE_H      338
#define VLT_RAIL_H       50
#define VLT_WIN_X        36
#define VLT_WIN_Y        112
#define VLT_WIN_W        408
#define VLT_WIN_H        230

typedef struct {
    uint8_t tab;        /* 0=Photos, 1=Echo Memos, 2=transfer detail (legacy ID) */
    uint8_t return_tab; /* 2 means an external shortcut opened transfer directly. */
    uint16_t photos_before_transfer;
    char outgoing[32];
    bool from_recorder;
    bool more_open;
    bool more_pressed;
    bool had_wifi_before_ap;
    uint8_t share_mode; /* 0=Wi-Fi HTTP/AP, 1=Bluetooth BLE */
    bool fullscreen;    /* Tab 0 fullscreen photo lightbox */
    int photo_idx;
    int echo_sel;       /* 0..7 active tape slot for BOOT playback */
    uint16_t thumb[THUMB_W * THUMB_H];
    int loaded_idx;
    uint32_t anim_ms;
    uint16_t qr_size;
    char qr_url[sizeof(((mp_transfer_status_t *)0)->qr_url)];
    uint8_t qr_bits[VLT_QR_STRIDE * VLT_SEND_QR_SIZE];
} vault_state_t;

_Static_assert(sizeof(vault_state_t) <= MP_APP_STATE_ARENA_BYTES,
               "vault_state_t must fit MP_APP_STATE_ARENA_BYTES");

static const mp_box_t more_button = {290, 0, 50, MP_COMPACT_HEADER_H};
static const mp_box_t transfer_item = {194, 56, 256, 88};
static const mp_box_t capture_item = {194, 150, 256, 88};
static const mp_box_t retry_hotspot = {36, 204, 408, 88};
static const mp_box_t share_tabs[] = {{42, 56, 198, 30}, {240, 56, 198, 30}};

static void vault_stop_sharing(void)
{
    mp_hw_transfer_wifi_stop();
    mp_hw_transfer_ble_stop();
}

static void vault_activate_share_mode(vault_state_t *st)
{
    if (st->share_mode == 0u) {
        mp_hw_transfer_ble_stop();
    } else {
        mp_hw_transfer_wifi_stop();
        (void)mp_hw_transfer_ble_start();
    }
}

static void start_hotspot(mp_ctx_t *ctx, vault_state_t *st)
{
    mp_transfer_status_t cur;
    mp_hw_transfer_get_status(&cur);
    if (!cur.ap_active) {
        st->had_wifi_before_ap = (ctx->sensors &&
                                  (ctx->sensors->wifi_online || ctx->sensors->wifi_state != 0));
    }
    bool ok = st->outgoing[0] ? mp_transfer_http_send(st->outgoing) : mp_hw_transfer_wifi_start(true);
    if (!ok && ctx->toast)
        ctx->toast(ctx, ctx->lang_en ? "Hotspot failed. Try again" : "开启热点失败，请重试");
}

static void select_recording(mp_ctx_t *ctx, vault_state_t *st)
{
    if (!ctx->store || ctx->store->echo_slots[st->echo_sel].valid) return;
    for (int i = 0; i < MP_ECHO_SLOTS; i++) {
        if (ctx->store->echo_slots[i].valid) {
            st->echo_sel = i;
            break;
        }
    }
}

static void open_transfer(mp_ctx_t *ctx, vault_state_t *st, bool send)
{
    char file[32] = {0};
    if (send && !mp_media_select(st->tab == 1, st->tab == 1 ? st->echo_sel : st->photo_idx, file)) {
        if (ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Select a saved file" : "请选择已保存的文件");
        return;
    }
    if (mp_audio_echo_is_playing(ctx->audio)) mp_audio_echo_stop(ctx->audio);
    memcpy(st->outgoing, file, sizeof(file));
    st->return_tab = st->tab;
    st->photos_before_transfer = mp_hw_photo_count();
    st->tab = 2;
    st->share_mode = 0;
    vault_activate_share_mode(st);
    if (send) start_hotspot(ctx, st);
}

static void vault_enter(mp_ctx_t *ctx, void *state, uint8_t tab)
{
    if (!state) return;
    vault_state_t *st = (vault_state_t *)state;
    st->tab = (tab <= 2u) ? tab : 0u;
    st->return_tab = st->tab;
    st->outgoing[0] = 0;
    st->from_recorder = false;
    st->more_open = st->more_pressed = false;
    st->had_wifi_before_ap = false;
    st->share_mode = 0u;
    st->fullscreen = false;
    int count = mp_hw_photo_count();
    st->photo_idx = count ? count - 1 : 0;
    st->echo_sel = 0;
    st->loaded_idx = -1;
    st->anim_ms = 0u;
    st->qr_size = 0;
    st->qr_url[0] = '\0';
    memset(st->thumb, 0, sizeof(st->thumb));
    if (tab >= MP_VAULT_SEND_ECHO_BASE && tab < MP_VAULT_SEND_ECHO_BASE + MP_ECHO_SLOTS) {
        st->tab = 1;
        st->echo_sel = tab - MP_VAULT_SEND_ECHO_BASE;
        open_transfer(ctx, st, true);
        st->from_recorder = st->tab == 2;
    } else if (st->tab == 1u) {
        select_recording(ctx, st);
    } else if (st->tab == 2u) {
        vault_activate_share_mode(st);
    }
}

static void vault_exit(mp_ctx_t *ctx, void *state)
{
    (void)state;
    vault_stop_sharing();
    if (ctx && mp_audio_echo_is_playing(ctx->audio)) {
        mp_audio_echo_stop(ctx->audio);
    }
}

static bool vault_back(mp_ctx_t *ctx, void *state)
{
    vault_state_t *st = (vault_state_t *)state;
    if (!st) return false;
    if (st->more_open) {
        st->more_open = st->more_pressed = false;
    } else if (st->tab == 2u && st->return_tab < 2u) {
        vault_stop_sharing();
        st->outgoing[0] = 0;
        if (st->from_recorder && ctx->open_app) {
            ctx->open_app(ctx, MP_APP_ECHO, (uint8_t)st->echo_sel);
            return true;
        }
        st->tab = st->return_tab;
        if (st->tab == 1u) select_recording(ctx, st);
        st->loaded_idx = -1;
        int count = mp_hw_photo_count();
        if (count != st->photos_before_transfer) st->photo_idx = count ? count - 1 : 0;
    } else if (st->tab == 0u && st->fullscreen) {
        st->fullscreen = false;
    } else {
        return false;
    }
    if (ctx && ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
    return true;
}

static void vault_tick(mp_ctx_t *ctx, void *state, uint32_t dt_ms)
{
    if (!state) return;
    vault_state_t *st = (vault_state_t *)state;
    (void)ctx;
    if (dt_ms > 200u) dt_ms = 200u;
    st->anim_ms += dt_ms;
}

static void vault_step_photo(mp_ctx_t *ctx, vault_state_t *st, int delta)
{
    if (!ctx || !st) return;
    int n = mp_hw_photo_count();
    if (n <= 0) {
        st->photo_idx = 0;
        st->loaded_idx = -1;
        st->fullscreen = false;
        return;
    }
    if (n == 1) {
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        return;
    }
    st->photo_idx = ((st->photo_idx + delta) % n + n) % n;
    st->loaded_idx = -1;
    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
}

static void vault_delete_current_photo(mp_ctx_t *ctx, vault_state_t *st)
{
    if (!ctx || !st) return;
    int n = mp_hw_photo_count();
    if (n <= 0) {
        st->photo_idx = 0;
        st->fullscreen = false;
        return;
    }
    if (st->photo_idx < 0 || st->photo_idx >= n) st->photo_idx = 0;
    if (mp_hw_photo_delete(st->photo_idx)) {
        int rem = mp_hw_photo_count();
        if (rem <= 0) {
            st->photo_idx = 0;
            st->fullscreen = false;
            memset(st->thumb, 0, sizeof(st->thumb));
        } else if (st->photo_idx >= rem) {
            st->photo_idx = rem - 1;
        }
        st->loaded_idx = -1;
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
        if (ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Photo Deleted" : "已删除底片");
    } else {
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        if (ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Delete failed" : "删除失败");
    }
}

static void vault_toggle_echo_slot(mp_ctx_t *ctx, vault_state_t *st, int slot)
{
    if (!ctx || !st || !ctx->store || slot < 0 || slot >= MP_ECHO_SLOTS) return;
    st->echo_sel = slot;
    mp_echo_meta_t *em = &ctx->store->echo_slots[slot];
    if (em->valid) {
        if (!ctx->audio) {
            if (ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Audio unavailable" : "音频未就绪");
            return;
        }
        if (mp_audio_echo_is_playing(ctx->audio) && mp_audio_echo_active_slot(ctx->audio) == slot) {
            mp_audio_echo_stop(ctx->audio);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        } else if (mp_hw_echo_ensure_loaded(ctx->audio, slot) &&
                   mp_audio_echo_play(ctx->audio, slot, em->pitch_mode)) {
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        } else {
            em->valid = 0u;
            em->duration_ds = 0u;
            em->repeat_daily = 0u;
            if (ctx->request_save) ctx->request_save(ctx);
            if (ctx->toast) {
                ctx->toast(ctx, ctx->lang_en ? "Audio missing · Re-record"
                                             : "音频缺失 · 请重新录音");
            }
        }
    } else if (ctx->open_app) {
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        ctx->open_app(ctx, MP_APP_ECHO, (uint8_t)slot);
    }
}

static void vault_input(mp_ctx_t *ctx, void *state, const mp_input_evt_t *ev)
{
    if (!ctx || !state || !ev) return;
    vault_state_t *st = (vault_state_t *)state;
    if (mp_photo_save_pending()) {
        if (ev->type == MP_INP_TAP) {
            if (mp_compact_hit_back(ev->x, ev->y) && ctx->go_home) ctx->go_home(ctx);
            else if (mp_compact_hit_right(ev->x, ev->y) && ctx->open_app)
                ctx->open_app(ctx, MP_APP_CAMERA, 0u);
        }
        return;
    }
    /* Capture the whole interaction while the menu is visible. An outside
     * tap can only dismiss it, even over a recording or a delete action. */
    if (st->more_open) {
        bool inside = mp_box_hit(transfer_item, ev->x, ev->y);
        st->more_pressed = ev->type == MP_INP_DOWN && inside;
        if (ev->type == MP_INP_TAP || ev->type == MP_INP_DOUBLE_TAP) {
            st->more_open = false;
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            if (inside) open_transfer(ctx, st, false);
            else if (mp_box_hit(capture_item, ev->x, ev->y) && ctx->open_app)
                ctx->open_app(ctx, st->tab ? MP_APP_ECHO : MP_APP_CAMERA, 0);
        } else if (ev->type == MP_INP_CANCEL) {
            st->more_open = false;
        }
        return;
    }
    if (st->tab < 2 && !st->fullscreen && mp_box_hit(more_button, ev->x, ev->y)) {
        st->more_pressed = ev->type == MP_INP_DOWN;
        if (ev->type == MP_INP_TAP) {
            st->more_open = true;
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        }
        return;
    }
    st->more_pressed = false;
    int n = mp_hw_photo_count();

    if (st->tab == 0u && st->fullscreen && n <= 0) {
        st->fullscreen = false;
    }

    if (st->tab == 0u && n > 0) {
        if (st->fullscreen && ev->type == MP_INP_SWIPE_DOWN) {
            st->fullscreen = false;
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            return;
        }
        if (ev->type == MP_INP_SWIPE_LEFT || ev->type == MP_INP_INTERACT_RIGHT) {
            vault_step_photo(ctx, st, 1);
            return;
        }
        if (ev->type == MP_INP_SWIPE_RIGHT || ev->type == MP_INP_INTERACT_LEFT) {
            vault_step_photo(ctx, st, -1);
            return;
        }
        if (ev->type == MP_INP_BOOT_CLICK) {
            if (n == 1) {
                st->fullscreen = !st->fullscreen;
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            } else {
                vault_step_photo(ctx, st, 1);
            }
            return;
        }
    } else if (st->tab == 0u && n == 0 && ev->type == MP_INP_BOOT_CLICK) {
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        if (ctx->open_app) ctx->open_app(ctx, MP_APP_CAMERA, 0);
        return;
    } else if (st->tab == 1u && ev->type == MP_INP_BOOT_CLICK) {
        if (mp_audio_echo_is_playing(ctx->audio)) {
            mp_audio_echo_stop(ctx->audio);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            return;
        }
        if (ctx->store) {
            int target = -1;
            int sel = mp_clampi(st->echo_sel, 0, MP_ECHO_SLOTS - 1);
            if (ctx->store->echo_slots[sel].valid) {
                target = sel;
            } else {
                for (int i = 0; i < MP_ECHO_SLOTS; i++) {
                    if (ctx->store->echo_slots[i].valid) {
                        target = i;
                        break;
                    }
                }
            }
            if (target >= 0) {
                vault_toggle_echo_slot(ctx, st, target);
            } else if (ctx->open_app) {
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                ctx->open_app(ctx, MP_APP_ECHO, (uint8_t)sel);
            }
        }
        return;
    }

    /* Long-press a recorded cassette bay on Tab 1 to clear the slot */
    if (st->tab == 1u && ev->type == MP_INP_LONG_PRESS) {
        if (!ctx->store) return;
        if (ev->y >= 82 && ev->y < 426 && ev->x >= 20 && ev->x < 460) {
            int col = (ev->x >= 240) ? 1 : 0;
            int row = (ev->y - 82) / 86;
            if (row >= 0 && row < 4) {
                int slot = row * 2 + col;
                st->echo_sel = slot;
                if (ctx->store->echo_slots[slot].valid) {
                    (void)mp_hw_echo_delete(ctx->audio, slot);
                    ctx->store->echo_slots[slot].valid = 0;
                    ctx->store->echo_slots[slot].duration_ds = 0;
                    ctx->store->echo_slots[slot].repeat_daily = 0;
                    select_recording(ctx, st);
                    if (ctx->request_save) ctx->request_save(ctx);
                    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_HEAVY);
                    if (ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Tape Cleared" : "已清除该槽位留声");
                } else {
                    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                    if (ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Slot empty · Tap to record" : "空槽位 · 点按录音");
                }
            }
        }
        return;
    }

    if (st->tab == 2 && ev->type == MP_INP_DOUBLE_TAP) return;
    if (ev->type != MP_INP_TAP && ev->type != MP_INP_DOUBLE_TAP) return;

    /* Header actions stay separate from the share mode selector. */
    if (mp_compact_hit_back(ev->x, ev->y)) {
        if (!vault_back(ctx, st) && ctx->go_home) ctx->go_home(ctx);
        return;
    }
    if (mp_compact_hit_right(ev->x, ev->y)) {
        if (st->tab == 2u) {
            mp_transfer_status_t ts;
            mp_hw_transfer_get_status(&ts);
            if (st->outgoing[0]) {
                if (!ts.http_running) start_hotspot(ctx, st);
                else (void)vault_back(ctx, st);
                return;
            }
            if (st->share_mode == 0u) {
                if (ts.http_running) mp_hw_transfer_wifi_stop();
                else start_hotspot(ctx, st);
            } else {
                if (ts.ble_advertising || ts.ble_connected) mp_hw_transfer_ble_stop();
                else (void)mp_hw_transfer_ble_start();
            }
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        } else {
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
            open_transfer(ctx, st, true);
        }
        return;
    }

    int tapped = st->tab < 2 ? mp_compact_tab_at(ev->x, ev->y, 2) : -1;
    if (tapped >= 0) {
        uint8_t next_tab = (uint8_t)tapped;
        if (next_tab != st->tab) {
            st->tab = next_tab;
            if (next_tab == 1) select_recording(ctx, st);
            st->fullscreen = false;
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        }
        return;
    }

    if (st->tab == 0u) {
        if (n <= 0) {
            /* Empty light-table: tap glass window or left bottom action -> Camera; right -> Echo */
            if (mp_ui_hit_rect(ev->x, ev->y, VLT_TABLE_X, VLT_WIN_Y, VLT_TABLE_W, VLT_WIN_H)) {
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                if (ctx->open_app) ctx->open_app(ctx, MP_APP_CAMERA, 0);
                return;
            }
            if (ev->y >= 396 && ev->y < 434) {
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                if (ev->x < 240) {
                    if (ctx->open_app) ctx->open_app(ctx, MP_APP_CAMERA, 0);
                } else {
                    if (ctx->open_app) ctx->open_app(ctx, MP_APP_ECHO, 0);
                }
                return;
            }
        } else if (st->fullscreen) {
            /* Fullscreen photo lightbox: tap image to close; transport strip at y=396..434 */
            if (mp_ui_hit_rect(ev->x, ev->y, 24, 61, 432, 324)) {
                st->fullscreen = false;
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                return;
            }
            if (ev->y >= 396 && ev->y < 434) {
                if (ev->x < 162) {
                    vault_step_photo(ctx, st, -1);
                } else if (ev->x < 318) {
                    vault_delete_current_photo(ctx, st);
                } else {
                    vault_step_photo(ctx, st, 1);
                }
                return;
            }
        } else {
            /* Slide-mount flanking left/right film advance arrows (non-overlapping with photo) */
            if (mp_ui_hit_rect(ev->x, ev->y, 24, 140, 56, 174)) {
                vault_step_photo(ctx, st, -1);
                return;
            }
            if (mp_ui_hit_rect(ev->x, ev->y, 400, 140, 56, 174)) {
                vault_step_photo(ctx, st, 1);
                return;
            }
            /* Tap slide gate center photo to enter fullscreen lightbox */
            if (mp_ui_hit_rect(ev->x, ev->y, 80, 119, 320, 216)) {
                st->fullscreen = true;
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                return;
            }
            /* Bottom slim transport strip (y=396..434): Prev | Delete | Next */
            if (ev->y >= 396 && ev->y < 434) {
                if (ev->x < 162) {
                    vault_step_photo(ctx, st, -1);
                } else if (ev->x < 318) {
                    vault_delete_current_photo(ctx, st);
                } else {
                    vault_step_photo(ctx, st, 1);
                }
                return;
            }
        }
    } else if (st->tab == 1u) {
        /* Tab 1: 2x4 Microcassette Tape Rack (CH 01-08) */
        if (!ctx->store) return;
        if (ev->y >= 82 && ev->y < 426 && ev->x >= 20 && ev->x < 460) {
            int col = (ev->x >= 240) ? 1 : 0;
            int row = (ev->y - 82) / 86;
            if (row >= 0 && row < 4) {
                int slot = row * 2 + col;
                vault_toggle_echo_slot(ctx, st, slot);
            }
        }
    } else {
        mp_transfer_status_t ts;
        mp_hw_transfer_get_status(&ts);
        if (st->outgoing[0]) {
            if (!ts.http_running && mp_box_hit(retry_hotspot, ev->x, ev->y)) start_hotspot(ctx, st);
            return;
        }
        for (uint8_t i = 0; i < 2; ++i) {
            if (!mp_box_hit(share_tabs[i], ev->x, ev->y)) continue;
            if (i != st->share_mode) {
                st->share_mode = i;
                vault_activate_share_mode(st);
                if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
            }
            return;
        }
        if (st->share_mode == 0u) {
            if (ts.http_running) {
                /* Action buttons at y=346..392: Left = Switch AP/STA, Right = Stop */
                if (ev->y >= 346 && ev->y <= 394) {
                    if (ev->x >= 36 && ev->x < 238) {
                        bool want_ap = !ts.ap_active;
                        if (!want_ap &&
                            (!ctx->sensors ||
                             (!ctx->sensors->wifi_online && ctx->sensors->wifi_state == 0 &&
                              !st->had_wifi_before_ap))) {
                            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                            if (ctx->toast) {
                                ctx->toast(ctx, ctx->lang_en ? "Connect Wi-Fi in Settings first"
                                                             : "请先在设置中连接 Wi-Fi");
                            }
                            return;
                        }
                        if (want_ap) {
                            st->had_wifi_before_ap = (ctx->sensors &&
                                                      (ctx->sensors->wifi_online || ctx->sensors->wifi_state != 0));
                        }
                        mp_hw_transfer_wifi_stop();
                        bool ok = mp_hw_transfer_wifi_start(want_ap);
                        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
                        if (!ok && ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Switch failed" : "切换失败，请重试");
                    } else if (ev->x >= 242 && ev->x <= 444) {
                        st->had_wifi_before_ap = false;
                        mp_hw_transfer_wifi_stop();
                        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                        if (ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Transfer Stopped" : "已停止无线传输");
                    }
                    return;
                }
            } else {
                /* Idle Wi-Fi view buttons: y=292..338 Primary Start, y=346..388 Secondary */
                if (ev->y >= 290 && ev->y <= 340 && ev->x >= 40 && ev->x <= 440) {
                    start_hotspot(ctx, st);
                    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
                    return;
                }
                if (ev->y >= 344 && ev->y <= 392 && ev->x >= 40 && ev->x <= 440) {
                    if (ev->x < 240) {
                        if (!ctx->sensors || (!ctx->sensors->wifi_online && ctx->sensors->wifi_state == 0)) {
                            if (ctx->toast) {
                                ctx->toast(ctx, ctx->lang_en ? "Connect Wi-Fi in Settings first"
                                                             : "请先在设置中连接 Wi-Fi");
                            }
                            return;
                        }
                        bool ok = mp_hw_transfer_wifi_start(false);
                        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
                        if (!ok && ctx->toast) {
                            ctx->toast(ctx, ctx->lang_en ? "Wi-Fi unavailable" : "局域网暂不可用");
                        }
                    } else {
                        /* Switch to BLE direct */
                        st->share_mode = 1u;
                        vault_activate_share_mode(st);
                        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                    }
                    return;
                }
            }
        } else {
            /* BLE Direct toggle button (y=290..344, x=44..436) */
            if (ev->y >= 288 && ev->y <= 346 && ev->x >= 40 && ev->x <= 440) {
                if (ts.ble_advertising || ts.ble_connected) {
                    mp_hw_transfer_ble_stop();
                    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
                    if (ctx->toast) ctx->toast(ctx, ctx->lang_en ? "BLE Stopped" : "已关闭蓝牙广播");
                } else {
                    bool ok = mp_hw_transfer_ble_start();
                    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
                    if (ctx->toast) {
                        ctx->toast(ctx, ok
                            ? (ctx->lang_en ? "BLE Advertising" : "蓝牙已开始广播")
                            : (ctx->lang_en ? "BLE unavailable" : "蓝牙服务未就绪"));
                    }
                }
                return;
            }
        }
    }
}

static void draw_sprocket_row(mp_canvas_t *fb, int y_top)
{
    /* 10 evenly spaced punched 35mm sprocket perforations with warm light-table glow */
    for (int i = 0; i < 10; i++) {
        int hx = 37 + i * 42;
        mp_gfx_fill_round_rect(fb, hx, y_top, 22, 13, 3, VLT_C_SPROCKET);
        mp_gfx_hline(fb, hx + 2, y_top + 1, 18, VLT_C_SPROCK_HI, 210);
        mp_gfx_stroke_round_rect(fb, hx, y_top, 22, 13, 3, 1, mp_rgb565(0x3D3A34u), 190);
    }
}

static void draw_film_frame_chassis(mp_canvas_t *fb, const mp_store_t *store,
                                    int cur_idx, int total,
                                    bool is_sentry, uint32_t epoch_s)
{
    /* Outer 35mm darkroom film-strip housing (x=24..456, y=58..396) */
    mp_gfx_fill_round_rect(fb, VLT_TABLE_X, VLT_TABLE_Y, VLT_TABLE_W, VLT_TABLE_H, 12, VLT_C_FILM_BASE);
    mp_gfx_stroke_round_rect(fb, VLT_TABLE_X, VLT_TABLE_Y, VLT_TABLE_W, VLT_TABLE_H, 12, 1, VLT_C_BORDER, 230);

    /* Top & bottom acetate sprocket rails */
    mp_gfx_fill_rect(fb, VLT_TABLE_X + 1, VLT_TABLE_Y + 1, VLT_TABLE_W - 2, VLT_RAIL_H - 1, VLT_C_RAIL);
    mp_gfx_fill_rect(fb, VLT_TABLE_X + 1, VLT_TABLE_Y + VLT_TABLE_H - VLT_RAIL_H,
                     VLT_TABLE_W - 2, VLT_RAIL_H - 1, VLT_C_RAIL);
    mp_gfx_hline(fb, VLT_TABLE_X + 2, VLT_TABLE_Y + VLT_RAIL_H, VLT_TABLE_W - 4, VLT_C_RULE, 255);
    mp_gfx_hline(fb, VLT_TABLE_X + 2, VLT_TABLE_Y + VLT_TABLE_H - VLT_RAIL_H, VLT_TABLE_W - 4, VLT_C_RULE, 255);

    draw_sprocket_row(fb, VLT_TABLE_Y + 7);
    draw_sprocket_row(fb, VLT_TABLE_Y + VLT_TABLE_H - 20);

    /* Vintage orange 35mm film-edge markings along top rebate */
    char f1[32], f2[32], fcnt[32];
    int n1 = (total > 0) ? (cur_idx + 1) : 1;
    int n2 = n1 + 1;
    snprintf(f1, sizeof(f1), "%02dA", n1);
    snprintf(f2, sizeof(f2), "%02dA", n2);

    mp_font_draw(fb, MP_FONT_SM, 38, VLT_TABLE_Y + 25, "ESP-400", VLT_C_REBATE, 225);
    mp_font_draw(fb, MP_FONT_SM, 162, VLT_TABLE_Y + 25, f1, VLT_C_REBATE, 235);
    /* Crisp vector hollow-style advance arrow marker */
    mp_gfx_fill_tri(fb, 214.0f, (float)(VLT_TABLE_Y + 31),
                    214.0f, (float)(VLT_TABLE_Y + 41),
                    224.0f, (float)(VLT_TABLE_Y + 36), VLT_C_REBATE, 225);
    mp_font_draw(fb, MP_FONT_SM, 238, VLT_TABLE_Y + 25, f2, VLT_C_REBATE, 210);

    if (total > 0) {
        snprintf(fcnt, sizeof(fcnt), "%02d/%02d", cur_idx + 1, total);
        mp_font_draw_aligned(fb, MP_FONT_SM, 346, VLT_TABLE_Y + 25, 96, MP_ALIGN_RIGHT,
                             fcnt, MP_C_ORANGE, 245);
    } else {
        mp_font_draw_aligned(fb, MP_FONT_SM, 346, VLT_TABLE_Y + 25, 96, MP_ALIGN_RIGHT,
                             "35MM", VLT_C_REBATE, 195);
    }

    /* Bottom film-edge markings */
    int bot_txt_y = VLT_TABLE_Y + VLT_TABLE_H - VLT_RAIL_H + 3;
    mp_font_draw(fb, MP_FONT_SM, 38, bot_txt_y, "POCKET 35", VLT_C_REBATE, 185);
    if (total > 0) {
        mp_font_draw_aligned(fb, MP_FONT_SM, 176, bot_txt_y, 128, MP_ALIGN_CENTER,
                             is_sentry ? "SENTRY" : "SLIDE",
                             is_sentry ? VLT_C_RED : VLT_C_REBATE, 235);
        if (epoch_s > 0u) {
            uint32_t day_s = mp_tz_local_day_sec(store, epoch_s);
            snprintf(fcnt, sizeof(fcnt), "%02u:%02u",
                     (unsigned)(day_s / 3600u), (unsigned)((day_s % 3600u) / 60u));
        } else {
            snprintf(fcnt, sizeof(fcnt), "DX 400");
        }
        mp_font_draw_aligned(fb, MP_FONT_SM, 346, bot_txt_y, 96, MP_ALIGN_RIGHT,
                             fcnt, VLT_C_REBATE, 220);
    } else {
        mp_gfx_fill_tri(fb, 196.0f, (float)(bot_txt_y + 6),
                        196.0f, (float)(bot_txt_y + 16),
                        205.0f, (float)(bot_txt_y + 11), VLT_C_REBATE, 190);
        mp_font_draw(fb, MP_FONT_SM, 212, bot_txt_y, "36 EXP", VLT_C_REBATE, 185);
        mp_font_draw_aligned(fb, MP_FONT_SM, 346, bot_txt_y, 96, MP_ALIGN_RIGHT,
                             "ISO 400", VLT_C_REBATE, 185);
    }
}

static void draw_crop_marks(mp_canvas_t *fb, int x0, int y0, int x1, int y1,
                            int arm, uint16_t col, uint8_t alpha)
{
    /* Top-left */
    mp_gfx_fill_rect_a(fb, x0, y0, arm, 2, col, alpha);
    mp_gfx_fill_rect_a(fb, x0, y0, 2, arm, col, alpha);
    /* Top-right */
    mp_gfx_fill_rect_a(fb, x1 - arm, y0, arm, 2, col, alpha);
    mp_gfx_fill_rect_a(fb, x1 - 2, y0, 2, arm, col, alpha);
    /* Bottom-left */
    mp_gfx_fill_rect_a(fb, x0, y1 - 2, arm, 2, col, alpha);
    mp_gfx_fill_rect_a(fb, x0, y1 - arm, 2, arm, col, alpha);
    /* Bottom-right */
    mp_gfx_fill_rect_a(fb, x1 - arm, y1 - 2, arm, 2, col, alpha);
    mp_gfx_fill_rect_a(fb, x1 - 2, y1 - arm, 2, arm, col, alpha);
}

static void render_light_table_empty(mp_canvas_t *fb, bool en)
{
    draw_film_frame_chassis(fb, NULL, 0, 0, false, 0u);

    /* Backlit matte frosted light-table glass window */
    mp_gfx_fill_vgrad_round_rect(fb, VLT_WIN_X, VLT_WIN_Y, VLT_WIN_W, VLT_WIN_H, 6,
                                 0x232428u, 0x16171Au);
    mp_gfx_stroke_round_rect(fb, VLT_WIN_X, VLT_WIN_Y, VLT_WIN_W, VLT_WIN_H, 6, 1,
                             mp_rgb565(0x363940u), 215);

    /* Inner illuminated diffuser mat */
    const int ix = VLT_WIN_X + 10;
    const int iy = VLT_WIN_Y + 8;
    const int iw = VLT_WIN_W - 20;
    const int ih = VLT_WIN_H - 16;
    mp_gfx_fill_round_rect(fb, ix, iy, iw, ih, 4, mp_rgb565(0x1B1C20u));
    mp_gfx_stroke_round_rect(fb, ix, iy, iw, ih, 4, 1, mp_rgb565(0x2B2E35u), 190);

    /* Subtle darkroom calibration grid (rule of thirds) */
    uint16_t grid_c = mp_rgb565(0x3A3E48u);
    mp_gfx_vline(fb, ix + iw / 3, iy + 8, ih - 16, grid_c, 55);
    mp_gfx_vline(fb, ix + (iw * 2) / 3, iy + 8, ih - 16, grid_c, 55);
    mp_gfx_hline(fb, ix + 8, iy + ih / 3, iw - 16, grid_c, 55);
    mp_gfx_hline(fb, ix + 8, iy + (ih * 2) / 3, iw - 16, grid_c, 55);

    /* Precision corner crop marks */
    draw_crop_marks(fb, ix + 12, iy + 10, ix + iw - 12, iy + ih - 10,
                    16, mp_rgb565(0xC8CCD4u), 210);

    /* Subtle diagonal crosshair reticle radiating from center optical loupe */
    const float cx = 240.0f;
    const float cy = 202.0f;
    uint16_t diag_c = mp_rgb565(0x525662u);
    mp_gfx_line(fb, (float)(ix + 24), (float)(iy + 20), cx - 40.0f, cy - 26.0f, 1.0f, diag_c, 85);
    mp_gfx_line(fb, (float)(ix + iw - 24), (float)(iy + 20), cx + 40.0f, cy - 26.0f, 1.0f, diag_c, 85);
    mp_gfx_line(fb, (float)(ix + 24), (float)(iy + ih - 20), cx - 40.0f, cy + 26.0f, 1.0f, diag_c, 85);
    mp_gfx_line(fb, (float)(ix + iw - 24), (float)(iy + ih - 20), cx + 40.0f, cy + 26.0f, 1.0f, diag_c, 85);

    /* Central 35mm optical inspection loupe reticle */
    mp_gfx_stroke_round_rect(fb, 146, 142, 188, 120, 3, 1, mp_rgb565(0x464A54u), 135);
    mp_gfx_stroke_circle(fb, cx, cy, 34.0f, 1.4f, mp_rgb565(0x6E7380u), 185);
    mp_gfx_stroke_circle(fb, cx, cy, 15.0f, 1.2f, mp_rgb565(0xA4A8B2u), 200);
    mp_gfx_line(fb, cx - 44.0f, cy, cx - 19.0f, cy, 1.2f, mp_rgb565(0x8E939Eu), 175);
    mp_gfx_line(fb, cx + 19.0f, cy, cx + 44.0f, cy, 1.2f, mp_rgb565(0x8E939Eu), 175);
    mp_gfx_line(fb, cx, cy - 42.0f, cx, cy - 19.0f, 1.2f, mp_rgb565(0x8E939Eu), 175);
    mp_gfx_line(fb, cx, cy + 19.0f, cx, cy + 42.0f, 1.2f, mp_rgb565(0x8E939Eu), 175);
    mp_gfx_fill_circle(fb, cx, cy, 3.0f, MP_C_ORANGE, 245);

    /* Crisp technical stamp */
    mp_font_draw_aligned(fb, MP_FONT_BODY, VLT_WIN_X, 266, VLT_WIN_W, MP_ALIGN_CENTER,
                         "FRAME 00 / READY", MP_C_TEXT, 255);
    mp_font_draw_aligned(fb, MP_FONT_SM, VLT_WIN_X, 298, VLT_WIN_W, MP_ALIGN_CENTER,
                         en ? "35MM LIGHT TABLE · TAP TO SHOOT" : "35MM 底片灯箱 · 点按拍照",
                         MP_C_TEXT_SEC, 235);

    /* Clear 1-tap flat action deck (y=402..432, zero bulky pills) */
    const char *act_l = en ? "Open Camera" : "打开相机拍摄";
    int lw = mp_font_measure(MP_FONT_SM, act_l);
    int lx = 28 + (208 - lw) / 2;
    mp_gfx_fill_circle(fb, (float)(lx - 11), 417.0f, 3.5f, MP_C_ORANGE, 255);
    mp_font_draw(fb, MP_FONT_SM, lx, 405, act_l, MP_C_ORANGE, 255);

    mp_gfx_vline(fb, 240, 408, 18, VLT_C_RULE, 220);

    const char *act_r = en ? "Echo Record" : "打开留声录音";
    mp_font_draw_aligned(fb, MP_FONT_SM, 244, 405, 208, MP_ALIGN_CENTER,
                         act_r, MP_C_TEXT_TER, 255);
}

static void vault_ensure_thumb_loaded(vault_state_t *st, int n)
{
    if (n <= 0) {
        st->photo_idx = 0;
        st->loaded_idx = -1;
        return;
    }
    if (st->photo_idx < 0) st->photo_idx = 0;
    if (st->photo_idx >= n) st->photo_idx = n - 1;
    if (st->loaded_idx != st->photo_idx) {
        if (mp_hw_photo_read_rgb565(st->photo_idx, st->thumb, THUMB_W, THUMB_H)) {
            st->loaded_idx = st->photo_idx;
        } else {
            for (int i = 0; i < THUMB_W * THUMB_H; i++) {
                st->thumb[i] = VLT_C_FILM_BASE;
            }
        }
    }
}

static void render_light_table_photo(mp_canvas_t *fb, const mp_store_t *store,
                                     vault_state_t *st, int n, bool en)
{
    vault_ensure_thumb_loaded(st, n);

    mp_photo_meta_t m;
    bool has_meta = mp_hw_photo_meta(st->photo_idx, &m);
    draw_film_frame_chassis(fb, store, st->photo_idx, n,
                            has_meta ? m.is_sentry : false,
                            has_meta ? m.epoch_s : 0u);

    /* Backlit 35mm slide mount surround */
    mp_gfx_fill_round_rect(fb, VLT_WIN_X, VLT_WIN_Y, VLT_WIN_W, VLT_WIN_H, 6, mp_rgb565(0x131418u));
    mp_gfx_stroke_round_rect(fb, VLT_WIN_X, VLT_WIN_Y, VLT_WIN_W, VLT_WIN_H, 6, 1,
                             mp_rgb565(0x2F3239u), 220);

    /* Precision inset 35mm slide gate + photo */
    const int px = 80;
    const int py = 119;
    const int pw = 320;
    const int ph = 216;
    mp_gfx_fill_rect(fb, px - 2, py - 2, pw + 4, ph + 4, mp_rgb565(0x3A3D45u));
    mp_gfx_blit_rgb565_fit(fb, px, py, pw, ph, st->thumb, THUMB_W, THUMB_H);
    draw_crop_marks(fb, px + 6, py + 6, px + pw - 6, py + ph - 6, 12, MP_C_TEXT, 165);

    /* Clean translucent frame index + name HUD inside slide */
    if (has_meta) {
        char hud[64];
        snprintf(hud, sizeof(hud), "%02d/%02d · %.20s", st->photo_idx + 1, n, m.name);
        int hw = mp_font_measure(MP_FONT_SM, hud) + 18;
        if (hw > pw - 20) hw = pw - 20;
        mp_gfx_fill_round_rect_a(fb, px + 8, py + 8, hw, 26, 4, VLT_C_BG, 195);
        mp_font_draw_aligned(fb, MP_FONT_SM, px + 17, py + 9, hw - 18, MP_ALIGN_LEFT, hud,
                             m.is_sentry ? VLT_C_RED : MP_C_TEXT, 255);
    }

    /* Left & right optical film-advance arrows flanking the slide mount */
    uint16_t arr_col = (n > 1) ? MP_C_TEXT : mp_rgb565(0x3A3D45u);
    uint8_t arr_a = (n > 1) ? 235u : 150u;
    mp_gfx_line(fb, 61.0f, 217.0f, 51.0f, 227.0f, 2.0f, arr_col, arr_a);
    mp_gfx_line(fb, 51.0f, 227.0f, 61.0f, 237.0f, 2.0f, arr_col, arr_a);
    mp_gfx_line(fb, 419.0f, 217.0f, 429.0f, 227.0f, 2.0f, arr_col, arr_a);
    mp_gfx_line(fb, 429.0f, 227.0f, 419.0f, 237.0f, 2.0f, arr_col, arr_a);

    /* Slim flat transport & delete strip (y=402..432) */
    uint16_t nav_c = (n > 1) ? MP_C_TEXT_TER : VLT_C_DIM;
    mp_font_draw_aligned(fb, MP_FONT_SM, 28, 405, 130, MP_ALIGN_CENTER,
                         en ? "< PREV" : "< 上一片", nav_c, 255);
    mp_gfx_vline(fb, 162, 408, 18, VLT_C_RULE, 220);
    mp_font_draw_aligned(fb, MP_FONT_SM, 166, 405, 148, MP_ALIGN_CENTER,
                         en ? "Delete" : "删除底片", VLT_C_RED, 255);
    mp_gfx_vline(fb, 318, 408, 18, VLT_C_RULE, 220);
    mp_font_draw_aligned(fb, MP_FONT_SM, 322, 405, 130, MP_ALIGN_CENTER,
                         en ? "NEXT >" : "下一片 >", nav_c, 255);
}

static void render_light_table_fullscreen(mp_canvas_t *fb, const mp_store_t *store,
                                          vault_state_t *st, int n, bool en)
{
    vault_ensure_thumb_loaded(st, n);

    mp_photo_meta_t m;
    bool has_meta = mp_hw_photo_meta(st->photo_idx, &m);

    /* R60-safe 4:3 lightbox image frame (x=24..456, y=61..385) */
    const int px = 24;
    const int py = 61;
    const int pw = 432;
    const int ph = 324;
    mp_gfx_fill_round_rect(fb, px - 2, py - 2, pw + 4, ph + 4, 4, VLT_C_BORDER);
    mp_gfx_blit_rgb565_fit(fb, px, py, pw, ph, st->thumb, THUMB_W, THUMB_H);
    draw_crop_marks(fb, px + 8, py + 8, px + pw - 8, py + ph - 8, 14, MP_C_TEXT, 180);

    if (has_meta) {
        char hud[72];
        if (m.epoch_s > 0u) {
            uint32_t day_s = mp_tz_local_day_sec(store, m.epoch_s);
            snprintf(hud, sizeof(hud), "%s · %.18s · %02u:%02u",
                     m.is_sentry ? "SENTRY" : "SLIDE", m.name,
                     (unsigned)(day_s / 3600u), (unsigned)((day_s % 3600u) / 60u));
        } else {
            snprintf(hud, sizeof(hud), "%s · %.20s",
                     m.is_sentry ? "SENTRY" : "SLIDE", m.name);
        }
        int hw = mp_font_measure(MP_FONT_SM, hud) + 20;
        if (hw > pw - 40) hw = pw - 40;
        mp_gfx_fill_round_rect_a(fb, px + 20, py + ph - 40, hw, 26, 4, VLT_C_BG, 200);
        mp_font_draw_aligned(fb, MP_FONT_SM, px + 30, py + ph - 39, hw - 20, MP_ALIGN_LEFT,
                             hud, m.is_sentry ? VLT_C_RED : MP_C_TEXT, 255);
    }

    uint16_t nav_c = (n > 1) ? MP_C_TEXT_TER : VLT_C_DIM;
    mp_font_draw_aligned(fb, MP_FONT_SM, 28, 405, 130, MP_ALIGN_CENTER,
                         en ? "< PREV" : "< 上一片", nav_c, 255);
    mp_gfx_vline(fb, 162, 408, 18, VLT_C_RULE, 220);
    mp_font_draw_aligned(fb, MP_FONT_SM, 166, 405, 148, MP_ALIGN_CENTER,
                         en ? "Delete" : "删除底片", VLT_C_RED, 255);
    mp_gfx_vline(fb, 318, 408, 18, VLT_C_RULE, 220);
    mp_font_draw_aligned(fb, MP_FONT_SM, 322, 405, 130, MP_ALIGN_CENTER,
                         en ? "NEXT >" : "下一片 >", nav_c, 255);
}

static void draw_tape_reel(mp_canvas_t *fb, float cx, float cy, bool recorded,
                           bool playing, float phase_rad)
{
    /* Outer ferric tape pack */
    mp_gfx_fill_circle(fb, cx, cy, 9.0f, recorded ? VLT_C_TAPE_PACK : mp_rgb565(0x1E2025u), 255);
    mp_gfx_stroke_circle(fb, cx, cy, 9.0f, 1.0f,
                         playing ? MP_C_ORANGE : mp_rgb565(0x3B3E47u), 210);
    /* Precision inner hub */
    mp_gfx_fill_circle(fb, cx, cy, 4.2f, mp_rgb565(0x101114u), 255);
    uint16_t spoke_c = playing ? MP_C_ORANGE : (recorded ? MP_C_TEXT_TER : mp_rgb565(0x464A54u));
    for (int k = 0; k < 3; k++) {
        float a = phase_rad + (float)k * 2.0943951f;
        mp_gfx_line(fb, cx + mp_cosf(a) * 1.5f, cy + mp_sinf(a) * 1.5f,
                    cx + mp_cosf(a) * 4.5f, cy + mp_sinf(a) * 4.5f,
                    1.2f, spoke_c, 240);
    }
}

static void render_tape_rack(mp_ctx_t *ctx, const vault_state_t *st, mp_canvas_t *fb, bool en)
{
    if (!ctx || !ctx->store) return;
    int valid_cnt = 0;
    for (int i = 0; i < MP_ECHO_SLOTS; i++) {
        if (ctx->store->echo_slots[i].valid) valid_cnt++;
    }
    bool any_playing = mp_audio_echo_is_playing(ctx->audio);

    /* Minimal rack header telemetry (y=52..76) */
    mp_font_draw(fb, MP_FONT_SM, 28, 53,
                 en ? "TAPE RACK · CH 01-08" : "磁带通道 · CH 01-08",
                 VLT_C_MUTED, 255);
    char sum[32];
    if (any_playing) {
        snprintf(sum, sizeof(sum), "%d/8 %s", valid_cnt, en ? "PLAY" : "播放中");
    } else {
        snprintf(sum, sizeof(sum), "%d/8 %s", valid_cnt, en ? "READY" : "待录");
    }
    mp_font_draw_aligned(fb, MP_FONT_SM, 290, 53, 162, MP_ALIGN_RIGHT, sum,
                         (any_playing || valid_cnt > 0) ? MP_C_ORANGE : VLT_C_DIM, 255);

    float spin_rad = (float)(st->anim_ms % 1800u) * (6.2831853f / 1800.0f);

    /* 2x4 precision magnetic microcassette rack (CH 01..CH 08) */
    for (int i = 0; i < MP_ECHO_SLOTS; i++) {
        const mp_echo_meta_t *em = &ctx->store->echo_slots[i];
        bool rec = (em->valid != 0);
        bool playing = (any_playing && mp_audio_echo_active_slot(ctx->audio) == i);

        int bx = (i % 2 == 0) ? 24 : 248;
        int by = 82 + (i / 2) * 86;
        const int bw = 208;
        const int bh = 78;

        uint16_t bay_bg = playing ? VLT_C_TAPE_PLAY : (rec ? VLT_C_TAPE_ACT : VLT_C_TAPE_BAY);
        uint16_t bay_bd = (rec && st->echo_sel == i) ? MP_C_ORANGE : (rec ? mp_rgb565(0x363A43u) : VLT_C_RULE);
        mp_gfx_fill_round_rect(fb, bx, by, bw, bh, 8, bay_bg);
        mp_gfx_stroke_round_rect(fb, bx, by, bw, bh, 8, 1, bay_bd, 240);

        /* Left 4px vertical active channel bar */
        mp_gfx_fill_round_rect(fb, bx + 5, by + 10, 4, bh - 20, 2,
                               rec ? MP_C_ORANGE : VLT_C_RULE);

        /* Channel ID & duration / status */
        char ch_lbl[32];
        snprintf(ch_lbl, sizeof(ch_lbl), "CH %02d", i + 1);
        mp_font_draw(fb, MP_FONT_SM, bx + 15, by + 6, ch_lbl,
                     rec ? MP_C_TEXT : VLT_C_MUTED, 255);

        char dur_lbl[32];
        if (rec) {
            snprintf(dur_lbl, sizeof(dur_lbl), "%u.%us",
                     (unsigned)(em->duration_ds / 10u), (unsigned)(em->duration_ds % 10u));
            mp_font_draw_aligned(fb, MP_FONT_SM, bx + 98, by + 6, 98, MP_ALIGN_RIGHT,
                                 dur_lbl, MP_C_ORANGE, 255);
        } else {
            mp_font_draw_aligned(fb, MP_FONT_SM, bx + 98, by + 6, 98, MP_ALIGN_RIGHT,
                                 en ? "EMPTY" : "空槽位", VLT_C_DIM, 255);
        }

        /* Mini dual-spool cassette window */
        const int wx = bx + 15;
        const int wy = by + 31;
        const int ww = 86;
        const int wh = 27;
        mp_gfx_fill_round_rect(fb, wx, wy, ww, wh, 4, VLT_C_RAIL);
        mp_gfx_stroke_round_rect(fb, wx, wy, ww, wh, 4, 1,
                                 playing ? MP_C_ORANGE : mp_rgb565(0x282B32u), 210);
        mp_gfx_hline(fb, wx + 20, wy + 21, 46,
                     playing ? MP_C_ORANGE : mp_rgb565(0x363942u), 190);
        float reel_a = playing ? spin_rad : (0.5f * (float)i);
        draw_tape_reel(fb, (float)(wx + 21), (float)(wy + 13), rec, playing, reel_a);
        draw_tape_reel(fb, (float)(wx + 65), (float)(wy + 13), rec, playing, reel_a + 0.8f);

        /* Right slot timestamp & 1-tap play/record cue */
        if (rec) {
            char tm_lbl[32];
            snprintf(tm_lbl, sizeof(tm_lbl), "%02u:%02u",
                     (unsigned)(em->hour % 24u), (unsigned)(em->minute % 60u));
            mp_font_draw_aligned(fb, MP_FONT_SM, bx + 106, by + 25, 90, MP_ALIGN_RIGHT,
                                 tm_lbl, MP_C_TEXT_SEC, 255);
            if (playing) {
                mp_gfx_fill_rect(fb, bx + 114, by + 51, 8, 8, MP_C_ORANGE);
                mp_font_draw_aligned(fb, MP_FONT_SM, bx + 124, by + 45, 72, MP_ALIGN_RIGHT,
                                     en ? "STOP" : "停止", MP_C_ORANGE, 255);
            } else {
                mp_gfx_fill_tri(fb, (float)(bx + 114), (float)(by + 50),
                                (float)(bx + 114), (float)(by + 60),
                                (float)(bx + 122), (float)(by + 55), MP_C_ORANGE, 255);
                mp_font_draw_aligned(fb, MP_FONT_SM, bx + 124, by + 45, 72, MP_ALIGN_RIGHT,
                                     em->repeat_daily ? (en ? "DAILY" : "每日")
                                                      : (en ? "PLAY" : "播放"),
                                     MP_C_TEXT_TER, 255);
            }
        } else {
            mp_font_draw_aligned(fb, MP_FONT_SM, bx + 106, by + 35, 90, MP_ALIGN_RIGHT,
                                 en ? "REC +" : "点击录音", VLT_C_MUTED, 210);
        }

        /* Bottom active orange tape progress / capacity bar */
        const int bar_x = bx + 15;
        const int bar_y = by + 68;
        const int bar_w = 181;
        mp_gfx_fill_round_rect(fb, bar_x, bar_y, bar_w, 4, 2, mp_rgb565(0x1C1E23u));
        if (rec) {
            int fill_w = (bar_w * mp_clampi((int)em->duration_ds, 18, 100)) / 100;
            uint32_t echo_len = playing ? mp_audio_echo_samples(ctx->audio, i) : 0u;
            float play_pos = playing ? mp_audio_echo_play_pos(ctx->audio) : -1.0f;
            if (playing && echo_len > 0u && play_pos >= 0.0f) {
                float frac = play_pos / (float)echo_len;
                fill_w = mp_clampi((int)(frac * (float)bar_w + 0.5f), 8, bar_w);
            }
            mp_gfx_fill_round_rect(fb, bar_x, bar_y, fill_w, 4, 2, MP_C_ORANGE);
        }
    }
}

static void vault_ensure_qr(vault_state_t *st, const char *url)
{
    int size = st->outgoing[0] ? VLT_SEND_QR_SIZE : VLT_QR_SIZE;
    if (url && st->qr_size == size && !strcmp(st->qr_url, url)) return;
    st->qr_size = 0;
    st->qr_url[0] = '\0';
    if (url && url[0] && mp_hw_qr_render(url, size, st->qr_bits, VLT_QR_STRIDE)) {
        snprintf(st->qr_url, sizeof(st->qr_url), "%s", url);
        st->qr_size = size;
    }
}

static void draw_qr_card(mp_canvas_t *fb, const vault_state_t *st, int card_y)
{
    const int pad = 8;
    const int card_sz = st->qr_size + pad * 2;
    const int card_x = (MP_LCD_W - card_sz) / 2;
    if (!st->qr_size || !fb->pixels) return;
    mp_gfx_fill_round_rect(fb, card_x, card_y, card_sz, card_sz, 10, MP_C_WHITE);
    const int qx = card_x + pad;
    const int qy = card_y + pad;
    for (int y = 0; y < st->qr_size; ++y) {
        int py = qy + y;
        if (py < 0 || py >= fb->height) continue;
        const uint8_t *src_row = &st->qr_bits[y * VLT_QR_STRIDE];
        uint16_t *dst_row = &fb->pixels[py * fb->width + qx];
        for (int x = 0; x < st->qr_size; ++x) {
            if (src_row[x >> 3] & (uint8_t)(0x80u >> (x & 7))) {
                dst_row[x] = VLT_C_BG;
            }
        }
    }
}

static void transfer_line(mp_canvas_t *fb, int y, mp_font_id_t font, const char *text, uint16_t color)
{
    mp_ui_label(fb, (mp_box_t){28, y, 424, 38}, font, MP_ALIGN_CENTER, text, color);
}

static void render_outgoing(mp_canvas_t *fb, vault_state_t *st, const mp_transfer_status_t *ts, bool en)
{
    const char *action = ts->http_running ? (en ? "Done" : "完成") : (en ? "Retry" : "重试");
    mp_compact_header(fb, en ? "Send to phone" : "发到手机", action, MP_C_ORANGE);
    transfer_line(fb, 48, MP_FONT_SM, st->outgoing, MP_C_TEXT_SEC);
    vault_ensure_qr(st, ts->qr_url);
    if (!ts->http_running) {
        transfer_line(fb, 142, MP_FONT_BODY, en ? "Hotspot unavailable" : "热点暂不可用", MP_C_TEXT);
        mp_ui_action(fb, retry_hotspot, en ? "Retry hotspot" : "重新开启热点", MP_ACTION_PRIMARY, false);
        return;
    }
    if (!ts->wifi_url[0]) {
        transfer_line(fb, 192, MP_FONT_BODY, en ? "Starting hotspot" : "正在开启热点", MP_C_TEXT);
        transfer_line(fb, 234, MP_FONT_SM, en ? "Keep this screen open" : "请保持此页面开启", MP_C_TEXT_SEC);
        return;
    }
    draw_qr_card(fb, st, 88);
    if (!ts->ap_connected) {
        if (!st->qr_size) {
            transfer_line(fb, 166, MP_FONT_BODY, en ? "Join in Wi-Fi settings" : "请在 Wi-Fi 设置中加入热点", MP_C_TEXT);
            transfer_line(fb, 212, MP_FONT_SM, ts->ap_ssid, MP_C_ORANGE);
            transfer_line(fb, 252, MP_FONT_BODY, ts->ap_pass, MP_C_TEXT);
            return;
        }
        transfer_line(fb, 338, MP_FONT_BODY, en ? "Scan to join" : "手机扫码加入热点", MP_C_TEXT);
        transfer_line(fb, 376, MP_FONT_SM, en ? "Use Camera and tap Join" : "用手机相机扫码，点「加入」", MP_C_TEXT_SEC);
        transfer_line(fb, 409, MP_FONT_SM, ts->ap_ssid, MP_C_ORANGE);
    } else {
        const char *title = ts->http_downloads ? (en ? "Save on your phone" : "请在手机上保存") :
                                                 (en ? "Phone connected" : "手机已连接");
        const char *hint = st->qr_size ? (en ? "No page? Scan again" : "未弹出页面时，再扫一次") :
                                         (en ? "Open in Safari or Chrome" : "请在浏览器打开下方地址");
        transfer_line(fb, 338, MP_FONT_BODY, title, MP_C_TEXT);
        transfer_line(fb, 376, MP_FONT_SM, hint, MP_C_TEXT_SEC);
        transfer_line(fb, 409, MP_FONT_SM, ts->wifi_url, MP_C_ORANGE);
    }
}

static void render_share_center(mp_ctx_t *ctx, vault_state_t *st, mp_canvas_t *fb,
                                const mp_transfer_status_t *ts_in, bool en)
{
    mp_transfer_status_t ts;
    if (ts_in) {
        ts = *ts_in;
    } else {
        mp_hw_transfer_get_status(&ts);
    }

    const char *labels[] = {en ? "Scan & Send" : "扫码快传", en ? "Bluetooth" : "蓝牙 BLE"};
    mp_gfx_fill_round_rect(fb, 40, 54, 400, 34, 8, VLT_C_TAPE_BAY);
    for (int i = 0; i < 2; ++i) {
        bool selected = st->share_mode == i;
        mp_box_t box = share_tabs[i];
        if (selected) {
            mp_gfx_fill_round_rect(fb, box.x, box.y, box.w, box.h, 6, VLT_C_TAPE_ACT);
            mp_gfx_stroke_round_rect(fb, box.x, box.y, box.w, box.h, 6, 1, MP_C_ORANGE, 220);
        }
        mp_ui_label(fb, box, MP_FONT_SM, MP_ALIGN_CENTER, labels[i], selected ? MP_C_TEXT : VLT_C_MUTED);
    }

    if (st->share_mode == 0u) {
        if (ts.http_running) {
            const bool hotspot = ts.ap_active;
            vault_ensure_qr(st, ts.qr_url);
            draw_qr_card(fb, st, 94);
            const char *title;
            const char *hint;
            char sub[96] = {0};
            if (!ts.wifi_url[0]) {
                title = hotspot ? (en ? "Starting hotspot" : "正在开启热点")
                                : (en ? "Connecting to Wi-Fi" : "正在连接 Wi-Fi");
                hint = en ? "Keep this screen open" : "请保持此页面开启";
            } else if (hotspot && !ts.ap_connected) {
                title = en ? "Scan to join" : "扫码加入热点";
                snprintf(sub, sizeof(sub), "%s", ts.ap_ssid);
                hint = en ? "Tap Join to open the transfer page" : "手机相机扫码，点「加入」打开快传";
                if (!st->qr_size) snprintf(sub, sizeof(sub), "%s   %s", ts.ap_ssid, ts.ap_pass);
            } else if (hotspot) {
                title = en ? "Phone connected" : "手机已连接";
                snprintf(sub, sizeof(sub), "%s", ts.wifi_url);
                hint = en ? "No pop-up? Scan to open" : "若未弹出快传页，扫码打开";
                if (ts.http_uploads) {
                    snprintf(sub, sizeof(sub), en ? "%lu received" : "已接收 %lu 个文件",
                             (unsigned long)ts.http_uploads);
                    hint = ts.wifi_url;
                }
            } else {
                title = en ? "Scan on the same Wi-Fi" : "同一 Wi-Fi 下扫码";
                snprintf(sub, sizeof(sub), en ? "%lu received" : "已接收 %lu 个文件",
                         (unsigned long)ts.http_uploads);
                hint = en ? "Can't open? Switch to hotspot" : "网页打不开时，请切换到热点";
            }
            mp_font_draw_aligned(fb, MP_FONT_BODY, 24, 267, 432, MP_ALIGN_CENTER, title, MP_C_TEXT, 255);
            mp_font_draw_aligned(fb, MP_FONT_SM, 24, 297, 432, MP_ALIGN_CENTER, sub, MP_C_ORANGE, 255);
            mp_font_draw_aligned(fb, MP_FONT_SM, 24, 321, 432, MP_ALIGN_CENTER, hint, MP_C_TEXT_SEC, 255);

            /* Bottom action buttons (y=348..388) */
            mp_gfx_fill_round_rect(fb, 40, 348, 194, 40, 8, VLT_C_TAPE_ACT);
            mp_gfx_stroke_round_rect(fb, 40, 348, 194, 40, 8, 1, VLT_C_BORDER, 255);
            mp_font_draw_aligned(fb, MP_FONT_SM, 40, 357, 194, MP_ALIGN_CENTER,
                                 hotspot
                                     ? (en ? "Same Wi-Fi" : "同一 Wi-Fi")
                                     : (en ? "Use Hotspot" : "切换热点"),
                                 MP_C_TEXT, 255);

            mp_gfx_fill_round_rect(fb, 246, 348, 194, 40, 8, VLT_C_TAPE_BAY);
            mp_gfx_stroke_round_rect(fb, 246, 348, 194, 40, 8, 1, VLT_C_RED, 210);
            mp_font_draw_aligned(fb, MP_FONT_SM, 246, 357, 194, MP_ALIGN_CENTER,
                                 en ? "Stop Sharing" : "停止快传", VLT_C_RED, 255);
        } else {
            bool online = (ctx && ctx->sensors && ctx->sensors->wifi_online);
            mp_gfx_fill_round_rect(fb, 36, 102, 408, 174, 12, VLT_C_TAPE_BAY);
            mp_gfx_stroke_round_rect(fb, 36, 102, 408, 174, 12, 1, VLT_C_BORDER, 255);

            /* Minimal geometric Wi-Fi arc emblem */
            mp_gfx_arc(fb, 240.0f, 168.0f, 26.0f, 2.2f, 225.0f, 90.0f, online ? MP_C_ORANGE : VLT_C_MUTED, 230);
            mp_gfx_arc(fb, 240.0f, 168.0f, 16.0f, 2.2f, 225.0f, 90.0f, online ? MP_C_ORANGE : VLT_C_MUTED, 230);
            mp_gfx_fill_circle(fb, 240.0f, 168.0f, 4.0f, online ? MP_C_ORANGE : VLT_C_MUTED, 255);

            mp_font_draw_aligned(fb, MP_FONT_BODY, 48, 186, 384, MP_ALIGN_CENTER,
                                 en ? "iPhone and Android" : "iPhone 和安卓手机",
                                 MP_C_TEXT, 255);
            mp_font_draw_aligned(fb, MP_FONT_SM, 48, 222, 384, MP_ALIGN_CENTER,
                                 en ? "Send photos and audio without an app"
                                    : "扫码传照片和录音，无需安装应用",
                                 VLT_C_MUTED, 255);

            /* Primary Start Button (y=292..338) */
            mp_gfx_fill_round_rect(fb, 40, 292, 400, 46, 10, VLT_C_TAPE_ACT);
            mp_gfx_stroke_round_rect(fb, 40, 292, 400, 46, 10, 1, MP_C_ORANGE, 240);
            mp_font_draw_aligned(fb, MP_FONT_BODY, 40, 302, 400, MP_ALIGN_CENTER,
                                 en ? "Scan to Join" : "开启扫码直连",
                                 MP_C_ORANGE, 255);

            /* Secondary Row (y=348..388): LAN | BLE */
            mp_gfx_fill_round_rect(fb, 40, 348, 194, 40, 8, VLT_C_TAPE_BAY);
            mp_gfx_stroke_round_rect(fb, 40, 348, 194, 40, 8, 1, VLT_C_BORDER, 255);
            mp_font_draw_aligned(fb, MP_FONT_SM, 40, 357, 194, MP_ALIGN_CENTER,
                                 en ? "Same Wi-Fi" : "同一 Wi-Fi", online ? MP_C_TEXT_SEC : VLT_C_DIM, 255);

            mp_gfx_fill_round_rect(fb, 246, 348, 194, 40, 8, VLT_C_TAPE_BAY);
            mp_gfx_stroke_round_rect(fb, 246, 348, 194, 40, 8, 1, VLT_C_BORDER, 255);
            mp_font_draw_aligned(fb, MP_FONT_SM, 246, 357, 194, MP_ALIGN_CENTER,
                                 en ? "Use Bluetooth BLE" : "改用蓝牙 BLE", MP_C_TEXT_SEC, 255);
        }
    } else {
        /* Bluetooth BLE Direct GATT Transfer Card (y=98..276) */
        bool ble_on = ts.ble_advertising || ts.ble_connected;
        uint16_t st_col = ts.ble_connected ? MP_C_OK : (ts.ble_advertising ? MP_C_ORANGE : VLT_C_DIM);

        mp_gfx_fill_round_rect(fb, 36, 98, 408, 178, 12, VLT_C_TAPE_BAY);
        mp_gfx_stroke_round_rect(fb, 36, 98, 408, 178, 12, 1,
                                 ble_on ? st_col : VLT_C_BORDER, ble_on ? 210 : 255);

        /* Top row: live indicator dot + BLE device name + MTU */
        mp_gfx_fill_circle(fb, 60.0f, 126.0f, 5.5f, st_col, 255);
        mp_font_draw(fb, MP_FONT_BODY, 76, 113,
                     ts.ble_name[0] ? ts.ble_name : "Mosaico-Pocket", MP_C_TEXT, 255);
        char mtu_s[24];
        snprintf(mtu_s, sizeof(mtu_s), "MTU %u",
                 (unsigned)((ts.ble_connected && ts.ble_mtu) ? ts.ble_mtu : 256u));
        mp_font_draw_aligned(fb, MP_FONT_SM, 316, 117, 112, MP_ALIGN_RIGHT, mtu_s, VLT_C_MUTED, 255);
        mp_gfx_hline(fb, 52, 148, 376, VLT_C_RULE, 220);

        /* Live BLE state readout */
        if (ts.ble_busy) {
            char b_lbl[64];
            snprintf(b_lbl, sizeof(b_lbl), en ? "Sending %s · %u%%" : "正在传输 %s · %u%%",
                     ts.last_file[0] ? ts.last_file : "file", (unsigned)ts.ble_progress_pct);
            mp_font_draw_aligned(fb, MP_FONT_SM, 48, 162, 384, MP_ALIGN_CENTER, b_lbl, MP_C_ORANGE, 255);
            mp_gfx_fill_round_rect(fb, 64, 196, 352, 10, 5, VLT_C_RAIL);
            int pw = (352 * mp_clampi((int)ts.ble_progress_pct, 4, 100)) / 100;
            mp_gfx_fill_round_rect(fb, 64, 196, pw, 10, 5, MP_C_ORANGE);
        } else if (ts.ble_connected) {
            mp_font_draw_aligned(fb, MP_FONT_BODY, 48, 166, 384, MP_ALIGN_CENTER,
                                 en ? "Phone Connected" : "手机已连接 · 等待选文件", MP_C_OK, 255);
            mp_font_draw_aligned(fb, MP_FONT_SM, 48, 204, 384, MP_ALIGN_CENTER,
                                 en ? "Choose .jpg / .wav in BLE client"
                                    : "可在手机蓝牙页面直接下载照片与录音",
                                 VLT_C_MUTED, 255);
        } else if (ts.ble_advertising) {
            mp_font_draw_aligned(fb, MP_FONT_BODY, 48, 166, 384, MP_ALIGN_CENTER,
                                 en ? "BLE Advertising..." : "蓝牙广播中 · 等待连接", MP_C_ORANGE, 255);
            mp_font_draw_aligned(fb, MP_FONT_SM, 48, 204, 384, MP_ALIGN_CENTER,
                                 en ? "Connect via Chrome / Bluefy WebBLE"
                                    : "手机 Chrome / Bluefy 搜索连接",
                                 VLT_C_MUTED, 255);
        } else {
            mp_font_draw_aligned(fb, MP_FONT_BODY, 48, 166, 384, MP_ALIGN_CENTER,
                                 en ? "BLE Transfer Idle" : "蓝牙直传未开启", VLT_C_MUTED, 255);
            mp_font_draw_aligned(fb, MP_FONT_SM, 48, 204, 384, MP_ALIGN_CENTER,
                                 en ? "Direct offline phone transfer via GATT"
                                    : "无需 Wi-Fi 即可蓝牙直传照片与录音",
                                 VLT_C_DIM, 255);
        }

        char cnt_s[48];
        snprintf(cnt_s, sizeof(cnt_s), en ? "Completed %lu transfers · GATT 2-CCCD"
                                          : "已完成 %lu 次蓝牙传输 · BLE 5.0",
                 (unsigned long)ts.ble_transfers);
        mp_font_draw_aligned(fb, MP_FONT_SM, 48, 240, 384, MP_ALIGN_CENTER, cnt_s, MP_C_TEXT_SEC, 255);

        /* Primary BLE Toggle Button (y=292..342) */
        mp_gfx_fill_round_rect(fb, 44, 292, 392, 50, 10, ble_on ? VLT_C_TAPE_BAY : VLT_C_TAPE_ACT);
        mp_gfx_stroke_round_rect(fb, 44, 292, 392, 50, 10, 1,
                                 ble_on ? VLT_C_RED : MP_C_ORANGE, 235);
        mp_font_draw_aligned(fb, MP_FONT_BODY, 44, 304, 392, MP_ALIGN_CENTER,
                             ble_on ? (en ? "Stop Bluetooth BLE" : "关闭蓝牙广播")
                                    : (en ? "Start Bluetooth BLE" : "开启蓝牙直传"),
                             ble_on ? VLT_C_RED : MP_C_ORANGE, 255);

        mp_font_draw_aligned(fb, MP_FONT_SM, 36, 356, 408, MP_ALIGN_CENTER,
                             en ? "Use pocket_ble_transfer.html / Web BLE"
                                : "支持 Web 蓝牙工具或同屏蓝牙页直连",
                             VLT_C_DIM, 255);
    }

    /* Bottom NAND Flash Telemetry Bar (y=396..428, R60-safe) */
    char nand_l[40], nand_r[40];
    if (ts.nand_mounted && ts.nand_total_kb > 0u) {
        uint32_t used_mb10 = (ts.nand_used_kb * 10u) / 1024u;
        uint32_t tot_mb = (ts.nand_total_kb + 512u) / 1024u;
        snprintf(nand_l, sizeof(nand_l), "NAND %u.%u / %u MB",
                 (unsigned)(used_mb10 / 10u), (unsigned)(used_mb10 % 10u), (unsigned)tot_mb);
    } else {
        snprintf(nand_l, sizeof(nand_l), en ? "NAND Standby" : "NAND 未挂载");
    }
    snprintf(nand_r, sizeof(nand_r), en ? "%u Photos · %u Echo" : "照片 %u · 录音 %u",
             (unsigned)ts.photo_count, (unsigned)ts.echo_count);
    mp_font_draw(fb, MP_FONT_SM, 36, 397, nand_l, VLT_C_MUTED, 255);
    mp_font_draw_aligned(fb, MP_FONT_SM, 240, 397, 204, MP_ALIGN_RIGHT, nand_r, MP_C_TEXT_SEC, 255);

    mp_gfx_fill_round_rect(fb, 36, 422, 408, 4, 2, mp_rgb565(0x1A1C22u));
    if (ts.nand_mounted && ts.nand_total_kb > 0u) {
        int fw = (int)((408ULL * ts.nand_used_kb) / ts.nand_total_kb);
        if (fw < 8 && (ts.photo_count > 0u || ts.echo_count > 0u)) fw = 8;
        if (fw > 408) fw = 408;
        if (fw > 0) mp_gfx_fill_round_rect(fb, 36, 422, fw, 4, 2, MP_C_ORANGE);
    }
}

static void vault_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb)
{
    if (!ctx || !state || !fb) return;
    vault_state_t *st = (vault_state_t *)state;
    bool en = ctx->lang_en;

    mp_canvas_clear(fb, VLT_C_BG);
    /* Show the latest shutter frame without acquiring the writer's lock. */
    int w, h;
    bool mirror;
    const uint16_t *pending = mp_photo_save_preview(&w, &h, &mirror);
    if (pending) {
        st->photo_idx = mp_hw_photo_count();
        st->loaded_idx = -1;
        mp_compact_header(fb, en ? "Vault" : "留声相册", en ? "Camera" : "拍照", MP_C_ORANGE);
        mp_gfx_blit_rgb565_fit_ex(fb, 24, 61, 432, 324, pending, w, h, mirror);
        draw_crop_marks(fb, 32, 69, 448, 377, 14, MP_C_TEXT, 180);
        mp_gfx_arc(fb, 166, 423, 9, 2, (float)(st->anim_ms % 900u) * 0.4f, 260, MP_C_ORANGE, 255);
        mp_font_draw(fb, MP_FONT_BODY, 188, 410, en ? "Saving photo" : "照片保存中", MP_C_TEXT, 255);
        return;
    }

    const char *send = en ? "To phone" : "发到手机";
    if (st->tab == 0u) {
        int n = mp_hw_photo_count();
        if (n <= 0) {
            st->fullscreen = false;
            mp_compact_header(fb, en ? "Vault" : "留声相册", send, VLT_C_DIM);
            render_light_table_empty(fb, en);
        } else if (st->fullscreen) {
            vault_ensure_thumb_loaded(st, n);
            char hdr_cnt[32];
            snprintf(hdr_cnt, sizeof(hdr_cnt), "%02d / %02d", st->photo_idx + 1, n);
            mp_compact_header(fb, hdr_cnt, send, MP_C_ORANGE);
            render_light_table_fullscreen(fb, ctx->store, st, n, en);
        } else {
            mp_compact_header(fb, en ? "Vault" : "留声相册", send, MP_C_ORANGE);
            render_light_table_photo(fb, ctx->store, st, n, en);
        }
    } else if (st->tab == 1u) {
        mp_compact_header(fb, en ? "Vault" : "留声相册", send,
                          ctx->store && ctx->store->echo_slots[st->echo_sel].valid ? MP_C_ORANGE : VLT_C_DIM);
        render_tape_rack(ctx, st, fb, en);
    } else {
        mp_transfer_status_t ts;
        mp_hw_transfer_get_status(&ts);
        if (st->outgoing[0]) {
            render_outgoing(fb, st, &ts, en);
            return;
        }
        bool active = (st->share_mode == 0u) ? ts.http_running : (ts.ble_advertising || ts.ble_connected);
        const char *action = active ? (en ? "Stop" : "停止") : (en ? "Start" : "开启");
        mp_compact_header(fb, en ? "From phone" : "从手机接收", action, MP_C_ORANGE);
        render_share_center(ctx, st, fb, &ts, en);
        return;
    }

    const char *tabs[] = {en ? "Photos" : "照片", en ? "Echo" : "留声"};
    mp_compact_tabs(fb, tabs, 2, st->tab);
    if (st->fullscreen) return;
    int cx = more_button.x + more_button.w / 2;
    for (int i = -1; i <= 1; ++i)
        mp_gfx_fill_circle(fb, cx + i * 9, more_button.h / 2 + 3, 2.5f,
                           st->more_open || st->more_pressed ? MP_C_TEXT : MP_C_TEXT_SEC, 255);
    if (st->more_open) {
        mp_gfx_fill_rect_a(fb, 0, MP_COMPACT_HEADER_H, MP_LCD_W, MP_LCD_H - MP_COMPACT_HEADER_H,
                           MP_C_BG, 158);
        mp_ui_row(fb, transfer_item, en ? "From phone" : "从手机接收", NULL, st->more_pressed);
        mp_ui_row(fb, capture_item, st->tab ? (en ? "Record" : "录音") : (en ? "Camera" : "拍照"), NULL, false);
        mp_icon_chevron_right(fb, transfer_item.x + transfer_item.w - 24,
                              transfer_item.y + transfer_item.h / 2, 15, MP_C_TEXT_SEC);
    }
}

static bool vault_mcp_cmd(mp_ctx_t *ctx, void *state, const char *action,
                          int32_t p1, const char *p2, char *reply, size_t cap)
{
    vault_state_t *st = (vault_state_t *)state;
    if (!ctx || !st || !action || mp_photo_save_pending()) return false;
    if ((!strcmp(action, "share") || !strcmp(action, "transfer")) && p2 && *p2 &&
        strcmp(p2, "wifi") && strcmp(p2, "lan") && strcmp(p2, "hotspot") &&
        strcmp(p2, "ble") && strcmp(p2, "bluetooth")) return false;
    if (st->outgoing[0] && (!strcmp(action, "tab") || !strcmp(action, "share") ||
        !strcmp(action, "transfer") || !strcmp(action, "next") || !strcmp(action, "prev") ||
        !strcmp(action, "fullscreen") || !strcmp(action, "play"))) {
        vault_stop_sharing();
        st->outgoing[0] = 0;
        st->from_recorder = false;
    }
    st->more_open = st->more_pressed = false;
    if (st->tab < 2u) {
        st->return_tab = st->tab;
        st->photos_before_transfer = mp_hw_photo_count();
    }

    if (strcmp(action, "tab") == 0) {
        uint8_t next = (p1 >= 2) ? 2u : ((p1 == 1) ? 1u : 0u);
        if (p2 && (strcmp(p2, "share") == 0 || strcmp(p2, "transfer") == 0 ||
                   strcmp(p2, "wifi") == 0 || strcmp(p2, "ble") == 0)) {
            next = 2u;
        } else if (p2 && (strcmp(p2, "echo") == 0 || strcmp(p2, "memos") == 0)) {
            next = 1u;
        } else if (p2 && (strcmp(p2, "photos") == 0 || strcmp(p2, "photo") == 0)) {
            next = 0u;
        }
        st->tab = next;
        if (next == 1u) select_recording(ctx, st);
        st->fullscreen = false;
        if (next == 2u) {
            st->share_mode = 0u;
            vault_stop_sharing();
        } else {
            vault_stop_sharing();
        }
        if (reply && cap > 0u) snprintf(reply, cap, "{\"tab\":%u}", (unsigned)st->tab);
        return true;
    }
    if (strcmp(action, "share") == 0 || strcmp(action, "transfer") == 0) {
        /* Open the transfer screen idle; require an explicit on-device tap to start radios. */
        st->tab = 2u;
        st->fullscreen = false;
        st->share_mode = 0u;
        vault_stop_sharing();
        mp_transfer_status_t ts;
        mp_hw_transfer_get_status(&ts);
        if (reply && cap > 0u) {
            snprintf(reply, cap,
                     "{\"confirm_on_device\":true,\"photos\":%u,\"echos\":%u}",
                     (unsigned)ts.photo_count, (unsigned)ts.echo_count);
        }
        return true;
    }
    if (st->tab == 2u && (strcmp(action, "next") == 0 || strcmp(action, "prev") == 0 ||
        strcmp(action, "fullscreen") == 0 || strcmp(action, "play") == 0)) vault_stop_sharing();
    if (strcmp(action, "next") == 0) {
        st->tab = 0u;
        vault_step_photo(ctx, st, 1);
        if (reply && cap > 0u) snprintf(reply, cap, "{\"photo_idx\":%d,\"count\":%d}", st->photo_idx, mp_hw_photo_count());
        return true;
    }
    if (strcmp(action, "prev") == 0) {
        st->tab = 0u;
        vault_step_photo(ctx, st, -1);
        if (reply && cap > 0u) snprintf(reply, cap, "{\"photo_idx\":%d,\"count\":%d}", st->photo_idx, mp_hw_photo_count());
        return true;
    }
    if (strcmp(action, "fullscreen") == 0) {
        int n = mp_hw_photo_count();
        st->tab = 0u;
        st->fullscreen = (n > 0) && (p1 != 0);
        if (reply && cap > 0u) snprintf(reply, cap, "{\"fullscreen\":%s}", st->fullscreen ? "true" : "false");
        return true;
    }
    if (strcmp(action, "play") == 0) {
        int slot = mp_clampi((int)p1, 0, MP_ECHO_SLOTS - 1);
        st->tab = 1u;
        st->fullscreen = false;
        vault_toggle_echo_slot(ctx, st, slot);
        if (reply && cap > 0u) {
            bool playing = (mp_audio_echo_is_playing(ctx->audio) && mp_audio_echo_active_slot(ctx->audio) == slot);
            snprintf(reply, cap, "{\"slot\":%d,\"playing\":%s}", slot, playing ? "true" : "false");
        }
        return true;
    }
    if (strcmp(action, "stop") == 0) {
        if (ctx->audio) mp_audio_echo_stop(ctx->audio);
        if (reply && cap > 0u) snprintf(reply, cap, "{\"stopped\":true}");
        return true;
    }
    return false;
}

static uint8_t vault_session_tab(const void *state)
{
    const vault_state_t *st = (const vault_state_t *)state;
    if (!st) return 0u;
    if (st->tab < 2u) return st->tab;
    return (st->return_tab < 2u) ? st->return_tab : 0u;
}

const mp_app_desc_t mp_app_vault = {
    .id = MP_APP_VAULT,
    .slug = "vault",
    .name_zh = "留声相册",
    .name_en = "Vault",
    .icon = MP_ICO_VAULT,
    .page = 0,
    .slot = 2,
    .flags = MP_APP_FLAG_NONE,
    .state_size = sizeof(vault_state_t),
    .on_enter = vault_enter,
    .on_exit = vault_exit,
    .on_input = vault_input,
    .on_tick = vault_tick,
    .on_render = vault_render,
    .on_back = vault_back,
    .on_mcp_cmd = vault_mcp_cmd,
    .session_tab = vault_session_tab,
};
