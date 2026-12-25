// SPDX-License-Identifier: Apache-2.0
/**
 * AI XiaoZhi MCP surface for Mosaico Pocket.
 *
 * Pure half compiles on Host for deterministic unit testing (including the
 * strict <= 4096-byte tools/list catalog budget gate and fuzzy ZH/EN alias
 * resolution across all 38 apps).
 * ESP_PLATFORM half registers all public tools on every XiaoZhi MCP engine
 * connect/reconnect and routes writes safely through a bounded 2-slot queue.
 */
#pragma once

#include "mp_app.h"
#include "mp_stock_query.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef ESP_PLATFORM
#include "esp_err.h"
struct esp_mcp_s;
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define MP_MCP_CATALOG_BUDGET 4096u
#define MP_MCP_RESULT_LIMIT   2048u
#define MP_MCP_CMD_QUEUE_CAP  2u

typedef enum {
    MP_MCP_TOOL_LIST_APPS = 0,
    MP_MCP_TOOL_OPEN_APP,
    MP_MCP_TOOL_GO_HOME,
    MP_MCP_TOOL_GET_STATUS,
    MP_MCP_TOOL_APP_ACTION,
    MP_MCP_TOOL_QUERY_STOCK,
    MP_MCP_TOOL_CAMERA_VISION,
    MP_MCP_TOOL_PLAY_MUSIC,
    MP_MCP_TOOL_COUNT,
    /* Internal commands only. Never registered with the transport. */
    MP_MCP_TOOL_FOCUS_CONTROL,
    MP_MCP_TOOL_MUSIC_CONTROL,
    MP_MCP_TOOL_LIGHT_CONTROL,
    MP_MCP_TOOL_LUCKY_DRAW,
    MP_MCP_TOOL_CAMERA_CONTROL,
    MP_MCP_TOOL_IR_REMOTE,
    MP_MCP_TOOL_NETEASE_CONTROL,
    MP_MCP_TOOL_RADIO_CONTROL
} mp_mcp_tool_id_t;

typedef struct {
    mp_mcp_tool_id_t tool;
    mp_app_id_t target_app;
    uint8_t tab;
    uint32_t context_id;
    char app[32];
    char action[24];
    char arg_str[48];
    char arg_str2[48];
    int32_t arg_int;
    int32_t arg_int2;
    bool arg_bool;
} mp_mcp_cmd_t;

typedef struct {
    bool ok;
    uint32_t context_id;
    mp_stock_request_t stock;
    char json[768];
} mp_mcp_reply_t;

void mp_mcp_context_changed(void);
uint32_t mp_mcp_context_id(void);

/* Pure catalog inspection & budget measurement */
const char *mp_mcp_tool_name(mp_mcp_tool_id_t id);
const char *mp_mcp_tool_desc(mp_mcp_tool_id_t id);
size_t mp_mcp_write_tool_entry(char *buf, size_t cap, mp_mcp_tool_id_t id);
size_t mp_mcp_catalog_bytes(void);

/* Pure dispatcher executed on UI owner thread (used by both firmware & host tests) */
void mp_mcp_execute_on_owner(mp_ctx_t *ctx, const mp_mcp_cmd_t *cmd, mp_mcp_reply_t *out);

#ifdef ESP_PLATFORM
/* Registered on mosaico_board_config_t.mcp->register_tools */
esp_err_t mp_mcp_register_tools(struct esp_mcp_s *engine, void *user_context);
/* Drained on GSP UI owner thread in on_event/on_frame */
bool mp_mcp_poll_pending(mp_mcp_cmd_t *out_cmd, uint32_t *out_ticket);
void mp_mcp_complete_pending(uint32_t ticket, const mp_mcp_reply_t *reply);
#endif

#ifdef __cplusplus
}
#endif
