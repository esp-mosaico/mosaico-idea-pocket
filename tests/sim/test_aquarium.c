// SPDX-License-Identifier: Apache-2.0
/* Inspect physics in a separate host target without exporting firmware internals. */
#include <assert.h>
#include "../../main/apps/desk/app_aquarium.c"
#include "../../main/apps/tools/mp_flick.h"

static float school_x(const aq_state_t *tank)
{
    float x = 0;
    for (int i = 0; i < 5; ++i)
        x += tank->heroes[i].x;
    return x / 5;
}

static float sweep(mp_ctx_t *ctx, aq_state_t *tank, int dir)
{
    for (int i = 0; i < 34; ++i) {
        ctx->now_ms += 32;
        mp_input_evt_t move = {.type = MP_INP_MOVE,
                               .x = 240 + (i - 17) * 9 * dir,
                               .y = 230,
                               .dx = 9 * dir,
                               .now_ms = ctx->now_ms};
        aq_input(ctx, tank, &move);
        aq_tick(ctx, tank, 32);
    }
    for (int i = 0; i < 18; ++i)
        aq_tick(ctx, tank, 32);
    return school_x(tank);
}

int main(void)
{
    mp_sensors_t sensors = {.imu_valid = true, .az_g = 1.0f};
    mp_ctx_t ctx = {.sensors = &sensors, .now_ms = 1000};
    aq_state_t tank;
    mp_store_t cfg;
    mp_store_defaults(&cfg);
    ctx.store = &cfg;
    aq_enter(&ctx, &tank, 0);
    assert(tank.population == 2 && tank.heroes[0].scale < .5f);
    aq_drop_food(&ctx, &tank, 240, 50, 5);
    assert(tank.eaten == 0);
    for (int n = 0; n < 500; ++n)
        aq_tick(&ctx, &tank, 33);
    assert(tank.eaten > 0);
    while (tank.eaten < 96) {
        int prev = tank.eaten;
        tank.pellets[0].active = true;
        aq_eat_pellet(&ctx, &tank, 0, prev % tank.population);
        aq_eat_pellet(&ctx, &tank, 0, 0);
        assert(tank.eaten == prev + 1);
        aq_tick(&ctx, &tank, 33);
        assert(tank.population == aq_population(tank.eaten));
    }
    assert(tank.population == 10);
    aq_exit(&ctx, &tank);
    aq_enter(&ctx, &tank, 0);
    assert(tank.population == 10 && tank.heroes[0].scale > 1);
    aq_exit(&ctx, &tank);
    aq_enter(&ctx, &tank, 0);
    float start = school_x(&tank);
    float right = sweep(&ctx, &tank, 1);
    float left = sweep(&ctx, &tank, -1);
    printf("Mean fish x: %.1f -> %.1f -> %.1f\n", start, right, left);
    assert(right > start + 30 && left < start - 30);
    assert(tank.follow_s > 0 && tank.flee_s == 0);
    /* A4: Non-reef styles (e.g. AQ_KOI, AQ_DEEP) never inflate heroes[4] as a pufferfish,
     * and tapping heroes[4] triggers dart/ripple (+ angler sparks in AQ_DEEP) without eating feeding taps. */
    assert(tank.style == AQ_KOI);
    sensors.az_g = 1.6f;
    aq_tick(&ctx, &tank, 32);
    assert(tank.follow_s == 0 && tank.flee_s > 0 && tank.heroes[4].puff_ms == 0);
    sensors.az_g = 1;
    for (int i = 0; i < 70; ++i)
        aq_tick(&ctx, &tank, 32);
    assert(!tank.flee_s && !tank.burst_cd_ms && !tank.heroes[4].puff_ms);

    /* Tap heroes[4] in AQ_KOI -> darts + drops food pellets, zero puffer inflation */
    memset(tank.pellets, 0, sizeof(tank.pellets));
    tank.heroes[4].dart_t = 0.0f;
    aq_input(&ctx, &tank, &(mp_input_evt_t){
        .type = MP_INP_TAP,
        .x = (int16_t)tank.heroes[4].x,
        .y = (int16_t)tank.heroes[4].y,
        .now_ms = ctx.now_ms + 50
    });
    assert(tank.heroes[4].puff_ms == 0 && tank.heroes[4].dart_t > 0.0f);
    int koi_pellets = 0;
    for (int i = 0; i < AQ_PELLET_MAX; ++i) if (tank.pellets[i].active) ++koi_pellets;
    assert(koi_pellets >= 3);

    /* Tap heroes[4] in AQ_DEEP -> angler lantern sparks + dart + drops food, zero puffer inflation */
    aq_select_style(&ctx, &tank, AQ_DEEP);
    memset(tank.pellets, 0, sizeof(tank.pellets));
    memset(tank.sparks, 0, sizeof(tank.sparks));
    tank.heroes[4].dart_t = 0.0f;
    aq_input(&ctx, &tank, &(mp_input_evt_t){
        .type = MP_INP_TAP,
        .x = (int16_t)tank.heroes[4].x,
        .y = (int16_t)tank.heroes[4].y,
        .now_ms = ctx.now_ms + 100
    });
    assert(tank.heroes[4].puff_ms == 0 && tank.heroes[4].dart_t > 0.0f);
    int deep_sparks = 0, deep_pellets = 0;
    for (int i = 0; i < AQ_SPARK_MAX; ++i) if (tank.sparks[i].active) ++deep_sparks;
    for (int i = 0; i < AQ_PELLET_MAX; ++i) if (tank.pellets[i].active) ++deep_pellets;
    assert(deep_sparks >= 8 && deep_pellets >= 3);

    /* Switch to AQ_REEF -> tapping heroes[4] inflates puffer and shockwave inflates puffer */
    aq_select_style(&ctx, &tank, AQ_REEF);
    memset(tank.pellets, 0, sizeof(tank.pellets));
    aq_input(&ctx, &tank, &(mp_input_evt_t){
        .type = MP_INP_TAP,
        .x = (int16_t)tank.heroes[4].x,
        .y = (int16_t)tank.heroes[4].y,
        .now_ms = ctx.now_ms + 150
    });
    assert(tank.heroes[4].puff_ms > 0);
    int reef_pellets = 0;
    for (int i = 0; i < AQ_PELLET_MAX; ++i) if (tank.pellets[i].active) ++reef_pellets;
    assert(reef_pellets == 0);
    for (int i = 0; i < 110; ++i)
        aq_tick(&ctx, &tank, 32);
    assert(tank.heroes[4].puff_ms == 0);
    sensors.az_g = 1.6f;
    aq_tick(&ctx, &tank, 32);
    assert(tank.follow_s == 0 && tank.flee_s > 0 && tank.heroes[4].puff_ms > 0);
    sensors.az_g = 1;
    for (int i = 0; i < 70; ++i)
        aq_tick(&ctx, &tank, 32);
    assert(!tank.flee_s && !tank.burst_cd_ms && !tank.heroes[4].puff_ms);
    aq_select_style(&ctx, &tank, AQ_KOI);
    aq_input(&ctx, &tank, &(mp_input_evt_t){.type = MP_INP_IMU_SHAKE});
    assert(tank.flee_s > 0 && tank.burst_cd_ms);
    aq_exit(&ctx, &tank);

    /* Exercise live switches without resetting the simulation or allocating a new cache. */
    uint16_t *pixels = calloc(480u * 480u, sizeof(*pixels));
    mp_canvas_t canvas;
    assert(pixels);
    mp_canvas_init(&canvas, pixels, 480, 480);
    aq_enter(&ctx, &tank, 0);
    uint16_t *cache = NULL;
    uint32_t hashes[AQ_STYLES] = {0};
    for (int i = 0; i < AQ_STYLES; ++i) {
        if (i) {
            aq_input(&ctx, &tank, &(mp_input_evt_t){.type = MP_INP_TAP, .x = 250, .y = 437});
            assert(tank.controls_ms && tank.tab == 0);
        }
        aq_input(&ctx, &tank, &(mp_input_evt_t){.type = MP_INP_TAP, .x = 60 + 60 * i, .y = 390});
        assert(tank.style == i);
        uint32_t variants_seen[3] = {0};
        for (int v = 0; v < 3; ++v) {
            unsigned prev = tank.variant;
            aq_input(&ctx, &tank, &(mp_input_evt_t){.type = MP_INP_TAP, .x = 60 + 60 * i, .y = 390});
            assert(tank.variant == (prev + 1) % 3);
            tank.controls_ms = 0;
            aq_render(&ctx, &tank, &canvas);
            for (unsigned k = 0; k < 480u * 480u; k += 3)
                variants_seen[v] = variants_seen[v] * 33u + pixels[k];
            for (int j = 0; j < v; ++j)
                assert(variants_seen[v] != variants_seen[j]);
            tank.controls_ms = 2200;
        }
        for (int n = 0; n < 72; ++n) {
            ctx.now_ms += 33;
            aq_tick(&ctx, &tank, 33);
            if (!(n % 12)) aq_render(&ctx, &tank, &canvas);
        }
        assert(!tank.controls_ms);
        memset(pixels, 0, 480u * 480u * sizeof(*pixels));
        aq_render(&ctx, &tank, &canvas);
        assert(tank.bg_cache && (!cache || tank.bg_cache == cache));
        cache = tank.bg_cache;
        assert(pixels[240] && pixels[479 * 480 + 240]);
        for (unsigned p = 0; p < 480u * 480u; p += 11)
            hashes[i] = hashes[i] * 33u + pixels[p];
        for (int j = 0; j < i; ++j)
            assert(hashes[j] != hashes[i]);
    }
    assert(aq_mcp_cmd(&ctx, &tank, "style", 0, "deep", NULL, 0));
    assert(tank.style == AQ_DEEP);
    assert(!aq_mcp_cmd(&ctx, &tank, "style", 0, "unknown", NULL, 0));
    aq_exit(&ctx, &tank);
    assert(!tank.bg_cache);
    aq_enter(&ctx, &tank, 0);
    assert(tank.style == AQ_DEEP);
    tank.bg_cache_failed = true;
    aq_render(&ctx, &tank, &canvas);
    assert(!tank.bg_cache);
    aq_exit(&ctx, &tank);
    free(pixels);

    mp_flick_t flick;
    int16_t pos = 10;
    mp_flick_begin(&flick, 100);
    mp_flick_move(&flick, &pos, 60, 120, 125);
    mp_flick_release(&flick, 135);
    mp_flick_tick(&flick, &pos, 16);
    assert(pos > 60 && pos < 120);
    for (int i = 0; i < 100; ++i)
        mp_flick_tick(&flick, &pos, 16);
    assert(!flick.running && pos == 120);
    mp_flick_begin(&flick, 900);
    mp_flick_move(&flick, &pos, 40, 120, 930);
    mp_flick_release(&flick, 1100);
    assert(!flick.running);
    return 0;
}
