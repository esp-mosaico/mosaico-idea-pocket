// SPDX-License-Identifier: Apache-2.0
#pragma once

/* Narrow, broad and pointed profiles, measured along the midrib. */
enum { PL_RAY, PL_SILK, PL_TEPAL };

static void pl_petal(mp_canvas_t *fb, float x, float y, float angle, float length,
                     float width, int shape, uint32_t throat, uint32_t tip)
{
    static const float profile[][6] = {
        {0.27f, 0.60f, 0.84f, 1.00f, 0.84f, 0},
        {0.38f, 0.80f, 1.00f, 0.94f, 0.65f, 0},
        {0.40f, 0.86f, 1.00f, 0.77f, 0.38f, 0},
    };
    static const float step[] = {0.16f, 0.36f, 0.58f, 0.78f, 0.93f, 1.0f};
    float u = mp_cosf(angle), v = mp_sinf(angle);
    float lx = x, ly = y, rx = x, ry = y;
    for (int i = 0; i < 6; ++i) {
        float w = profile[shape][i] * width;
        float cx = x + u * (length * step[i]), cy = y + v * (length * step[i]);
        float ax = cx - v*w, ay = cy + u*w, bx = cx + v*w, by = cy - u*w;
        uint16_t col = mp_lerp_rgb(throat, tip, (uint8_t)(step[i] * 255));
        if (i) mp_gfx_fill_tri(fb, lx, ly, rx, ry, ax, ay, col, 255);
        if (i < 5) mp_gfx_fill_tri(fb, ax, ay, rx, ry, bx, by, col, 255);
        lx = ax; ly = ay; rx = bx; ry = by;
    }
    if (width > 2.2f) {
        mp_gfx_line(fb, x, y, x + u*length*0.81f, y + v*length*0.81f,
                    1.0f, mp_rgb565(tip), 115);
    }
}

static void pl_whorl(mp_canvas_t *fb, float x, float y, float r, float phase,
                     int count, float width, int shape, uint32_t base, uint32_t edge)
{
    for (int i = 0; i < count; ++i) {
        float a = phase + i * (PL_TWO_PI_F / count);
        pl_petal(fb, x, y, a, r * (0.97f + 0.03f * mp_cosf(i*2.4f)),
                 width*r, shape, base, edge);
    }
}

