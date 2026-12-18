// SPDX-License-Identifier: Apache-2.0
#include "app_private.h"

#include <stdio.h>
#include <string.h>

static uint32_t next_rng(uint32_t *s)
{
    uint32_t x = *s ? *s : 0x5A3C961Fu;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *s = x;
    return x;
}

void uc_game_reset(uc_game_t *g, uint32_t seed)
{
    if (!g) return;
    memset(g, 0, sizeof(*g));
    g->phase = UC_PH_SETUP;
    g->last_elim = -1;
    g->rng = seed ? seed : 0x2468ACE1u;
    g->room_code = (uint16_t)(1000u + (next_rng(&g->rng) % 9000u));
    g->rev = 1u;
    for (unsigned i = 0u; i < UC_MAX_PLAYERS; ++i) g->p[i].vote_target = -1;
}

int uc_game_add_player(uc_game_t *g, const char *nick, const uint8_t mac[6], bool is_local)
{
    if (!g || g->phase != UC_PH_SETUP || !nick || !nick[0]) return -1;
    if (mac) {
        for (uint8_t i = 0u; i < g->count; ++i) {
            if (memcmp(g->p[i].mac, mac, 6) == 0) {
                snprintf(g->p[i].nick, sizeof(g->p[i].nick), "%s", nick);
                g->rev++;
                return (int)i;
            }
        }
    }
    if (g->count >= UC_MAX_PLAYERS) return -1;
    uint8_t idx = g->count++;
    uc_player_t *pl = &g->p[idx];
    memset(pl, 0, sizeof(*pl));
    snprintf(pl->nick, sizeof(pl->nick), "%s", nick);
    if (mac) memcpy(pl->mac, mac, 6);
    pl->alive = true;
    pl->vote_target = -1;
    pl->joined = true;
    pl->is_local = is_local;
    static const char hex[] = "0123456789abcdef";
    for (int k = 0; k < 16; ++k) pl->token[k] = hex[next_rng(&g->rng) & 15u];
    pl->token[16] = '\0';
    g->rev++;
    return (int)idx;
}

static uint16_t pick_word(uc_game_t *g, uint8_t cat)
{
    unsigned total = uc_words_count();
    if (cat == 0u || cat >= UC_CAT_COUNT) return (uint16_t)(next_rng(&g->rng) % total);
    uint16_t matches[96];
    unsigned m = 0u;
    for (unsigned i = 0u; i < total && m < 96u; ++i) {
        if (uc_words_get(i)->cat == cat) matches[m++] = (uint16_t)i;
    }
    return m ? matches[next_rng(&g->rng) % m] : (uint16_t)(next_rng(&g->rng) % total);
}

bool uc_game_start(uc_game_t *g, uint8_t spy_count, bool blank_on, uint8_t cat, uint8_t speak_sec)
{
    if (!g || g->count < UC_MIN_PLAYERS || g->count > UC_MAX_PLAYERS) return false;
    uint8_t max_spy = (uint8_t)((g->count - 1u) / 2u);
    if (spy_count < 1u) spy_count = 1u;
    if (spy_count > max_spy) spy_count = max_spy;
    if (blank_on && (uint8_t)(spy_count + 1u) >= g->count) blank_on = false;

    uint8_t order[UC_MAX_PLAYERS];
    for (uint8_t i = 0u; i < g->count; ++i) {
        order[i] = i;
        g->p[i].role = UC_ROLE_CIV;
        g->p[i].alive = true;
        g->p[i].vote_target = -1;
    }
    for (uint8_t i = g->count - 1u; i > 0u; --i) {
        uint8_t j = (uint8_t)(next_rng(&g->rng) % (i + 1u));
        uint8_t tmp = order[i]; order[i] = order[j]; order[j] = tmp;
    }
    for (uint8_t i = 0u; i < spy_count; ++i) g->p[order[i]].role = UC_ROLE_SPY;
    if (blank_on) g->p[order[spy_count]].role = UC_ROLE_BLANK;

    g->spy_count = spy_count;
    g->blank_on = blank_on;
    g->word_idx = pick_word(g, cat);
    g->round = 1u;
    g->tie_mask = 0u;
    g->tie_rounds = 0u;
    g->last_elim = -1;
    g->winner = UC_WIN_NONE;
    g->speaker = (uint8_t)(next_rng(&g->rng) % g->count);
    g->speak_left_s = speak_sec ? speak_sec : 45u;
    g->phase = UC_PH_REVEAL;
    g->rev++;
    return true;
}

static uint8_t first_alive_from(const uc_game_t *g, uint8_t start)
{
    for (uint8_t i = 0u; i < g->count; ++i) {
        uint8_t idx = (uint8_t)((start + i) % g->count);
        if (g->p[idx].alive) return idx;
    }
    return 0u;
}

void uc_game_begin_speak(uc_game_t *g, uint8_t speak_sec)
{
    if (!g || g->count == 0u) return;
    g->speaker = first_alive_from(g, g->speaker);
    g->speak_left_s = speak_sec ? speak_sec : 45u;
    g->phase = UC_PH_SPEAK;
    g->rev++;
}

