// SPDX-License-Identifier: Apache-2.0
#include "app_private.h"
#include "mp_shell.h"
#include "mp_mcp_tools.h"
#include "mp_notify.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>

static void advance(mp_shell_t *sh, uint32_t ms)
{
    mp_shell_tick(sh, sh->ctx.now_ms + ms, ms);
}

static void tap(mp_shell_t *sh, tea_button_t key)
{
    mp_box_t b = key == TEA_RESET ? (mp_box_t){380, 8, 64, 48} : tea_buttons[key];
    int x = b.x + b.w / 2, y = b.y + b.h / 2;
    mp_shell_pointer(sh, true, x, y, sh->ctx.now_ms);
    advance(sh, 20);
    mp_shell_pointer(sh, false, x, y, sh->ctx.now_ms);
}

static uint32_t query(mp_shell_t *sh, const char *expected)
{
    mp_mcp_reply_t reply;
    mp_mcp_cmd_t list = {.tool = MP_MCP_TOOL_LIST_APPS, .app = "current"};
    mp_mcp_execute_on_owner(&sh->ctx, &list, &reply);
    assert(reply.ok && reply.context_id && strstr(reply.json, "\"local\":\"status\""));
    mp_mcp_cmd_t status = {.tool = MP_MCP_TOOL_APP_ACTION, .app = "tea",
                           .context_id = reply.context_id, .action = "status"};
    mp_mcp_execute_on_owner(&sh->ctx, &status, &reply);
    assert(reply.ok && strstr(reply.json, expected));
    return status.context_id;
}

int main(void)
{
    mp_store_t st;
    mp_store_defaults(&st);
    mp_shell_t *sh = calloc(1, sizeof(*sh));
    assert(sh && mp_shell_init(sh, &st, NULL));
    assert(MP_ID_TEA >= MP_APP_COUNT && mp_layout_count(&st, false) >= 37);
    mp_app_id_t id = MP_APP_NONE;
    uint8_t tab = 0;
    assert(mp_app_resolve_alias("计时", &id, &tab) && id == MP_APP_CLOCK && tab == 2);
    assert(mp_app_resolve_alias("timer", &id, &tab) && id == MP_APP_CLOCK && tab == 2);
    assert(mp_app_resolve_alias("打开泡茶计时器", &id, NULL) && id == MP_ID_TEA);
    assert(mp_app_resolve_alias("泡茶", &id, NULL) && id == MP_ID_TEA);
    assert(mp_app_resolve_alias("tea timer", &id, NULL) && id == MP_ID_TEA);
    assert(mp_layout_find(&st, id) >= 0);
    assert(mp_layout_remove(&st, id) && mp_layout_restore(&st, id));
    mp_mcp_reply_t reply;
    mp_mcp_cmd_t open = {.tool = MP_MCP_TOOL_OPEN_APP, .arg_str = "泡茶计时"};
    mp_mcp_execute_on_owner(&sh->ctx, &open, &reply);
    assert(reply.ok && sh->active_app == id && reply.context_id);
    advance(sh, 500);
    query(sh, "\"left_s\":120");
    char tiny[3];
    assert(!tea_mcp(&sh->ctx, sh->app_arena, "status", 0, NULL, tiny, sizeof(tiny)));
    tap(sh, TEA_BLACK);
    query(sh, "\"total_s\":240");
    tap(sh, TEA_OOLONG);
    tap(sh, TEA_MORE);
    tap(sh, TEA_MORE);
    query(sh, "\"total_s\":210");
    tap(sh, TEA_LESS);
    tap(sh, TEA_MAIN);
    const tea_timer_t *t = tea_timer();
    assert(t->seconds == 195 && t->remaining_ms == 195000);
    tap(sh, TEA_GREEN);
    tap(sh, TEA_MORE);
    assert(t->kind == 1 && t->seconds == 195);
    advance(sh, 1450);
    tap(sh, TEA_MAIN);
    assert(t->phase == TEA_PAUSED && t->remaining_ms == 193490);
    advance(sh, 90000);
    query(sh, "\"state\":\"paused\"");
    tap(sh, TEA_MAIN);
    assert(t->phase == TEA_RUNNING && t->remaining_ms == 193490);
    uint32_t old_id = query(sh, "\"left_s\":194");
    mp_shell_go_home(sh);
    mp_shell_open_app(sh, MP_APP_REMOTE, 0);
    advance(sh, 100000);
    assert(t->phase == TEA_RUNNING && t->remaining_ms == 93490);
    mp_mcp_cmd_t old = {.tool = MP_MCP_TOOL_APP_ACTION, .app = "tea",
                        .context_id = old_id, .action = "status"};
    mp_mcp_execute_on_owner(&sh->ctx, &old, &reply);
    assert(!reply.ok && strstr(reply.json, "stale_context"));
    mp_shell_resume_app(sh, id);
    query(sh, "\"left_s\":94");
    mp_shell_go_home(sh);
    advance(sh, 93489);
    mp_notifications_t *n = &sh->bg.notifications;
    assert(!n->count && t->remaining_ms == 1);
    advance(sh, 1);
    assert(n->count == 1 && n->entries[0].app == id && !strcmp(n->entries[0].detail, "乌龙"));
    uint32_t serial = n->serial;
    advance(sh, 60000);
    assert(n->serial == serial && n->count == 1);
    mp_shell_resume_app(sh, id);
    query(sh, "\"state\":\"ready\"");
    tap(sh, TEA_MAIN);
    assert(t->phase == TEA_RUNNING && !n->count);
    tap(sh, TEA_RESET);
    advance(sh, 200000);
    assert(t->phase == TEA_IDLE && !n->count);
    tap(sh, TEA_GREEN);
    for (int i = 0; i < 10; ++i) tap(sh, TEA_LESS);
    assert(t->seconds == 15 && !tea_enabled(TEA_LESS));
    for (int i = 0; i < 42; ++i) tap(sh, TEA_MORE);
    assert(t->seconds == 600 && !tea_enabled(TEA_MORE));
    /* Start a new Shell near wrap to avoid simulating 49 days of unrelated reminders. */
    mp_shell_deinit(sh);
    st.lang_en = 1;
    assert(mp_shell_init(sh, &st, NULL));
    mp_shell_tick(sh, UINT32_MAX - 500, 10);
    mp_shell_open_app(sh, id, 0);
    tap(sh, TEA_BLACK);
    assert(mp_notify_set_mode(&sh->ctx, id, MP_NOTIFY_QUIET));
    tap(sh, TEA_MAIN);
    advance(sh, 240000);
    assert(t->phase == TEA_READY && n->count == 1 && !n->banner);
    assert(!strcmp(n->entries[0].title, "Tea is ready") && !strcmp(n->entries[0].detail, "Black"));
    assert(mp_notify_set_mode(&sh->ctx, id, MP_NOTIFY_OFF));
    tap(sh, TEA_MAIN);
    advance(sh, 250000);
    assert(t->phase == TEA_READY && !n->count);
    mp_shell_deinit(sh);
    assert(mp_shell_init(sh, &st, NULL));
    assert(t->phase == TEA_IDLE && t->kind == 2 && t->seconds == 240);
    mp_shell_deinit(sh);
    memset(st.app_data[id], 0xff, sizeof(st.app_data[id]));
    assert(mp_shell_init(sh, &st, NULL));
    assert(t->phase == TEA_IDLE && t->kind == 0 && t->seconds == 120);
    mp_shell_deinit(sh);
    free(sh);
    return 0;
}
