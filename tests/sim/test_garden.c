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
    pl_exit(&ctx, &plant);
    return 0;
}