void uc_game_next_speaker(uc_game_t *g, uint8_t speak_sec)
{
    if (!g || g->count == 0u) return;
    g->speaker = first_alive_from(g, (uint8_t)((g->speaker + 1u) % g->count));
    g->speak_left_s = speak_sec ? speak_sec : 45u;
    g->rev++;
}

void uc_game_begin_vote(uc_game_t *g)
{
    if (!g) return;
    for (uint8_t i = 0u; i < g->count; ++i) g->p[i].vote_target = -1;
    g->phase = (g->tie_mask != 0u) ? UC_PH_TIEBREAK : UC_PH_VOTE;
    g->rev++;
}

bool uc_game_cast_vote(uc_game_t *g, uint8_t voter, uint8_t target)
{
    if (!g || (g->phase != UC_PH_VOTE && g->phase != UC_PH_TIEBREAK)) return false;
    if (voter >= g->count || target >= g->count || voter == target) return false;
    if (!g->p[voter].alive || !g->p[target].alive) return false;
    if (g->phase == UC_PH_TIEBREAK && ((g->tie_mask & (1u << target)) == 0u)) return false;
    if (g->p[voter].vote_target >= 0) return false;
    g->p[voter].vote_target = (int8_t)target;
    g->rev++;
    return true;
}

bool uc_game_all_voted(const uc_game_t *g)
{
    if (!g) return false;
    for (uint8_t i = 0u; i < g->count; ++i) {
        if (g->p[i].alive && g->p[i].vote_target < 0) return false;
    }
    return true;
}

uint8_t uc_game_check_winner(const uc_game_t *g)
{
    if (!g) return UC_WIN_NONE;
    uint8_t civ = 0u, spy = 0u, blank = 0u;
    for (uint8_t i = 0u; i < g->count; ++i) {
        if (!g->p[i].alive) continue;
        if (g->p[i].role == UC_ROLE_CIV) civ++;
        else if (g->p[i].role == UC_ROLE_SPY) spy++;
        else blank++;
    }
    if (spy == 0u && blank == 0u) return UC_WIN_CIV;
    if (blank > 0u && (civ + spy + blank) <= 2u && spy == 0u) return UC_WIN_BLANK;
    if (spy >= (uint8_t)(civ + blank)) return UC_WIN_SPY;
    if (spy == 0u && blank >= civ) return UC_WIN_BLANK;
    return UC_WIN_NONE;
}

bool uc_game_tally(uc_game_t *g, uint8_t speak_sec)
{
    if (!g || g->count == 0u) return false;
    uint8_t votes[UC_MAX_PLAYERS] = {0};
    uint8_t best = 0u;
    for (uint8_t i = 0u; i < g->count; ++i) {
        int8_t t = g->p[i].vote_target;
        if (g->p[i].alive && t >= 0 && t < (int8_t)g->count && g->p[t].alive) {
            votes[t]++;
            if (votes[t] > best) best = votes[t];
        }
    }
    if (best == 0u) return false;
    uint8_t mask = 0u, tied = 0u;
    int8_t pick = -1;
    for (uint8_t i = 0u; i < g->count; ++i) {
        if (votes[i] == best) {
            mask |= (uint8_t)(1u << i);
            tied++;
            pick = (int8_t)i;
        }
    }
    if (tied > 1u && g->tie_rounds == 0u) {
        g->tie_mask = mask;
        g->tie_rounds = 1u;
        uc_game_begin_vote(g);
        return false;
    }
    if (tied > 1u) {
        /* Second consecutive tie: break deterministically via room RNG. */
        uint8_t cands[UC_MAX_PLAYERS];
        uint8_t cn = 0u;
        for (uint8_t i = 0u; i < g->count; ++i) {
            if (mask & (1u << i)) cands[cn++] = i;
        }
        pick = (int8_t)cands[next_rng(&g->rng) % cn];
    }
    g->p[pick].alive = false;
    g->last_elim = pick;
    g->tie_mask = 0u;
    g->tie_rounds = 0u;
    g->winner = uc_game_check_winner(g);
    if (g->winner != UC_WIN_NONE) {
        g->phase = UC_PH_RESULT;
    } else {
        g->round++;
        uc_game_begin_speak(g, speak_sec);
    }
    g->rev++;
    return true;
}

uint16_t uc_game_alive_mask(const uc_game_t *g)
{
    uint16_t m = 0u;
    if (!g) return 0u;
    for (uint8_t i = 0u; i < g->count; ++i) if (g->p[i].alive) m |= (uint16_t)(1u << i);
    return m;
}

uint16_t uc_game_voted_mask(const uc_game_t *g)
{
    uint16_t m = 0u;
    if (!g) return 0u;
    for (uint8_t i = 0u; i < g->count; ++i) if (g->p[i].alive && g->p[i].vote_target >= 0) m |= (uint16_t)(1u << i);
    return m;
}
