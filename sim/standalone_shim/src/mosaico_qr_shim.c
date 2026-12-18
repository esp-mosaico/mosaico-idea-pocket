// SPDX-License-Identifier: Apache-2.0
/* Standalone host ISO/IEC 18004 Byte-mode QR Code encoder (Versions 1..16, ECC-M). */
#include "mosaico_qr.h"

#include <stdlib.h>
#include <string.h>

#define QR_VER_MIN 1
#define QR_VER_MAX 16
#define QR_MAX_SIDE (QR_VER_MAX * 4 + 17)
#define QR_MAX_CODEWORDS 733
#define QR_MAX_EC_PER_BLK 30

typedef struct {
    uint16_t total_cw;
    uint16_t data_cw;
    uint8_t ec_per_blk;
    uint8_t g1_blocks;
    uint8_t g1_data;
    uint8_t g2_blocks;
    uint8_t g2_data;
    uint8_t align_cnt;
    uint8_t align[4];
} qr_ver_spec_t;

/* ISO/IEC 18004 Table 9 (ECC Level M) & Annex E alignment coordinates, V1..V16. */
static const qr_ver_spec_t k_ver_m[QR_VER_MAX] = {
    {  26,  16, 10, 1, 16, 0,  0, 0, { 0,  0,  0,  0 } }, /* V1  */
    {  44,  28, 16, 1, 28, 0,  0, 2, { 6, 18,  0,  0 } }, /* V2  */
    {  70,  44, 26, 1, 44, 0,  0, 2, { 6, 22,  0,  0 } }, /* V3  */
    { 100,  64, 18, 2, 32, 0,  0, 2, { 6, 26,  0,  0 } }, /* V4  */
    { 134,  86, 24, 2, 43, 0,  0, 2, { 6, 30,  0,  0 } }, /* V5  */
    { 172, 108, 16, 4, 27, 0,  0, 2, { 6, 34,  0,  0 } }, /* V6  */
    { 196, 124, 18, 4, 31, 0,  0, 3, { 6, 22, 38,  0 } }, /* V7  */
    { 242, 154, 22, 2, 38, 2, 39, 3, { 6, 24, 42,  0 } }, /* V8  */
    { 292, 182, 22, 3, 36, 2, 37, 3, { 6, 26, 46,  0 } }, /* V9  */
    { 346, 216, 26, 4, 43, 1, 44, 3, { 6, 28, 50,  0 } }, /* V10 */
    { 404, 254, 30, 1, 50, 4, 51, 3, { 6, 30, 54,  0 } }, /* V11 */
    { 466, 290, 22, 6, 36, 2, 37, 3, { 6, 32, 58,  0 } }, /* V12 */
    { 532, 334, 22, 8, 37, 1, 38, 3, { 6, 34, 62,  0 } }, /* V13 */
    { 581, 365, 24, 4, 40, 5, 41, 4, { 6, 26, 46, 66 } }, /* V14 */
    { 655, 415, 24, 5, 41, 5, 42, 4, { 6, 26, 48, 70 } }, /* V15 */
    { 733, 453, 28, 7, 45, 3, 46, 4, { 6, 26, 50, 74 } }, /* V16 */
};

static uint8_t gf_mul(uint8_t a, uint8_t b)
{
    uint8_t r = 0u;
    for (int i = 0; i < 8; ++i) {
        if (b & 1u) r ^= a;
        bool hi = (a & 0x80u) != 0u;
        a = (uint8_t)(a << 1);
        if (hi) a ^= 0x1Du;
        b >>= 1;
    }
    return r;
}

static void rs_generator(uint8_t deg, uint8_t *gen)
{
    memset(gen, 0, deg);
    gen[deg - 1u] = 1u;
    uint8_t root = 1u;
    for (uint8_t i = 0u; i < deg; ++i) {
        for (uint8_t j = 0u; j < deg; ++j) {
            gen[j] = gf_mul(gen[j], root);
            if ((uint8_t)(j + 1u) < deg) gen[j] ^= gen[j + 1u];
        }
        root = gf_mul(root, 2u);
    }
}

