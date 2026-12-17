// SPDX-License-Identifier: Apache-2.0
#include "mp_store.h"
#include <string.h>

typedef struct {
    mp_app_id_t id;
    uint8_t cat; /* 0..5 semantic category page */
} mp_curated_entry_t;

static const mp_curated_entry_t k_curated[] = {
#include "mp_layout.inc"
};
#define CATALOG_SIZE (sizeof(k_curated) / sizeof(k_curated[0]))

static const uint32_t app_keys[MP_EXTRA_SLOTS] = {
#include "mp_keys.inc"
};

static uint8_t *removed(mp_store_t *s, unsigned id)
{
    return id < MP_APP_COUNT ? &s->removed_from[id] : &s->extra_removed[id - MP_APP_COUNT];
}

int mp_layout_pages(const mp_store_t *s)
{
    for (int i = MP_EXTRA_SLOTS - 1; i >= 0; --i)
        if (s->extra_desktop[i] != MP_APP_NONE) return MP_DESKTOP_PAGES + 1 + i / MP_APPS_PER_PAGE;
    return MP_DESKTOP_PAGES;
}

int mp_layout_category(mp_app_id_t id)
{
    for (size_t i = 0; i < CATALOG_SIZE; ++i)
        if (k_curated[i].id == id) return k_curated[i].cat;
    return 0;
}

uint8_t mp_layout_at(const mp_store_t *s, unsigned pos)
{
    if (pos >= MP_LAYOUT_SLOTS) return MP_APP_NONE;
    if (pos < MP_APP_COUNT) return s->desktop[pos];
    return pos < MP_APP_LIMIT ? s->extra_desktop[pos - MP_APP_COUNT] : s->home_quick[pos - MP_APP_LIMIT];
}

static void put(mp_store_t *s, unsigned pos, uint8_t id)
{
    if (pos < MP_APP_COUNT) s->desktop[pos] = id;
    else if (pos < MP_APP_LIMIT) s->extra_desktop[pos - MP_APP_COUNT] = id;
    else if (pos < MP_LAYOUT_SLOTS) s->home_quick[pos - MP_APP_LIMIT] = id;
}

int mp_layout_find(const mp_store_t *s, unsigned id)
{
    if (mp_app_get(id))
        for (int i = 0; i < MP_LAYOUT_SLOTS; ++i)
            if (mp_layout_at(s, i) == id) return i;
    return -1;
}

static bool insert(mp_store_t *s, unsigned id, int page)
{
    for (int d = 0; d < MP_PAGE_CAP; ++d) {
        for (int sign = 1; sign >= -1; sign -= 2) {
            int p = page + sign * d;
            if (p < 0 || p >= MP_PAGE_CAP) continue;
            for (int i = p * 6; i < p * 6 + 6; ++i) {
                if (mp_layout_at(s, i) == MP_APP_NONE) {
                    put(s, i, id);
                    return true;
                }
            }
        }
    }
    return false;
}

void mp_layout_repair(mp_store_t *s)
{
    bool seen[MP_APP_LIMIT] = {false};
    for (unsigned i = 0; i < MP_EXTRA_SLOTS; ++i) {
        if (s->app_keys[i] == app_keys[i]) continue;
        unsigned id = MP_APP_COUNT + i;
        s->app_keys[i] = app_keys[i];
        *removed(s, id) = MP_APP_NONE;
        s->notify_mode[id] = 0;
        memset(s->app_data[id], 0, MP_APP_DATA_BYTES);
        for (int j = 0; j < MP_REMINDER_SLOTS; ++j)
            if (s->reminders[j].app == id) s->reminders[j].epoch = 0;
        for (int j = 0; j < MP_LAYOUT_SLOTS; ++j)
            if (mp_layout_at(s, j) == id) put(s, j, MP_APP_NONE);
    }
    for (int i = 0; i < MP_LAYOUT_SLOTS; ++i) {
        unsigned pos = (i + MP_APP_LIMIT) % MP_LAYOUT_SLOTS;
        unsigned id = mp_layout_at(s, pos);
        if (!mp_app_get(id) || seen[id] || mp_layout_hidden(s, id)) put(s, pos, MP_APP_NONE);
        else seen[id] = true;
    }
    for (size_t i = 0; i < CATALOG_SIZE; ++i) {
        unsigned id = k_curated[i].id;
        if (!seen[id] && !mp_layout_hidden(s, id)) insert(s, id, k_curated[i].cat);
    }
}

void mp_layout_init(mp_store_t *s)
{
    memset(s->extra_desktop, MP_APP_NONE, sizeof(s->extra_desktop));
    memset(s->extra_removed, MP_APP_NONE, sizeof(s->extra_removed));
    memset(s->desktop, MP_APP_NONE, sizeof(s->desktop));
    memset(s->removed_from, MP_APP_NONE, sizeof(s->removed_from));
    mp_layout_repair(s);
}

bool mp_layout_move(mp_store_t *s, unsigned from, unsigned to)
{
    if (from == to || to >= MP_LAYOUT_SLOTS || mp_layout_at(s, from) == MP_APP_NONE) return false;
    uint8_t dst = mp_layout_at(s, to);
    put(s, to, mp_layout_at(s, from));
    put(s, from, dst);
    return true;
}

bool mp_layout_remove(mp_store_t *s, unsigned id)
{
    int pos = mp_layout_find(s, id);
    if (pos < 0) return false;
    *removed(s, id) = pos;
    put(s, pos, MP_APP_NONE);
    return true;
}

bool mp_layout_restore(mp_store_t *s, unsigned id)
{
    if (!mp_layout_hidden(s, id)) return false;
    unsigned pos = *removed(s, id);
    if (mp_layout_at(s, pos) == MP_APP_NONE) put(s, pos, id);
    else if (!insert(s, id, pos < MP_APP_LIMIT ? (int)pos / 6 : mp_layout_category(id))) return false;
    *removed(s, id) = MP_APP_NONE;
    return true;
}

uint8_t mp_layout_nth(const mp_store_t *s, unsigned n, bool removed)
{
    for (unsigned i = 0; i < (removed ? CATALOG_SIZE : MP_LAYOUT_SLOTS); ++i) {
        unsigned id = removed ? k_curated[i].id : mp_layout_at(s, (i + MP_APP_LIMIT) % MP_LAYOUT_SLOTS);
        if (mp_app_get(id) && mp_layout_hidden(s, id) == removed && n-- == 0) return id;
    }
    return MP_APP_NONE;
}

unsigned mp_layout_count(const mp_store_t *s, bool removed)
{
    unsigned n = 0;
    for (size_t i = 0; i < CATALOG_SIZE; ++i) n += mp_layout_hidden(s, k_curated[i].id) == removed;
    return n;
}
