/*
 * SPDX-FileCopyrightText: 2026 Bojaqu
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "unity.h"
#include "bjq_mfrc522.h"
#include "bjq_mfrc522_isodep_priv.h"

static esp_err_t dummy_hw_reset_cb(bool assert_reset, void *user_ctx)
{
    (void)assert_reset;
    (void)user_ctx;
    return ESP_OK;
}

typedef struct {
    const uint8_t *expected_tx;
    size_t expected_tx_len;
    const uint8_t *rx_data;
    size_t rx_len;
    esp_err_t ret_err;
    uint32_t min_expected_timeout_ms;
} mock_frame_step_t;

typedef struct {
    const mock_frame_step_t *steps;
    size_t step_count;
    size_t step_idx;
    uint32_t last_timeout_ms;
    bool mismatch;
} mock_isodep_io_ctx_t;

static esp_err_t mock_isodep_transceive(void *ctx, const uint8_t *tx_frame, size_t tx_len, uint8_t *rx_frame,
                                        size_t *rx_len, uint32_t timeout_ms)
{
    mock_isodep_io_ctx_t *st = (mock_isodep_io_ctx_t *)ctx;
    st->last_timeout_ms = timeout_ms;
    if (st->step_idx >= st->step_count) {
        st->mismatch = true;
        return ESP_FAIL;
    }

    const mock_frame_step_t *step = &st->steps[st->step_idx++];
    if (step->expected_tx != NULL) {
        if (tx_len != step->expected_tx_len || memcmp(tx_frame, step->expected_tx, tx_len) != 0) {
            st->mismatch = true;
            return ESP_FAIL;
        }
    }
    if (step->min_expected_timeout_ms > 0U && timeout_ms < step->min_expected_timeout_ms) {
        st->mismatch = true;
        return ESP_FAIL;
    }
    if (step->ret_err != ESP_OK) {
        return step->ret_err;
    }
    if (step->rx_len > *rx_len) {
        return ESP_ERR_INVALID_SIZE;
    }
    if (step->rx_len > 0U) {
        memcpy(rx_frame, step->rx_data, step->rx_len);
    }
    *rx_len = step->rx_len;
    return ESP_OK;
}

TEST_CASE("init rejects null and invalid arguments", "[bjq_mfrc522]")
{
    bjq_mfrc522_handle_t handle = NULL;
    bjq_mfrc522_config_t cfg = {
        .spi_host = SPI2_HOST,
        .cs_io_num = GPIO_NUM_NC,
        .rst_io_num = GPIO_NUM_NC,
        .spi_clock_hz = 0,
        .timeout_ms = 0,
    };

    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_mfrc522_init(NULL, &handle));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_mfrc522_init(&cfg, NULL));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_mfrc522_init(&cfg, &handle));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_mfrc522_deinit(NULL));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_mfrc522_get_config(NULL, &cfg));

    /* Native rst_io_num and external hw_reset_cb are mutually exclusive. */
    cfg.cs_io_num = GPIO_NUM_4;
    cfg.rst_io_num = GPIO_NUM_5;
    cfg.hw_reset_cb = dummy_hw_reset_cb;
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_mfrc522_init(&cfg, &handle));
}

TEST_CASE("init rejects spi clock above MFRC522 datasheet limit", "[bjq_mfrc522]")
{
    bjq_mfrc522_handle_t handle = NULL;
    bjq_mfrc522_config_t cfg = {
        .spi_host = SPI2_HOST,
        .cs_io_num = GPIO_NUM_4,
        .rst_io_num = GPIO_NUM_NC,
        .spi_clock_hz = 20000000,
        .timeout_ms = 100,
    };

    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_mfrc522_init(&cfg, &handle));
}