static void rs_remainder(const uint8_t *data, size_t data_len,
                         const uint8_t *gen, uint8_t deg, uint8_t *rem)
{
    memset(rem, 0, deg);
    for (size_t i = 0u; i < data_len; ++i) {
        uint8_t factor = (uint8_t)(data[i] ^ rem[0]);
        memmove(rem, rem + 1, (size_t)(deg - 1u));
        rem[deg - 1u] = 0u;
        for (uint8_t j = 0u; j < deg; ++j) {
            rem[j] ^= gf_mul(gen[j], factor);
        }
    }
}

static int min_version_for_bytes(uint32_t data_len)
{
    for (int v = QR_VER_MIN; v <= QR_VER_MAX; ++v) {
        uint32_t hdr_bits = (v <= 9) ? 12u : 20u;
        uint32_t cap = ((uint32_t)k_ver_m[v - 1].data_cw * 8u - hdr_bits) / 8u;
        if (data_len <= cap) return v;
    }
    return -1;
}

static void push_bits(uint8_t *buf, size_t *bit_pos, uint32_t val, int nbits)
{
    for (int i = nbits - 1; i >= 0; --i) {
        if ((val >> i) & 1u) {
            buf[*bit_pos >> 3] |= (uint8_t)(1u << (7u - (*bit_pos & 7u)));
        }
        (*bit_pos)++;
    }
}

static inline uint8_t get_cell(const uint8_t *m, int side, int x, int y)
{
    return m[y * side + x];
}

static inline void set_func(uint8_t *mod, uint8_t *is_fn, int side, int x, int y, bool dark)
{
    mod[y * side + x] = dark ? 1u : 0u;
    is_fn[y * side + x] = 1u;
}

static void draw_finder(uint8_t *mod, uint8_t *is_fn, int side, int ox, int oy)
{
    for (int dy = -1; dy <= 7; ++dy) {
        for (int dx = -1; dx <= 7; ++dx) {
            int x = ox + dx;
            int y = oy + dy;
            if (x < 0 || y < 0 || x >= side || y >= side) continue;
            int ax = dx < 3 ? 3 - dx : dx - 3;
            int ay = dy < 3 ? 3 - dy : dy - 3;
            int d = ax > ay ? ax : ay;
            bool dark = (d <= 3) && (d != 2);
            set_func(mod, is_fn, side, x, y, dark);
        }
    }
}

static void draw_align(uint8_t *mod, uint8_t *is_fn, int side, int cx, int cy)
{
    for (int dy = -2; dy <= 2; ++dy) {
        for (int dx = -2; dx <= 2; ++dx) {
            int ax = dx < 0 ? -dx : dx;
            int ay = dy < 0 ? -dy : dy;
            int d = ax > ay ? ax : ay;
            set_func(mod, is_fn, side, cx + dx, cy + dy, d != 1);
        }
    }
}

static void draw_format_bits(uint8_t *mod, uint8_t *is_fn, int side, int mask)
{
    /* ECC Level M format indicator is 00 (0). */
    uint32_t data = (uint32_t)(mask & 7);
    uint32_t rem = data;
    for (int i = 0; i < 10; ++i) {
        rem = (rem << 1) ^ (((rem >> 9) & 1u) * 0x537u);
    }
    uint32_t bits = ((data << 10) | rem) ^ 0x5412u;

    for (int i = 0; i <= 5; ++i) set_func(mod, is_fn, side, 8, i, ((bits >> i) & 1u) != 0u);
    set_func(mod, is_fn, side, 8, 7, ((bits >> 6) & 1u) != 0u);
    set_func(mod, is_fn, side, 8, 8, ((bits >> 7) & 1u) != 0u);
    set_func(mod, is_fn, side, 7, 8, ((bits >> 8) & 1u) != 0u);
    for (int i = 9; i < 15; ++i) set_func(mod, is_fn, side, 14 - i, 8, ((bits >> i) & 1u) != 0u);

    for (int i = 0; i < 8; ++i) set_func(mod, is_fn, side, side - 1 - i, 8, ((bits >> i) & 1u) != 0u);
    for (int i = 8; i < 15; ++i) set_func(mod, is_fn, side, 8, side - 15 + i, ((bits >> i) & 1u) != 0u);
    set_func(mod, is_fn, side, 8, side - 8, true);
}

