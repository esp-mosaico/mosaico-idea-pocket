// SPDX-License-Identifier: Apache-2.0
#include <assert.h>
#include "../../main/apps/desk/app_plant.c"

int main(void)
{
    mp_store_t cfg, old;
    mp_store_defaults(&old);
    old.version = 2;
    old.size = 1192;
    old.plant_stage = 2;
    old.plant_xp = 80;
    assert(mp_store_import_v2(&cfg, &old, 1192));
    assert(cfg.plant_xp == 80 && cfg.plant_stage == 2 && !cfg.flower_album);
    assert(!mp_store_import_v2(&cfg, &old, 1191));
    mp_store_defaults(&cfg);
    mp_ctx_t ctx = {.store = &cfg, .now_ms = 100};
    plant_state_t plant;
    static uint16_t pixels[480 * 480];
    mp_canvas_t canvas;
    mp_canvas_init(&canvas, pixels, 480, 480);
    pl_enter(&ctx, &plant, 0);
    for (int n = 0; n < 11; ++n) {
        assert(!cfg.plant_stage && !cfg.plant_xp);
        pl_render(&ctx, &plant, &canvas);
        for (int i = 1; i <= 12; ++i) {
            ctx.now_ms += 450;
            pl_input(&ctx, &plant, &(mp_input_evt_t){.type = MP_INP_TAP, .x = 120, .y = 440});
            assert(cfg.plant_stage == (i < 2 ? 0 : i < 6 ? 1 : i < 12 ? 2 : 3));
            pl_tick(&ctx, &plant, 450);
            pl_render(&ctx, &plant, &canvas);
        }
        uint8_t flower = cfg.flower_seed;
        assert(flower && flower <= 10 && (cfg.flower_album & (1u << (flower - 1))));
        assert(__builtin_popcount(cfg.flower_album) == (n < 10 ? n + 1 : 10));
        pl_exit(&ctx, &plant);
        mp_store_sanitize(&cfg);
        pl_enter(&ctx, &plant, 0);
        assert(cfg.flower_seed == flower);
        pl_render(&ctx, &plant, &canvas);
        pl_input(&ctx, &plant, &(mp_input_evt_t){.type = MP_INP_TAP, .x = 180, .y = 370});
        assert(plant.album);
        pl_render(&ctx, &plant, &canvas);
        pl_input(&ctx, &plant, &(mp_input_evt_t){.type = MP_INP_TAP, .x = 180, .y = 435});
        assert(!plant.album && cfg.flower_seed != flower);
    }
    /* A5: on_back closes album instead of exiting to Home */
    assert(mp_app_plant.on_back != NULL);
    pl_input(&ctx, &plant, &(mp_input_evt_t){.type = MP_INP_TAP, .x = 180, .y = 370});
    assert(plant.album);
    assert(mp_app_plant.on_back(&ctx, &plant));
    assert(!plant.album);
    assert(!mp_app_plant.on_back(&ctx, &plant));

    /* B5: Draggable grow-light rail + phototropism sway + warm/full-spectrum toggle */
    pl_input(&ctx, &plant, &(mp_input_evt_t){.type = MP_INP_TAP, .x = 120, .y = 440});
    assert(cfg.plant_xp >= 10u);
    pl_input(&ctx, &plant, &(mp_input_evt_t){.type = MP_INP_DOWN, .x = 192, .y = 66});
    pl_input(&ctx, &plant, &(mp_input_evt_t){.type = MP_INP_MOVE, .x = 272, .y = 66});
    pl_input(&ctx, &plant, &(mp_input_evt_t){.type = MP_INP_UP,   .x = 272, .y = 66});
    assert(plant.lamp_x >= 265.0f && plant.grow_lamp_on);
    for (int k = 0; k < 40; ++k) {
        ctx.now_ms += 40;
        pl_tick(&ctx, &plant, 40);
    }
    assert(plant.photo_lean > 2.5f);
    pl_render(&ctx, &plant, &canvas);

    assert(!plant.lamp_purple);
    pl_input(&ctx, &plant, &(mp_input_evt_t){.type = MP_INP_DOWN, .x = 260, .y = 66});
    pl_input(&ctx, &plant, &(mp_input_evt_t){.type = MP_INP_UP,   .x = 260, .y = 66});
    pl_input(&ctx, &plant, &(mp_input_evt_t){.type = MP_INP_TAP,  .x = 260, .y = 66});
    assert(plant.lamp_purple);
    pl_render(&ctx, &plant, &canvas);

    /* B5: Long-press watering spawns condensation mist, swiping wipes glass clean */
    uint16_t xp_before_mist = cfg.plant_xp;
    pl_input(&ctx, &plant, &(mp_input_evt_t){.type = MP_INP_LONG_PRESS, .x = 120, .y = 440});
    assert(cfg.plant_xp == xp_before_mist + 12u && plant.mist_density > 0.5f);
    pl_render(&ctx, &plant, &canvas);
    for (int i = 0; i < PL_MIST_N; ++i) {
        if (plant.mist[i].alpha <= 0.04f) continue;
        ctx.now_ms += 100;
        pl_input(&ctx, &plant, &(mp_input_evt_t){
            .type = MP_INP_MOVE,
            .x = (int16_t)plant.mist[i].x,
            .y = (int16_t)plant.mist[i].y,
            .dx = 8, .dy = 0
        });
    }
    assert(plant.mist_density < 0.01f);

    /* B5: Periodic glistening leaf dewdrop spawns and grants +5 bonus XP on tap */
    plant.dew.active = false;
    plant.dew_spawn_ms = 0u;
    for (int k = 0; k < 260 && !plant.dew.active; ++k) {
        ctx.now_ms += 40;
        pl_tick(&ctx, &plant, 40);
    }
    assert(plant.dew.active);
    pl_render(&ctx, &plant, &canvas);
    uint16_t xp_before_dew = cfg.plant_xp;
    pl_input(&ctx, &plant, &(mp_input_evt_t){
        .type = MP_INP_TAP,
        .x = (int16_t)plant.dew.x,
        .y = (int16_t)plant.dew.y
    });
    assert(!plant.dew.active && cfg.plant_xp == xp_before_dew + 5u);

    pl_exit(&ctx, &plant);
    return 0;
}
