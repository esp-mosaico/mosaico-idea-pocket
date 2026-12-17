// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "mp_market_net.h"

/* A detail route stores its symbol index after the three list tabs. */
#define MP_STOCK_DETAIL_TAB 3
int mp_stock_symbol(const char *code);

/* The owner snapshots the visible selection. Never send app pointers to MCP workers. */
typedef struct {
    uint8_t mask;
    bool pending;
} mp_stock_request_t;

mp_stock_request_t mp_stock_prepare(const char *code, uint8_t visible,
                                    const mp_mkt_snapshot_t *snap, char *out, size_t cap);
mp_stock_request_t mp_markets_read(void *state, const char *code, char *out, size_t cap);

/* Synchronous I/O on the MCP worker only. The transport is replaceable for offline tests. */
typedef size_t (*mp_stock_fetch_t)(const char *url, char *buf, size_t cap);
void mp_stock_finish(mp_stock_request_t request, const char *code, mp_stock_fetch_t fetch,
                     char *out, size_t cap);
