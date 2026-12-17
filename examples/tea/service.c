// SPDX-License-Identifier: Apache-2.0
#include "app_private.h"
#include "mp_notify.h"
#include "mp_shell.h"

static const struct {
    const char *zh, *en;
    unsigned seconds;
} types[TEA_KINDS] = {
    {"绿茶", "Green", 120}, {"乌龙", "Oolong", 180}, {"红茶", "Black", 240}
};

/* The Shell owns this single session independently of the reused App arena. */
static tea_timer_t timer;
static uint32_t updated_ms;
typedef struct { uint8_t version, kind; uint16_t seconds; } tea_pref_t;

const tea_timer_t *tea_timer(void) { return &timer; }

const char *tea_name(unsigned kind, bool en)
{
    return en ? types[kind].en : types[kind].zh;
}

static void start(mp_ctx_t *ctx)
{
    tea_pref_t p = {0};
    if (!mp_app_read(ctx, MP_ID_TEA, &p, sizeof(p)) || p.version != 1 ||
        p.kind >= TEA_KINDS || !p.seconds || p.seconds > TEA_MAX_S || p.seconds % TEA_STEP_S)
        p = (tea_pref_t){1, 0, types[0].seconds};
    timer = (tea_timer_t){TEA_IDLE, p.kind, p.seconds, 1000u * p.seconds};
}

static void update(mp_ctx_t *ctx, uint32_t now)
{
    if (timer.phase != TEA_RUNNING) return;
    uint32_t elapsed = now - updated_ms;
    if ((int32_t)elapsed <= 0) return;
    updated_ms = now;
    if (elapsed < timer.remaining_ms) {
        timer.remaining_ms -= elapsed;
        return;
    }
    timer.remaining_ms = 0;
    timer.phase = TEA_READY;
    mp_notify_post(ctx, MP_ID_TEA, 1, 0, ctx->lang_en ? "Tea is ready" : "茶泡好了",
                   tea_name(timer.kind, ctx->lang_en));
}

static void tick(mp_ctx_t *ctx, bool visible)
{
    if (timer.phase != TEA_RUNNING) return;
    unsigned before = (timer.remaining_ms + 999u) / 1000u;
    update(ctx, ctx->now_ms);
    if (visible && ctx->owner && before != (timer.remaining_ms + 999u) / 1000u)
        ctx->owner->dirty = true;
}

bool tea_enabled(tea_button_t key)
{
    if (key == TEA_MAIN || key == TEA_RESET) return true;
    if (timer.phase == TEA_RUNNING || timer.phase == TEA_PAUSED) return false;
    if (key == TEA_LESS) return timer.seconds > TEA_STEP_S;
    if (key == TEA_MORE) return timer.seconds < TEA_MAX_S;
    return key >= TEA_GREEN && key <= TEA_BLACK;
}

void tea_apply(mp_ctx_t *ctx, tea_button_t key, uint32_t now)
{
    if (!tea_enabled(key)) return;
    if (timer.phase == TEA_RUNNING) {
        update(ctx, now);
        if (timer.phase == TEA_READY) return;
    }
    if (key == TEA_MAIN) {
        if (timer.phase == TEA_RUNNING) {
            timer.phase = TEA_PAUSED;
        } else {
            if (timer.phase != TEA_PAUSED) {
                timer.remaining_ms = 1000u * timer.seconds;
                const tea_pref_t p = {1, timer.kind, timer.seconds};
                mp_app_save(ctx, MP_ID_TEA, &p, sizeof(p));
                mp_notify_remove(ctx, MP_ID_TEA, 1);
            }
            updated_ms = now;
            timer.phase = TEA_RUNNING;
        }
    } else {
        if (key >= TEA_GREEN && key <= TEA_BLACK) {
            timer.kind = key - TEA_GREEN;
            timer.seconds = types[timer.kind].seconds;
        } else if (key == TEA_LESS) {
            timer.seconds -= TEA_STEP_S;
        } else if (key == TEA_MORE) {
            timer.seconds += TEA_STEP_S;
        } else if (timer.phase == TEA_IDLE) {
            timer.seconds = types[timer.kind].seconds;
        }
        if (timer.phase == TEA_READY) mp_notify_remove(ctx, MP_ID_TEA, 1);
        timer.phase = TEA_IDLE;
        timer.remaining_ms = timer.seconds * 1000u;
    }
    if (ctx->haptic) ctx->haptic(ctx, MP_HAPTIC_CLICK);
}

const mp_service_t mp_service_tea = {.start = start, .tick = tick};
