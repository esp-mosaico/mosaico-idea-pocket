// SPDX-License-Identifier: Apache-2.0
/**
 * Page 1 Slot 6: Teenage Engineering TP-7 Motorized Tape/Disc Field Recorder (留声机)
 *  - Hero machined matte-obsidian motorized platter (cx=240, cy=182, r=104) with
 *    concentric micro-grooves, brushed spindle cap, rotating finger dimple &
 *    articulated tonearm/tape-head indicator
 *  - Concentric 35-tick real-time VU meter arc (white -> amber -> #FF4C01 peak)
 *    driven by live mic DSP & playback audio, with calm standby glow on Frame 1
 *  - Precision 8-channel master-tape slot ruler (01..08)
 *  - Physical R60-safe flat machined tape-deck transport bar (Record / Play / Loop)
 *  - Preserves all 8-slot audio recording, 3-speed playback, daily schedule,
 *    long-press delete, and BOOT action recording hooks
 */
#include "mp_apps_decl.h"
#include "mp_compact_ui.h"
#include "mp_audio.h"
#include "mp_dsp.h"
#include "mp_font.h"
#include "mp_hw_bridge.h"
#include "mp_store.h"
#include "mp_theme.h"
#include "mp_ui.h"
#include "mp_vault_entry.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* ============================================================================
 * Teenage Engineering TP-7 Industrial Palette & Geometry (R60-safe 480x480)
 * ============================================================================ */
#define ECHO_PI_F           3.14159265f
#define ECHO_TAU_F          6.28318531f

#define PLATTER_CX          240
#define PLATTER_CY          182
#define PLATTER_R           104
#define VU_R_IN             115
#define VU_R_OUT            124

static const mp_box_t send_button = {24, 54, 120, 54};

#define ECHO_C_INK          MP_C_TEXT                    /* #FCFCFF */
#define ECHO_C_SEC          MP_C_TEXT_SEC                /* #91919B */
#define ECHO_C_QUIET        mp_rgb565(0x636670u)
#define ECHO_C_RULE         mp_rgb565(0x222428u)         /* 1px OLED hairline */
#define ECHO_C_RULE_SUB     mp_rgb565(0x191B20u)
#define ECHO_C_RIM          mp_rgb565(0x14161Bu)         /* machined platter rim */
#define ECHO_C_RIM_BD       mp_rgb565(0x31343Eu)         /* rim bevel hairline */
#define ECHO_C_DISC         mp_rgb565(0x0B0C0Fu)         /* matte-obsidian platter */
#define ECHO_C_GROOVE_A     mp_rgb565(0x171920u)         /* micro-groove ring */
#define ECHO_C_GROOVE_B     mp_rgb565(0x121419u)         /* alternating groove */
#define ECHO_C_DIMPLE_BG    mp_rgb565(0x060709u)         /* finger dimple recess */
#define ECHO_C_DIMPLE_BD    mp_rgb565(0x2C2F39u)         /* dimple chamfer */
#define ECHO_C_SPINDLE_OUT  mp_rgb565(0x20232Bu)         /* spindle flange */
#define ECHO_C_SPINDLE_TOP  mp_rgb565(0xD4D8E0u)         /* brushed metallic cap */
#define ECHO_C_SPINDLE_RING mp_rgb565(0xAEB3BEu)         /* lathe highlight */
#define ECHO_C_ARM          mp_rgb565(0xC2C6D0u)         /* brushed tonearm wand */
#define ECHO_C_ARM_DARK     mp_rgb565(0x454954u)         /* tonearm shadow */
#define ECHO_C_KEY_BG       mp_rgb565(0x131418u)         /* machined deck keycap */
#define ECHO_C_KEY_REC_BG   mp_rgb565(0x1E0D09u)         /* active record key tint */
#define ECHO_C_KEY_BD       mp_rgb565(0x2B2E36u)         /* keycap 1px border */
#define ECHO_C_KEY_HL       mp_rgb565(0x323640u)         /* subtle top edge sheen */
#define ECHO_C_VU_OFF       mp_rgb565(0x1B1D24u)         /* unlit VU LED tick */
#define ECHO_C_VU_WHT       mp_rgb565(0xE6E8EEu)         /* studio LED white */
#define ECHO_C_VU_AMB       MP_C_WARN                    /* #FDA711 amber */

typedef struct {
    int slot;              /* 0..7 */
    bool rec_active;
    float platter_ang;     /* radians */
    float arm_pos;         /* 0.0=parked, 1.0=engaged onto platter */
    float vu_smooth;       /* 0..1 smoothed VU meter level */
    float vu_peak;         /* 0..1 peak hold tick */
    uint32_t peak_hold_ms;
    uint32_t anim_ms;
    /* Direct jog-wheel drag on platter */
    bool platter_drag;
    float last_drag_ang;
    int last_drag_detent;
} echo_state_t;

_Static_assert(sizeof(echo_state_t) <= MP_APP_STATE_ARENA_BYTES,
               "echo_state_t must fit MP_APP_STATE_ARENA_BYTES");

/* ============================================================================
 * Audio & Slot Actions (Preserving All Store & mp_audio Contracts)
 * ============================================================================ */
static void finish_record(mp_ctx_t *ctx, echo_state_t *st)
{
    if (!ctx || !st || !ctx->audio) {
        if (st) st->rec_active = false;
        return;
    }
    uint32_t ds = mp_audio_echo_rec_stop(ctx->audio);
    st->rec_active = false;
    if (ds == 0u) {
        if (ctx->toast) ctx->toast(ctx, ctx->lang_en ? "No audio captured" : "未采集到声音");
        return;
    }
    if (!ctx->store) return;
    int slot = mp_clampi(st->slot, 0, MP_ECHO_SLOTS - 1);
    bool saved_nand = mp_hw_echo_save(ctx->audio, slot);
    mp_echo_meta_t *em = &ctx->store->echo_slots[slot];
    em->valid = 1u;
    em->duration_ds = (uint16_t)ds;
    em->hour = ctx->sensors ? (ctx->sensors->hour % 24u) : 12u;
    em->minute = ctx->sensors ? (ctx->sensors->minute % 60u) : 0u;
    if (ctx->request_save) ctx->request_save(ctx);
    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_DOUBLE);
    if (ctx->toast) {
        ctx->toast(ctx, saved_nand
            ? (ctx->lang_en ? "Voice Saved (NAND)" : "留声已存 NAND")
            : (ctx->lang_en ? "RAM only · Save failed" : "写入失败 · 仅本次可用"));
    }
}

