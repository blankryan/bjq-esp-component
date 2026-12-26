/*
 * SPDX-FileCopyrightText: 2026 Bojaqu
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <string.h>
#include "esp_random.h"
#include "psa/crypto.h"
#include "bjq_desfire_crypto.h"

#ifdef CONFIG_BJQ_DESFIRE_ENABLE_TEST_HOOKS
static bjq_desfire_test_rng_fn_t s_test_rng_fn = NULL;
static void *s_test_rng_ctx = NULL;

void bjq_desfire_test_set_rng(bjq_desfire_test_rng_fn_t fn, void *ctx)
{
    s_test_rng_fn = fn;
    s_test_rng_ctx = ctx;
}
#endif

void bjq_desfire_zeroize(void *buf, size_t len)
{
    if (buf == NULL || len == 0U) {
        return;
    }
    volatile uint8_t *p = (volatile uint8_t *)buf;
    while (len-- > 0U) {
        *p++ = 0U;
    }
}

bool bjq_desfire_ct_equal(const uint8_t *a, const uint8_t *b, size_t len)
{
    if (a == NULL || b == NULL) {
        return false;
    }
    uint8_t diff = 0U;
    for (size_t i = 0U; i < len; i++) {
        diff |= (uint8_t)(a[i] ^ b[i]);
    }
    return (diff == 0U);
}

uint32_t bjq_desfire_crc32_jam(const uint8_t *data, size_t len)
{
    uint32_t crc = 0xFFFFFFFFUL;
    for (size_t i = 0U; i < len; i++) {
        crc ^= (uint32_t)data[i];
        for (int bit = 0; bit < 8; bit++) {
            if ((crc & 1UL) != 0UL) {
                crc = (crc >> 1U) ^ 0xEDB88320UL;
            } else {
                crc >>= 1U;
            }
        }
    }
    return crc;
}

void bjq_desfire_fill_random(uint8_t *buf, size_t len)
{
    if (buf == NULL || len == 0U) {
        return;
    }
#ifdef CONFIG_BJQ_DESFIRE_ENABLE_TEST_HOOKS
    if (s_test_rng_fn != NULL) {
        s_test_rng_fn(buf, len, s_test_rng_ctx);
        return;
    }
#endif
    esp_fill_random(buf, len);
}

static esp_err_t psa_import_aes128(const uint8_t key[16], psa_algorithm_t alg, psa_key_usage_t usage,
                                   psa_key_id_t *out_key_id)
{
    if (psa_crypto_init() != PSA_SUCCESS) {
        return ESP_FAIL;
    }

    psa_key_attributes_t attr = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&attr, PSA_KEY_TYPE_AES);
    psa_set_key_bits(&attr, 128U);
    psa_set_key_usage_flags(&attr, usage);
    psa_set_key_algorithm(&attr, alg);

    psa_status_t st = psa_import_key(&attr, key, 16U, out_key_id);
    psa_reset_key_attributes(&attr);
    return (st == PSA_SUCCESS) ? ESP_OK : ESP_FAIL;
}

static esp_err_t psa_ecb_encrypt_block(psa_key_id_t key_id, const uint8_t in[16], uint8_t out[16])
{
    size_t out_len = 0U;
    psa_status_t st = psa_cipher_encrypt(key_id, PSA_ALG_ECB_NO_PADDING, in, 16U, out, 16U, &out_len);
    return (st == PSA_SUCCESS && out_len == 16U) ? ESP_OK : ESP_FAIL;
}

static void cmac_gf128_double(const uint8_t in[16], uint8_t out[16])
{
    uint8_t carry = 0U;
    for (int i = 15; i >= 0; i--) {
        uint8_t next_carry = (uint8_t)((in[i] & 0x80U) ? 1U : 0U);
        out[i] = (uint8_t)((in[i] << 1U) | carry);
        carry = next_carry;
    }
    if ((in[0] & 0x80U) != 0U) {
        out[15] ^= 0x87U;
    }
}

static void xor16(uint8_t dst[16], const uint8_t a[16], const uint8_t b[16])
{
    for (size_t i = 0U; i < 16U; i++) {
        dst[i] = (uint8_t)(a[i] ^ b[i]);
    }
}

esp_err_t bjq_desfire_aes128_ecb_encrypt(const uint8_t key[16], const uint8_t in[16], uint8_t out[16])
{
    if (key == NULL || in == NULL || out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    psa_key_id_t key_id = 0;
    esp_err_t err = psa_import_aes128(key, PSA_ALG_ECB_NO_PADDING, PSA_KEY_USAGE_ENCRYPT, &key_id);
    if (err != ESP_OK) {
        return err;
    }

    err = psa_ecb_encrypt_block(key_id, in, out);
    (void)psa_destroy_key(key_id);
    return err;
}

esp_err_t bjq_desfire_aes128_cbc_crypt(bool encrypt, const uint8_t key[16], const uint8_t iv[16], const uint8_t *in,
                                       uint8_t *out, size_t len)
{
    if (key == NULL || iv == NULL || in == NULL || out == NULL || len == 0U || (len % 16U) != 0U) {
        return ESP_ERR_INVALID_ARG;
    }

    psa_key_id_t key_id = 0;
    psa_key_usage_t usage = encrypt ? PSA_KEY_USAGE_ENCRYPT : PSA_KEY_USAGE_DECRYPT;
    esp_err_t err = psa_import_aes128(key, PSA_ALG_CBC_NO_PADDING, usage, &key_id);
    if (err != ESP_OK) {
        return err;
    }

    psa_cipher_operation_t op = PSA_CIPHER_OPERATION_INIT;
    psa_status_t st = encrypt ? psa_cipher_encrypt_setup(&op, key_id, PSA_ALG_CBC_NO_PADDING)
                              : psa_cipher_decrypt_setup(&op, key_id, PSA_ALG_CBC_NO_PADDING);
    if (st != PSA_SUCCESS) {
        (void)psa_destroy_key(key_id);
        return ESP_FAIL;
    }

    st = psa_cipher_set_iv(&op, iv, 16U);
    if (st != PSA_SUCCESS) {
        (void)psa_cipher_abort(&op);
        (void)psa_destroy_key(key_id);
        return ESP_FAIL;
    }

    size_t out_len = 0U;
    size_t fin_len = 0U;
    st = psa_cipher_update(&op, in, len, out, len, &out_len);
    if (st == PSA_SUCCESS) {
        st = psa_cipher_finish(&op, out + out_len, len - out_len, &fin_len);
    }

    (void)psa_cipher_abort(&op);
    (void)psa_destroy_key(key_id);

    if (st != PSA_SUCCESS || (out_len + fin_len) != len) {
        return ESP_FAIL;
    }
    return ESP_OK;
}

esp_err_t bjq_desfire_aes128_cmac_iov(const uint8_t key[16], const bjq_desfire_iov_t *iovs, size_t iov_count,
                                      uint8_t out_mac[16])
{
    if (key == NULL || out_mac == NULL || (iov_count > 0U && iovs == NULL)) {
        return ESP_ERR_INVALID_ARG;
    }

    psa_key_id_t key_id = 0;
    esp_err_t err = psa_import_aes128(key, PSA_ALG_ECB_NO_PADDING, PSA_KEY_USAGE_ENCRYPT, &key_id);
    if (err != ESP_OK) {
        return err;
    }

    uint8_t zero[16] = {0};
    uint8_t sub_l[16] = {0};
    uint8_t k1[16] = {0};
    uint8_t k2[16] = {0};
    uint8_t state[16] = {0};
    uint8_t block[16] = {0};
    uint8_t xored[16] = {0};

    err = psa_ecb_encrypt_block(key_id, zero, sub_l);
    if (err != ESP_OK) {
        goto cleanup;
    }
    cmac_gf128_double(sub_l, k1);
    cmac_gf128_double(k1, k2);

    size_t total_len = 0U;
    for (size_t i = 0U; i < iov_count; i++) {
        if (iovs[i].len > 0U && iovs[i].data == NULL) {
            err = ESP_ERR_INVALID_ARG;
            goto cleanup;
        }
        total_len += iovs[i].len;
    }

    size_t pos = 0U;
    size_t processed = 0U;
    for (size_t i = 0U; i < iov_count; i++) {
        size_t off = 0U;
        while (off < iovs[i].len) {
            size_t space = 16U - pos;
            size_t rem = iovs[i].len - off;
            size_t copy_len = (rem < space) ? rem : space;
            memcpy(&block[pos], &iovs[i].data[off], copy_len);
            pos += copy_len;
            off += copy_len;
            processed += copy_len;

            if (pos == 16U && processed < total_len) {
                xor16(xored, state, block);
                err = psa_ecb_encrypt_block(key_id, xored, state);
                if (err != ESP_OK) {
                    goto cleanup;
                }
                pos = 0U;
            }
        }
    }

    if (total_len > 0U && pos == 16U) {
        xor16(block, block, k1);
    } else {
        block[pos] = 0x80U;
        if (pos + 1U < 16U) {
            memset(&block[pos + 1U], 0, 15U - pos);
        }
        xor16(block, block, k2);
    }

    xor16(xored, state, block);
    err = psa_ecb_encrypt_block(key_id, xored, out_mac);

cleanup:
    (void)psa_destroy_key(key_id);
    bjq_desfire_zeroize(sub_l, sizeof(sub_l));
    bjq_desfire_zeroize(k1, sizeof(k1));
    bjq_desfire_zeroize(k2, sizeof(k2));
    bjq_desfire_zeroize(state, sizeof(state));
    bjq_desfire_zeroize(block, sizeof(block));
    bjq_desfire_zeroize(xored, sizeof(xored));
    return err;
}

void bjq_desfire_truncate_cmac(const uint8_t full_mac[16], uint8_t out_mac_t[8])
{
    for (size_t i = 0U; i < 8U; i++) {
        out_mac_t[i] = full_mac[(i * 2U) + 1U];
    }
}

esp_err_t bjq_desfire_an10922_diversify(const uint8_t master_key[16], const uint8_t *div_input, size_t div_input_len,
                                        uint8_t out_key[16])
{
    if (master_key == NULL || div_input == NULL || out_key == NULL || div_input_len == 0U || div_input_len > 31U) {
        return ESP_ERR_INVALID_ARG;
    }

    psa_key_id_t key_id = 0;
    esp_err_t err = psa_import_aes128(master_key, PSA_ALG_ECB_NO_PADDING, PSA_KEY_USAGE_ENCRYPT, &key_id);
    if (err != ESP_OK) {
        return err;
    }

    uint8_t zero[16] = {0};
    uint8_t sub_l[16] = {0};
    uint8_t k1[16] = {0};
    uint8_t k2[16] = {0};
    uint8_t d_buf[32] = {0};
    uint8_t c1[16] = {0};
    uint8_t xored[16] = {0};

    err = psa_ecb_encrypt_block(key_id, zero, sub_l);
    if (err != ESP_OK) {
        goto cleanup;
    }
    cmac_gf128_double(sub_l, k1);
    cmac_gf128_double(k1, k2);

    /* NXP AN10922 Section 2.2.1: D = 0x01 || div_input, always padded to 32 bytes when < 32 bytes. */
    d_buf[0] = 0x01U;
    memcpy(&d_buf[1], div_input, div_input_len);
    size_t d_len = 1U + div_input_len;
    bool padded = (d_len < 32U);
    if (padded) {
        d_buf[d_len] = 0x80U;
    }

    err = psa_ecb_encrypt_block(key_id, &d_buf[0], c1);
    if (err != ESP_OK) {
        goto cleanup;
    }

    xor16(xored, &d_buf[16], padded ? k2 : k1);
    xor16(xored, xored, c1);
    err = psa_ecb_encrypt_block(key_id, xored, out_key);

cleanup:
    (void)psa_destroy_key(key_id);
    bjq_desfire_zeroize(sub_l, sizeof(sub_l));
    bjq_desfire_zeroize(k1, sizeof(k1));
    bjq_desfire_zeroize(k2, sizeof(k2));
    bjq_desfire_zeroize(d_buf, sizeof(d_buf));
    bjq_desfire_zeroize(c1, sizeof(c1));
    bjq_desfire_zeroize(xored, sizeof(xored));
    return err;
}