TEST_CASE("protocol and register APIs reject null handles and invalid arguments", "[bjq_mfrc522]")
{
    uint8_t byte = 0;
    uint8_t buf[4] = {0};
    uint8_t block[BJQ_MFRC522_MIFARE_BLOCK_SIZE] = {0};
    bool present = false;
    size_t rx_len = 0;
    bjq_mfrc522_uid_t uid = {.bytes = {0x01, 0x02, 0x03, 0x04}, .size = 4, .sak = 0x08};
    bjq_mfrc522_mifare_key_t key = {.bytes = BJQ_MFRC522_MIFARE_DEFAULT_KEY};
    bjq_mfrc522_isodep_t session = {0};

    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_mfrc522_reset(NULL));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_mfrc522_set_hw_reset_cb(NULL, dummy_hw_reset_cb, NULL));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_mfrc522_read_version(NULL, &byte));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_mfrc522_set_antenna(NULL, true));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_mfrc522_set_rx_gain(NULL, BJQ_MFRC522_RX_GAIN_33DB));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_mfrc522_write_reg(NULL, 0x01U, 0x00U));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_mfrc522_write_reg_buf(NULL, 0x09U, buf, sizeof(buf)));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_mfrc522_read_reg(NULL, 0x37U, &byte));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_mfrc522_read_reg_buf(NULL, 0x09U, buf, sizeof(buf)));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_mfrc522_set_reg_bits(NULL, 0x14U, 0x03U));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_mfrc522_clear_reg_bits(NULL, 0x14U, 0x03U));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_mfrc522_is_new_card_present(NULL, &present));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_mfrc522_wakeup_card(NULL, &present));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_mfrc522_read_card_uid(NULL, &uid));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_mfrc522_halt_card(NULL));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_mfrc522_stop_crypto(NULL));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG,
                      bjq_mfrc522_mifare_authenticate(NULL, BJQ_MFRC522_MIFARE_KEY_A, 4U, &key, &uid));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_mfrc522_mifare_read_block(NULL, 4U, block));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_mfrc522_mifare_write_block(NULL, 4U, block));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_mfrc522_mifare_write_block_raw(NULL, 4U, block));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG,
                      bjq_mfrc522_isodep_rats(NULL, BJQ_MFRC522_ISODEP_FSDI_DEFAULT, 0U, &session));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG,
                      bjq_mfrc522_isodep_transceive(NULL, &session, buf, sizeof(buf), buf, sizeof(buf), &rx_len));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_mfrc522_isodep_deselect(NULL, &session));
}

TEST_CASE("get_picc_type decodes standard ISO14443A SAK values", "[bjq_mfrc522]")
{
    TEST_ASSERT_EQUAL(BJQ_MFRC522_PICC_MIFARE_1K, bjq_mfrc522_get_picc_type(0x08U));
    TEST_ASSERT_EQUAL(BJQ_MFRC522_PICC_MIFARE_4K, bjq_mfrc522_get_picc_type(0x18U));
    TEST_ASSERT_EQUAL(BJQ_MFRC522_PICC_MIFARE_ULTRALIGHT, bjq_mfrc522_get_picc_type(0x00U));
    TEST_ASSERT_EQUAL(BJQ_MFRC522_PICC_MIFARE_MINI, bjq_mfrc522_get_picc_type(0x09U));
    TEST_ASSERT_EQUAL(BJQ_MFRC522_PICC_ISO_14443_4, bjq_mfrc522_get_picc_type(0x20U));
    TEST_ASSERT_EQUAL(BJQ_MFRC522_PICC_ISO_14443_4, bjq_mfrc522_get_picc_type(0x28U));
    TEST_ASSERT_EQUAL(BJQ_MFRC522_PICC_ISO_14443_4, bjq_mfrc522_get_picc_type(0x38U));
    TEST_ASSERT_EQUAL(BJQ_MFRC522_PICC_NOT_COMPLETE, bjq_mfrc522_get_picc_type(0x04U));
    TEST_ASSERT_EQUAL(BJQ_MFRC522_PICC_UNKNOWN, bjq_mfrc522_get_picc_type(0x7FU));
    TEST_ASSERT_NOT_NULL(bjq_mfrc522_picc_type_name(BJQ_MFRC522_PICC_MIFARE_1K));
    TEST_ASSERT_NOT_NULL(bjq_mfrc522_picc_type_name(BJQ_MFRC522_PICC_UNKNOWN));
}