static void draw_version_bits(uint8_t *mod, uint8_t *is_fn, int side, int ver)
{
    if (ver < 7) return;
    uint32_t rem = (uint32_t)ver;
    for (int i = 0; i < 12; ++i) {
        rem = (rem << 1) ^ (((rem >> 11) & 1u) * 0x1F25u);
    }
    uint32_t bits = ((uint32_t)ver << 12) | rem;
    for (int i = 0; i < 18; ++i) {
        bool dark = ((bits >> i) & 1u) != 0u;
        int a = side - 11 + (i % 3);
        int b = i / 3;
        set_func(mod, is_fn, side, a, b, dark);
        set_func(mod, is_fn, side, b, a, dark);
    }
}

static bool mask_bit(int mask, int x, int y)
{
    switch (mask) {
    case 0: return ((x + y) & 1) == 0;
    case 1: return (y & 1) == 0;
    case 2: return (x % 3) == 0;
    case 3: return ((x + y) % 3) == 0;
    case 4: return (((y / 2) + (x / 3)) & 1) == 0;
    case 5: return ((x * y) % 2 + (x * y) % 3) == 0;
    case 6: return ((((x * y) % 2) + ((x * y) % 3)) & 1) == 0;
    default: return ((((x + y) % 2) + ((x * y) % 3)) & 1) == 0;
    }
}

static void apply_mask(uint8_t *mod, const uint8_t *is_fn, int side, int mask)
{
    for (int y = 0; y < side; ++y) {
        for (int x = 0; x < side; ++x) {
            if (!is_fn[y * side + x] && mask_bit(mask, x, y)) {
                mod[y * side + x] ^= 1u;
            }
        }
    }
}

static int penalty_score(const uint8_t *mod, int side)
{
    int score = 0;
    /* Rule 1: adjacent modules of same color in row/col */
    for (int y = 0; y < side; ++y) {
        uint8_t prev = get_cell(mod, side, 0, y);
        int run = 1;
        for (int x = 1; x < side; ++x) {
            uint8_t cur = get_cell(mod, side, x, y);
            if (cur == prev) {
                run++;
            } else {
                if (run >= 5) score += 3 + (run - 5);
                prev = cur;
                run = 1;
            }
        }
        if (run >= 5) score += 3 + (run - 5);
    }
    for (int x = 0; x < side; ++x) {
        uint8_t prev = get_cell(mod, side, x, 0);
        int run = 1;
        for (int y = 1; y < side; ++y) {
            uint8_t cur = get_cell(mod, side, x, y);
            if (cur == prev) {
                run++;
            } else {
                if (run >= 5) score += 3 + (run - 5);
                prev = cur;
                run = 1;
            }
        }
        if (run >= 5) score += 3 + (run - 5);
    }
    /* Rule 2: 2x2 blocks of same color */
    for (int y = 0; y < side - 1; ++y) {
        for (int x = 0; x < side - 1; ++x) {
            uint8_t c = get_cell(mod, side, x, y);
            if (c == get_cell(mod, side, x + 1, y) &&
                c == get_cell(mod, side, x, y + 1) &&
                c == get_cell(mod, side, x + 1, y + 1)) {
                score += 3;
            }
        }
    }
    /* Rule 4: dark/light balance */
    int dark = 0;
    int total = side * side;
    for (int i = 0; i < total; ++i) dark += (int)mod[i];
    int diff = dark * 20 - total * 10;
    if (diff < 0) diff = -diff;
    int k = diff / total;
    score += k * 10;
    return score;
}

