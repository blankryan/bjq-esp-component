/*
 * SPDX-FileCopyrightText: 2026 Bojaqu
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "unity.h"
#include "bjq_desfire.h"
#include "bjq_desfire_crypto.h"

typedef struct {
    const uint8_t *expected_tx;
    size_t expected_tx_len;
    const uint8_t *rx_apdu;
    size_t rx_len;
    esp_err_t ret_err;
} mock_apdu_step_t;

typedef struct {
    const mock_apdu_step_t *steps;
    size_t step_count;
    size_t step_idx;
    bool mismatch;
} mock_apdu_ctx_t;

static esp_err_t mock_apdu_transceive(void *transport_ctx, const uint8_t *tx_apdu, size_t tx_len, uint8_t *rx_apdu,
                                      size_t rx_buf_size, size_t *out_rx_len)
{
    mock_apdu_ctx_t *st = (mock_apdu_ctx_t *)transport_ctx;
    if (st == NULL || st->step_idx >= st->step_count) {
        if (st != NULL) {
            st->mismatch = true;
        }
        return ESP_FAIL;
    }

    const mock_apdu_step_t *step = &st->steps[st->step_idx++];
    if (step->expected_tx != NULL) {
        if (tx_len != step->expected_tx_len || memcmp(tx_apdu, step->expected_tx, tx_len) != 0) {
            st->mismatch = true;
            return ESP_FAIL;
        }
    }
    if (step->ret_err != ESP_OK) {
        return step->ret_err;
    }
    if (step->rx_len > rx_buf_size) {
        return ESP_ERR_INVALID_SIZE;
    }
    if (step->rx_len > 0U) {
        memcpy(rx_apdu, step->rx_apdu, step->rx_len);
    }
    *out_rx_len = step->rx_len;
    return ESP_OK;
}

static void fixed_rng_cb(uint8_t *buf, size_t len, void *ctx)
{
    const uint8_t *src = (const uint8_t *)ctx;
    memcpy(buf, src, len);
}

static bool is_all_zero(const uint8_t *buf, size_t len)
{
    for (size_t i = 0U; i < len; i++) {
        if (buf[i] != 0U) {
            return false;
        }
    }
    return true;
}

TEST_CASE("init, deinit, and API argument/state validation", "[bjq_desfire]")
{
    bjq_desfire_handle_t handle = NULL;
    bjq_desfire_config_t cfg = {.transceive = NULL, .transport_ctx = NULL};

    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_desfire_init(NULL, &handle));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_desfire_init(&cfg, &handle));

    cfg.transceive = mock_apdu_transceive;
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_desfire_init(&cfg, NULL));
    TEST_ASSERT_EQUAL(ESP_OK, bjq_desfire_init(&cfg, &handle));
    TEST_ASSERT_NOT_NULL(handle);

    const uint8_t zero_key[16] = {0};
    const uint8_t valid_aid[3] = {0x01U, 0x02U, 0x03U};
    const uint8_t zero_aid[3] = BJQ_DESFIRE_PICC_AID;
    uint8_t buf[16] = {0};
    uint8_t sw2 = 0U;
    bjq_desfire_version_t ver = {0};

    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_desfire_deinit(NULL));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_desfire_clear_session(NULL));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_desfire_get_last_status(NULL, &sw2));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_desfire_get_last_status(handle, NULL));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_desfire_get_version(NULL, &ver));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_desfire_select_application(handle, NULL));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_desfire_auth_ev2_first(handle, 14U, zero_key));

    /* Unauthenticated handle rejects MAC/FULL file access and ChangeKey. */
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE,
                      bjq_desfire_read_data(handle, 0U, 0U, 8U, BJQ_DESFIRE_COMM_FULL, buf, sizeof(buf)));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, bjq_desfire_write_data(handle, 0U, 0U, buf, 8U, BJQ_DESFIRE_COMM_MAC));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, bjq_desfire_change_key(handle, 0U, zero_key, 1U, NULL));

    /* Bounds & AES-only enforcement on enrollment APIs. */
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG,
                      bjq_desfire_create_application(handle, zero_aid, 0x0FU, BJQ_DESFIRE_KEY_SETTINGS2_AES(2U)));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_desfire_create_application(handle, valid_aid, 0x0FU, 0x02U));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG,
                      bjq_desfire_create_std_data_file(handle, 32U, BJQ_DESFIRE_COMM_FULL, 0xEEEEU, 64U));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG,
                      bjq_desfire_create_std_data_file(handle, 0U, BJQ_DESFIRE_COMM_FULL, 0xEEEEU, 0U));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_SIZE,
                      bjq_desfire_read_data(handle, 0U, 0U, 16U, BJQ_DESFIRE_COMM_PLAIN, buf, 8U));

    TEST_ASSERT_EQUAL(ESP_OK, bjq_desfire_deinit(handle));
}

