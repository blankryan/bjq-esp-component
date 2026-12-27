/*
 * SPDX-FileCopyrightText: 2026 Bojaqu
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_err.h"
#include "esp_log.h"
#include "bjq_desfire.h"
#include "bjq_mfrc522.h"

static const char *TAG = "bjq_desfire_example";

/* Adjust these GPIOs to match your MFRC522 board wiring. */
#define EXAMPLE_SPI_HOST SPI2_HOST
#define EXAMPLE_PIN_MISO GPIO_NUM_2
#define EXAMPLE_PIN_MOSI GPIO_NUM_4
#define EXAMPLE_PIN_SCLK GPIO_NUM_5
#define EXAMPLE_PIN_CS GPIO_NUM_6

typedef struct {
    bjq_mfrc522_handle_t reader;
    bjq_mfrc522_isodep_t *session;
    uint8_t last_sw1;
    uint8_t last_sw2;
    bool has_last_sw;
} desfire_mfrc522_transport_t;

static esp_err_t mfrc522_isodep_apdu_transceive(void *transport_ctx, const uint8_t *tx_apdu, size_t tx_len,
                                                uint8_t *rx_apdu, size_t rx_buf_size, size_t *out_rx_len)
{
    desfire_mfrc522_transport_t *ctx = (desfire_mfrc522_transport_t *)transport_ctx;
    if (ctx == NULL || ctx->reader == NULL || ctx->session == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    ctx->has_last_sw = false;
    esp_err_t err =
        bjq_mfrc522_isodep_transceive(ctx->reader, ctx->session, tx_apdu, tx_len, rx_apdu, rx_buf_size, out_rx_len);
    if (err == ESP_OK && out_rx_len != NULL && *out_rx_len >= 2U) {
        ctx->last_sw1 = rx_apdu[*out_rx_len - 2U];
        ctx->last_sw2 = rx_apdu[*out_rx_len - 1U];
        ctx->has_last_sw = true;
    }
    return err;
}

static void run_offline_diversification_check(void)
{
    /* Demonstrate NXP AN10922 per-card AES-128 key diversification (offline, no card required). */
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
    ESP_LOGI(TAG, "NXP AN10922 AES-128 key diversification self-check OK (key bytes not logged)");
    memset(diversified_key, 0, sizeof(diversified_key));
}

static bool probe_isodep_card_with_desfire(bjq_mfrc522_handle_t reader, bjq_desfire_handle_t desfire,
                                           desfire_mfrc522_transport_t *transport)
{
    bjq_mfrc522_isodep_t session = {0};
    esp_err_t err = bjq_mfrc522_isodep_rats(reader, BJQ_MFRC522_ISODEP_FSDI_DEFAULT, 0U, &session);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "ISO-DEP RATS failed: %s", esp_err_to_name(err));
        return false;
    }

    ESP_LOGI(TAG, "ISO-DEP RATS/ATS OK: len=%u FSC=%u FWT=%" PRIu32 " ms SFGT=%" PRIu32 " ms CID=%s",
             (unsigned)session.raw_len, (unsigned)session.fsc, session.fwt_ms, session.sfgt_ms,
             session.cid_supported ? "yes" : "no");
    ESP_LOG_BUFFER_HEX_LEVEL(TAG, session.raw, session.raw_len, ESP_LOG_INFO);

    transport->session = &session;
    transport->has_last_sw = false;

    bjq_desfire_version_t ver = {0};
    err = bjq_desfire_get_version(desfire, &ver);
    if (err == ESP_OK) {
        ESP_LOGI(TAG,
                 "DESFire GetVersion OK: HW vendor=0x%02X type=0x%02X subtype=0x%02X v%u.%u storage=0x%02X | SW v%u.%u "
                 "| prod W%02X/20%02X",
                 ver.hw_vendor_id, ver.hw_type, ver.hw_subtype, (unsigned)ver.hw_major_version,
                 (unsigned)ver.hw_minor_version, ver.hw_storage_size, (unsigned)ver.sw_major_version,
                 (unsigned)ver.sw_minor_version, ver.prod_week, ver.prod_year);

        const uint8_t picc_aid[BJQ_DESFIRE_AID_LEN] = BJQ_DESFIRE_PICC_AID;
        err = bjq_desfire_select_application(desfire, picc_aid);
        if (err == ESP_OK) {
            ESP_LOGI(TAG, "DESFire SelectApplication(00:00:00 PICC) OK");
        } else {
            ESP_LOGW(TAG, "DESFire SelectApplication(00:00:00) failed: %s", esp_err_to_name(err));
        }
    } else if (transport->has_last_sw) {
        ESP_LOGW(TAG,
                 "DESFire GetVersion not supported/rejected (err=%s, SW=%02X:%02X - expected for non-DESFire ISO-DEP "
                 "cards such as e-KTP/e-Money/EMV)",
                 esp_err_to_name(err), transport->last_sw1, transport->last_sw2);
    } else {
        ESP_LOGW(TAG, "DESFire GetVersion failed: %s", esp_err_to_name(err));
    }

    (void)bjq_desfire_clear_session(desfire);
    transport->session = NULL;

    err = bjq_mfrc522_isodep_deselect(reader, &session);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "ISO-DEP S(DESELECT) OK");
        return true;
    }

    ESP_LOGW(TAG, "ISO-DEP S(DESELECT) failed: %s", esp_err_to_name(err));
    return false;
}

