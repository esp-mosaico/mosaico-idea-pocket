// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Direct NetEase Cloud Music WEAPI + EAPI request encryption (adapted from
 * demo/bt-speaker and demo/xiaozhi-bot). Zero external crypto dependencies;
 * PSRAM scratch buffers with volatile wipe on ESP32-S31.
 */
size_t mp_ncm_encrypt_weapi(const char *json_payload, const char *random_key16,
                            char *out_body, size_t out_cap);

size_t mp_ncm_encrypt_eapi(const char *api_path, const char *json_payload,
                           char *out_body, size_t out_cap);

bool mp_ncm_url_encode(const char *src, char *dst, size_t capacity);

void mp_ncm_md5(const uint8_t *data, size_t len, uint8_t out16[16]);
void mp_ncm_aes128_ecb(const uint8_t key[16], const uint8_t in[16], uint8_t out[16]);

#ifdef __cplusplus
}
#endif