TEST_CASE("RFC 4493 AES-128-CMAC and NXP AN10922 key diversification match official vectors", "[bjq_desfire]")
{
    /* RFC 4493 Test Vectors */
    const uint8_t rfc_key[16] = {
        0x2BU, 0x7EU, 0x15U, 0x16U, 0x28U, 0xAEU, 0xD2U, 0xA6U, 0xABU, 0xF7U, 0x15U, 0x88U, 0x09U, 0xCFU, 0x4FU, 0x3CU,
    };
    const uint8_t exp_empty[16] = {
        0xBBU, 0x1DU, 0x69U, 0x29U, 0xE9U, 0x59U, 0x37U, 0x28U, 0x7FU, 0xA3U, 0x7DU, 0x12U, 0x9BU, 0x75U, 0x67U, 0x46U,
    };
    const uint8_t msg16[16] = {
        0x6BU, 0xC1U, 0xBEU, 0xE2U, 0x2EU, 0x40U, 0x9FU, 0x96U, 0xE9U, 0x3DU, 0x7EU, 0x11U, 0x73U, 0x93U, 0x17U, 0x2AU,
    };
    const uint8_t exp16[16] = {
        0x07U, 0x0AU, 0x16U, 0xB4U, 0x6BU, 0x4DU, 0x41U, 0x44U, 0xF7U, 0x9BU, 0xDDU, 0x9DU, 0xD0U, 0x4AU, 0x28U, 0x7CU,
    };
    const uint8_t msg40[40] = {
        0x6BU, 0xC1U, 0xBEU, 0xE2U, 0x2EU, 0x40U, 0x9FU, 0x96U, 0xE9U, 0x3DU, 0x7EU, 0x11U, 0x73U, 0x93U,
        0x17U, 0x2AU, 0xAEU, 0x2DU, 0x8AU, 0x57U, 0x1EU, 0x03U, 0xACU, 0x9CU, 0x9EU, 0xB7U, 0x6FU, 0xACU,
        0x45U, 0xAFU, 0x8EU, 0x51U, 0x30U, 0xC8U, 0x1CU, 0x46U, 0xA3U, 0x5CU, 0xE4U, 0x11U,
    };
    const uint8_t exp40[16] = {
        0xDFU, 0xA6U, 0x67U, 0x47U, 0xDEU, 0x9AU, 0xE6U, 0x30U, 0x30U, 0xCAU, 0x32U, 0x61U, 0x14U, 0x97U, 0xC8U, 0x27U,
    };

    uint8_t mac[16] = {0};
    TEST_ASSERT_EQUAL(ESP_OK, bjq_desfire_aes128_cmac_iov(rfc_key, NULL, 0U, mac));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(exp_empty, mac, 16U);

    bjq_desfire_iov_t iov16 = {.data = msg16, .len = sizeof(msg16)};
    TEST_ASSERT_EQUAL(ESP_OK, bjq_desfire_aes128_cmac_iov(rfc_key, &iov16, 1U, mac));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(exp16, mac, 16U);

    bjq_desfire_iov_t iov40[2] = {
        {.data = &msg40[0], .len = 19U},
        {.data = &msg40[19], .len = 21U},
    };
    TEST_ASSERT_EQUAL(ESP_OK, bjq_desfire_aes128_cmac_iov(rfc_key, iov40, 2U, mac));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(exp40, mac, 16U);

    /* Official NXP AN10922 Section 2.2.1 AES-128 Key Diversification Vector (17-byte div_input -> padded K2). */
    const uint8_t mk[16] = {
        0x00U, 0x11U, 0x22U, 0x33U, 0x44U, 0x55U, 0x66U, 0x77U, 0x88U, 0x99U, 0xAAU, 0xBBU, 0xCCU, 0xDDU, 0xEEU, 0xFFU,
    };
    const uint8_t div17[] = {
        0x04U, 0x78U, 0x2EU, 0x21U, 0x80U, 0x1DU, 0x80U, 0x30U, 0x42U,
        0xF5U, 0x4EU, 0x58U, 0x50U, 0x20U, 0x41U, 0x62U, 0x75U,
    };
    const uint8_t exp_div17[16] = {
        0xA8U, 0xDDU, 0x63U, 0xA3U, 0xB8U, 0x9DU, 0x54U, 0xB3U, 0x7CU, 0xA8U, 0x02U, 0x47U, 0x3FU, 0xDAU, 0x91U, 0x75U,
    };
    uint8_t out_key[16] = {0};
    TEST_ASSERT_EQUAL(ESP_OK, bjq_desfire_diversify_aes128_key(mk, div17, sizeof(div17), out_key));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(exp_div17, out_key, 16U);

    /* NXP AN10922 31-byte div_input (0x01 || 31B = 32B unpadded K1 path). */
    const uint8_t div31[31] = {
        0x04U, 0x78U, 0x2EU, 0x21U, 0x80U, 0x1DU, 0x80U, 0x30U, 0x42U, 0xF5U, 0x4EU, 0x58U, 0x50U, 0x20U, 0x41U, 0x62U,
        0x75U, 0x01U, 0x02U, 0x03U, 0x04U, 0x05U, 0x06U, 0x07U, 0x08U, 0x09U, 0x0AU, 0x0BU, 0x0CU, 0x0DU, 0x0EU,
    };
    const uint8_t exp_div31[16] = {
        0x74U, 0xE5U, 0x4DU, 0xB0U, 0x25U, 0x2BU, 0x96U, 0xCDU, 0x6EU, 0xD5U, 0xD4U, 0x57U, 0x98U, 0xA1U, 0xB7U, 0x44U,
    };
    TEST_ASSERT_EQUAL(ESP_OK, bjq_desfire_diversify_aes128_key(mk, div31, sizeof(div31), out_key));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(exp_div31, out_key, 16U);

    /* Bounds enforcement */
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_desfire_diversify_aes128_key(mk, div17, 0U, out_key));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_desfire_diversify_aes128_key(mk, div31, 32U, out_key));
}

