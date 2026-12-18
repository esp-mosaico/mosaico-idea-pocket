// SPDX-License-Identifier: Apache-2.0
#include "mp_netease_crypto.h"
#include "mp_assets.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "esp_random.h"
#endif

static void wipe_bytes(void *p, size_t n)
{
    if (!p) return;
    volatile uint8_t *v = (volatile uint8_t *)p;
    for (size_t i = 0u; i < n; ++i) v[i] = 0u;
}

static void *crypto_alloc(size_t n)
{
    return mp_asset_alloc_psram(n);
}

static void crypto_free(void *p, size_t n)
{
    if (!p) return;
    wipe_bytes(p, n);
    mp_asset_free(p);
}

bool mp_ncm_url_encode(const char *src, char *dst, size_t capacity)
{
    static const char hex[] = "0123456789ABCDEF";
    if (!src || !dst || !capacity) return false;
    size_t used = 0u;
    for (const unsigned char *p = (const unsigned char *)src; *p; ++p) {
        const unsigned char c = *p;
        const bool safe = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                          (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~';
        if (safe) {
            if (used + 2u > capacity) return false;
            dst[used++] = (char)c;
        } else {
            if (used + 4u > capacity) return false;
            dst[used++] = '%';
            dst[used++] = hex[c >> 4];
            dst[used++] = hex[c & 15u];
        }
    }
    dst[used] = '\0';
    return true;
}

/* ---- FIPS-197 AES-128 Encryption ------------------------------------------ */
static const uint8_t k_sbox[256] = {
    0x63,0x7c,0x77,0x7b,0xf2,0x6b,0x6f,0xc5,0x30,0x01,0x67,0x2b,0xfe,0xd7,0xab,0x76,
    0xca,0x82,0xc9,0x7d,0xfa,0x59,0x47,0xf0,0xad,0xd4,0xa2,0xaf,0x9c,0xa4,0x72,0xc0,
    0xb7,0xfd,0x93,0x26,0x36,0x3f,0xf7,0xcc,0x34,0xa5,0xe5,0xf1,0x71,0xd8,0x31,0x15,
    0x04,0xc7,0x23,0xc3,0x18,0x96,0x05,0x9a,0x07,0x12,0x80,0xe2,0xeb,0x27,0xb2,0x75,
    0x09,0x83,0x2c,0x1a,0x1b,0x6e,0x5a,0xa0,0x52,0x3b,0xd6,0xb3,0x29,0xe3,0x2f,0x84,
    0x53,0xd1,0x00,0xed,0x20,0xfc,0xb1,0x5b,0x6a,0xcb,0xbe,0x39,0x4a,0x4c,0x58,0xcf,
    0xd0,0xef,0xaa,0xfb,0x43,0x4d,0x33,0x85,0x45,0xf9,0x02,0x7f,0x50,0x3c,0x9f,0xa8,
    0x51,0xa3,0x40,0x8f,0x92,0x9d,0x38,0xf5,0xbc,0xb6,0xda,0x21,0x10,0xff,0xf3,0xd2,
    0xcd,0x0c,0x13,0xec,0x5f,0x97,0x44,0x17,0xc4,0xa7,0x7e,0x3d,0x64,0x5d,0x19,0x73,
    0x60,0x81,0x4f,0xdc,0x22,0x2a,0x90,0x88,0x46,0xee,0xb8,0x14,0xde,0x5e,0x0b,0xdb,
    0xe0,0x32,0x3a,0x0a,0x49,0x06,0x24,0x5c,0xc2,0xd3,0xac,0x62,0x91,0x95,0xe4,0x79,
    0xe7,0xc8,0x37,0x6d,0x8d,0xd5,0x4e,0xa9,0x6c,0x56,0xf4,0xea,0x65,0x7a,0xae,0x08,
    0xba,0x78,0x25,0x2e,0x1c,0xa6,0xb4,0xc6,0xe8,0xdd,0x74,0x1f,0x4b,0xbd,0x8b,0x8a,
    0x70,0x3e,0xb5,0x66,0x48,0x03,0xf6,0x0e,0x61,0x35,0x57,0xb9,0x86,0xc1,0x1d,0x9e,
    0xe1,0xf8,0x98,0x11,0x69,0xd9,0x8e,0x94,0x9b,0x1e,0x87,0xe9,0xce,0x55,0x28,0xdf,
    0x8c,0xa1,0x89,0x0d,0xbf,0xe6,0x42,0x68,0x41,0x99,0x2d,0x0f,0xb0,0x54,0xbb,0x16,
};

static const uint8_t k_rcon[10] = {
    0x01,0x02,0x04,0x08,0x10,0x20,0x40,0x80,0x1b,0x36
};

static inline uint8_t xtime(uint8_t x)
{
    return (uint8_t)((x << 1) ^ ((x & 0x80u) ? 0x1bu : 0x00u));
}

static void aes128_expand_key(const uint8_t key[16], uint8_t rk[176])
{
    memcpy(rk, key, 16);
    for (int i = 4; i < 44; ++i) {
        uint8_t t[4];
        memcpy(t, rk + (i - 1) * 4, 4);
        if ((i & 3) == 0) {
            uint8_t tmp = t[0];
            t[0] = k_sbox[t[1]] ^ k_rcon[i / 4 - 1];
            t[1] = k_sbox[t[2]];
            t[2] = k_sbox[t[3]];
            t[3] = k_sbox[tmp];
        }
        for (int j = 0; j < 4; ++j) rk[i * 4 + j] = rk[(i - 4) * 4 + j] ^ t[j];
    }
}

static void aes128_block(const uint8_t rk[176], const uint8_t in[16], uint8_t out[16])
{
    uint8_t s[16];
    for (int i = 0; i < 16; ++i) s[i] = in[i] ^ rk[i];
    for (int round = 1; round <= 10; ++round) {
        for (int i = 0; i < 16; ++i) s[i] = k_sbox[s[i]];
        uint8_t t;
        t = s[1];  s[1]  = s[5];  s[5]  = s[9];  s[9]  = s[13]; s[13] = t;
        t = s[2];  s[2]  = s[10]; s[10] = t;
        t = s[6];  s[6]  = s[14]; s[14] = t;
        t = s[15]; s[15] = s[11]; s[11] = s[7];  s[7]  = s[3];  s[3]  = t;
        if (round < 10) {
            for (int c = 0; c < 4; ++c) {
                uint8_t *col = s + c * 4;
                uint8_t a0 = col[0], a1 = col[1], a2 = col[2], a3 = col[3];
                uint8_t u = a0 ^ a1 ^ a2 ^ a3;
                col[0] ^= u ^ xtime(a0 ^ a1);
                col[1] ^= u ^ xtime(a1 ^ a2);
                col[2] ^= u ^ xtime(a2 ^ a3);
                col[3] ^= u ^ xtime(a3 ^ a0);
            }
        }
        const uint8_t *rkp = rk + round * 16;
        for (int i = 0; i < 16; ++i) s[i] ^= rkp[i];
    }
    memcpy(out, s, 16);
    wipe_bytes(s, sizeof(s));
}

void mp_ncm_aes128_ecb(const uint8_t key[16], const uint8_t in[16], uint8_t out[16])
{
    uint8_t rk[176];
    aes128_expand_key(key, rk);
    aes128_block(rk, in, out);
    wipe_bytes(rk, sizeof(rk));
}

static size_t aes128_cbc_pkcs7(const uint8_t key[16], const uint8_t iv[16],
                               const uint8_t *in, size_t in_len,
                               uint8_t *out, size_t out_cap)
{
    const size_t pad = 16u - (in_len & 15u);
    const size_t total = in_len + pad;
    if (total > out_cap) return 0u;
    uint8_t rk[176], prev[16], blk[16];
    aes128_expand_key(key, rk);
    memcpy(prev, iv, 16);
    for (size_t off = 0u; off < total; off += 16u) {
        for (size_t j = 0u; j < 16u; ++j) {
            blk[j] = ((off + j < in_len) ? in[off + j] : (uint8_t)pad) ^ prev[j];
        }
        aes128_block(rk, blk, out + off);
        memcpy(prev, out + off, 16);
    }
    wipe_bytes(rk, sizeof(rk));
    wipe_bytes(blk, sizeof(blk));
    return total;
}

static size_t aes128_ecb_pkcs7(const uint8_t key[16], const uint8_t *in, size_t in_len,
                               uint8_t *out, size_t out_cap)
{
    const size_t pad = 16u - (in_len & 15u);
    const size_t total = in_len + pad;
    if (total > out_cap) return 0u;
    uint8_t rk[176], blk[16];
    aes128_expand_key(key, rk);
    for (size_t off = 0u; off < total; off += 16u) {
        for (size_t j = 0u; j < 16u; ++j) {
            blk[j] = (off + j < in_len) ? in[off + j] : (uint8_t)pad;
        }
        aes128_block(rk, blk, out + off);
    }
    wipe_bytes(rk, sizeof(rk));
    wipe_bytes(blk, sizeof(blk));
    return total;
}

/* ---- RFC 1321 MD5 --------------------------------------------------------- */
static inline uint32_t rotl32(uint32_t x, uint32_t n) { return (x << n) | (x >> (32u - n)); }

static const uint32_t k_md5_t[64] = {
    0xd76aa478u,0xe8c7b756u,0x242070dbu,0xc1bdceeeu,0xf57c0fafu,0x4787c62au,0xa8304613u,0xfd469501u,
    0x698098d8u,0x8b44f7afu,0xffff5bb1u,0x895cd7beu,0x6b901122u,0xfd987193u,0xa679438eu,0x49b40821u,
    0xf61e2562u,0xc040b340u,0x265e5a51u,0xe9b6c7aau,0xd62f105du,0x02441453u,0xd8a1e681u,0xe7d3fbc8u,
    0x21e1cde6u,0xc33707d6u,0xf4d50d87u,0x455a14edu,0xa9e3e905u,0xfcefa3f8u,0x676f02d9u,0x8d2a4c8au,
    0xfffa3942u,0x8771f681u,0x6d9d6122u,0xfde5380cu,0xa4beea44u,0x4bdecfa9u,0xf6bb4b60u,0xbebfbc70u,
    0x289b7ec6u,0xeaa127fau,0xd4ef3085u,0x04881d05u,0xd9d4d039u,0xe6db99e5u,0x1fa27cf8u,0xc4ac5665u,
    0xf4292244u,0x432aff97u,0xab9423a7u,0xfc93a039u,0x655b59c3u,0x8f0ccc92u,0xffeff47du,0x85845dd1u,
    0x6fa87e4fu,0xfe2ce6e0u,0xa3014314u,0x4e0811a1u,0xf7537e82u,0xbd3af235u,0x2ad7d2bbu,0xeb86d391u,
};

static const uint8_t k_md5_s[64] = {
    7,12,17,22,7,12,17,22,7,12,17,22,7,12,17,22,
    5, 9,14,20,5, 9,14,20,5, 9,14,20,5, 9,14,20,
    4,11,16,23,4,11,16,23,4,11,16,23,4,11,16,23,
    6,10,15,21,6,10,15,21,6,10,15,21,6,10,15,21,
};

static void md5_block(uint32_t st[4], const uint8_t blk[64])
{
    uint32_t m[16];
    for (int i = 0; i < 16; ++i) {
        m[i] = (uint32_t)blk[i * 4] | ((uint32_t)blk[i * 4 + 1] << 8) |
               ((uint32_t)blk[i * 4 + 2] << 16) | ((uint32_t)blk[i * 4 + 3] << 24);
    }
    uint32_t a = st[0], b = st[1], c = st[2], d = st[3];
    for (uint32_t i = 0u; i < 64u; ++i) {
        uint32_t f, g;
        if (i < 16u) { f = (b & c) | ((~b) & d); g = i; }
        else if (i < 32u) { f = (d & b) | ((~d) & c); g = (5u * i + 1u) & 15u; }
        else if (i < 48u) { f = b ^ c ^ d; g = (3u * i + 5u) & 15u; }
        else { f = c ^ (b | (~d)); g = (7u * i) & 15u; }
        uint32_t tmp = d;
        d = c; c = b;
        b += rotl32(a + f + k_md5_t[i] + m[g], k_md5_s[i]);
        a = tmp;
    }
    st[0] += a; st[1] += b; st[2] += c; st[3] += d;
}

void mp_ncm_md5(const uint8_t *data, size_t len, uint8_t out16[16])
{
    uint32_t st[4] = {0x67452301u, 0xefcdab89u, 0x98badcfeu, 0x10325476u};
    size_t off = 0u;
    while (off + 64u <= len) { md5_block(st, data + off); off += 64u; }
    uint8_t tail[128] = {0};
    const size_t rem = len - off;
    if (rem) memcpy(tail, data + off, rem);
    tail[rem] = 0x80u;
    const size_t pad_len = rem < 56u ? 64u : 128u;
    const uint64_t bits = (uint64_t)len * 8ull;
    for (int i = 0; i < 8; ++i) tail[pad_len - 8u + (size_t)i] = (uint8_t)(bits >> (i * 8));
    md5_block(st, tail);
    if (pad_len == 128u) md5_block(st, tail + 64);
    for (int i = 0; i < 4; ++i) {
        out16[i * 4 + 0] = (uint8_t)(st[i] & 0xffu);
        out16[i * 4 + 1] = (uint8_t)((st[i] >> 8) & 0xffu);
        out16[i * 4 + 2] = (uint8_t)((st[i] >> 16) & 0xffu);
        out16[i * 4 + 3] = (uint8_t)((st[i] >> 24) & 0xffu);
    }
}

static size_t base64_encode(const uint8_t *in, size_t len, char *out, size_t cap)
{
    static const char k_b64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    const size_t need = ((len + 2u) / 3u) * 4u;
    if (need + 1u > cap) return 0u;
    size_t j = 0u;
    for (size_t i = 0u; i < len; i += 3u) {
        uint32_t v = (uint32_t)in[i] << 16;
        if (i + 1u < len) v |= (uint32_t)in[i + 1u] << 8;
        if (i + 2u < len) v |= (uint32_t)in[i + 2u];
        out[j++] = k_b64[(v >> 18) & 0x3fu];
        out[j++] = k_b64[(v >> 12) & 0x3fu];
        out[j++] = (i + 1u < len) ? k_b64[(v >> 6) & 0x3fu] : '=';
        out[j++] = (i + 2u < len) ? k_b64[v & 0x3fu] : '=';
    }
    out[j] = '\0';
    return j;
}

/* ---- Raw No-Padding RSA-1024 (e = 65537 = 2^16 + 1) ----------------------- */
enum { RSA_LIMBS = 32 };

static const uint8_t k_ncm_mod[128] = {
    0xe0,0xb5,0x09,0xf6,0x25,0x9d,0xf8,0x64,0x2d,0xbc,0x35,0x66,0x29,0x01,0x47,0x7d,
    0xf2,0x26,0x77,0xec,0x15,0x2b,0x5f,0xf6,0x8a,0xce,0x61,0x5b,0xb7,0xb7,0x25,0x15,
    0x2b,0x3a,0xb1,0x7a,0x87,0x6a,0xea,0x8a,0x5a,0xa7,0x6d,0x2e,0x41,0x76,0x29,0xec,
    0x4e,0xe3,0x41,0xf5,0x61,0x35,0xfc,0xcf,0x69,0x52,0x80,0x10,0x4e,0x03,0x12,0xec,
    0xbd,0xa9,0x25,0x57,0xc9,0x38,0x70,0x11,0x4a,0xf6,0xc9,0xd0,0x5c,0x4f,0x7f,0x0c,
    0x36,0x85,0xb7,0xa4,0x6b,0xee,0x25,0x59,0x32,0x57,0x5c,0xce,0x10,0xb4,0x24,0xd8,
    0x13,0xcf,0xe4,0x87,0x5d,0x3e,0x82,0x04,0x7b,0x97,0xdd,0xef,0x52,0x74,0x1d,0x54,
    0x6b,0x8e,0x28,0x9d,0xc6,0x93,0x5b,0x3e,0xce,0x04,0x62,0xdb,0x0a,0x22,0xb8,0xe7,
};

static void be_to_limbs(const uint8_t *be, size_t len, uint32_t limbs[RSA_LIMBS])
{
    memset(limbs, 0, sizeof(uint32_t) * RSA_LIMBS);
    for (size_t i = 0u; i < len && i < 128u; ++i) {
        limbs[i / 4u] |= ((uint32_t)be[len - 1u - i]) << ((i % 4u) * 8u);
    }
}

static int limbs_cmp(const uint32_t a[RSA_LIMBS], const uint32_t b[RSA_LIMBS])
{
    for (int i = RSA_LIMBS - 1; i >= 0; --i) {
        if (a[i] != b[i]) return a[i] > b[i] ? 1 : -1;
    }
    return 0;
}

static void limbs_sub(uint32_t a[RSA_LIMBS], const uint32_t b[RSA_LIMBS])
{
    uint64_t borrow = 0u;
    for (int i = 0; i < RSA_LIMBS; ++i) {
        uint64_t av = a[i], bv = (uint64_t)b[i] + borrow;
        if (av < bv) { a[i] = (uint32_t)((1ull << 32) + av - bv); borrow = 1u; }
        else { a[i] = (uint32_t)(av - bv); borrow = 0u; }
    }
}

static void limbs_mulmod(uint32_t out[RSA_LIMBS], const uint32_t a[RSA_LIMBS],
                         const uint32_t b[RSA_LIMBS], const uint32_t mod[RSA_LIMBS])
{
    uint32_t acc[RSA_LIMBS] = {0};
    for (int bit = RSA_LIMBS * 32 - 1; bit >= 0; --bit) {
        uint32_t carry = 0u;
        for (int i = 0; i < RSA_LIMBS; ++i) {
            uint32_t nc = acc[i] >> 31;
            acc[i] = (acc[i] << 1) | carry;
            carry = nc;
        }
        if (carry || limbs_cmp(acc, mod) >= 0) limbs_sub(acc, mod);
        if ((b[bit >> 5] >> (bit & 31)) & 1u) {
            uint64_t c = 0u;
            for (int i = 0; i < RSA_LIMBS; ++i) {
                uint64_t sum = (uint64_t)acc[i] + a[i] + c;
                acc[i] = (uint32_t)sum;
                c = sum >> 32;
            }
            if (c || limbs_cmp(acc, mod) >= 0) limbs_sub(acc, mod);
        }
    }
    memcpy(out, acc, sizeof(acc));
}

static void rsa_encrypt_16(const uint8_t rev_key16[16], char out_hex[257])
{
    static const char k_hex[] = "0123456789abcdef";
    uint32_t mod[RSA_LIMBS], base[RSA_LIMBS], cur[RSA_LIMBS], tmp[RSA_LIMBS];
    be_to_limbs(k_ncm_mod, 128u, mod);
    be_to_limbs(rev_key16, 16u, base);
    memcpy(cur, base, sizeof(cur));
    for (int i = 0; i < 16; ++i) {
        limbs_mulmod(tmp, cur, cur, mod);
        memcpy(cur, tmp, sizeof(cur));
    }
    limbs_mulmod(tmp, cur, base, mod);
    for (int i = 0; i < 128; ++i) {
        size_t pos = 127u - (size_t)i;
        uint8_t byte = (uint8_t)((tmp[pos / 4u] >> ((pos % 4u) * 8u)) & 0xffu);
        out_hex[i * 2] = k_hex[byte >> 4];
        out_hex[i * 2 + 1] = k_hex[byte & 0x0fu];
    }
    out_hex[256] = '\0';
}

size_t mp_ncm_encrypt_weapi(const char *json_payload, const char *random_key16,
                            char *out_body, size_t out_cap)
{
    static const uint8_t k_preset[17] = "0CoJUm6Qyw8W8jud";
    static const uint8_t k_iv[17] = "0102030405060708";
    static const char k_alnum[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
    if (!json_payload || !out_body || out_cap < 320u) return 0u;

    uint8_t sec_key[16];
    if (random_key16 && strlen(random_key16) >= 16u) {
        memcpy(sec_key, random_key16, 16);
    } else {
        for (int i = 0; i < 16; ++i) {
#ifdef ESP_PLATFORM
            uint32_t r = esp_random();
#else
            uint32_t r = (uint32_t)rand();
#endif
            sec_key[i] = (uint8_t)k_alnum[r % (sizeof(k_alnum) - 1u)];
        }
    }

    const size_t in_len = strlen(json_payload);
    const size_t c1_cap = in_len + 32u;
    const size_t b1_cap = ((c1_cap + 2u) / 3u) * 4u + 4u;
    const size_t c2_cap = b1_cap + 32u;
    const size_t b2_cap = ((c2_cap + 2u) / 3u) * 4u + 4u;
    uint8_t *c1 = crypto_alloc(c1_cap);
    char *b1 = crypto_alloc(b1_cap);
    uint8_t *c2 = crypto_alloc(c2_cap);
    char *b2 = crypto_alloc(b2_cap);
    size_t res_len = 0u;

    if (c1 && b1 && c2 && b2) {
        size_t c1_len = aes128_cbc_pkcs7(k_preset, k_iv, (const uint8_t *)json_payload, in_len, c1, c1_cap);
        size_t b1_len = c1_len ? base64_encode(c1, c1_len, b1, b1_cap) : 0u;
        size_t c2_len = b1_len ? aes128_cbc_pkcs7(sec_key, k_iv, (const uint8_t *)b1, b1_len, c2, c2_cap) : 0u;
        size_t b2_len = c2_len ? base64_encode(c2, c2_len, b2, b2_cap) : 0u;
        if (b2_len > 0u) {
            uint8_t rev[16];
            for (int i = 0; i < 16; ++i) rev[i] = sec_key[15 - i];
            char enc_key[257];
            rsa_encrypt_16(rev, enc_key);
            wipe_bytes(rev, sizeof(rev));
            memcpy(out_body, "params=", 7);
            if (mp_ncm_url_encode(b2, out_body + 7, out_cap - 7)) {
                size_t pos = strlen(out_body);
                int tail = snprintf(out_body + pos, out_cap - pos, "&encSecKey=%s", enc_key);
                if (tail > 0 && pos + (size_t)tail < out_cap) res_len = pos + (size_t)tail;
            }
        }
    }
    wipe_bytes(sec_key, sizeof(sec_key));
    crypto_free(c1, c1_cap);
    crypto_free(b1, b1_cap);
    crypto_free(c2, c2_cap);
    crypto_free(b2, b2_cap);
    if (!res_len) out_body[0] = '\0';
    return res_len;
}

size_t mp_ncm_encrypt_eapi(const char *api_path, const char *json_payload,
                           char *out_body, size_t out_cap)
{
    static const uint8_t k_eapi_key[17] = "e82ckenh8dichen8";
    static const char k_hex_lo[] = "0123456789abcdef";
    static const char k_hex_hi[] = "0123456789ABCDEF";
    if (!api_path || !json_payload || !out_body || out_cap < 64u) return 0u;

    const size_t path_len = strlen(api_path);
    const size_t json_len = strlen(json_payload);
    const size_t msg_cap = path_len + json_len + 32u;
    const size_t plain_cap = path_len + json_len + 80u;
    const size_t enc_cap = plain_cap + 32u;
    char *msg = crypto_alloc(msg_cap);
    char *plain = crypto_alloc(plain_cap);
    uint8_t *enc = crypto_alloc(enc_cap);
    uint8_t digest[16] = {0};
    size_t res_len = 0u;

    if (msg && plain && enc) {
        int mlen = snprintf(msg, msg_cap, "nobody%suse%smd5forencrypt", api_path, json_payload);
        if (mlen > 0 && (size_t)mlen < msg_cap) {
            mp_ncm_md5((const uint8_t *)msg, (size_t)mlen, digest);
            char md5_hex[33];
            for (int i = 0; i < 16; ++i) {
                md5_hex[i * 2] = k_hex_lo[digest[i] >> 4];
                md5_hex[i * 2 + 1] = k_hex_lo[digest[i] & 0x0fu];
            }
            md5_hex[32] = '\0';
            int plen = snprintf(plain, plain_cap, "%s-36cd479b6b5-%s-36cd479b6b5-%s",
                                api_path, json_payload, md5_hex);
            if (plen > 0 && (size_t)plen < plain_cap) {
                size_t elen = aes128_ecb_pkcs7(k_eapi_key, (const uint8_t *)plain,
                                               (size_t)plen, enc, enc_cap);
                size_t need = 7u + elen * 2u;
                if (elen > 0u && need + 1u <= out_cap) {
                    memcpy(out_body, "params=", 7);
                    for (size_t i = 0u; i < elen; ++i) {
                        out_body[7u + i * 2u] = k_hex_hi[enc[i] >> 4];
                        out_body[7u + i * 2u + 1u] = k_hex_hi[enc[i] & 0x0fu];
                    }
                    out_body[need] = '\0';
                    res_len = need;
                }
            }
        }
    }
    wipe_bytes(digest, sizeof(digest));
    crypto_free(msg, msg_cap);
    crypto_free(plain, plain_cap);
    crypto_free(enc, enc_cap);
    if (!res_len) out_body[0] = '\0';
    return res_len;
}
