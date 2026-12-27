/*
 * SPDX-FileCopyrightText: 2026 Bojaqu
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <inttypes.h>
#include <stdbool.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_err.h"
#include "esp_log.h"
#include "bjq_mfrc522.h"

static const char *TAG = "bjq_mfrc522_example";

/* Adjust these GPIOs to match your board wiring. */
#define EXAMPLE_SPI_HOST SPI2_HOST
#define EXAMPLE_PIN_MISO GPIO_NUM_2
#define EXAMPLE_PIN_MOSI GPIO_NUM_4
#define EXAMPLE_PIN_SCLK GPIO_NUM_5
#define EXAMPLE_PIN_CS GPIO_NUM_6

/* Sector 1, first safe user data block (never block 0 or a sector trailer). */
#define EXAMPLE_MIFARE_DATA_BLOCK 4U

static void demo_mifare_classic_rw(bjq_mfrc522_handle_t reader, const bjq_mfrc522_uid_t *uid)
{
    const bjq_mfrc522_mifare_key_t default_key = {
        .bytes = BJQ_MFRC522_MIFARE_DEFAULT_KEY,
    };

    esp_err_t err =
        bjq_mfrc522_mifare_authenticate(reader, BJQ_MFRC522_MIFARE_KEY_A, EXAMPLE_MIFARE_DATA_BLOCK, &default_key, uid);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "MIFARE Key A auth failed on block %u: %s", (unsigned)EXAMPLE_MIFARE_DATA_BLOCK,
                 esp_err_to_name(err));
        return;
    }

    uint8_t original[BJQ_MFRC522_MIFARE_BLOCK_SIZE] = {0};
    err = bjq_mfrc522_mifare_read_block(reader, EXAMPLE_MIFARE_DATA_BLOCK, original);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "MIFARE read failed on block %u: %s", (unsigned)EXAMPLE_MIFARE_DATA_BLOCK, esp_err_to_name(err));
        return;
    }
    ESP_LOG_BUFFER_HEX_LEVEL(TAG, original, sizeof(original), ESP_LOG_INFO);

    uint8_t payload[BJQ_MFRC522_MIFARE_BLOCK_SIZE] = "BJQ_MFRC522_V03";
    err = bjq_mfrc522_mifare_write_block(reader, EXAMPLE_MIFARE_DATA_BLOCK, payload);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "MIFARE write failed on block %u: %s", (unsigned)EXAMPLE_MIFARE_DATA_BLOCK, esp_err_to_name(err));
        return;
    }

    uint8_t readback[BJQ_MFRC522_MIFARE_BLOCK_SIZE] = {0};
    err = bjq_mfrc522_mifare_read_block(reader, EXAMPLE_MIFARE_DATA_BLOCK, readback);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "MIFARE readback failed on block %u: %s", (unsigned)EXAMPLE_MIFARE_DATA_BLOCK,
                 esp_err_to_name(err));
        return;
    }

    if (memcmp(payload, readback, sizeof(payload)) == 0) {
        ESP_LOGI(TAG, "MIFARE block %u write/readback verified: \"%.15s\"", (unsigned)EXAMPLE_MIFARE_DATA_BLOCK,
                 (const char *)readback);
    } else {
        ESP_LOGW(TAG, "MIFARE block %u readback mismatch", (unsigned)EXAMPLE_MIFARE_DATA_BLOCK);
    }
}