TEST_CASE("NXP AN12196 AuthenticateEV2First, CommMode.Full/MAC I/O, and ChangeKey", "[bjq_desfire]")
{
    const uint8_t key0[16] = {0};
    uint8_t fixed_rnda[16] = {
        0xA5U, 0xA4U, 0xA3U, 0xA2U, 0xA1U, 0xA0U, 0x9FU, 0x9EU, 0x9DU, 0x9CU, 0x9BU, 0x9AU, 0x99U, 0x98U, 0x97U, 0x96U,
    };
    bjq_desfire_test_set_rng(fixed_rng_cb, fixed_rnda);

    /* Step 1: AuthenticateEV2First (0x71) */
    const uint8_t tx_auth1[] = {0x90U, 0x71U, 0x00U, 0x00U, 0x02U, 0x00U, 0x00U, 0x00U};
    const uint8_t rx_auth1[] = {
        0x7CU, 0x76U, 0xCDU, 0x23U, 0xA6U, 0x1DU, 0xB0U, 0x89U, 0xE2U,
        0x87U, 0xE2U, 0x2AU, 0xC4U, 0x6BU, 0x4AU, 0x61U, 0x91U, 0xAFU,
    };
    const uint8_t tx_auth2[] = {
        0x90U, 0xAFU, 0x00U, 0x00U, 0x20U, 0x3FU, 0x27U, 0xDAU, 0x92U, 0xBFU, 0xF1U, 0x52U, 0xD8U,
        0x21U, 0xEDU, 0xB5U, 0x18U, 0xD1U, 0x37U, 0x75U, 0x68U, 0x52U, 0x51U, 0xDEU, 0x11U, 0x77U,
        0x74U, 0x60U, 0x49U, 0x82U, 0x13U, 0x36U, 0x7CU, 0x42U, 0x36U, 0xE8U, 0x41U, 0x00U,
    };
    const uint8_t rx_auth2[] = {
        0x0AU, 0xF9U, 0x14U, 0x52U, 0x5BU, 0xB1U, 0x76U, 0xB5U, 0x2FU, 0x17U, 0x02U, 0x9AU,
        0xCAU, 0xA3U, 0x07U, 0xAAU, 0x13U, 0xEDU, 0x27U, 0xD7U, 0x1DU, 0xEDU, 0x59U, 0x81U,
        0x3DU, 0xD8U, 0xB7U, 0xBAU, 0xF2U, 0x8FU, 0xD2U, 0xD9U, 0x91U, 0x00U,
    };

    /* Step 2: CommMode.Full WriteData(file=1, off=0, len=16, "BOJAQU_CRED_0001") at CmdCtr=0 */
    const uint8_t tx_write_full[] = {
        0x90U, 0x3DU, 0x00U, 0x00U, 0x2FU, 0x01U, 0x00U, 0x00U, 0x00U, 0x10U, 0x00U, 0x00U, 0xA3U, 0xF9U,
        0xBAU, 0x58U, 0x60U, 0xF5U, 0x89U, 0x77U, 0x16U, 0xF8U, 0xABU, 0x86U, 0x02U, 0x68U, 0x0FU, 0xDBU,
        0x46U, 0x1BU, 0x0EU, 0x89U, 0xB2U, 0x37U, 0xD1U, 0x82U, 0xCEU, 0x5DU, 0x8AU, 0x8CU, 0x81U, 0xD9U,
        0x0FU, 0x5DU, 0x59U, 0x76U, 0x10U, 0x8AU, 0xCDU, 0x82U, 0x3AU, 0xF5U, 0x00U,
    };
    const uint8_t rx_write_full[] = {0x14U, 0x83U, 0xCCU, 0x2BU, 0xD6U, 0xD7U, 0x6DU, 0x66U, 0x91U, 0x00U};

    /* Step 3: CommMode.Full ReadData(file=1, off=0, len=16) at CmdCtr=1 */
    const uint8_t tx_read_full[] = {
        0x90U, 0xBDU, 0x00U, 0x00U, 0x0FU, 0x01U, 0x00U, 0x00U, 0x00U, 0x10U, 0x00U,
        0x00U, 0x78U, 0xADU, 0x2BU, 0x89U, 0x92U, 0xD9U, 0x4EU, 0xE7U, 0x00U,
    };
    const uint8_t rx_read_full[] = {
        0xC7U, 0xBAU, 0xE8U, 0x96U, 0x24U, 0xEBU, 0x22U, 0xEFU, 0x82U, 0x61U, 0x76U, 0x4FU, 0x57U, 0xBAU,
        0xA5U, 0x7EU, 0x93U, 0xF8U, 0x22U, 0x9DU, 0x96U, 0x25U, 0xFFU, 0xB8U, 0x29U, 0x30U, 0xBEU, 0xD8U,
        0x06U, 0x33U, 0x0CU, 0x09U, 0x6EU, 0x30U, 0x19U, 0x1FU, 0x9AU, 0xC1U, 0xB1U, 0x9FU, 0x91U, 0x00U,
    };

    /* Step 4: CommMode.MAC ReadData(file=2, off=0, len=8) at CmdCtr=2 */
    const uint8_t tx_read_mac[] = {
        0x90U, 0xBDU, 0x00U, 0x00U, 0x0FU, 0x02U, 0x00U, 0x00U, 0x00U, 0x08U, 0x00U,
        0x00U, 0x84U, 0x66U, 0xF0U, 0xECU, 0x02U, 0xD8U, 0xC9U, 0xDBU, 0x00U,
    };
    const uint8_t rx_read_mac[] = {
        0x01U, 0x02U, 0x03U, 0x04U, 0x05U, 0x06U, 0x07U, 0x08U, 0xD5U,
        0x73U, 0xDAU, 0x73U, 0x89U, 0xB7U, 0xBCU, 0x15U, 0x91U, 0x00U,
    };

    /* Step 5: ChangeKey(key_no=1, new_key=01..10, ver=1, old_key=00..00) at CmdCtr=3 */
    const uint8_t tx_change_key[] = {
        0x90U, 0xC4U, 0x00U, 0x00U, 0x29U, 0x01U, 0x39U, 0x6EU, 0xBBU, 0xFFU, 0x53U, 0x54U, 0xF8U, 0xFDU, 0xC1U, 0x72U,
        0x6FU, 0xB5U, 0x47U, 0x71U, 0x1EU, 0xEEU, 0x96U, 0x70U, 0x66U, 0xCAU, 0x79U, 0x61U, 0x56U, 0xC8U, 0x06U, 0xB1U,
        0x50U, 0xCFU, 0x88U, 0x5BU, 0x16U, 0xF6U, 0xFDU, 0x0DU, 0x0DU, 0x8EU, 0xE2U, 0x1AU, 0x35U, 0x07U, 0x00U,
    };
    const uint8_t rx_change_key[] = {0x33U, 0xC0U, 0xA4U, 0x19U, 0xE8U, 0x69U, 0x50U, 0x5AU, 0x91U, 0x00U};

    const mock_apdu_step_t steps[] = {
        {tx_auth1, sizeof(tx_auth1), rx_auth1, sizeof(rx_auth1), ESP_OK},
        {tx_auth2, sizeof(tx_auth2), rx_auth2, sizeof(rx_auth2), ESP_OK},
        {tx_write_full, sizeof(tx_write_full), rx_write_full, sizeof(rx_write_full), ESP_OK},
        {tx_read_full, sizeof(tx_read_full), rx_read_full, sizeof(rx_read_full), ESP_OK},
        {tx_read_mac, sizeof(tx_read_mac), rx_read_mac, sizeof(rx_read_mac), ESP_OK},
        {tx_change_key, sizeof(tx_change_key), rx_change_key, sizeof(rx_change_key), ESP_OK},
    };
    mock_apdu_ctx_t io_ctx = {.steps = steps, .step_count = sizeof(steps) / sizeof(steps[0])};
    bjq_desfire_config_t cfg = {.transceive = mock_apdu_transceive, .transport_ctx = &io_ctx};
    bjq_desfire_handle_t handle = NULL;
    TEST_ASSERT_EQUAL(ESP_OK, bjq_desfire_init(&cfg, &handle));

    TEST_ASSERT_EQUAL(ESP_OK, bjq_desfire_auth_ev2_first(handle, 0U, key0));

    const uint8_t exp_enc[16] = {
        0x46U, 0xD1U, 0x47U, 0xE9U, 0xB8U, 0x12U, 0x1CU, 0xF6U, 0x78U, 0x1EU, 0x5CU, 0xCCU, 0x8BU, 0xF4U, 0x2FU, 0xACU,
    };
    const uint8_t exp_mac[16] = {
        0xE3U, 0x46U, 0x6DU, 0xAFU, 0x96U, 0x11U, 0xA3U, 0x00U, 0x35U, 0x66U, 0x1BU, 0x3CU, 0x0EU, 0x70U, 0xB0U, 0x17U,
    };
    const uint8_t exp_ti[4] = {0x11U, 0x22U, 0x33U, 0x44U};
    uint8_t got_enc[16] = {0};
    uint8_t got_mac[16] = {0};
    uint8_t got_ti[4] = {0};
    uint16_t got_ctr = 99U;

    TEST_ASSERT_TRUE(bjq_desfire_test_get_session_debug(handle, got_enc, got_mac, got_ti, &got_ctr));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(exp_enc, got_enc, 16U);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(exp_mac, got_mac, 16U);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(exp_ti, got_ti, 4U);
    TEST_ASSERT_EQUAL(0U, got_ctr);

    const uint8_t cred[16] = {'B', 'O', 'J', 'A', 'Q', 'U', '_', 'C', 'R', 'E', 'D', '_', '0', '0', '0', '1'};
    TEST_ASSERT_EQUAL(ESP_OK, bjq_desfire_write_data(handle, 1U, 0U, cred, sizeof(cred), BJQ_DESFIRE_COMM_FULL));

    uint8_t read_back[16] = {0};
    esp_err_t rd_err = bjq_desfire_read_data(handle, 1U, 0U, 16U, BJQ_DESFIRE_COMM_FULL, read_back, sizeof(read_back));
    TEST_ASSERT_EQUAL(ESP_OK, rd_err);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(cred, read_back, 16U);

    uint8_t mac_data[8] = {0};
    const uint8_t exp_mac_data[8] = {0x01U, 0x02U, 0x03U, 0x04U, 0x05U, 0x06U, 0x07U, 0x08U};
    TEST_ASSERT_EQUAL(ESP_OK,
                      bjq_desfire_read_data(handle, 2U, 0U, 8U, BJQ_DESFIRE_COMM_MAC, mac_data, sizeof(mac_data)));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(exp_mac_data, mac_data, 8U);

    const uint8_t new_key[16] = {
        0x01U, 0x02U, 0x03U, 0x04U, 0x05U, 0x06U, 0x07U, 0x08U, 0x09U, 0x0AU, 0x0BU, 0x0CU, 0x0DU, 0x0EU, 0x0FU, 0x10U,
    };
    TEST_ASSERT_EQUAL(ESP_OK, bjq_desfire_change_key(handle, 1U, new_key, 0x01U, key0));
    TEST_ASSERT_TRUE(bjq_desfire_test_get_session_debug(handle, NULL, NULL, NULL, &got_ctr));
    TEST_ASSERT_EQUAL(4U, got_ctr);
    TEST_ASSERT_FALSE(io_ctx.mismatch);
    TEST_ASSERT_EQUAL(io_ctx.step_count, io_ctx.step_idx);

    TEST_ASSERT_EQUAL(ESP_OK, bjq_desfire_clear_session(handle));
    TEST_ASSERT_FALSE(bjq_desfire_test_get_session_debug(handle, got_enc, got_mac, got_ti, &got_ctr));
    TEST_ASSERT_TRUE(is_all_zero(got_enc, sizeof(got_enc)));
    TEST_ASSERT_TRUE(is_all_zero(got_mac, sizeof(got_mac)));
    TEST_ASSERT_TRUE(is_all_zero(got_ti, sizeof(got_ti)));
    TEST_ASSERT_EQUAL(0U, got_ctr);

    TEST_ASSERT_EQUAL(ESP_OK, bjq_desfire_deinit(handle));
    bjq_desfire_test_set_rng(NULL, NULL);
}

