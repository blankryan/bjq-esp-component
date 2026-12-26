/*
 * SPDX-FileCopyrightText: 2026 Bojaqu
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdint.h>
#include <string.h>
#include "esp_err.h"
#include "esp_log.h"
#include "bjq_desfire.h"

static const char *TAG = "bjq_desfire_example";

/*
 * Example APDU transport stub.
 * In a product application, forward tx_apdu/rx_apdu to bjq_mfrc522_isodep_transceive()
 * (or another ISO/IEC 14443-4 NFC frontend).
 */
static esp_err_t example_apdu_transceive(void *transport_ctx, const uint8_t *tx_apdu, size_t tx_len, uint8_t *rx_apdu,
                                         size_t rx_buf_size, size_t *out_rx_len)
{
    (void)transport_ctx;
    (void)tx_apdu;
    (void)tx_len;
    if (rx_buf_size < 2U) {
        return ESP_ERR_INVALID_SIZE;
    }
    /* Return minimal DESFire SW1=0x91 SW2=0x00 stub status when no physical reader is attached. */
    rx_apdu[0] = 0x91U;
    rx_apdu[1] = 0x00U;
    *out_rx_len = 2U;
    return ESP_OK;
}

void app_main(void)
{
    /* 1. Demonstrate NXP AN10922 per-card AES-128 key diversification (offline, no card required). */
    const uint8_t master_key[BJQ_DESFIRE_AES128_KEY_LEN] = {
        0x00U, 0x11U, 0x22U, 0x33U, 0x44U, 0x55U, 0x66U, 0x77U, 0x88U, 0x99U, 0xAAU, 0xBBU, 0xCCU, 0xDDU, 0xEEU, 0xFFU,
    };
    const uint8_t div_input[] = {
        0x04U, 0x78U, 0x2EU, 0x21U, 0x80U, 0x1DU, 0x80U, /* 7-byte UID */
        0x30U, 0x42U, 0xF5U,                             /* 3-byte AID */
        0x4EU, 0x58U, 0x50U, 0x20U, 0x41U, 0x62U, 0x75U, /* SystemIdentifier ("NXP Abu") */
    };
    uint8_t diversified_key[BJQ_DESFIRE_AES128_KEY_LEN] = {0};

    ESP_ERROR_CHECK(bjq_desfire_diversify_aes128_key(master_key, div_input, sizeof(div_input), diversified_key));
    ESP_LOGI(TAG, "NXP AN10922 AES-128 key diversification succeeded (key bytes intentionally not logged)");

    /* 2. Initialize a DESFire handle with an injected ISO-DEP APDU transport. */
    bjq_desfire_config_t cfg = {
        .transceive = example_apdu_transceive,
        .transport_ctx = NULL,
    };
    bjq_desfire_handle_t desfire = NULL;
    ESP_ERROR_CHECK(bjq_desfire_init(&cfg, &desfire));

    const uint8_t app_aid[BJQ_DESFIRE_AID_LEN] = {0x30U, 0x42U, 0xF5U};
    ESP_ERROR_CHECK(bjq_desfire_select_application(desfire, app_aid));
    ESP_LOGI(TAG, "Selected application AID 30:42:F5 via injected APDU transport");

    /* Cleanly zeroize session state and free handle. */
    ESP_ERROR_CHECK(bjq_desfire_clear_session(desfire));
    ESP_ERROR_CHECK(bjq_desfire_deinit(desfire));
    memset(diversified_key, 0, sizeof(diversified_key));
}