TEST_CASE("uid_to_hex formats 4, 7, and 10 byte UIDs and enforces bounds", "[bjq_mfrc522]")
{
    char out[BJQ_MFRC522_UID_HEX_STR_MIN_LEN] = {0};

    bjq_mfrc522_uid_t uid4 = {
        .bytes = {0xDE, 0xAD, 0xBE, 0xEF},
        .size = 4,
        .sak = 0x08,
    };
    TEST_ASSERT_EQUAL(ESP_OK, bjq_mfrc522_uid_to_hex(&uid4, out, sizeof(out)));
    TEST_ASSERT_EQUAL_STRING("DE:AD:BE:EF", out);
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_SIZE, bjq_mfrc522_uid_to_hex(&uid4, out, 11));

    bjq_mfrc522_uid_t uid7 = {
        .bytes = {0x04, 0xA1, 0xB2, 0xC3, 0xD4, 0xE5, 0xF6},
        .size = 7,
        .sak = 0x00,
    };
    TEST_ASSERT_EQUAL(ESP_OK, bjq_mfrc522_uid_to_hex(&uid7, out, sizeof(out)));
    TEST_ASSERT_EQUAL_STRING("04:A1:B2:C3:D4:E5:F6", out);

    bjq_mfrc522_uid_t uid10 = {
        .bytes = {0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A},
        .size = 10,
        .sak = 0x20,
    };
    TEST_ASSERT_EQUAL(ESP_OK, bjq_mfrc522_uid_to_hex(&uid10, out, sizeof(out)));
    TEST_ASSERT_EQUAL_STRING("01:02:03:04:05:06:07:08:09:0A", out);

    bjq_mfrc522_uid_t bad = {.size = 5};
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_mfrc522_uid_to_hex(&bad, out, sizeof(out)));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_mfrc522_uid_to_hex(NULL, out, sizeof(out)));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_mfrc522_uid_to_hex(&uid4, NULL, sizeof(out)));
}

TEST_CASE("mifare block classification guards manufacturer and 1K/4K sector trailers", "[bjq_mfrc522]")
{
    TEST_ASSERT_TRUE(bjq_mfrc522_mifare_is_manufacturer_block(0U));
    TEST_ASSERT_FALSE(bjq_mfrc522_mifare_is_manufacturer_block(1U));
    TEST_ASSERT_FALSE(bjq_mfrc522_mifare_is_manufacturer_block(4U));
    TEST_ASSERT_FALSE(bjq_mfrc522_mifare_is_manufacturer_block(255U));

    /* MIFARE 1K / lower 32 sectors of 4K (4 blocks per sector) */
    TEST_ASSERT_FALSE(bjq_mfrc522_mifare_is_sector_trailer(0U));
    TEST_ASSERT_FALSE(bjq_mfrc522_mifare_is_sector_trailer(2U));
    TEST_ASSERT_TRUE(bjq_mfrc522_mifare_is_sector_trailer(3U));
    TEST_ASSERT_FALSE(bjq_mfrc522_mifare_is_sector_trailer(4U));
    TEST_ASSERT_TRUE(bjq_mfrc522_mifare_is_sector_trailer(7U));
    TEST_ASSERT_TRUE(bjq_mfrc522_mifare_is_sector_trailer(63U));
    TEST_ASSERT_FALSE(bjq_mfrc522_mifare_is_sector_trailer(126U));
    TEST_ASSERT_TRUE(bjq_mfrc522_mifare_is_sector_trailer(127U));

    /* MIFARE 4K upper 8 sectors (16 blocks per sector) */
    TEST_ASSERT_FALSE(bjq_mfrc522_mifare_is_sector_trailer(128U));
    TEST_ASSERT_FALSE(bjq_mfrc522_mifare_is_sector_trailer(131U));
    TEST_ASSERT_FALSE(bjq_mfrc522_mifare_is_sector_trailer(142U));
    TEST_ASSERT_TRUE(bjq_mfrc522_mifare_is_sector_trailer(143U));
    TEST_ASSERT_TRUE(bjq_mfrc522_mifare_is_sector_trailer(159U));
    TEST_ASSERT_FALSE(bjq_mfrc522_mifare_is_sector_trailer(254U));
    TEST_ASSERT_TRUE(bjq_mfrc522_mifare_is_sector_trailer(255U));
}