TEST_CASE("GetVersion 3-frame 0xAF, CreateApplication, CreateStdDataFile, and multi-frame WriteData", "[bjq_desfire]")
{
    const uint8_t tx_ver1[] = {0x90U, 0x60U, 0x00U, 0x00U, 0x00U};
    const uint8_t rx_ver1[] = {0x04U, 0x01U, 0x01U, 0x12U, 0x00U, 0x18U, 0x05U, 0x91U, 0xAFU};
    const uint8_t tx_af[] = {0x90U, 0xAFU, 0x00U, 0x00U, 0x00U};
    const uint8_t rx_ver2[] = {0x04U, 0x01U, 0x01U, 0x02U, 0x00U, 0x18U, 0x05U, 0x91U, 0xAFU};
    const uint8_t rx_ver3[] = {
        0x04U, 0x78U, 0x2EU, 0x21U, 0x80U, 0x1DU, 0x80U, 0xA1U, 0xB2U, 0xC3U, 0xD4U, 0xE5U, 0x24U, 0x26U, 0x91U, 0x00U,
    };

    const uint8_t tx_create_app[] = {0x90U, 0xCAU, 0x00U, 0x00U, 0x05U, 0x30U, 0x42U, 0xF5U, 0x0FU, 0x82U, 0x00U};
    const uint8_t rx_ok[] = {0x91U, 0x00U};

    /* CreateStdDataFile: file=1, Full(0x03), AR(R=1,W=2,RW=3,Chg=0 -> 0x1230 -> LE 30 12), size=64 (40 00 00) */
    const uint8_t tx_create_file[] = {
        0x90U, 0xCDU, 0x00U, 0x00U, 0x07U, 0x01U, 0x03U, 0x30U, 0x12U, 0x40U, 0x00U, 0x00U, 0x00U,
    };

    /* 70-byte Plain WriteData -> total 77B (7B header + 70B data) -> chunk1 59B (0x3D -> 91 AF), chunk2 18B (0xAF) */
    const uint8_t rx_more[] = {0x91U, 0xAFU};
    const mock_apdu_step_t steps[] = {
        {tx_ver1, sizeof(tx_ver1), rx_ver1, sizeof(rx_ver1), ESP_OK},
        {tx_af, sizeof(tx_af), rx_ver2, sizeof(rx_ver2), ESP_OK},
        {tx_af, sizeof(tx_af), rx_ver3, sizeof(rx_ver3), ESP_OK},
        {tx_create_app, sizeof(tx_create_app), rx_ok, sizeof(rx_ok), ESP_OK},
        {tx_create_file, sizeof(tx_create_file), rx_ok, sizeof(rx_ok), ESP_OK},
        {NULL, 0U, rx_more, sizeof(rx_more), ESP_OK},
        {NULL, 0U, rx_ok, sizeof(rx_ok), ESP_OK},
    };
    mock_apdu_ctx_t io_ctx = {.steps = steps, .step_count = sizeof(steps) / sizeof(steps[0])};
    bjq_desfire_config_t cfg = {.transceive = mock_apdu_transceive, .transport_ctx = &io_ctx};
    bjq_desfire_handle_t handle = NULL;
    TEST_ASSERT_EQUAL(ESP_OK, bjq_desfire_init(&cfg, &handle));

    bjq_desfire_version_t ver = {0};
    TEST_ASSERT_EQUAL(ESP_OK, bjq_desfire_get_version(handle, &ver));
    TEST_ASSERT_EQUAL_HEX8(0x04U, ver.hw_vendor_id);
    TEST_ASSERT_EQUAL_HEX8(0x12U, ver.hw_major_version);
    TEST_ASSERT_EQUAL_HEX8(0x18U, ver.hw_storage_size);
    TEST_ASSERT_EQUAL_HEX8(0x24U, ver.prod_week);
    TEST_ASSERT_EQUAL_HEX8(0x26U, ver.prod_year);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(rx_ver3, ver.uid, 7U);

    const uint8_t aid[3] = {0x30U, 0x42U, 0xF5U};
    TEST_ASSERT_EQUAL(ESP_OK, bjq_desfire_create_application(handle, aid, 0x0FU, BJQ_DESFIRE_KEY_SETTINGS2_AES(2U)));
    esp_err_t file_err = bjq_desfire_create_std_data_file(handle, 1U, BJQ_DESFIRE_COMM_FULL,
                                                          BJQ_DESFIRE_ACCESS_RIGHTS(1U, 2U, 3U, 0U), 64U);
    TEST_ASSERT_EQUAL(ESP_OK, file_err);

    uint8_t bulk[70] = {0};
    memset(bulk, 0x5AU, sizeof(bulk));
    TEST_ASSERT_EQUAL(ESP_OK, bjq_desfire_write_data(handle, 1U, 0U, bulk, sizeof(bulk), BJQ_DESFIRE_COMM_PLAIN));
    TEST_ASSERT_FALSE(io_ctx.mismatch);
    TEST_ASSERT_EQUAL(io_ctx.step_count, io_ctx.step_idx);

    TEST_ASSERT_EQUAL(ESP_OK, bjq_desfire_deinit(handle));
}

