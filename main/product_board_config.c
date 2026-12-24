// SPDX-License-Identifier: Apache-2.0
/**
 * Product board-service declaration shared by ESP32-S31 firmware and Host sim:
 *  - SNTP clock (initial CST-8, overridden at start by mp_tz_apply)
 *  - Schema-v4 persisted mp_store_t (<= 4096 B)
 *  - AI XiaoZhi MCP catalog (ESP_PLATFORM)
 */
#include "product_content_adapter.h"
#include "mp_mcp_tools.h"
#include "mp_store.h"

#include <string.h>

static bool store_migrate(uint32_t stored_schema, const void *stored_data,
                          size_t stored_size, void *current_data,
                          size_t current_size, void *user_ctx)
{
    (void)user_ctx;
    if (!current_data || current_size != sizeof(mp_store_t)) return false;
    mp_store_t *dst = (mp_store_t *)current_data;
    if (stored_schema == 4 && mp_store_import_v4(dst, stored_data, stored_size)) return true;
    if (stored_schema == 3 && mp_store_import_v3(dst, stored_data, stored_size)) return true;
    if (stored_schema == 2 && mp_store_import_v2(dst, stored_data, stored_size)) return true;
    if (stored_schema == 1 && mp_store_import_v1(dst, stored_data, stored_size)) return true;
    if (stored_data && stored_schema == MP_STORE_VERSION &&
        stored_size == sizeof(mp_store_t) &&
        mp_store_validate(stored_data, stored_size, NULL)) {
        memcpy(dst, stored_data, stored_size);
        mp_store_sanitize(dst);
        return true;
    }
    mp_store_defaults(dst);
    return true;
}

const mosaico_board_product_state_t *product_state_descriptor_get(void)
{
    static mp_store_t s_defaults;
    static bool s_defaults_ready = false;
    static mosaico_board_product_state_t s_desc;
    if (!s_defaults_ready) {
        mp_store_defaults(&s_defaults);
        s_desc.schema_version = MP_STORE_VERSION;
        s_desc.data = product_persistent_store();
        s_desc.size = sizeof(mp_store_t);
        s_desc.defaults = &s_defaults;
        s_desc.migrate = store_migrate;
        s_desc.validate = mp_store_validate;
        s_defaults_ready = true;
    }
    return &s_desc;
}

const mosaico_board_config_t *product_board_config_get(void)
{
    static const mosaico_board_clock_config_t k_clock = {
        .timezone = "CST-8",
        .server = NULL,
    };
#ifdef ESP_PLATFORM
    static const mosaico_board_mcp_config_t k_mcp = {
        .register_tools = mp_mcp_register_tools,
        .user_context = NULL,
    };
#endif
    static mosaico_board_config_t s_cfg;
    if (!s_cfg.abi_version) {
        s_cfg = (mosaico_board_config_t)MOSAICO_BOARD_CONFIG_INIT(product_descriptor_get());
        s_cfg.clock = &k_clock;
        s_cfg.product_state = product_state_descriptor_get();
#ifdef ESP_PLATFORM
        s_cfg.mcp = &k_mcp;
#endif
    }
    return &s_cfg;
}

_Static_assert(sizeof(mp_store_t) <= MOSAICO_BOARD_PRODUCT_STATE_MAX_BYTES,
               "mp_store_t must fit the board product-state slot");