TEST_CASE("isodep ATS parsing decodes DESFire EV2/EV3 ATS, defaults, and rejects malformed frames", "[bjq_mfrc522]")
{
    bjq_mfrc522_isodep_t session = {0};

    /* DESFire EV2/EV3 ATS: TL=6, T0=0x75 (TA1+TB1+TC1, FSCI=5->64B), TA1=0x77, TB1=0x81 (FWI=8, SFGI=1), TC1=0x02 */
    const uint8_t desfire_ats[] = {0x06U, 0x75U, 0x77U, 0x81U, 0x02U, 0x80U};
    TEST_ASSERT_EQUAL(ESP_OK, bjq_mfrc522_isodep_parse_ats(desfire_ats, sizeof(desfire_ats), 0U, 5000U, &session));
    TEST_ASSERT_TRUE(session.active);
    TEST_ASSERT_EQUAL(sizeof(desfire_ats), session.raw_len);
    TEST_ASSERT_EQUAL(64U, session.fsc);
    TEST_ASSERT_EQUAL(78U, session.fwt_ms);
    TEST_ASSERT_EQUAL(1U, session.sfgt_ms);
    TEST_ASSERT_EQUAL(0U, session.block_num);
    TEST_ASSERT_TRUE(session.cid_supported);

    /* Minimal ATS (TL=1): defaults FSC=32, FWI=4 (~5 ms), SFGI=0, CID supported=true. */
    const uint8_t min_ats[] = {0x01U};
    TEST_ASSERT_EQUAL(ESP_OK, bjq_mfrc522_isodep_parse_ats(min_ats, sizeof(min_ats), 0U, 5000U, &session));
    TEST_ASSERT_EQUAL(32U, session.fsc);
    TEST_ASSERT_EQUAL(5U, session.fwt_ms);
    TEST_ASSERT_EQUAL(0U, session.sfgt_ms);

    /* Card advertises TC1=0x00 (no CID support): cid=0 succeeds, cid=1 rejected. */
    const uint8_t no_cid_ats[] = {0x03U, 0x45U, 0x00U};
    TEST_ASSERT_EQUAL(ESP_OK, bjq_mfrc522_isodep_parse_ats(no_cid_ats, sizeof(no_cid_ats), 0U, 5000U, &session));
    TEST_ASSERT_FALSE(session.cid_supported);
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_SUPPORTED,
                      bjq_mfrc522_isodep_parse_ats(no_cid_ats, sizeof(no_cid_ats), 1U, 5000U, &session));

    /* Malformed/truncated ATS rejected. */
    const uint8_t trunc_ats[] = {0x02U, 0x75U};
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_RESPONSE,
                      bjq_mfrc522_isodep_parse_ats(trunc_ats, sizeof(trunc_ats), 0U, 5000U, &session));
    const uint8_t bad_tl[] = {0x05U, 0x00U};
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_RESPONSE,
                      bjq_mfrc522_isodep_parse_ats(bad_tl, sizeof(bad_tl), 0U, 5000U, &session));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_mfrc522_isodep_parse_ats(NULL, 1U, 0U, 5000U, &session));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_mfrc522_isodep_parse_ats(min_ats, 1U, 15U, 5000U, &session));
}