static bool demo_isodep_get_version(bjq_mfrc522_handle_t reader)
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

    /* DESFire ISO 7816-4 native-wrapped GetVersion (0x60) followed by 0xAF continuation frames. */
    const uint8_t cmd_get_ver[] = {0x90U, 0x60U, 0x00U, 0x00U, 0x00U};
    const uint8_t cmd_af[] = {0x90U, 0xAFU, 0x00U, 0x00U, 0x00U};
    uint8_t ver_data[64] = {0};
    size_t ver_len = 0U;

    const uint8_t *tx_apdu = cmd_get_ver;
    size_t tx_len = sizeof(cmd_get_ver);
    bool ver_ok = false;

    for (unsigned frame = 0U; frame < 4U; frame++) {
        uint8_t rx_apdu[64] = {0};
        size_t rx_len = 0U;
        err = bjq_mfrc522_isodep_transceive(reader, &session, tx_apdu, tx_len, rx_apdu, sizeof(rx_apdu), &rx_len);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "ISO-DEP GetVersion frame %u failed: %s", frame, esp_err_to_name(err));
            break;
        }
        if (rx_len < 2U || rx_apdu[rx_len - 2U] != 0x91U) {
            ESP_LOGW(TAG, "ISO-DEP GetVersion unexpected response (len=%u)", (unsigned)rx_len);
            break;
        }

        size_t chunk_len = rx_len - 2U;
        uint8_t sw2 = rx_apdu[rx_len - 1U];
        if (chunk_len > sizeof(ver_data) - ver_len) {
            ESP_LOGW(TAG, "ISO-DEP GetVersion payload exceeded buffer");
            break;
        }
        if (chunk_len > 0U) {
            memcpy(&ver_data[ver_len], rx_apdu, chunk_len);
            ver_len += chunk_len;
        }

        if (sw2 == 0x00U) {
            ver_ok = true;
            break;
        }
        if (sw2 != 0xAFU) {
            ESP_LOGW(TAG, "ISO-DEP GetVersion status SW=91:%02X", sw2);
            break;
        }

        tx_apdu = cmd_af;
        tx_len = sizeof(cmd_af);
    }

    if (ver_ok && ver_len >= 14U) {
        ESP_LOGI(TAG, "DESFire GetVersion OK (%u bytes): HW vendor=0x%02X type=0x%02X v%u.%u storage=0x%02X, SW v%u.%u",
                 (unsigned)ver_len, ver_data[0], ver_data[1], (unsigned)ver_data[3], (unsigned)ver_data[4], ver_data[5],
                 (unsigned)ver_data[10], (unsigned)ver_data[11]);
    } else if (ver_ok) {
        ESP_LOGI(TAG, "DESFire GetVersion OK (%u bytes)", (unsigned)ver_len);
    }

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
    spi_bus_config_t bus_cfg = {
        .mosi_io_num = EXAMPLE_PIN_MOSI,
        .miso_io_num = EXAMPLE_PIN_MISO,
        .sclk_io_num = EXAMPLE_PIN_SCLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
    };

    ESP_ERROR_CHECK(spi_bus_initialize(EXAMPLE_SPI_HOST, &bus_cfg, SPI_DMA_CH_AUTO));

    bjq_mfrc522_config_t cfg = {
        .spi_host = EXAMPLE_SPI_HOST,
        .cs_io_num = EXAMPLE_PIN_CS,
        .rst_io_num = GPIO_NUM_NC,
        .spi_clock_hz = 0,
        .timeout_ms = 0,
    };

    bjq_mfrc522_handle_t reader = NULL;
    esp_err_t err = bjq_mfrc522_init(&cfg, &reader);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to initialize bjq_mfrc522: %s", esp_err_to_name(err));
        ESP_ERROR_CHECK(spi_bus_free(EXAMPLE_SPI_HOST));
        return;
    }

    uint8_t version = 0;
    if (bjq_mfrc522_read_version(reader, &version) == ESP_OK) {
        ESP_LOGI(TAG, "MFRC522 VersionReg=0x%02X", version);
    }

    ESP_LOGI(TAG, "Polling for ISO/IEC 14443-3A cards...");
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
                    deselected = demo_isodep_get_version(reader);
                } else if (picc_type == BJQ_MFRC522_PICC_MIFARE_1K || picc_type == BJQ_MFRC522_PICC_MIFARE_4K ||
                           picc_type == BJQ_MFRC522_PICC_MIFARE_MINI) {
                    demo_mifare_classic_rw(reader, &uid);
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