TEST_CASE("negative security: bad RndA', tampered CMAC, and counter desync reject and zeroize", "[bjq_desfire]")
{
    const uint8_t key0[16] = {0};
    uint8_t fixed_rnda[16] = {
        0xA5U, 0xA4U, 0xA3U, 0xA2U, 0xA1U, 0xA0U, 0x9FU, 0x9EU, 0x9DU, 0x9CU, 0x9BU, 0x9AU, 0x99U, 0x98U, 0x97U, 0x96U,
    };
    bjq_desfire_test_set_rng(fixed_rng_cb, fixed_rnda);

    const uint8_t rx_auth1[] = {
        0x7CU, 0x76U, 0xCDU, 0x23U, 0xA6U, 0x1DU, 0xB0U, 0x89U, 0xE2U,
        0x87U, 0xE2U, 0x2AU, 0xC4U, 0x6BU, 0x4AU, 0x61U, 0x91U, 0xAFU,
    };
    /* Flip 1 bit in rx_auth2 ciphertext so decrypted RndA' mismatches. */
    uint8_t rx_auth2_bad[] = {
        0x0AU, 0xF9U, 0x14U, 0x52U, 0x5BU, 0xB1U, 0x76U, 0xB5U, 0x2FU, 0x17U, 0x02U, 0x9AU,
        0xCAU, 0xA3U, 0x07U, 0xAAU, 0x13U, 0xEDU, 0x27U, 0xD7U, 0x1DU, 0xEDU, 0x59U, 0x81U,
        0x3DU, 0xD8U, 0xB7U, 0xBAU, 0xF2U, 0x8FU, 0xD2U, 0xD8U, 0x91U, 0x00U,
    };

    const mock_apdu_step_t bad_auth_steps[] = {
        {NULL, 0U, rx_auth1, sizeof(rx_auth1), ESP_OK},
        {NULL, 0U, rx_auth2_bad, sizeof(rx_auth2_bad), ESP_OK},
    };
    mock_apdu_ctx_t bad_ctx = {.steps = bad_auth_steps, .step_count = 2U};
    bjq_desfire_config_t cfg = {.transceive = mock_apdu_transceive, .transport_ctx = &bad_ctx};
    bjq_desfire_handle_t handle = NULL;
    TEST_ASSERT_EQUAL(ESP_OK, bjq_desfire_init(&cfg, &handle));

    TEST_ASSERT_EQUAL(ESP_ERR_NOT_ALLOWED, bjq_desfire_auth_ev2_first(handle, 0U, key0));
    uint8_t got_enc[16] = {0};
    uint8_t got_mac[16] = {0};
    uint8_t got_ti[4] = {0};
    TEST_ASSERT_FALSE(bjq_desfire_test_get_session_debug(handle, got_enc, got_mac, got_ti, NULL));
    TEST_ASSERT_TRUE(is_all_zero(got_enc, sizeof(got_enc)));
    TEST_ASSERT_TRUE(is_all_zero(got_mac, sizeof(got_mac)));
    TEST_ASSERT_EQUAL(ESP_OK, bjq_desfire_deinit(handle));

    /* Tampered response CMAC on WriteData Full invalidates & zeroizes session. */
    const uint8_t rx_auth2_ok[] = {
        0x0AU, 0xF9U, 0x14U, 0x52U, 0x5BU, 0xB1U, 0x76U, 0xB5U, 0x2FU, 0x17U, 0x02U, 0x9AU,
        0xCAU, 0xA3U, 0x07U, 0xAAU, 0x13U, 0xEDU, 0x27U, 0xD7U, 0x1DU, 0xEDU, 0x59U, 0x81U,
        0x3DU, 0xD8U, 0xB7U, 0xBAU, 0xF2U, 0x8FU, 0xD2U, 0xD9U, 0x91U, 0x00U,
    };
    const uint8_t rx_write_bad_mac[] = {0x14U, 0x83U, 0xCCU, 0x2BU, 0xD6U, 0xD7U, 0x6DU, 0x67U, 0x91U, 0x00U};
    const mock_apdu_step_t tamper_steps[] = {
        {NULL, 0U, rx_auth1, sizeof(rx_auth1), ESP_OK},
        {NULL, 0U, rx_auth2_ok, sizeof(rx_auth2_ok), ESP_OK},
        {NULL, 0U, rx_write_bad_mac, sizeof(rx_write_bad_mac), ESP_OK},
    };
    mock_apdu_ctx_t tamper_ctx = {.steps = tamper_steps, .step_count = 3U};
    cfg.transport_ctx = &tamper_ctx;
    TEST_ASSERT_EQUAL(ESP_OK, bjq_desfire_init(&cfg, &handle));
    TEST_ASSERT_EQUAL(ESP_OK, bjq_desfire_auth_ev2_first(handle, 0U, key0));

    const uint8_t cred[16] = {'B', 'O', 'J', 'A', 'Q', 'U', '_', 'C', 'R', 'E', 'D', '_', '0', '0', '0', '1'};
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_MAC,
                      bjq_desfire_write_data(handle, 1U, 0U, cred, sizeof(cred), BJQ_DESFIRE_COMM_FULL));
    TEST_ASSERT_FALSE(bjq_desfire_test_get_session_debug(handle, got_enc, got_mac, got_ti, NULL));
    TEST_ASSERT_TRUE(is_all_zero(got_enc, sizeof(got_enc)));
    TEST_ASSERT_TRUE(is_all_zero(got_mac, sizeof(got_mac)));
    TEST_ASSERT_TRUE(is_all_zero(got_ti, sizeof(got_ti)));

    TEST_ASSERT_EQUAL(ESP_OK, bjq_desfire_deinit(handle));

    /* Counter desync: card replies with MAC computed for CmdCtr=3 instead of CmdCtr=1. */
    const uint8_t rx_desync_mac[] = {
        0x01U, 0x02U, 0x03U, 0x04U, 0x05U, 0x06U, 0x07U, 0x08U, 0xD5U,
        0x73U, 0xDAU, 0x73U, 0x89U, 0xB7U, 0xBCU, 0x15U, 0x91U, 0x00U,
    };
    const mock_apdu_step_t desync_steps[] = {
        {NULL, 0U, rx_auth1, sizeof(rx_auth1), ESP_OK},
        {NULL, 0U, rx_auth2_ok, sizeof(rx_auth2_ok), ESP_OK},
        {NULL, 0U, rx_desync_mac, sizeof(rx_desync_mac), ESP_OK},
    };
    mock_apdu_ctx_t desync_ctx = {.steps = desync_steps, .step_count = 3U};
    cfg.transport_ctx = &desync_ctx;
    TEST_ASSERT_EQUAL(ESP_OK, bjq_desfire_init(&cfg, &handle));
    TEST_ASSERT_EQUAL(ESP_OK, bjq_desfire_auth_ev2_first(handle, 0U, key0));

    uint8_t out_buf[8] = {0};
    esp_err_t desync_err = bjq_desfire_read_data(handle, 2U, 0U, 8U, BJQ_DESFIRE_COMM_MAC, out_buf, sizeof(out_buf));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_MAC, desync_err);
    TEST_ASSERT_FALSE(bjq_desfire_test_get_session_debug(handle, got_enc, got_mac, got_ti, NULL));
    TEST_ASSERT_TRUE(is_all_zero(got_enc, sizeof(got_enc)));
    TEST_ASSERT_TRUE(is_all_zero(got_mac, sizeof(got_mac)));
    TEST_ASSERT_EQUAL(ESP_OK, bjq_desfire_deinit(handle));

    /* Same-key ChangeKey (old_key == NULL) succeeds and auto-clears/zeroizes the session. */
    const uint8_t rx_ok_only[] = {0x91U, 0x00U};
    const mock_apdu_step_t self_ck_steps[] = {
        {NULL, 0U, rx_auth1, sizeof(rx_auth1), ESP_OK},
        {NULL, 0U, rx_auth2_ok, sizeof(rx_auth2_ok), ESP_OK},
        {NULL, 0U, rx_ok_only, sizeof(rx_ok_only), ESP_OK},
    };
    mock_apdu_ctx_t self_ck_ctx = {.steps = self_ck_steps, .step_count = 3U};
    cfg.transport_ctx = &self_ck_ctx;
    TEST_ASSERT_EQUAL(ESP_OK, bjq_desfire_init(&cfg, &handle));
    TEST_ASSERT_EQUAL(ESP_OK, bjq_desfire_auth_ev2_first(handle, 0U, key0));

    const uint8_t replacement_key[16] = {
        0x10U, 0x11U, 0x12U, 0x13U, 0x14U, 0x15U, 0x16U, 0x17U, 0x18U, 0x19U, 0x1AU, 0x1BU, 0x1CU, 0x1DU, 0x1EU, 0x1FU,
    };
    TEST_ASSERT_EQUAL(ESP_OK, bjq_desfire_change_key(handle, 0U, replacement_key, 0x02U, NULL));
    TEST_ASSERT_FALSE(bjq_desfire_test_get_session_debug(handle, got_enc, got_mac, got_ti, NULL));
    TEST_ASSERT_TRUE(is_all_zero(got_enc, sizeof(got_enc)));
    TEST_ASSERT_TRUE(is_all_zero(got_mac, sizeof(got_mac)));
    TEST_ASSERT_EQUAL(ESP_OK, bjq_desfire_deinit(handle));

    bjq_desfire_test_set_rng(NULL, NULL);
}

void app_main(void)
{
    UNITY_BEGIN();
    unity_run_all_tests();
    UNITY_END();
}