TEST_CASE("isodep RATS clamps FSDI to FIFO limit, toggles PCB block numbers, and deselects", "[bjq_mfrc522]")
{
    const uint8_t exp_rats[] = {0xE0U, 0x50U}; /* FSDI=8 clamped to 5 (64B FIFO), CID=0 */
    const uint8_t ats_rsp[] = {0x06U, 0x75U, 0x77U, 0x81U, 0x02U, 0x80U};
    const uint8_t apdu1_tx[] = {0x90U, 0x60U, 0x00U, 0x00U, 0x00U};
    const uint8_t exp_ib0[] = {0x02U, 0x90U, 0x60U, 0x00U, 0x00U, 0x00U};
    const uint8_t rsp_ib0[] = {0x02U, 0x04U, 0x01U, 0x91U, 0xAFU};
    const uint8_t apdu2_tx[] = {0x90U, 0xAFU, 0x00U, 0x00U, 0x00U};
    const uint8_t exp_ib1[] = {0x03U, 0x90U, 0xAFU, 0x00U, 0x00U, 0x00U};
    const uint8_t rsp_ib1[] = {0x03U, 0x05U, 0x02U, 0x91U, 0x00U};
    const uint8_t exp_desel[] = {0xC2U};
    const uint8_t rsp_desel[] = {0xC2U};

    const mock_frame_step_t steps[] = {
        {exp_rats, sizeof(exp_rats), ats_rsp, sizeof(ats_rsp), ESP_OK, 0U},
        {exp_ib0, sizeof(exp_ib0), rsp_ib0, sizeof(rsp_ib0), ESP_OK, 0U},
        {exp_ib1, sizeof(exp_ib1), rsp_ib1, sizeof(rsp_ib1), ESP_OK, 0U},
        {exp_desel, sizeof(exp_desel), rsp_desel, sizeof(rsp_desel), ESP_OK, 0U},
    };
    mock_isodep_io_ctx_t ctx = {.steps = steps, .step_count = sizeof(steps) / sizeof(steps[0])};
    bjq_mfrc522_isodep_io_t io = {
        .transceive_frame = mock_isodep_transceive,
        .ctx = &ctx,
        .max_retries = 3U,
        .max_wtx_count = 10U,
        .max_fwt_ms = 5000U,
        .min_timeout_ms = 50U,
    };

    bjq_mfrc522_isodep_t session = {0};
    TEST_ASSERT_EQUAL(ESP_OK, bjq_mfrc522_isodep_rats_io(&io, 8U, 0U, &session));
    TEST_ASSERT_TRUE(session.active);
    TEST_ASSERT_EQUAL(0U, session.block_num);

    uint8_t rx[16] = {0};
    size_t rx_len = 0;
    esp_err_t err =
        bjq_mfrc522_isodep_transceive_io(&io, &session, apdu1_tx, sizeof(apdu1_tx), rx, sizeof(rx), &rx_len);
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_EQUAL(4U, rx_len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(&rsp_ib0[1], rx, 4U);
    TEST_ASSERT_EQUAL(1U, session.block_num);

    err = bjq_mfrc522_isodep_transceive_io(&io, &session, apdu2_tx, sizeof(apdu2_tx), rx, sizeof(rx), &rx_len);
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_EQUAL(4U, rx_len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(&rsp_ib1[1], rx, 4U);
    TEST_ASSERT_EQUAL(0U, session.block_num);

    TEST_ASSERT_EQUAL(ESP_OK, bjq_mfrc522_isodep_deselect_io(&io, &session));
    TEST_ASSERT_FALSE(session.active);
    TEST_ASSERT_FALSE(ctx.mismatch);
    TEST_ASSERT_EQUAL(ctx.step_count, ctx.step_idx);

    /* Inactive session rejects transceive with ESP_ERR_INVALID_STATE. */
    err = bjq_mfrc522_isodep_transceive_io(&io, &session, apdu1_tx, sizeof(apdu1_tx), rx, sizeof(rx), &rx_len);
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_STATE, err);
}

TEST_CASE("isodep handles TX chaining, RX chaining, and RX buffer bounds", "[bjq_mfrc522]")
{
    /* FSC=16 -> max_inf = 16 - 1(PCB) - 2(CRC) = 13 bytes per I-block. Send 20B (13 + 7) and receive 18B (10 + 8). */
    bjq_mfrc522_isodep_t session = {
        .fsc = 16U,
        .fwt_ms = 50U,
        .block_num = 0U,
        .cid = 0U,
        .cid_supported = true,
        .active = true,
    };

    uint8_t tx_apdu[20];
    for (size_t i = 0; i < sizeof(tx_apdu); i++) {
        tx_apdu[i] = (uint8_t)(0xA0U + i);
    }

    uint8_t exp_tx0[14];
    exp_tx0[0] = 0x12U; /* I-Block, chaining=1, block_num=0 */
    memcpy(&exp_tx0[1], &tx_apdu[0], 13U);
    const uint8_t rsp_ack0[] = {0xA2U}; /* R(ACK) block_num=0 */

    uint8_t exp_tx1[8];
    exp_tx1[0] = 0x03U; /* I-Block, chaining=0, block_num=1 */
    memcpy(&exp_tx1[1], &tx_apdu[13], 7U);

    const uint8_t rsp_rx0[] = {0x13U, 0x01U, 0x02U, 0x03U, 0x04U, 0x05U, 0x06U, 0x07U, 0x08U, 0x09U, 0x0AU};
    const uint8_t exp_ack_rx[] = {0xA2U}; /* PCD requests next block_num=0 */
    const uint8_t rsp_rx1[] = {0x02U, 0x11U, 0x12U, 0x13U, 0x14U, 0x15U, 0x16U, 0x17U, 0x18U};

    const mock_frame_step_t steps[] = {
        {exp_tx0, sizeof(exp_tx0), rsp_ack0, sizeof(rsp_ack0), ESP_OK, 0U},
        {exp_tx1, sizeof(exp_tx1), rsp_rx0, sizeof(rsp_rx0), ESP_OK, 0U},
        {exp_ack_rx, sizeof(exp_ack_rx), rsp_rx1, sizeof(rsp_rx1), ESP_OK, 0U},
    };
    mock_isodep_io_ctx_t ctx = {.steps = steps, .step_count = sizeof(steps) / sizeof(steps[0])};
    bjq_mfrc522_isodep_io_t io = {
        .transceive_frame = mock_isodep_transceive,
        .ctx = &ctx,
        .max_retries = 3U,
        .max_wtx_count = 10U,
        .max_fwt_ms = 5000U,
        .min_timeout_ms = 50U,
    };

    uint8_t rx[32] = {0};
    size_t rx_len = 0;
    esp_err_t err = bjq_mfrc522_isodep_transceive_io(&io, &session, tx_apdu, sizeof(tx_apdu), rx, sizeof(rx), &rx_len);
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_FALSE(ctx.mismatch);
    TEST_ASSERT_EQUAL(18U, rx_len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(&rsp_rx0[1], rx, 10U);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(&rsp_rx1[1], &rx[10], 8U);
    TEST_ASSERT_EQUAL(1U, session.block_num);

    /* Verify undersized RX buffer fails with ESP_ERR_INVALID_SIZE. */
    session.block_num = 0U;
    ctx.step_idx = 0U;
    uint8_t small_rx[12] = {0};
    err =
        bjq_mfrc522_isodep_transceive_io(&io, &session, tx_apdu, sizeof(tx_apdu), small_rx, sizeof(small_rx), &rx_len);
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_SIZE, err);
}

TEST_CASE("isodep handles S(WTX) timeout extension, WTX limits, and R(NAK) CRC retries", "[bjq_mfrc522]")
{
    bjq_mfrc522_isodep_t session = {
        .fsc = 64U,
        .fwt_ms = 100U,
        .block_num = 0U,
        .cid = 0U,
        .cid_supported = true,
        .active = true,
    };

    const uint8_t apdu[] = {0x90U, 0x3DU, 0x00U, 0x00U, 0x00U};
    const uint8_t exp_ib0[] = {0x02U, 0x90U, 0x3DU, 0x00U, 0x00U, 0x00U};
    const uint8_t rsp_wtx[] = {0xF2U, 0x05U}; /* WTXM = 5 -> expects timeout >= 500 ms */
    const uint8_t exp_wtx[] = {0xF2U, 0x05U};
    const uint8_t exp_nak[] = {0xB2U}; /* R(NAK) block_num=0 after CRC error */
    const uint8_t rsp_ok[] = {0x02U, 0x91U, 0x00U};

    const mock_frame_step_t steps[] = {
        {exp_ib0, sizeof(exp_ib0), rsp_wtx, sizeof(rsp_wtx), ESP_OK, 0U},
        {exp_wtx, sizeof(exp_wtx), NULL, 0U, ESP_ERR_INVALID_CRC, 500U},
        {exp_nak, sizeof(exp_nak), rsp_ok, sizeof(rsp_ok), ESP_OK, 0U},
    };
    mock_isodep_io_ctx_t ctx = {.steps = steps, .step_count = sizeof(steps) / sizeof(steps[0])};
    bjq_mfrc522_isodep_io_t io = {
        .transceive_frame = mock_isodep_transceive,
        .ctx = &ctx,
        .max_retries = 3U,
        .max_wtx_count = 2U,
        .max_fwt_ms = 5000U,
        .min_timeout_ms = 50U,
    };

    uint8_t rx[8] = {0};
    size_t rx_len = 0;
    esp_err_t err = bjq_mfrc522_isodep_transceive_io(&io, &session, apdu, sizeof(apdu), rx, sizeof(rx), &rx_len);
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_FALSE(ctx.mismatch);
    TEST_ASSERT_EQUAL(2U, rx_len);
    TEST_ASSERT_EQUAL_HEX8(0x91U, rx[0]);
    TEST_ASSERT_EQUAL_HEX8(0x00U, rx[1]);
    TEST_ASSERT_EQUAL(1U, session.block_num);

    /* Exceeding max_wtx_count fails with ESP_ERR_TIMEOUT. */
    session.block_num = 0U;
    const mock_frame_step_t wtx_flood[] = {
        {exp_ib0, sizeof(exp_ib0), rsp_wtx, sizeof(rsp_wtx), ESP_OK, 0U},
        {exp_wtx, sizeof(exp_wtx), rsp_wtx, sizeof(rsp_wtx), ESP_OK, 500U},
        {exp_wtx, sizeof(exp_wtx), rsp_wtx, sizeof(rsp_wtx), ESP_OK, 500U},
    };
    mock_isodep_io_ctx_t flood_ctx = {.steps = wtx_flood, .step_count = sizeof(wtx_flood) / sizeof(wtx_flood[0])};
    io.ctx = &flood_ctx;
    err = bjq_mfrc522_isodep_transceive_io(&io, &session, apdu, sizeof(apdu), rx, sizeof(rx), &rx_len);
    TEST_ASSERT_EQUAL(ESP_ERR_TIMEOUT, err);
}

TEST_CASE("isodep includes and validates CID byte when non-zero CID is active", "[bjq_mfrc522]")
{
    bjq_mfrc522_isodep_t session = {
        .fsc = 64U,
        .fwt_ms = 50U,
        .block_num = 0U,
        .cid = 3U,
        .cid_supported = true,
        .active = true,
    };

    const uint8_t apdu[] = {0x90U, 0x60U, 0x00U, 0x00U, 0x00U};
    const uint8_t exp_ib0_cid[] = {0x0AU, 0x03U, 0x90U, 0x60U, 0x00U, 0x00U, 0x00U};
    const uint8_t rsp_ib0_cid[] = {0x0AU, 0x03U, 0x91U, 0x00U};
    const uint8_t exp_desel_cid[] = {0xCAU, 0x03U};
    const uint8_t rsp_desel_cid[] = {0xCAU, 0x03U};

    const mock_frame_step_t steps[] = {
        {exp_ib0_cid, sizeof(exp_ib0_cid), rsp_ib0_cid, sizeof(rsp_ib0_cid), ESP_OK, 0U},
        {exp_desel_cid, sizeof(exp_desel_cid), rsp_desel_cid, sizeof(rsp_desel_cid), ESP_OK, 0U},
    };
    mock_isodep_io_ctx_t ctx = {.steps = steps, .step_count = sizeof(steps) / sizeof(steps[0])};
    bjq_mfrc522_isodep_io_t io = {
        .transceive_frame = mock_isodep_transceive,
        .ctx = &ctx,
        .max_retries = 3U,
        .max_wtx_count = 10U,
        .max_fwt_ms = 5000U,
        .min_timeout_ms = 50U,
    };

    uint8_t rx[8] = {0};
    size_t rx_len = 0;
    esp_err_t err = bjq_mfrc522_isodep_transceive_io(&io, &session, apdu, sizeof(apdu), rx, sizeof(rx), &rx_len);
    TEST_ASSERT_EQUAL(ESP_OK, err);
    TEST_ASSERT_EQUAL(2U, rx_len);
    TEST_ASSERT_EQUAL(ESP_OK, bjq_mfrc522_isodep_deselect_io(&io, &session));
    TEST_ASSERT_FALSE(ctx.mismatch);
    TEST_ASSERT_FALSE(session.active);
}

void app_main(void)
{
    UNITY_BEGIN();
    unity_run_all_tests();
    UNITY_END();
}