static void toggle_record(mp_ctx_t *ctx, echo_state_t *st)
{
    if (!ctx || !st || !ctx->audio) {
        if (ctx && ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Audio unavailable" : "音频未就绪");
        return;
    }
    if (!st->rec_active) {
        mp_audio_echo_stop(ctx->audio);
        if (mp_audio_echo_rec_start(ctx->audio, st->slot)) {
            st->rec_active = true;
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
        } else {
            mp_audio_sfx(ctx->audio, MP_SFX_ERROR);
            if (ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Audio memory full" : "录音内存已满");
        }
    } else {
        finish_record(ctx, st);
    }
}

static void toggle_playback(mp_ctx_t *ctx, echo_state_t *st)
{
    if (!ctx || !st || !ctx->store) return;
    mp_echo_meta_t *em = &ctx->store->echo_slots[st->slot];
    if (st->rec_active) {
        finish_record(ctx, st);
        return;
    }
    if (em->valid) {
        if (!ctx->audio) {
            if (ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Audio unavailable" : "音频未就绪");
            return;
        }
        if (ctx->audio->echo_playing && ctx->audio->echo_active_slot == st->slot) {
            mp_audio_echo_stop(ctx->audio);
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        } else if (mp_hw_echo_ensure_loaded(ctx->audio, st->slot) &&
                   mp_audio_echo_play(ctx->audio, st->slot, em->pitch_mode)) {
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
        } else {
            em->valid = 0u;
            em->duration_ds = 0u;
            em->repeat_daily = 0u;
            if (ctx->request_save) ctx->request_save(ctx);
            if (ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Audio missing · Record again" : "音频缺失 · 请重新录音");
        }
    } else if (ctx->toast) {
        ctx->toast(ctx, ctx->lang_en ? "Slot empty · Record first" : "空槽位 · 先点录音");
    }
}

static void delete_slot(mp_ctx_t *ctx, echo_state_t *st, int idx)
{
    if (!ctx || !ctx->store || idx < 0 || idx >= MP_ECHO_SLOTS) return;
    if (st && st->rec_active &&
        ((ctx->audio && ctx->audio->echo_active_slot == idx) || idx == st->slot)) {
        if (ctx->audio) (void)mp_audio_echo_rec_stop(ctx->audio);
        st->rec_active = false;
    }
    if (!ctx->store->echo_slots[idx].valid) {
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        if (ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Slot empty" : "空槽位");
        return;
    }
    (void)mp_hw_echo_delete(ctx->audio, idx);
    ctx->store->echo_slots[idx].valid = 0u;
    ctx->store->echo_slots[idx].duration_ds = 0u;
    ctx->store->echo_slots[idx].repeat_daily = 0u;
    if (ctx->request_save) ctx->request_save(ctx);
    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_HEAVY);
    if (ctx->toast) ctx->toast(ctx, ctx->lang_en ? "Slot Deleted" : "已删除该槽位留声");
}

/* ============================================================================
 * Lifecycle: enter, exit, back, tick, input
 * ============================================================================ */
static void echo_enter(mp_ctx_t *ctx, void *state, uint8_t tab)
{
    (void)ctx;
    if (!state) return;
    echo_state_t *st = (echo_state_t *)state;
    memset(st, 0, sizeof(*st));
    st->slot = (tab < MP_ECHO_SLOTS) ? (int)tab : 0;
    st->rec_active = false;
    st->platter_ang = 0.62f; /* Crisp resting angle showing dimple & radial index on Frame 1 */
    st->arm_pos = 0.0f;
    st->vu_smooth = 0.0f;
    st->vu_peak = 0.0f;
    st->peak_hold_ms = 0u;
    st->anim_ms = 0u;
    st->platter_drag = false;
    st->last_drag_ang = 0.0f;
    st->last_drag_detent = 0;
}

static void echo_exit(mp_ctx_t *ctx, void *state)
{
    echo_state_t *st = (echo_state_t *)state;
    if (st && st->rec_active) {
        finish_record(ctx, st);
    }
    if (ctx && ctx->audio) mp_audio_echo_stop(ctx->audio);
}

static bool echo_back(mp_ctx_t *ctx, void *state)
{
    echo_state_t *st = (echo_state_t *)state;
    if (st && st->rec_active) {
        finish_record(ctx, st);
        return true;
    }
    return false;
}

static float sample_playback_level(const mp_audio_t *a, int slot)
{
    if (!a || !a->echo_playing || slot < 0 || slot >= MP_ECHO_SLOTS) return 0.0f;
    const int16_t *buf = a->echo_buf[slot];
    uint32_t len = a->echo_len[slot];
    if (!buf || len == 0u) return 0.0f;
    float fpos = mp_clampf(a->echo_play_pos, 0.0f, (float)(len - 1u));
    uint32_t pos = (uint32_t)fpos;
    uint32_t peak = 0u;
    uint32_t end = pos + 96u;
    if (end > len) end = len;
    for (uint32_t i = pos; i < end; i += 3u) {
        int32_t s = (int32_t)buf[i];
        uint32_t ab = (uint32_t)(s < 0 ? -s : s);
        if (ab > peak) peak = ab;
    }
    return mp_clampf((float)peak * (1.0f / 18000.0f), 0.0f, 1.0f);
}

static void echo_tick(mp_ctx_t *ctx, void *state, uint32_t dt_ms)
{
    if (!ctx || !state) return;
    if (dt_ms > 200u) dt_ms = 200u;
    echo_state_t *st = (echo_state_t *)state;
    st->anim_ms += dt_ms;

    /* Auto-finalize when 10s buffer fills in mic tap (atomic acquire load) */
    if (st->rec_active && (!ctx->audio || !mp_audio_is_echo_recording(ctx->audio))) {
        finish_record(ctx, st);
    }

    bool playing = (ctx->audio != NULL && ctx->audio->echo_playing);
    int play_slot = (playing && ctx->audio->echo_active_slot >= 0 &&
                     ctx->audio->echo_active_slot < MP_ECHO_SLOTS)
                  ? (int)ctx->audio->echo_active_slot
                  : st->slot;
    bool active = st->rec_active || playing;
    float dt_s = mp_clampf((float)dt_ms * 0.001f, 0.0f, 0.1f);

    /* Smoothly articulate machined tonearm / tape head onto platter when active */
    float arm_target = active ? 1.0f : 0.0f;
    float arm_step = dt_s * 6.5f;
    if (st->arm_pos < arm_target) {
        st->arm_pos += arm_step;
        if (st->arm_pos > arm_target) st->arm_pos = arm_target;
    } else if (st->arm_pos > arm_target) {
        st->arm_pos -= arm_step;
        if (st->arm_pos < arm_target) st->arm_pos = arm_target;
    }

    /* Compute real-time VU target from live mic DSP / record tap / playback PCM */
    float dsp_norm = 0.0f;
    if (ctx->dsp && ctx->dsp->db_fast > 32.0f) {
        dsp_norm = mp_clampf((ctx->dsp->db_fast - 32.0f) / 62.0f, 0.0f, 1.0f);
    }
    float target_vu = 0.0f;
    if (st->rec_active) {
        float rec_l = ctx->audio ? ctx->audio->echo_rec_level : 0.0f;
        target_vu = (rec_l > dsp_norm) ? rec_l : dsp_norm;
        if (target_vu < 0.08f) target_vu = 0.08f;
    } else if (playing) {
        target_vu = sample_playback_level(ctx->audio, play_slot);
        if (target_vu < 0.10f) {
            target_vu = 0.12f + 0.08f * mp_sinf((float)st->anim_ms * 0.009f);
        }
    } else {
        target_vu = dsp_norm * 0.85f;
    }

    /* Fast attack, smooth studio VU ballistic release */
    if (target_vu > st->vu_smooth) {
        st->vu_smooth += (target_vu - st->vu_smooth) * mp_clampf(dt_s * 22.0f, 0.25f, 1.0f);
    } else {
        st->vu_smooth += (target_vu - st->vu_smooth) * mp_clampf(dt_s * 7.5f, 0.08f, 1.0f);
    }
    if (st->vu_smooth >= st->vu_peak) {
        st->vu_peak = st->vu_smooth;
        st->peak_hold_ms = 550u;
    } else if (st->peak_hold_ms > dt_ms) {
        st->peak_hold_ms -= dt_ms;
    } else {
        st->peak_hold_ms = 0u;
        st->vu_peak -= dt_s * 0.45f;
        if (st->vu_peak < st->vu_smooth) st->vu_peak = st->vu_smooth;
    }

    /* Motorized TP-7 platter rotation (scales with pitch speed & live mic energy) */
    if (active && !st->platter_drag) {
        float speed = 1.95f; /* rad/s (~33 rpm feel) */
        if (playing && ctx->store) {
            uint8_t pm = ctx->store->echo_slots[play_slot].pitch_mode % 3u;
            if (pm == 1u) speed = 2.65f;      /* Chipmunk 1.35x */
            else if (pm == 2u) speed = 1.48f; /* Vintage radio 0.78x */
        } else if (st->rec_active) {
            speed = 1.85f + st->vu_smooth * 0.55f;
        }
        st->platter_ang += speed * dt_s;
        if (st->platter_ang >= ECHO_TAU_F) st->platter_ang -= ECHO_TAU_F;
    }
}

static void echo_input(mp_ctx_t *ctx, void *state, const mp_input_evt_t *ev)
{
    if (!ctx || !state || !ev) return;
    echo_state_t *st = (echo_state_t *)state;
    st->slot = mp_clampi(st->slot, 0, MP_ECHO_SLOTS - 1);
    mp_echo_meta_t *em = ctx->store ? &ctx->store->echo_slots[st->slot] : NULL;

    /* Physical BOOT short/hold recording support */
    if (ev->type == MP_INP_BOOT_CLICK || ev->type == MP_INP_BOOT_HOLD) {
        toggle_record(ctx, st);
        return;
    }

    /* Scrub the slot ruler without interrupting an active recording. */
    bool prev = ev->type == MP_INP_INTERACT_LEFT || ev->type == MP_INP_SWIPE_RIGHT;
    bool next = ev->type == MP_INP_INTERACT_RIGHT || ev->type == MP_INP_SWIPE_LEFT;
    if (prev || next) {
        bool key = ev->type == MP_INP_INTERACT_LEFT || ev->type == MP_INP_INTERACT_RIGHT;
        int start_y = ev->y - ev->dy;
        if (!st->rec_active && (key || (start_y >= 318 && start_y < 376))) {
            if (ctx->audio && ctx->audio->echo_playing) mp_audio_echo_stop(ctx->audio);
            st->slot = (st->slot + MP_ECHO_SLOTS + (next ? 1 : -1)) % MP_ECHO_SLOTS;
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        }
        return;
    }

    /* Tactile jog-wheel rotation on the motorized platter */
    if (ev->type == MP_INP_DOWN) {
        float dx = (float)(ev->x - PLATTER_CX);
        float dy = (float)(ev->y - PLATTER_CY);
        float r2 = dx * dx + dy * dy;
        if (r2 >= 30.0f * 30.0f && r2 <= (float)(PLATTER_R * PLATTER_R)) {
            st->platter_drag = true;
            st->last_drag_ang = mp_atan2f(dy, dx);
            st->last_drag_detent = (int)(st->platter_ang * 6.0f);
            return;
        }
    } else if (ev->type == MP_INP_MOVE && st->platter_drag) {
        float dx = (float)(ev->x - PLATTER_CX);
        float dy = (float)(ev->y - PLATTER_CY);
        float ang = mp_atan2f(dy, dx);
        float diff = ang - st->last_drag_ang;
        if (diff > ECHO_PI_F) diff -= ECHO_TAU_F;
        if (diff < -ECHO_PI_F) diff += ECHO_TAU_F;
        st->last_drag_ang = ang;
        st->platter_ang += diff;
        if (st->platter_ang >= ECHO_TAU_F) st->platter_ang -= ECHO_TAU_F;
        if (st->platter_ang < 0.0f) st->platter_ang += ECHO_TAU_F;
        int detent = (int)(st->platter_ang * 6.0f);
        if (detent != st->last_drag_detent) {
            st->last_drag_detent = detent;
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        }
        return;
    } else if (ev->type == MP_INP_UP) {
        st->platter_drag = false;
        return;
    }

    /* Long-press on 8-channel tape slot ruler (y=318..374) or Key 2 deletes recording */
    if (ev->type == MP_INP_LONG_PRESS) {
        /* Keep transfer out of the recorder controls and never interrupt audio. */
        if (mp_ui_hit_rect(ev->x, ev->y, 144, 0, 192, MP_COMPACT_HEADER_H) &&
            !st->rec_active && !(ctx->audio && ctx->audio->echo_playing)) {
            if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
            if (ctx->open_app) ctx->open_app(ctx, MP_APP_VAULT, 2u);
            return;
        }
        if (ev->x >= 28 && ev->x < 452 && ev->y >= 316 && ev->y < 376) {
            int idx = (ev->x - 32) / 52;
            if (idx < 0) idx = 0;
            if (idx >= MP_ECHO_SLOTS) idx = MP_ECHO_SLOTS - 1;
            delete_slot(ctx, st, idx);
            return;
        }
        if (mp_ui_hit_rect(ev->x, ev->y, 312, 382, 128, 72)) {
            delete_slot(ctx, st, st->slot);
            return;
        }
        return;
    }

    if (ev->type != MP_INP_TAP) return;
    if (em && em->valid && !st->rec_active && mp_box_hit(send_button, ev->x, ev->y)) {
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
        if (ctx->open_app) ctx->open_app(ctx, MP_APP_VAULT, MP_VAULT_SEND_ECHO_BASE + st->slot);
        return;
    }
    if (mp_compact_hit_back(ev->x, ev->y)) {
        if (st->rec_active) {
            finish_record(ctx, st);
        } else if (ctx->go_home) {
            ctx->go_home(ctx);
        }
        return;
    }
    if (mp_compact_hit_right(ev->x, ev->y)) {
        if (!em) return;
        em->pitch_mode = (uint8_t)((em->pitch_mode + 1u) % 3u);
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        if (ctx->request_save) ctx->request_save(ctx);
        if (ctx->toast) {
            static const char *const k_pm_zh[3] = {"原声", "花栗鼠", "老电台"};
            static const char *const k_pm_en[3] = {"Normal", "Chipmunk", "Radio"};
            ctx->toast(ctx, ctx->lang_en ? k_pm_en[em->pitch_mode] : k_pm_zh[em->pitch_mode]);
        }
        return;
    }

    /* Tap center spindle cap to quick-play (or stop recording) */
    {
        int dx = ev->x - PLATTER_CX;
        int dy = ev->y - PLATTER_CY;
        if (dx * dx + dy * dy <= 30 * 30) {
            if (st->rec_active) finish_record(ctx, st);
            else if (em && em->valid) toggle_playback(ctx, st);
            else toggle_record(ctx, st);
            return;
        }
    }

    /* 8-channel Master-Tape Slot Ruler (x=32..448, y=318..374) */
    if (ev->x >= 24 && ev->x < 456 && ev->y >= 318 && ev->y < 376) {
        int idx = (ev->x - 32) / 52;
        if (idx < 0) idx = 0;
        if (idx >= MP_ECHO_SLOTS) idx = MP_ECHO_SLOTS - 1;
        if (st->rec_active) finish_record(ctx, st);
        if (ctx->audio && ctx->audio->echo_playing) mp_audio_echo_stop(ctx->audio);
        st->slot = idx;
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        return;
    }

    /* Physical Tape-Deck Transport Bar (y=384..452, R60-safe x=44..436) */
    if (mp_ui_hit_rect(ev->x, ev->y, 44, 382, 124, 72)) {
        toggle_record(ctx, st);
    } else if (mp_ui_hit_rect(ev->x, ev->y, 178, 382, 124, 72)) {
        toggle_playback(ctx, st);
    } else if (mp_ui_hit_rect(ev->x, ev->y, 312, 382, 124, 72)) {
        if (!em) return;
        em->repeat_daily = em->repeat_daily ? 0u : 1u;
        if (ctx->request_save) ctx->request_save(ctx);
        if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_TICK);
        if (ctx->toast) {
            ctx->toast(ctx, em->repeat_daily
                ? (ctx->lang_en ? "Daily reminder ON" : "已开启每日提醒")
                : (ctx->lang_en ? "Daily reminder OFF" : "已关闭每日提醒"));
        }
    }
}

/* ============================================================================
 * TP-7 Industrial Rendering Helpers
 * ============================================================================ */
static void draw_vu_meter_arc(mp_canvas_t *fb, const echo_state_t *st, bool active)
{
    const float cx = (float)PLATTER_CX;
    const float cy = (float)PLATTER_CY;
    const int n_ticks = 29;
    const float start_deg = -84.0f;
    const float step_deg = 6.0f;

    /* Live VU bar when recording/playing/ambient audio; refined breathing standby glow on Frame 1 */
    float vu = st->vu_smooth;
    bool standby_glow = (!active && vu < 0.04f);
    float breath = 0.5f + 0.5f * mp_sinf((float)st->anim_ms * 0.0024f);
    int lit_count = (int)(vu * (float)n_ticks + 0.5f);
    int peak_idx = (st->vu_peak > 0.04f) ? (int)(st->vu_peak * (float)(n_ticks - 1) + 0.5f) : -1;

    for (int i = 0; i < n_ticks; ++i) {
        float deg = start_deg + (float)i * step_deg;
        float rad = (deg - 90.0f) * (ECHO_PI_F / 180.0f);
        float ca = mp_cosf(rad);
        float sa = mp_sinf(rad);
        bool major = (i == 0 || i == 14 || i == 22 || i == 28);
        float r0 = (float)VU_R_IN;
        float r1 = major ? (float)(VU_R_OUT + 2) : (float)VU_R_OUT;

        uint16_t tick_col = (i >= 24) ? MP_C_ORANGE
                          : (i >= 18) ? ECHO_C_VU_AMB
                          : ECHO_C_VU_WHT;

        if (!standby_glow && i < lit_count) {
            mp_gfx_line(fb, cx + ca * r0, cy + sa * r0, cx + ca * r1, cy + sa * r1,
                        2.5f, tick_col, 255u);
        } else if (!standby_glow && i == peak_idx) {
            mp_gfx_line(fb, cx + ca * r0, cy + sa * r0, cx + ca * (r1 + 1.0f), cy + sa * (r1 + 1.0f),
                        2.6f, MP_C_ORANGE, 255u);
        } else if (standby_glow) {
            /* Subtle symmetrical studio standby glow centered around 12 o'clock (idx 11..17) */
            int dist = i - 14;
            if (dist < 0) dist = -dist;
            if (dist <= 3) {
                uint8_t a = (uint8_t)(75 + (int)((3 - dist) * 32) + (int)(breath * 42.0f));
                mp_gfx_line(fb, cx + ca * r0, cy + sa * r0, cx + ca * r1, cy + sa * r1,
                            2.2f, (dist == 0) ? MP_C_ORANGE : ECHO_C_VU_WHT, a);
            } else {
                mp_gfx_line(fb, cx + ca * r0, cy + sa * r0, cx + ca * r1, cy + sa * r1,
                            1.8f, ECHO_C_VU_OFF, 255u);
            }
        } else {
            mp_gfx_line(fb, cx + ca * r0, cy + sa * r0, cx + ca * r1, cy + sa * r1,
                        1.8f, ECHO_C_VU_OFF, 255u);
        }
    }
}

static void draw_motorized_platter(mp_canvas_t *fb, const echo_state_t *st, bool playing)
{
    const float cx = (float)PLATTER_CX;
    const float cy = (float)PLATTER_CY;
    const float ang = st->platter_ang;
    const float ca = mp_cosf(ang);
    const float sa = mp_sinf(ang);

    /* Subtle orange acoustic halo when actively recording loud sound */
    if (st->rec_active && st->vu_smooth > 0.08f) {
        float pulse_r = (float)PLATTER_R + 2.0f + st->vu_smooth * 7.0f;
        mp_gfx_stroke_circle(fb, cx, cy, pulse_r, 2.0f, MP_C_ORANGE,
                             (uint8_t)mp_clampi((int)(st->vu_smooth * 190.0f), 40, 190));
    }

    /* Outer anodized machined rim + matte-obsidian platter disc */
    mp_gfx_fill_circle(fb, cx, cy, (float)PLATTER_R, ECHO_C_RIM, 255u);
    mp_gfx_stroke_circle(fb, cx, cy, (float)PLATTER_R, 1.3f,
                         st->rec_active ? MP_C_ORANGE : ECHO_C_RIM_BD, 255u);
    mp_gfx_fill_circle(fb, cx, cy, (float)(PLATTER_R - 5), ECHO_C_DISC, 255u);

    /* Concentric machined micro-groove rings */
    static const float k_grooves[7] = {94.0f, 85.0f, 76.0f, 67.0f, 58.0f, 49.0f, 40.0f};
    for (int i = 0; i < 7; ++i) {
        mp_gfx_stroke_circle(fb, cx, cy, k_grooves[i], 1.0f,
                             (i & 1) ? ECHO_C_GROOVE_B : ECHO_C_GROOVE_A, 255u);
    }

    /* Subtle brushed radial sheen spokes (static studio overhead specular lines) */
    mp_gfx_line(fb, cx - 64.0f, cy - 64.0f, cx - 24.0f, cy - 24.0f, 10.0f, MP_C_WHITE, 14u);
    mp_gfx_line(fb, cx + 24.0f, cy + 24.0f, cx + 64.0f, cy + 64.0f, 10.0f, MP_C_WHITE, 12u);

    /* Tactile rotating radial index notch (spins smoothly with platter) */
    uint16_t idx_col = st->rec_active ? MP_C_ORANGE
                     : (playing ? ECHO_C_INK : mp_rgb565(0xD85016u));
    mp_gfx_line(fb, cx + ca * 33.0f, cy + sa * 33.0f,
                cx + ca * 96.0f, cy + sa * 96.0f, 3.0f, idx_col, 255u);
    /* Opposite subtle counterbalance strobe mark */
    mp_gfx_line(fb, cx - ca * 86.0f, cy - sa * 86.0f,
                cx - ca * 96.0f, cy - sa * 96.0f, 2.0f, ECHO_C_RIM_BD, 220u);

    /* Iconic TE TP-7 circular finger-dimple cup rotating on the platter */
    float dx = cx + ca * 66.0f;
    float dy = cy + sa * 66.0f;
    mp_gfx_fill_circle(fb, dx, dy, 11.5f, ECHO_C_DIMPLE_BG, 255u);
    mp_gfx_stroke_circle(fb, dx, dy, 11.5f, 1.3f,
                         st->rec_active ? MP_C_ORANGE : ECHO_C_DIMPLE_BD, 255u);
    mp_gfx_fill_circle(fb, dx, dy, 2.5f, st->rec_active ? MP_C_ORANGE : ECHO_C_RIM_BD, 255u);

    /* Brushed metallic central spindle cap (r=27) */
    mp_gfx_fill_circle(fb, cx, cy, 27.5f, ECHO_C_SPINDLE_OUT, 255u);
    mp_gfx_stroke_circle(fb, cx, cy, 27.5f, 1.2f,
                         st->rec_active ? MP_C_ORANGE : (playing ? ECHO_C_INK : ECHO_C_RIM_BD), 255u);
    mp_gfx_fill_circle(fb, cx, cy, 22.5f, ECHO_C_SPINDLE_TOP, 255u);
    mp_gfx_stroke_circle(fb, cx, cy, 16.5f, 1.0f, ECHO_C_SPINDLE_RING, 180u);
    mp_gfx_stroke_circle(fb, cx, cy, 10.5f, 1.0f, MP_C_WHITE, 130u);
    /* Center hex/spindle bore */
    mp_gfx_fill_circle(fb, cx, cy, 5.5f, MP_C_BG, 255u);
    mp_gfx_stroke_circle(fb, cx, cy, 5.8f, 1.0f, ECHO_C_ARM_DARK, 220u);
}

/* Articulated machined tonearm / magnetic tape-head indicator on right side */
static void draw_tonearm_head(mp_canvas_t *fb, const echo_state_t *st, bool active)
{
    const float px = 394.0f;
    const float py = 102.0f;
    /* Pivot sweeps smoothly from parked outside rim (98 deg) onto r=85 groove (124 deg) */
    float deg = 98.0f + st->arm_pos * 26.0f;
    float rad = deg * (ECHO_PI_F / 180.0f);
    float ca = mp_cosf(rad);
    float sa = mp_sinf(rad);

    float elbow_x = px + ca * 84.0f;
    float elbow_y = py + sa * 84.0f;
    float head_rad = (deg + 18.0f) * (ECHO_PI_F / 180.0f);
    float tip_x = elbow_x + mp_cosf(head_rad) * 28.0f;
    float tip_y = elbow_y + mp_sinf(head_rad) * 28.0f;

    /* Subtle dark drop shadow beneath wand */
    mp_gfx_line(fb, px + 2.0f, py + 2.0f, elbow_x + 2.0f, elbow_y + 2.0f, 3.4f, MP_C_BG, 180u);
    mp_gfx_line(fb, elbow_x + 2.0f, elbow_y + 2.0f, tip_x + 2.0f, tip_y + 2.0f, 3.4f, MP_C_BG, 180u);

    /* Machined titanium wand */
    mp_gfx_line(fb, px, py, elbow_x, elbow_y, 2.8f, ECHO_C_ARM, 255u);
    mp_gfx_line(fb, elbow_x, elbow_y, tip_x, tip_y, 3.6f, ECHO_C_ARM, 255u);

    /* Cartridge / magnetic tape-head tip block + live orange status pip */
    mp_gfx_fill_circle(fb, tip_x, tip_y, 5.0f, ECHO_C_RIM, 255u);
    mp_gfx_stroke_circle(fb, tip_x, tip_y, 5.0f, 1.2f, active ? MP_C_ORANGE : ECHO_C_ARM, 255u);
    if (active) {
        mp_gfx_fill_circle(fb, tip_x, tip_y, 2.2f, MP_C_ORANGE, 255u);
    }

    /* Machined gimbal base */
    mp_gfx_fill_circle(fb, px, py, 13.0f, ECHO_C_RIM, 255u);
    mp_gfx_stroke_circle(fb, px, py, 13.0f, 1.2f, ECHO_C_RIM_BD, 255u);
    mp_gfx_fill_circle(fb, px, py, 5.5f, ECHO_C_SPINDLE_OUT, 255u);
    mp_gfx_fill_circle(fb, px, py, 2.4f, active ? MP_C_ORANGE : ECHO_C_SEC, 255u);
}

/* Precision 8-Channel Master-Tape Slot Ruler (y=322..368, x=32..448) */
static void draw_tape_slot_ruler(const mp_ctx_t *ctx, const echo_state_t *st, mp_canvas_t *fb)
{
    if (!ctx || !ctx->store) return;
    const int rx = 32;
    const int ry = 322;
    const int rw = 416; /* 8 * 52px exact */
    const int rh = 46;
    const int cw = 52;

    mp_gfx_fill_rect(fb, rx, ry, rw, 1, ECHO_C_RULE);
    mp_gfx_fill_rect(fb, rx, ry + rh, rw, 1, ECHO_C_RULE);

    for (int i = 0; i < MP_ECHO_SLOTS; ++i) {
        int cx0 = rx + i * cw;
        const mp_echo_meta_t *slot_m = &ctx->store->echo_slots[i];
        bool sel = (i == st->slot);
        bool has = (slot_m->valid != 0u);

        mp_gfx_fill_rect(fb, cx0, ry + 1, 1, rh - 1, ECHO_C_RULE_SUB);

        /* Channel index "01" .. "08" */
        char ch_s[8];
        snprintf(ch_s, sizeof(ch_s), "%02d", i + 1);
        uint16_t num_col = sel ? ECHO_C_INK : (has ? MP_C_TEXT_TER : ECHO_C_QUIET);
        mp_font_draw_aligned(fb, MP_FONT_SM, cx0, ry + 4, cw, MP_ALIGN_CENTER, ch_s, num_col, 255u);

        /* Subtle daily-loop corner indicator pip */
        if (slot_m->repeat_daily) {
            mp_gfx_fill_rect(fb, cx0 + cw - 7, ry + 6, 3, 3, sel ? MP_C_ORANGE : ECHO_C_SEC);
        }

        /* Master-tape occupancy track (y=ry+29..34) */
        int bar_x = cx0 + 7;
        int bar_w = cw - 14; /* 38px */
        int bar_y = ry + 30;
        if (has || (sel && st->rec_active)) {
            mp_gfx_fill_rect(fb, bar_x, bar_y, bar_w, 5, ECHO_C_RULE_SUB);
            uint32_t dur_ds = slot_m->duration_ds;
            if (sel && st->rec_active && ctx->audio) {
                dur_ds = (ctx->audio->echo_len[i] * 10u) / MP_AUDIO_RATE;
            }
            int fill_w = (int)((dur_ds * (uint32_t)bar_w) / 100u);
            if (fill_w < 6) fill_w = 6;
            if (fill_w > bar_w) fill_w = bar_w;
            mp_gfx_fill_rect(fb, bar_x, bar_y, fill_w, 5, MP_C_ORANGE);
            /* Crisp white duration end-tick */
            mp_gfx_fill_rect(fb, bar_x + fill_w - 1, bar_y - 1, 1, 7, ECHO_C_INK);
        } else {
            /* Subtle dotted baseline for empty tape slot */
            for (int d = 0; d < 6; ++d) {
                mp_gfx_fill_rect(fb, bar_x + 2 + d * 6, bar_y + 2, 2, 1, ECHO_C_RIM_BD);
            }
        }

        /* Bright bottom underline for currently selected channel */
        if (sel) {
            mp_gfx_fill_rect(fb, cx0 + 4, ry + rh - 2, cw - 8, 2,
                             st->rec_active ? MP_C_ORANGE : ECHO_C_INK);
        }
    }
    mp_gfx_fill_rect(fb, rx + rw, ry, 1, rh + 1, ECHO_C_RULE_SUB);
}

/* Physical Tape-Deck Transport Keycap with Drawn Vector Hardware Symbols */
static void draw_transport_deck(const mp_ctx_t *ctx, const echo_state_t *st, mp_canvas_t *fb)
{
    if (!ctx || !ctx->store) return;
    const mp_echo_meta_t *em = &ctx->store->echo_slots[st->slot];
    bool en = ctx->lang_en;
    bool playing = (ctx->audio != NULL && ctx->audio->echo_playing && ctx->audio->echo_active_slot == st->slot);
    bool has = (em->valid != 0u);
    bool loop_on = (em->repeat_daily != 0u);

    const int ky = 384;
    const int kh = 68;
    const int kw = 124;
    const int kcy = ky + kh / 2;
    const int lh = mp_font_line_height(MP_FONT_BODY);
    const int ty = ky + (kh - lh) / 2;

    /* Key 0: Record / Stop (x=44..168) */
    {
        int kx = 44;
        mp_gfx_fill_round_rect(fb, kx, ky, kw, kh, 6,
                               st->rec_active ? ECHO_C_KEY_REC_BG : ECHO_C_KEY_BG);
        mp_gfx_stroke_round_rect(fb, kx, ky, kw, kh, 6, 1,
                                 st->rec_active ? MP_C_ORANGE : ECHO_C_KEY_BD, 255u);
        mp_gfx_hline(fb, kx + 6, ky + 1, kw - 12,
                     st->rec_active ? MP_C_ORANGE : ECHO_C_KEY_HL, 120u);

        if (st->rec_active) {
            mp_gfx_fill_round_rect(fb, kx + 24, kcy - 6, 12, 12, 2, MP_C_ORANGE);
            mp_font_draw(fb, MP_FONT_BODY, kx + 46, ty, en ? "STOP" : "停止", MP_C_ORANGE, 255u);
        } else {
            mp_gfx_fill_circle(fb, (float)(kx + 30), (float)kcy, 6.2f, MP_C_ORANGE, 255u);
            mp_font_draw(fb, MP_FONT_BODY, kx + 46, ty, en ? "REC" : "录音", ECHO_C_INK, 255u);
        }
    }

    /* Key 1: Play / Stop (x=178..302) */
    {
        int kx = 178;
        mp_gfx_fill_round_rect(fb, kx, ky, kw, kh, 6, ECHO_C_KEY_BG);
        mp_gfx_stroke_round_rect(fb, kx, ky, kw, kh, 6, 1,
                                 playing ? ECHO_C_INK : ECHO_C_KEY_BD, 255u);
        mp_gfx_hline(fb, kx + 6, ky + 1, kw - 12, ECHO_C_KEY_HL, 120u);

        uint16_t ic = (playing || has) ? ECHO_C_INK : ECHO_C_QUIET;
        if (playing) {
            mp_gfx_fill_round_rect(fb, kx + 24, kcy - 5, 11, 11, 2, ECHO_C_INK);
            mp_font_draw(fb, MP_FONT_BODY, kx + 46, ty, en ? "STOP" : "停播", ECHO_C_INK, 255u);
        } else {
            mp_gfx_fill_tri(fb, (float)(kx + 25), (float)(kcy - 7),
                            (float)(kx + 25), (float)(kcy + 7),
                            (float)(kx + 37), (float)kcy, ic, 255u);
            mp_font_draw(fb, MP_FONT_BODY, kx + 46, ty, en ? "PLAY" : "播放", ic, 255u);
        }
    }

    /* Key 2: Loop / Long-press Delete (x=312..436) */
    {
        int kx = 312;
        mp_gfx_fill_round_rect(fb, kx, ky, kw, kh, 6, ECHO_C_KEY_BG);
        mp_gfx_stroke_round_rect(fb, kx, ky, kw, kh, 6, 1,
                                 loop_on ? MP_C_ORANGE : ECHO_C_KEY_BD, loop_on ? 190u : 255u);
        mp_gfx_hline(fb, kx + 6, ky + 1, kw - 12, ECHO_C_KEY_HL, 120u);

        /* Crisp drawn circular loop arrow icon */
        uint16_t ic = loop_on ? MP_C_ORANGE : ECHO_C_SEC;
        float icx = (float)(kx + 30);
        float icy = (float)kcy;
        mp_gfx_arc(fb, icx, icy, 6.8f, 1.8f, 35.0f, 285.0f, ic, 255u);
        mp_gfx_fill_tri(fb, icx + 4.0f, icy - 9.0f,
                        icx + 9.0f, icy - 3.5f,
                        icx + 2.5f, icy - 3.0f, ic, 255u);
        mp_font_draw(fb, MP_FONT_BODY, kx + 46, ty, en ? "LOOP" : "循环",
                     loop_on ? ECHO_C_INK : ECHO_C_SEC, 255u);
    }
}

static void echo_render(mp_ctx_t *ctx, void *state, mp_canvas_t *fb)
{
    if (!ctx || !state || !fb || !ctx->store) return;
    const echo_state_t *st = (const echo_state_t *)state;
    int slot = mp_clampi(st->slot, 0, MP_ECHO_SLOTS - 1);
    const mp_echo_meta_t *em = &ctx->store->echo_slots[slot];
    bool en = ctx->lang_en;
    bool playing = (ctx->audio != NULL && ctx->audio->echo_playing);
    bool playing_this = (playing && ctx->audio->echo_active_slot == slot);
    bool active = st->rec_active || playing;

    static const char *const k_pm_zh[3] = {"原声", "花栗鼠", "老电台"};
    static const char *const k_pm_en[3] = {"Normal", "Chipmunk", "Radio"};
    uint8_t pm = em->pitch_mode % 3u;

    mp_canvas_clear(fb, MP_C_BG);

    mp_compact_header(fb, en ? "Echo" : "留声机", en ? k_pm_en[pm] : k_pm_zh[pm],
                      pm == 0u ? MP_C_TEXT_SEC : MP_C_ORANGE);
    mp_gfx_fill_rect(fb, 24, 48, 432, 1, ECHO_C_RULE);

    /* 2. Concentric Real-Time VU Meter Arc + Hero Motorized TP-7 Platter + Tonearm */
    draw_vu_meter_arc(fb, st, active);
    draw_motorized_platter(fb, st, playing);
    draw_tonearm_head(fb, st, active);
    if (em->valid && !st->rec_active) {
        mp_gfx_fill_round_rect(fb, send_button.x, send_button.y, send_button.w, send_button.h, 12, ECHO_C_RULE);
        mp_ui_label(fb, send_button, MP_FONT_SM, MP_ALIGN_CENTER, en ? "To phone" : "发到手机", MP_C_ORANGE);
    }

    /* 3. Centered Crisp Recording Timecode Readout (y=292..316) */
    char time_s[64];
    if (st->rec_active) {
        uint32_t rec_s = ctx->audio ? (ctx->audio->echo_len[slot] / MP_AUDIO_RATE) : 0u;
        snprintf(time_s, sizeof(time_s), "REC  00:%02u / 10s  ·  CH %02d",
                 (unsigned)rec_s, slot + 1);
        mp_font_draw_aligned(fb, MP_FONT_SM, 24, 294, 432, MP_ALIGN_CENTER, time_s, MP_C_ORANGE, 255u);
    } else if (playing_this) {
        float fpos = mp_clampf(ctx->audio->echo_play_pos, 0.0f, (float)(MP_AUDIO_RATE * 10u));
        uint32_t cur_s = (uint32_t)fpos / MP_AUDIO_RATE;
        uint32_t tot_s = (em->duration_ds > 0u && em->duration_ds < 10u)
                       ? 1u : ((em->duration_ds + 5u) / 10u);
        snprintf(time_s, sizeof(time_s), "PLAY  00:%02u / 00:%02u  ·  CH %02d",
                 (unsigned)cur_s, (unsigned)tot_s, slot + 1);
        mp_font_draw_aligned(fb, MP_FONT_SM, 24, 294, 432, MP_ALIGN_CENTER, time_s, ECHO_C_INK, 255u);
    } else if (em->valid) {
        uint32_t whole = em->duration_ds / 10u;
        uint32_t frac_d = em->duration_ds % 10u;
        snprintf(time_s, sizeof(time_s), "00:%02u.%u / 10s  ·  CH %02d  ·  %02u:%02u",
                 (unsigned)whole, (unsigned)frac_d, slot + 1,
                 (unsigned)(em->hour % 24u), (unsigned)(em->minute % 60u));
        mp_font_draw_aligned(fb, MP_FONT_SM, 24, 294, 432, MP_ALIGN_CENTER, time_s, MP_C_TEXT_TER, 255u);
    } else {
        snprintf(time_s, sizeof(time_s), en ? "00:00 / 10s  ·  CH %02d  ·  BOOT REC"
                                            : "00:00 / 10s  ·  CH %02d  ·  按 BOOT 录音",
                 slot + 1);
        mp_font_draw_aligned(fb, MP_FONT_SM, 24, 294, 432, MP_ALIGN_CENTER, time_s, ECHO_C_SEC, 255u);
    }

    /* 4. Studio Master-Tape 8-Channel Slot Ruler (y=322..368) */
    draw_tape_slot_ruler(ctx, st, fb);

    /* 5. Physical Tape-Deck Transport Bar (y=384..452, R60-safe x=44..436) */
    draw_transport_deck(ctx, st, fb);
}

static bool echo_mcp_cmd(mp_ctx_t *ctx, void *state, const char *action,
                         int32_t p1, const char *p2, char *reply, size_t cap)
{
    echo_state_t *st = (echo_state_t *)state;
    if (!ctx || !st || !action || !ctx->store) return false;
    (void)p2;

    if (strcmp(action, "slot") == 0) {
        int next = mp_clampi((int)p1, 0, MP_ECHO_SLOTS - 1);
        if (st->rec_active) finish_record(ctx, st);
        if (ctx->audio && ctx->audio->echo_playing) mp_audio_echo_stop(ctx->audio);
        st->slot = next;
        if (reply && cap > 0u) snprintf(reply, cap, "{\"slot\":%d}", st->slot);
        return true;
    }
    if (strcmp(action, "record") == 0) {
        if (p1 >= 0 && p1 < MP_ECHO_SLOTS) st->slot = (int)p1;
        if (!st->rec_active) toggle_record(ctx, st);
        if (reply && cap > 0u) snprintf(reply, cap, "{\"recording\":%s,\"slot\":%d}", st->rec_active ? "true" : "false", st->slot);
        return true;
    }
    if (strcmp(action, "stop") == 0) {
        if (st->rec_active) finish_record(ctx, st);
        if (ctx->audio) mp_audio_echo_stop(ctx->audio);
        if (reply && cap > 0u) snprintf(reply, cap, "{\"stopped\":true}");
        return true;
    }
    if (strcmp(action, "play") == 0) {
        if (p1 >= 0 && p1 < MP_ECHO_SLOTS) st->slot = (int)p1;
        toggle_playback(ctx, st);
        if (reply && cap > 0u) {
            bool playing = (ctx->audio && ctx->audio->echo_playing && ctx->audio->echo_active_slot == st->slot);
            snprintf(reply, cap, "{\"playing\":%s,\"slot\":%d}", playing ? "true" : "false", st->slot);
        }
        return true;
    }
    if (strcmp(action, "pitch") == 0) {
        mp_echo_meta_t *em = &ctx->store->echo_slots[st->slot];
        em->pitch_mode = (p1 >= 0) ? (uint8_t)((uint32_t)p1 % 3u) : (uint8_t)((em->pitch_mode + 1u) % 3u);
        if (ctx->request_save) ctx->request_save(ctx);
        if (reply && cap > 0u) snprintf(reply, cap, "{\"pitch_mode\":%u}", (unsigned)em->pitch_mode);
        return true;
    }
    if (strcmp(action, "daily") == 0) {
        mp_echo_meta_t *em = &ctx->store->echo_slots[st->slot];
        em->repeat_daily = (p1 != 0) ? 1u : 0u;
        if (ctx->request_save) ctx->request_save(ctx);
        if (reply && cap > 0u) snprintf(reply, cap, "{\"repeat_daily\":%s}", em->repeat_daily ? "true" : "false");
        return true;
    }
    if (strcmp(action, "delete") == 0) {
        int idx = (p1 >= 0 && p1 < MP_ECHO_SLOTS) ? (int)p1 : st->slot;
        delete_slot(ctx, st, idx);
        if (reply && cap > 0u) snprintf(reply, cap, "{\"deleted\":%d}", idx);
        return true;
    }
    return false;
}

const mp_app_desc_t mp_app_echo = {
    .id = MP_APP_ECHO,
    .slug = "echo",
    .name_zh = "留声机",
    .name_en = "Echo",
    .icon = MP_ICO_ECHO,
    .page = 0,
    .slot = 5,
    .flags = MP_APP_FLAG_NEEDS_MIC | MP_APP_FLAG_BOOT_HOLD_OWNED,
    .state_size = sizeof(echo_state_t),
    .on_enter = echo_enter,
    .on_exit = echo_exit,
    .on_input = echo_input,
    .on_tick = echo_tick,
    .on_render = echo_render,
    .on_back = echo_back,
    .on_mcp_cmd = echo_mcp_cmd,
};