static void pl_flower(mp_canvas_t *fb, float x, float y, float radius, float t, int kind)
{
    if (radius < 1.0f) return;
    float r = radius, a = 0.055f * mp_sinf(t*1.3f);
    uint16_t honey = mp_rgb565(0xffc441);
    switch (kind) {
    case 0: /* Daisy */
    case 1: { /* Sunflower */
        bool sun = kind == 1;
        int n = sun ? 13 : 9;
        pl_whorl(fb,x,y,r,a,n,0.147f,sun ? PL_TEPAL : PL_RAY,
                 sun ? 0xc84509 : 0x6169a1, sun ? 0xffb013 : 0xdce7ff);
        pl_whorl(fb,x,y,r*0.93f,a+PL_PI_F/n,n,0.16f,sun ? PL_TEPAL : PL_RAY,
                 sun ? 0xdf6404 : 0xc2a1ad, sun ? 0xffef51 : 0xfffef5);
        float core = r * (sun ? 0.43f : 0.29f);
        mp_gfx_fill_circle(fb,x,y,core,mp_rgb565(sun ? 0x8a4117 : 0xe9810a),255);
        mp_gfx_fill_circle(fb,x,y-core*0.08f,core*0.83f,sun ? mp_rgb565(0x422013) : honey,255);
        int seeds = sun ? 30 : 12;
        for (int i = 1; i <= seeds; ++i) {
            float d = core*0.89f*mp_sqrtf((float)i/seeds);
            float p = i*2.39996f;
            mp_gfx_fill_circle(fb,x+d*mp_cosf(p),y+d*mp_sinf(p),core*0.115f,
                               sun ? honey : mp_rgb565(0xfff99a),i%2 ? 200 : 126);
        }
        return;
    }
    case 2: /* Rose: concentric curled lips wind inward. */
        pl_whorl(fb,x,y,r,a,6,0.45f,PL_SILK,0x6f0027,0xff5579);
        for (int i = 0; i < 11; ++i) {
            float p = a + i*2.4f;
            float s = r*(0.97f - i*0.078f);
            float cx = x + mp_cosf(p)*s*0.34f, cy = y + mp_sinf(p)*s*0.34f;
            mp_gfx_fill_circle(fb,cx,cy,s*0.53f,mp_rgb565(0xff8091),255);
            mp_gfx_fill_circle(fb,cx,cy,s*0.48f,mp_rgb565(0xe01646),255);
            mp_gfx_fill_circle(fb,x+(cx-x)*0.75f,y+(cy-y)*0.75f,s*0.36f,mp_rgb565(0x9f0038),255);
        }
        return;
    case 3: /* Tulip */
    case 8: { /* Magnolia */
        bool tulip = kind == 3;
        float up = a - PL_PI_F*0.5f;
        float base = y + r*0.68f;
        if (!tulip) {
            for (int side = -1; side <= 1; side += 2)
                pl_petal(fb,x,base,up+side*1.11f,r,0.23f*r,PL_SILK,0xac3179,0xffd4ec);
        }
        pl_petal(fb,x,base,up,1.65f*r,0.42f*r,PL_TEPAL,
                 tulip ? 0x891544 : 0xba4782,tulip ? 0xff6958 : 0xfff7fe);
        for (int side = -1; side <= 1; side += 2) {
            pl_petal(fb,x,base,up+side*(tulip ? 0.37f : 0.65f),1.45f*r,
                     r*(tulip ? 0.36f : 0.31f),PL_TEPAL,
                     tulip ? 0xb91437 : 0x98265c,tulip ? 0xffab46 : 0xfff0f9);
        }
        pl_petal(fb,x,base,up-0.11f,1.22f*r,0.42f*r,PL_TEPAL,
                 tulip ? 0xe52637 : 0xcf4980,tulip ? 0xffdf76 : 0xfffdf8);
        return;
    }
    case 4: /* Stargazer lily */
        pl_whorl(fb,x,y,r,a+0.5f,3,0.275f,PL_TEPAL,0xdf3960,0xffd7db);
        pl_whorl(fb,x,y,r,a-0.55f,3,0.315f,PL_TEPAL,0xee194f,0xffffee);
        for (int i = 0; i < 6; ++i) {
            float p = i*PL_PI_F/3 + a + 0.5f;
            float u = mp_cosf(p), v = mp_sinf(p);
            for (int j = -1; j <= 1; ++j) {
                float d = j ? 0.45f : 0.58f;
                mp_gfx_fill_circle(fb,x+r*(u*d-v*j*0.11f),y+r*(v*d+u*j*0.11f),
                                   r*0.027f,mp_rgb565(0x9c1244),210);
            }
            float sx = x+u*r*0.32f, sy = y+v*r*0.32f;
            mp_gfx_line(fb,x,y,sx,sy,1.2f,mp_rgb565(0xffffc8),255);
            mp_gfx_fill_circle(fb,sx,sy,0.06f*r,mp_rgb565(0x9a4514),255);
        }
        break;
    case 5: /* Hydrangea: small four-sepal florets on a dome. */
        mp_gfx_fill_circle(fb,x,y,0.84f*r,mp_rgb565(0x4335a4),255);
        for (int i = 18; i >= 0; --i) {
            float d = i > 6 ? 0.76f : (i ? 0.39f : 0);
            float p = a + (i > 6 ? 0.26f + i*PL_PI_F/6 : i*PL_PI_F/3);
            float cx = x + r*d*mp_cosf(p), cy = y + r*d*mp_sinf(p);
            for (int j = 0; j < 4; ++j) {
                float q = p*1.6f+j*PL_PI_F*0.5f;
                float dx = cx + mp_cosf(q)*r*0.12f, dy = cy + mp_sinf(q)*r*0.12f;
                mp_gfx_fill_circle(fb,dx,dy,r*0.113f,
                                   mp_lerp_rgb(i%2 ? 0x575af9 : 0x974cec,0xc2f9ff,
                                               (uint8_t)(120 - 92*mp_sinf(p))),255);
            }
            mp_gfx_fill_circle(fb,cx,cy,r*0.047f,mp_rgb565(0xfffbdc),255);
        }
        return;
    case 6: /* Himalayan blue poppy */
        pl_whorl(fb,x,y,r,a,4,0.53f,PL_SILK,0x25278e,0x4595ff);
        pl_whorl(fb,x,y,r*0.92f,a+0.74f,4,0.50f,PL_SILK,0x0f339d,0x70edff);
        mp_gfx_fill_circle(fb,x,y,r*0.26f,mp_rgb565(0x14255f),255);
        for (int i = 0; i < 12; ++i) {
            float p = a + i*PL_PI_F/6;
            mp_gfx_fill_circle(fb,x+r*0.24f*mp_cosf(p),y+r*0.24f*mp_sinf(p),r*0.055f,honey,255);
        }
        break;
    case 7: /* Black iris: three upright standards and three bearded falls. */
        pl_whorl(fb,x,y,r,a-PL_PI_F/2,3,0.39f,PL_SILK,0x120b2a,0xb079ed);
        pl_whorl(fb,x,y,r,a+PL_PI_F/2,3,0.43f,PL_SILK,0x371b6e,0x995ac8);
        pl_whorl(fb,x,y,r*0.88f,a+PL_PI_F/2,3,0.42f,PL_SILK,0x8844b7,0x1a0f30);
        pl_whorl(fb,x,y,r*0.52f,a+PL_PI_F/2,3,0.15f,PL_TEPAL,0xffefaa,0xff9a13);
        break;
    default: /* Night-blooming cereus */
        mp_gfx_fill_circle(fb,x,y,r,mp_rgb565(0xc1ffff),25);
        pl_whorl(fb,x,y,r,a,13,0.097f,PL_TEPAL,0x35657e,0x92f2ff);
        pl_whorl(fb,x,y,r*0.84f,a+0.21f,9,0.18f,PL_TEPAL,0x688bbf,0xf4ffff);
        pl_whorl(fb,x,y,r*0.61f,a,8,0.24f,PL_TEPAL,0xf1cf76,0xffffff);
        break;
    }
    mp_gfx_fill_circle(fb,x,y,r*0.13f,honey,255);
    mp_gfx_fill_circle(fb,x-r*0.03f,y-r*0.04f,r*0.08f,mp_rgb565(0xfff9bf),255);
}
