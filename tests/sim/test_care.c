// SPDX-License-Identifier: Apache-2.0
#include <assert.h>
#include <string.h>
#include <stdlib.h>
#include "mp_care_rules.h"
#include "mp_mcp_tools.h"
#include "board_rules.h"
#include "mp_shell.h"

static rule_engine_t engine;

bool mosaico_board_automation_bind(const mosaico_board_automation_hook_t *hooks, size_t count)
{
    if (engine.hooks || !rules_hooks_valid(hooks, count)) return false;
    engine.hooks = hooks;
    engine.hook_count = count;
    return true;
}

static uint32_t signals;
bool mosaico_board_automation_signal(const char *key)
{
    for (unsigned i = 0; i < engine.hook_count; ++i) {
        if (engine.hooks[i].apply || strcmp(key, engine.hooks[i].key)) continue;
        signals |= 1u << (8 + i);
        return true;
    }
    return false;
}

static bool run(const rule_action_t *act, void *context)
{
    (void)context;
    assert(act->kind == RULE_PRODUCT);
    return act->hook->apply(act->value, act->hook->context);
}

int main(void)
{
    rule_book_t draft;
    char reply[RULE_REPLY];
    bool changed;
    assert(mp_care_bind());
    assert(rules_command(&engine, &draft, "catalog", 1, NULL, NULL, reply, &changed));
    assert(strstr(reply, "pocket.feed") && strstr(reply, "pocket.new_fry"));
    assert(rules_command(&engine, &draft, "catalog", 5, NULL, NULL, reply, &changed));
    assert(strstr(reply, "pocket.water"));
    assert(!rules_command(&engine, &draft, "add", 0, MP_FOCUS_DONE, "pocket.feed=9", reply, &changed));
    assert(rules_command(&engine, &draft, "add", 0, MP_FOCUS_DONE, "pocket.feed=5", reply, &changed) &&
           changed);
    rules_accept(&engine, &draft);
    assert(rules_command(&engine, &draft, "add", 0, MP_NEW_FRY, "pocket.water=1", reply, &changed) &&
           changed);
    rules_accept(&engine, &draft);
    mp_shell_t *sh = calloc(1, sizeof(*sh));
    mp_store_t store;
    mp_store_defaults(&store);
    assert(sh && mp_shell_init(sh, &store, NULL));
    mp_bg_t bg = {0};
    mp_bg_pomo_start(&bg, &store, 1);
    bool pause = false;
    mp_bg_tick(&bg, &store, &sh->sensors, 60000, 0, &pause);
    assert(signals);
    rules_tick(&engine, &(rule_sample_t){.signals = signals, .now_ms = 60100}, run, NULL);
    signals = 0;
    assert(!mp_care_deliver(sh));
    mp_mcp_cmd_t cmd = {.tool = MP_MCP_TOOL_OPEN_APP, .arg_str = "aquarium"};
    mp_mcp_reply_t r;
    mp_mcp_execute_on_owner(&sh->ctx, &cmd, &r);
    assert(r.ok && r.context_id && strstr(r.json, "progress") && strstr(r.json, "Prism"));
    cmd = (mp_mcp_cmd_t){.tool = MP_MCP_TOOL_APP_ACTION,
                         .app = "aquarium",
                         .action = "style",
                         .arg_str = "月夜",
                         .context_id = r.context_id};
    mp_mcp_execute_on_owner(&sh->ctx, &cmd, &r);
    assert(r.ok && strstr(r.json, "Moon"));
    mp_mcp_cmd_t status = {.tool = MP_MCP_TOOL_GET_STATUS};
    mp_mcp_execute_on_owner(&sh->ctx, &status, &r);
    assert(r.ok && strstr(r.json, "progress") && r.json[strlen(r.json) - 1] == '}');
    sh->cc_open = true;
    assert(!mp_care_deliver(sh));
    sh->cc_open = false;
    assert(mp_care_deliver(sh));
    assert(!mp_care_deliver(sh));
    for (int i = 0; i < 600; ++i) {
        sh->ctx.now_ms += 33;
        sh->active_desc->on_tick(&sh->ctx, sh->app_arena, 33);
    }
    assert(signals && store.fish_meals[0] + store.fish_meals[1] == 5);
    rules_tick(&engine, &(rule_sample_t){.signals = signals, .now_ms = 81000}, run, NULL);
    signals = 0;
    assert(!mp_care_deliver(sh));
    assert(!store.plant_xp);
    mp_shell_open_app(sh, MP_APP_PLANT, 0);
    mp_mcp_execute_on_owner(&sh->ctx, &cmd, &r);
    assert(!r.ok);
    assert(mp_care_deliver(sh));
    assert(!mp_care_deliver(sh));
    assert(store.plant_xp == 10);
    cmd = (mp_mcp_cmd_t){.tool = MP_MCP_TOOL_LIST_APPS, .app = "current"};
    mp_mcp_execute_on_owner(&sh->ctx, &cmd, &r);
    assert(r.ok && strstr(r.json, "bloom") && strstr(r.json, "0/10"));
    cmd = (mp_mcp_cmd_t){
        .tool = MP_MCP_TOOL_APP_ACTION, .app = "plant", .action = "water", .context_id = r.context_id};
    for (int i = 0; i < 11; ++i) {
        mp_mcp_execute_on_owner(&sh->ctx, &cmd, &r);
        assert(r.ok);
    }
    assert(signals && store.flower_album);
    strcpy(cmd.action, "bloom");
    mp_mcp_execute_on_owner(&sh->ctx, &cmd, &r);
    assert(r.ok && strstr(r.json, "1/10"));
    mp_shell_deinit(sh);
    free(sh);
    return 0;
}
