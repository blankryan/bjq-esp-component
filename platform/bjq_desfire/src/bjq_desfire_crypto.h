/*
 * SPDX-FileCopyrightText: 2026 Bojaqu
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "sdkconfig.h"

#ifdef __cplusplus
extern "C" {
#endif

struct bjq_desfire_ctx;

typedef struct {
    const uint8_t *data;
    size_t len;
} bjq_desfire_iov_t;

void bjq_desfire_zeroize(void *buf, size_t len);
bool bjq_desfire_ct_equal(const uint8_t *a, const uint8_t *b, size_t len);
uint32_t bjq_desfire_crc32_jam(const uint8_t *data, size_t len);
void bjq_desfire_fill_random(uint8_t *buf, size_t len);

esp_err_t bjq_desfire_aes128_ecb_encrypt(const uint8_t key[16], const uint8_t in[16], uint8_t out[16]);
esp_err_t bjq_desfire_aes128_cbc_crypt(bool encrypt, const uint8_t key[16], const uint8_t iv[16], const uint8_t *in,
                                       uint8_t *out, size_t len);
esp_err_t bjq_desfire_aes128_cmac_iov(const uint8_t key[16], const bjq_desfire_iov_t *iovs, size_t iov_count,
                                      uint8_t out_mac[16]);
esp_err_t bjq_desfire_an10922_diversify(const uint8_t master_key[16], const uint8_t *div_input, size_t div_input_len,
                                        uint8_t out_key[16]);
void bjq_desfire_truncate_cmac(const uint8_t full_mac[16], uint8_t out_mac_t[8]);

#ifdef CONFIG_BJQ_DESFIRE_ENABLE_TEST_HOOKS
typedef void (*bjq_desfire_test_rng_fn_t)(uint8_t *buf, size_t len, void *ctx);
void bjq_desfire_test_set_rng(bjq_desfire_test_rng_fn_t fn, void *ctx);

/* Test-only inspection of session key derivation and zeroization state. */
bool bjq_desfire_test_get_session_debug(const struct bjq_desfire_ctx *ctx, uint8_t out_enc_key[16],
                                        uint8_t out_mac_key[16], uint8_t out_ti[4], uint16_t *out_cmd_ctr);
#endif /* CONFIG_BJQ_DESFIRE_ENABLE_TEST_HOOKS */

#ifdef __cplusplus
}
#endif