static bool encode_qr_matrix(const uint8_t *data, uint32_t data_len,
                             int ver, uint8_t *mod)
{
    const qr_ver_spec_t *sp = &k_ver_m[ver - 1];
    int side = ver * 4 + 17;

    uint8_t data_buf[QR_MAX_CODEWORDS];
    uint8_t codewords[QR_MAX_CODEWORDS];
    memset(data_buf, 0, sp->data_cw);

    size_t bit_pos = 0u;
    push_bits(data_buf, &bit_pos, 0x4u, 4); /* Byte mode */
    push_bits(data_buf, &bit_pos, data_len, ver <= 9 ? 8 : 16);
    for (uint32_t i = 0u; i < data_len; ++i) {
        push_bits(data_buf, &bit_pos, data[i], 8);
    }
    size_t cap_bits = (size_t)sp->data_cw * 8u;
    size_t term = cap_bits - bit_pos;
    if (term > 4u) term = 4u;
    push_bits(data_buf, &bit_pos, 0u, (int)term);
    if ((bit_pos & 7u) != 0u) {
        push_bits(data_buf, &bit_pos, 0u, (int)(8u - (bit_pos & 7u)));
    }
    size_t byte_pos = bit_pos >> 3;
    uint8_t pad = 0xECu;
    while (byte_pos < sp->data_cw) {
        data_buf[byte_pos++] = pad;
        pad = (pad == 0xECu) ? 0x11u : 0xECu;
    }

    /* Split into blocks, compute Reed-Solomon EC, and interleave */
    uint8_t gen[QR_MAX_EC_PER_BLK];
    rs_generator(sp->ec_per_blk, gen);

    uint8_t num_blks = (uint8_t)(sp->g1_blocks + sp->g2_blocks);
    uint8_t ec_blks[10][QR_MAX_EC_PER_BLK];
    const uint8_t *blk_ptrs[10];
    uint8_t blk_lens[10];
    size_t off = 0u;
    uint8_t max_blk_data = 0u;
    for (uint8_t b = 0u; b < num_blks; ++b) {
        uint8_t dlen = (b < sp->g1_blocks) ? sp->g1_data : sp->g2_data;
        blk_ptrs[b] = data_buf + off;
        blk_lens[b] = dlen;
        if (dlen > max_blk_data) max_blk_data = dlen;
        rs_remainder(blk_ptrs[b], dlen, gen, sp->ec_per_blk, ec_blks[b]);
        off += dlen;
    }

    size_t cw_out = 0u;
    for (uint8_t i = 0u; i < max_blk_data; ++i) {
        for (uint8_t b = 0u; b < num_blks; ++b) {
            if (i < blk_lens[b]) codewords[cw_out++] = blk_ptrs[b][i];
        }
    }
    for (uint8_t i = 0u; i < sp->ec_per_blk; ++i) {
        for (uint8_t b = 0u; b < num_blks; ++b) {
            codewords[cw_out++] = ec_blks[b][i];
        }
    }

    /* Draw function patterns */
    uint8_t is_fn[QR_MAX_SIDE * QR_MAX_SIDE];
    memset(mod, 0, (size_t)side * (size_t)side);
    memset(is_fn, 0, (size_t)side * (size_t)side);

    for (int i = 0; i < side; ++i) {
        set_func(mod, is_fn, side, 6, i, (i & 1) == 0);
        set_func(mod, is_fn, side, i, 6, (i & 1) == 0);
    }
    draw_finder(mod, is_fn, side, 0, 0);
    draw_finder(mod, is_fn, side, side - 7, 0);
    draw_finder(mod, is_fn, side, 0, side - 7);

    for (uint8_t i = 0u; i < sp->align_cnt; ++i) {
        for (uint8_t j = 0u; j < sp->align_cnt; ++j) {
            if ((i == 0u && j == 0u) ||
                (i == 0u && j == sp->align_cnt - 1u) ||
                (i == sp->align_cnt - 1u && j == 0u)) {
                continue;
            }
            draw_align(mod, is_fn, side, sp->align[i], sp->align[j]);
        }
    }
    draw_format_bits(mod, is_fn, side, 0);
    draw_version_bits(mod, is_fn, side, ver);

    /* Place interleaved codeword bits in zigzag order */
    size_t total_bits = cw_out * 8u;
    size_t idx = 0u;
    for (int right = side - 1; right >= 1; right -= 2) {
        if (right == 6) right = 5;
        bool upward = (((right + 1) & 2) == 0);
        for (int step = 0; step < side; ++step) {
            int y = upward ? (side - 1 - step) : step;
            for (int col = 0; col < 2; ++col) {
                int x = right - col;
                if (is_fn[y * side + x]) continue;
                bool dark = false;
                if (idx < total_bits) {
                    dark = ((codewords[idx >> 3] >> (7u - (idx & 7u))) & 1u) != 0u;
                    idx++;
                }
                mod[y * side + x] = dark ? 1u : 0u;
            }
        }
    }

    /* Evaluate all 8 masks and apply the lowest-penalty mask */
    int best_mask = 0;
    int best_score = 0x7FFFFFFF;
    for (int mask = 0; mask < 8; ++mask) {
        apply_mask(mod, is_fn, side, mask);
        draw_format_bits(mod, is_fn, side, mask);
        int sc = penalty_score(mod, side);
        if (sc < best_score) {
            best_score = sc;
            best_mask = mask;
        }
        apply_mask(mod, is_fn, side, mask);
    }
    apply_mask(mod, is_fn, side, best_mask);
    draw_format_bits(mod, is_fn, side, best_mask);
    return true;
}