void app_main(void)
{
    run_offline_diversification_check();

    spi_bus_config_t bus_cfg = {
        .mosi_io_num = EXAMPLE_PIN_MOSI,
        .miso_io_num = EXAMPLE_PIN_MISO,
        .sclk_io_num = EXAMPLE_PIN_SCLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
    };
    ESP_ERROR_CHECK(spi_bus_initialize(EXAMPLE_SPI_HOST, &bus_cfg, SPI_DMA_CH_AUTO));

    bjq_mfrc522_config_t mfrc_cfg = {
        .spi_host = EXAMPLE_SPI_HOST,
        .cs_io_num = EXAMPLE_PIN_CS,
        .rst_io_num = GPIO_NUM_NC,
        .spi_clock_hz = 0,
        .timeout_ms = 0,
    };

    bjq_mfrc522_handle_t reader = NULL;
    esp_err_t err = bjq_mfrc522_init(&mfrc_cfg, &reader);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to initialize bjq_mfrc522: %s", esp_err_to_name(err));
        ESP_ERROR_CHECK(spi_bus_free(EXAMPLE_SPI_HOST));
        return;
    }

    uint8_t version = 0;
    if (bjq_mfrc522_read_version(reader, &version) == ESP_OK) {
        ESP_LOGI(TAG, "MFRC522 VersionReg=0x%02X", version);
    }

    desfire_mfrc522_transport_t transport = {
        .reader = reader,
        .session = NULL,
        .last_sw1 = 0U,
        .last_sw2 = 0U,
        .has_last_sw = false,
    };

    bjq_desfire_config_t desfire_cfg = {
        .transceive = mfrc522_isodep_apdu_transceive,
        .transport_ctx = &transport,
    };
    bjq_desfire_handle_t desfire = NULL;
    ESP_ERROR_CHECK(bjq_desfire_init(&desfire_cfg, &desfire));

    ESP_LOGI(TAG, "Polling for ISO/IEC 14443-4 (ISO-DEP / DESFire / e-KTP / e-Money) cards...");
    while (true) {
        bool present = false;
        err = bjq_mfrc522_is_new_card_present(reader, &present);
        if (err == ESP_OK && present) {
            bjq_mfrc522_uid_t uid = {0};
            err = bjq_mfrc522_read_card_uid(reader, &uid);
            if (err == ESP_OK) {
                char uid_hex[BJQ_MFRC522_UID_HEX_STR_MIN_LEN] = {0};
                ESP_ERROR_CHECK(bjq_mfrc522_uid_to_hex(&uid, uid_hex, sizeof(uid_hex)));
                bjq_mfrc522_picc_type_t picc_type = bjq_mfrc522_get_picc_type(uid.sak);
                ESP_LOGI(TAG, "Card detected: UID=%s (%u bytes) SAK=0x%02X Type=%s", uid_hex, (unsigned)uid.size,
                         uid.sak, bjq_mfrc522_picc_type_name(picc_type));

                bool deselected = false;
                if (picc_type == BJQ_MFRC522_PICC_ISO_14443_4) {
                    deselected = probe_isodep_card_with_desfire(reader, desfire, &transport);
                } else {
                    ESP_LOGI(TAG, "Non-ISO-DEP card (SAK=0x%02X); skipping DESFire probe (needs ISO-DEP SAK)", uid.sak);
                }

                if (!deselected) {
                    (void)bjq_mfrc522_halt_card(reader);
                }
                (void)bjq_mfrc522_stop_crypto(reader);
            } else {
                ESP_LOGW(TAG, "Failed to read card UID: %s", esp_err_to_name(err));
            }
        }
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}
