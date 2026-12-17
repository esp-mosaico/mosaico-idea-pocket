// SPDX-License-Identifier: Apache-2.0
/**
 * Generated application registry and ZH/EN fuzzy alias resolver (used by desktop, quick
 * switcher, and AI XiaoZhi MCP pocket.open_app).
 */
#include "mp_app.h"
#include "mp_apps_decl.h"

#include <ctype.h>
#include <string.h>

static const mp_app_desc_t *const k_apps[MP_APP_LIMIT] = {
#include "mp_catalog.inc"
};

static const struct { mp_app_id_t id; const mp_service_t *ops; } services[] = {
#include "mp_services.inc"
};

#define SERVICE_COUNT (sizeof(services) / sizeof(services[0]))

void mp_services_start(mp_ctx_t *ctx)
{
    for (size_t i = 0; i < SERVICE_COUNT; ++i)
        if (services[i].ops->start) services[i].ops->start(ctx);
}

void mp_services_tick(mp_ctx_t *ctx, mp_app_id_t visible)
{
    for (size_t i = 0; i < SERVICE_COUNT; ++i)
        if (services[i].ops->tick) services[i].ops->tick(ctx, visible == services[i].id);
}

void mp_services_stop(mp_ctx_t *ctx)
{
    for (size_t i = SERVICE_COUNT; i-- > 0;)
        if (services[i].ops->stop) services[i].ops->stop(ctx);
}

const mp_app_desc_t *mp_app_get(mp_app_id_t id)
{
    if ((int)id < 0 || id >= MP_APP_LIMIT) return NULL;
    return k_apps[id];
}

const mp_app_desc_t *mp_app_at(int page, int slot)
{
    if (page < 0 || page >= MP_PAGE_CAP || slot < 0 || slot >= MP_APPS_PER_PAGE) return NULL;
    int idx = page * MP_APPS_PER_PAGE + slot;
    if (idx < 0 || idx >= MP_APP_LIMIT) return NULL;
    return k_apps[idx];
}

typedef struct {
    const char *needle;
    mp_app_id_t app;
    uint8_t tab;
} mp_alias_t;

/* Ordered from most specific (sub-tabs) to general app synonyms. */
static const mp_alias_t k_aliases[] = {
#include "mp_aliases.inc"
};

static void to_lower_copy(const char *src, char *dst, size_t cap)
{
    if (!dst || cap == 0) return;
    size_t i = 0;
    if (src) {
        while (src[i] && i + 1 < cap) {
            unsigned char ch = (unsigned char)src[i];
            dst[i] = (ch < 128) ? (char)tolower(ch) : (char)ch;
            i++;
        }
    }
    dst[i] = '\0';
}

static bool alias_matches(const char *hay_low, const char *hay_orig, const char *needle)
{
    if (!needle || !needle[0]) return false;
    size_t nlen = strlen(needle);
    bool ascii_short = (nlen <= 3u);
    if (ascii_short) {
        for (size_t i = 0; i < nlen; ++i) {
            if ((unsigned char)needle[i] >= 128u) { ascii_short = false; break; }
        }
    }
    if (!ascii_short) {
        return strstr(hay_low, needle) != NULL || strstr(hay_orig, needle) != NULL;
    }
    /* Short ASCII aliases ("ai", "ir", "db", "sit", etc.) require word boundaries
     * so "ai" never shadows "rain"/"train". */
    const char *p = hay_low;
    while ((p = strstr(p, needle)) != NULL) {
        bool left_ok = (p == hay_low) || !isalnum((unsigned char)p[-1]);
        bool right_ok = (p[nlen] == '\0') || !isalnum((unsigned char)p[nlen]);
        if (left_ok && right_ok) return true;
        p += 1;
    }
    return false;
}

bool mp_app_resolve_alias(const char *query, mp_app_id_t *out_app, uint8_t *out_tab)
{
    if (!query || !query[0]) return false;
    char low[64];
    to_lower_copy(query, low, sizeof(low));

    /* 1. Exact slug / English / Chinese match */
    for (int i = 0; i < MP_APP_LIMIT; i++) {
        const mp_app_desc_t *d = k_apps[i];
        if (!d) continue;
        char en_low[32];
        to_lower_copy(d->name_en, en_low, sizeof(en_low));
        if (strcmp(low, d->slug) == 0 || strcmp(low, en_low) == 0 ||
            strcmp(query, d->name_zh) == 0) {
            if (out_app) *out_app = d->id;
            if (out_tab) *out_tab = 0;
            return true;
        }
    }

    /* 2. Curated ZH/EN synonym & sub-tab match (prefer longest needle) */
    const size_t n = sizeof(k_aliases) / sizeof(k_aliases[0]);
    size_t best_len = 0u;
    size_t best_idx = 0u;
    for (size_t i = 0; i < n; i++) {
        size_t nlen = strlen(k_aliases[i].needle);
        if (nlen > best_len && alias_matches(low, query, k_aliases[i].needle)) {
            best_len = nlen;
            best_idx = i;
        }
    }
    if (best_len > 0u) {
        if (out_app) *out_app = k_aliases[best_idx].app;
        if (out_tab) *out_tab = k_aliases[best_idx].tab;
        return true;
    }

    /* 3. Partial slug/name fallback */
    for (int i = 0; i < MP_APP_LIMIT; i++) {
        const mp_app_desc_t *d = k_apps[i];
        if (!d) continue;
        char en_low[32];
        to_lower_copy(d->name_en, en_low, sizeof(en_low));
        if (strstr(low, d->slug) != NULL || strstr(low, en_low) != NULL ||
            strstr(query, d->name_zh) != NULL) {
            if (out_app) *out_app = d->id;
            if (out_tab) *out_tab = 0;
            return true;
        }
    }
    return false;
}