bool mosaico_qr_render(const void *data, uint32_t data_len, int32_t size,
                       bool quiet_zone, uint8_t *bits, int32_t stride)
{
    if (!bits || size <= 0 || stride < MOSAICO_QR_MIN_STRIDE(size)) return false;
    memset(bits, 0, (size_t)stride * (size_t)size);
    if (!data && data_len > 0u) return false;

    int min_ver = min_version_for_bytes(data_len);
    if (min_ver < 0) return false;

    int chosen_ver = min_ver;
    int scale = 0;
    if (quiet_zone) {
        int best_rem = size + 1;
        for (int v = min_ver; v <= min_ver + 2 && v <= QR_VER_MAX; ++v) {
            int with_qz = (v * 4 + 17) + 4;
            int sc = size / with_qz;
            int rem = size % with_qz;
            if (sc > 0 && rem < best_rem) {
                best_rem = rem;
                chosen_ver = v;
                scale = sc;
            }
        }
        if (scale <= 0) return false;
    } else {
        int side = chosen_ver * 4 + 17;
        scale = size / side;
        if (scale <= 0) return false;
    }

    int side = chosen_ver * 4 + 17;
    uint8_t mod[QR_MAX_SIDE * QR_MAX_SIDE];
    if (!encode_qr_matrix((const uint8_t *)data, data_len, chosen_ver, mod)) {
        return false;
    }

    int scaled = side * scale;
    int margin = (size - scaled) / 2;
    for (int my = 0; my < side; ++my) {
        for (int mx = 0; mx < side; ++mx) {
            if (!mod[my * side + mx]) continue;
            int py0 = margin + my * scale;
            int px0 = margin + mx * scale;
            for (int dy = 0; dy < scale; ++dy) {
                uint8_t *row = bits + (size_t)(py0 + dy) * (size_t)stride;
                for (int dx = 0; dx < scale; ++dx) {
                    int px = px0 + dx;
                    row[px >> 3] |= (uint8_t)(1u << (7 - (px & 7)));
                }
            }
        }
    }
    return true;
}
