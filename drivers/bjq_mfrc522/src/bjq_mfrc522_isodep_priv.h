/*
 * SPDX-FileCopyrightText: 2026 Bojaqu
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "bjq_mfrc522.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Internal transport abstraction used to drive and deterministically unit-test ISO-DEP framing.
 */
typedef struct {
    /**
     * @brief Exchange a single ISO-DEP RF frame (CRC_A appended on TX and verified/stripped on RX).
     */
    esp_err_t (*transceive_frame)(void *ctx, const uint8_t *tx_frame, size_t tx_len, uint8_t *rx_frame, size_t *rx_len,
                                  uint32_t timeout_ms);
    /**
     * @brief Optional delay callback (used for ATS SFGT wait; NULL skips delay in unit tests).
     */
    void (*delay_ms)(void *ctx, uint32_t ms);
    void *ctx;
    uint32_t max_retries;
    uint32_t max_wtx_count;
    uint32_t max_fwt_ms;
    uint32_t min_timeout_ms;
} bjq_mfrc522_isodep_io_t;

esp_err_t bjq_mfrc522_isodep_parse_ats(const uint8_t *ats, size_t ats_len, uint8_t cid, uint32_t max_fwt_ms,
                                       bjq_mfrc522_isodep_t *out_session);

esp_err_t bjq_mfrc522_isodep_rats_io(const bjq_mfrc522_isodep_io_t *io, uint8_t fsdi, uint8_t cid,
                                     bjq_mfrc522_isodep_t *out_session);

esp_err_t bjq_mfrc522_isodep_transceive_io(const bjq_mfrc522_isodep_io_t *io, bjq_mfrc522_isodep_t *session,
                                           const uint8_t *tx_apdu, size_t tx_len, uint8_t *rx_apdu, size_t rx_buf_size,
                                           size_t *out_rx_len);

esp_err_t bjq_mfrc522_isodep_deselect_io(const bjq_mfrc522_isodep_io_t *io, bjq_mfrc522_isodep_t *session);

#ifdef __cplusplus
}
#endif
