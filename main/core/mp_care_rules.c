// SPDX-License-Identifier: Apache-2.0
#include "mp_care_rules.h"

#if MP_CARE_RULES
#include "mp_shell.h"

/* Both callbacks and delivery run on the render task. Queue quantities only,
 * never an app state pointer, since the arena is reused on every switch. */
typedef struct {
    uint8_t queued;
    uint8_t limit;
} care_queue_t;

static care_queue_t food = {.limit = 8};
static care_queue_t water = {.limit = 1};

static bool queue_care(uint16_t value, void *context)
{
    care_queue_t *queue = context;
    if (!value || queue->queued + value > queue->limit) return false;
    queue->queued += value;
    return true;
}

static const mosaico_board_automation_hook_t care_hooks[] = {
    {.key = MP_FOCUS_DONE, .label = "完成一轮番茄专注"},
    {.key = MP_BLOOM, .label = "盆栽开花"},
    {.key = MP_NEW_FRY, .label = "鱼缸添新鱼苗"},
    {.key = "pocket.feed",
     .label = "鱼缸前台时投喂指定粒数",
     .apply = queue_care,
     .context = &food,
     .min_value = 1,
     .max_value = 8},
    {.key = "pocket.water",
     .label = "盆栽前台时浇水一次",
     .apply = queue_care,
     .context = &water,
     .min_value = 1,
     .max_value = 1},
};

bool mp_care_bind(void)
{
    return mosaico_board_automation_bind(care_hooks, sizeof(care_hooks) / sizeof(*care_hooks));
}

bool mp_care_deliver(mp_shell_t *sh)
{
    if ((!food.queued && !water.queued) || !sh || sh->view != MP_SHELL_APP || sh->app_paused ||
        sh->system_covered || sh->settings_open || sh->cc_open || sh->switcher_open || sh->voice_expanded ||
        sh->notices.dialog || sh->bg.has_active_alert || !sh->active_desc || !sh->app_arena ||
        sh->active_desc->id != sh->active_app || !sh->active_desc->on_mcp_cmd)
        return false;

    bool fish = sh->active_app == MP_APP_LIQUID;
    if (!fish && sh->active_app != MP_APP_PLANT) return false;
    care_queue_t *queue = fish ? &food : &water;
    if (!queue->queued ||
        !sh->active_desc->on_mcp_cmd(&sh->ctx, sh->app_arena, fish ? "auto_feed" : "auto_water",
                                     queue->queued, NULL, NULL, 0))
        return false;
    queue->queued = 0;
    sh->dirty = true;
    return true;
}
#endif
