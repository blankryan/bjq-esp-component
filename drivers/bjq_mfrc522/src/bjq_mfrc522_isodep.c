/*
 * SPDX-FileCopyrightText: 2026 Bojaqu
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "esp_log.h"
#include "bjq_mfrc522_isodep_priv.h"
#include "bjq_mfrc522_regs.h"

static const char *TAG = "bjq_mfrc522_isodep";

/* ISO/IEC 14443-4 Table 1: FSCI -> FSC (bytes), RFU entries 9..15 clamped to 256. */
static const uint16_t k_fsc_table[16] = {
    16U, 24U, 32U, 40U, 48U, 64U, 96U, 128U, 256U, 256U, 256U, 256U, 256U, 256U, 256U, 256U,
};

/* MFRC522 64-byte FIFO minus 2-byte CRC_A leaves 62 bytes for PCB + optional CID + INF. */
#define ISODEP_MAX_FRAME_NO_CRC (BJQ_MFRC522_FIFO_SIZE - 2U)
#define ISODEP_MAX_INF_CAP 60U
#define ISODEP_FWT_MARGIN_MS 15U

static uint32_t isodep_fwi_to_ms(uint8_t fwi)
{
    /* FWT = (256 * 16 / 13.56 MHz) * 2^FWI = 302.065 us * 2^FWI, rounded up to ms. */
    uint8_t clamped = (fwi > 14U) ? 4U : fwi;
    uint64_t us = (302065ULL << clamped) / 1000ULL;
    uint32_t ms = (uint32_t)((us + 999ULL) / 1000ULL);
    return (ms > 0U) ? ms : 1U;
}

static uint32_t isodep_clamp_timeout(uint32_t base_ms, uint32_t multiplier, const bjq_mfrc522_isodep_io_t *io)
{
    uint64_t scaled = (uint64_t)base_ms * (uint64_t)multiplier + ISODEP_FWT_MARGIN_MS;
    uint32_t min_ms = (io->min_timeout_ms > 0U) ? io->min_timeout_ms : 20U;
    uint32_t max_ms = (io->max_fwt_ms > 0U) ? io->max_fwt_ms : 5000U;
    if (scaled < (uint64_t)min_ms) {
        scaled = (uint64_t)min_ms;
    }
    if (scaled > (uint64_t)max_ms) {
        scaled = (uint64_t)max_ms;
    }
    return (uint32_t)scaled;
}

static bool isodep_is_retryable_err(esp_err_t err)
{
    return (err == ESP_ERR_TIMEOUT || err == ESP_ERR_INVALID_CRC || err == ESP_ERR_INVALID_RESPONSE);
}

static bool isodep_use_cid(const bjq_mfrc522_isodep_t *session)
{
    return (session->cid > 0U && session->cid_supported);
}

static esp_err_t isodep_parse_rx_header(const uint8_t *rx_buf, size_t rx_len, const bjq_mfrc522_isodep_t *session,
                                        uint8_t *out_pcb, const uint8_t **out_inf, size_t *out_inf_len)
{
    if (rx_len < 1U) {
        return ESP_ERR_INVALID_RESPONSE;
    }

    uint8_t pcb = rx_buf[0];
    size_t offset = 1U;
    bool expect_cid = isodep_use_cid(session);
    bool has_cid = ((pcb & BJQ_MFRC522_ISODEP_PCB_CID_FOLLOWING) != 0U);

    if (has_cid) {
        if (!expect_cid || rx_len < 2U) {
            return ESP_ERR_INVALID_RESPONSE;
        }
        if ((rx_buf[offset] & 0x0FU) != session->cid) {
            return ESP_ERR_INVALID_RESPONSE;
        }
        offset++;
    } else if (expect_cid) {
        return ESP_ERR_INVALID_RESPONSE;
    }

    /* NAD is never negotiated by this driver; reject any I-block carrying NAD. */
    if ((pcb & 0xC0U) == 0x00U && (pcb & BJQ_MFRC522_ISODEP_PCB_NAD_FOLLOWING) != 0U) {
        return ESP_ERR_INVALID_RESPONSE;
    }

    *out_pcb = pcb;
    *out_inf = &rx_buf[offset];
    *out_inf_len = rx_len - offset;
    return ESP_OK;
}

static size_t isodep_build_rblock(uint8_t *out_frame, bool is_nak, const bjq_mfrc522_isodep_t *session)
{
    uint8_t pcb = is_nak ? BJQ_MFRC522_ISODEP_PCB_RBLOCK_NAK : BJQ_MFRC522_ISODEP_PCB_RBLOCK_ACK;
    pcb |= (uint8_t)(session->block_num & BJQ_MFRC522_ISODEP_PCB_BLOCK_NUM_MASK);
    size_t len = 0U;
    if (isodep_use_cid(session)) {
        pcb |= BJQ_MFRC522_ISODEP_PCB_CID_FOLLOWING;
        out_frame[len++] = pcb;
        out_frame[len++] = session->cid;
    } else {
        out_frame[len++] = pcb;
    }
    return len;
}

static size_t isodep_build_wtx_response(uint8_t *out_frame, uint8_t wtxm, const bjq_mfrc522_isodep_t *session)
{
    uint8_t pcb = BJQ_MFRC522_ISODEP_PCB_SBLOCK_WTX;
    size_t len = 0U;
    if (isodep_use_cid(session)) {
        pcb |= BJQ_MFRC522_ISODEP_PCB_CID_FOLLOWING;
        out_frame[len++] = pcb;
        out_frame[len++] = session->cid;
    } else {
        out_frame[len++] = pcb;
    }
    out_frame[len++] = (uint8_t)(wtxm & 0x3FU);
    return len;
}

esp_err_t bjq_mfrc522_isodep_parse_ats(const uint8_t *ats, size_t ats_len, uint8_t cid, uint32_t max_fwt_ms,
                                       bjq_mfrc522_isodep_t *out_session)
{
    if (ats == NULL || out_session == NULL || ats_len == 0U || cid > BJQ_MFRC522_ISODEP_MAX_CID) {
        return ESP_ERR_INVALID_ARG;
    }

    uint8_t tl = ats[0];
    if (tl == 0U || (size_t)tl != ats_len || ats_len > BJQ_MFRC522_ISODEP_ATS_MAX_LEN) {
        return ESP_ERR_INVALID_RESPONSE;
    }

    uint8_t fsci = 2U;         /* ISO 14443-4 default FSC = 32 bytes */
    uint8_t fwi = 4U;          /* ISO 14443-4 default FWI = 4 (~4.83 ms) */
    uint8_t sfgi = 0U;         /* ISO 14443-4 default SFGI = 0 (no guard time) */
    bool cid_supported = true; /* ISO 14443-4 default when TC(1) absent */

    if (tl > 1U) {
        size_t idx = 1U;
        uint8_t t0 = ats[idx++];
        fsci = (uint8_t)(t0 & 0x0FU);

        if ((t0 & 0x10U) != 0U) {
            if (idx >= tl) {
                return ESP_ERR_INVALID_RESPONSE;
            }
            idx++; /* TA(1) */
        }
        if ((t0 & 0x20U) != 0U) {
            if (idx >= tl) {
                return ESP_ERR_INVALID_RESPONSE;
            }
            uint8_t tb1 = ats[idx++];
            fwi = (uint8_t)((tb1 >> 4U) & 0x0FU);
            sfgi = (uint8_t)(tb1 & 0x0FU);
            if (fwi == 15U) {
                fwi = 4U;
            }
            if (sfgi == 15U) {
                sfgi = 0U;
            }
        }
        if ((t0 & 0x40U) != 0U) {
            if (idx >= tl) {
                return ESP_ERR_INVALID_RESPONSE;
            }
            uint8_t tc1 = ats[idx++];
            cid_supported = ((tc1 & 0x02U) != 0U);
        }
    }

    if (cid > 0U && !cid_supported) {
        return ESP_ERR_NOT_SUPPORTED;
    }

    uint32_t fwt_ms = isodep_fwi_to_ms(fwi);
    uint32_t sfgt_ms = (sfgi == 0U) ? 0U : isodep_fwi_to_ms(sfgi);
    if (max_fwt_ms > 0U) {
        if (fwt_ms > max_fwt_ms) {
            fwt_ms = max_fwt_ms;
        }
        if (sfgt_ms > max_fwt_ms) {
            sfgt_ms = max_fwt_ms;
        }
    }

    memset(out_session, 0, sizeof(*out_session));
    memcpy(out_session->raw, ats, ats_len);
    out_session->raw_len = ats_len;
    out_session->fsc = k_fsc_table[fsci];
    out_session->fwt_ms = fwt_ms;
    out_session->sfgt_ms = sfgt_ms;
    out_session->block_num = 0U;
    out_session->cid = cid;
    out_session->cid_supported = cid_supported;
    out_session->active = true;
    return ESP_OK;
}

esp_err_t bjq_mfrc522_isodep_rats_io(const bjq_mfrc522_isodep_io_t *io, uint8_t fsdi, uint8_t cid,
                                     bjq_mfrc522_isodep_t *out_session)
{
    if (io == NULL || io->transceive_frame == NULL || out_session == NULL || fsdi > 8U ||
        cid > BJQ_MFRC522_ISODEP_MAX_CID) {
        return ESP_ERR_INVALID_ARG;
    }

    uint8_t eff_fsdi = (fsdi > BJQ_MFRC522_ISODEP_MAX_FSDI_FIFO) ? BJQ_MFRC522_ISODEP_MAX_FSDI_FIFO : fsdi;
    if (eff_fsdi != fsdi) {
        ESP_LOGD(TAG, "Clamping RATS FSDI from %u to %u (64-byte MFRC522 FIFO limit)", (unsigned)fsdi,
                 (unsigned)eff_fsdi);
    }

    uint8_t rats[2] = {
        BJQ_MFRC522_ISODEP_CMD_RATS,
        (uint8_t)((eff_fsdi << 4U) | (cid & 0x0FU)),
    };
    uint8_t ats_buf[ISODEP_MAX_FRAME_NO_CRC] = {0};
    size_t ats_len = sizeof(ats_buf);
    uint32_t rats_timeout = isodep_clamp_timeout(50U, 1U, io);

    esp_err_t err = io->transceive_frame(io->ctx, rats, sizeof(rats), ats_buf, &ats_len, rats_timeout);
    if (err != ESP_OK) {
        memset(out_session, 0, sizeof(*out_session));
        return err;
    }

    err = bjq_mfrc522_isodep_parse_ats(ats_buf, ats_len, cid, io->max_fwt_ms, out_session);
    if (err != ESP_OK) {
        memset(out_session, 0, sizeof(*out_session));
        return err;
    }

    if (out_session->sfgt_ms > 0U && io->delay_ms != NULL) {
        io->delay_ms(io->ctx, out_session->sfgt_ms);
    }

    return ESP_OK;
}

esp_err_t bjq_mfrc522_isodep_transceive_io(const bjq_mfrc522_isodep_io_t *io, bjq_mfrc522_isodep_t *session,
                                           const uint8_t *tx_apdu, size_t tx_len, uint8_t *rx_apdu, size_t rx_buf_size,
                                           size_t *out_rx_len)
{
    if (io == NULL || io->transceive_frame == NULL || session == NULL || tx_apdu == NULL || tx_len == 0U ||
        rx_apdu == NULL || rx_buf_size == 0U || out_rx_len == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    if (!session->active || session->fsc < 16U) {
        return ESP_ERR_INVALID_STATE;
    }

    *out_rx_len = 0U;

    const bool use_cid = isodep_use_cid(session);
    const size_t hdr_len = use_cid ? 2U : 1U;
    const size_t max_frame = (session->fsc < BJQ_MFRC522_FIFO_SIZE) ? (size_t)session->fsc : BJQ_MFRC522_FIFO_SIZE;
    if (max_frame <= hdr_len + 2U) {
        return ESP_ERR_INVALID_STATE;
    }
    size_t max_inf = max_frame - hdr_len - 2U;
    if (max_inf > ISODEP_MAX_INF_CAP) {
        max_inf = ISODEP_MAX_INF_CAP;
    }

    const uint32_t max_retries = (io->max_retries > 0U) ? io->max_retries : 3U;
    const uint32_t max_wtx = (io->max_wtx_count > 0U) ? io->max_wtx_count : 10U;
    const uint32_t base_timeout_ms = isodep_clamp_timeout(session->fwt_ms, 1U, io);

    uint8_t tx_frame[ISODEP_MAX_FRAME_NO_CRC] = {0};
    uint8_t ctrl_frame[4] = {0};
    uint8_t rx_frame[ISODEP_MAX_FRAME_NO_CRC] = {0};

    size_t tx_offset = 0U;
    size_t rx_offset = 0U;
    uint32_t wtx_count = 0U;
    bool rx_chaining = false;

    /* Phase 1: Transmit APDU (with TX chaining if tx_len > max_inf) and receive first response I-block. */
    while (tx_offset < tx_len) {
        size_t chunk = tx_len - tx_offset;
        if (chunk > max_inf) {
            chunk = max_inf;
        }
        bool more_tx = (tx_offset + chunk) < tx_len;

        uint8_t tx_pcb = (uint8_t)(BJQ_MFRC522_ISODEP_PCB_IBLOCK | (more_tx ? BJQ_MFRC522_ISODEP_PCB_CHAINING : 0U) |
                                   (use_cid ? BJQ_MFRC522_ISODEP_PCB_CID_FOLLOWING : 0U) |
                                   (session->block_num & BJQ_MFRC522_ISODEP_PCB_BLOCK_NUM_MASK));
        size_t tx_frame_len = 0U;
        tx_frame[tx_frame_len++] = tx_pcb;
        if (use_cid) {
            tx_frame[tx_frame_len++] = session->cid;
        }
        memcpy(&tx_frame[tx_frame_len], &tx_apdu[tx_offset], chunk);
        tx_frame_len += chunk;

        const uint8_t *send_ptr = tx_frame;
        size_t send_len = tx_frame_len;
        uint32_t timeout_ms = base_timeout_ms;
        uint32_t retries = 0U;
        bool block_done = false;

        while (!block_done) {
            size_t rx_len = sizeof(rx_frame);
            esp_err_t err = io->transceive_frame(io->ctx, send_ptr, send_len, rx_frame, &rx_len, timeout_ms);
            timeout_ms = base_timeout_ms;

            if (err != ESP_OK) {
                if (!isodep_is_retryable_err(err) || retries >= max_retries) {
                    return err;
                }
                retries++;
                send_len = isodep_build_rblock(ctrl_frame, true, session);
                send_ptr = ctrl_frame;
                continue;
            }

            uint8_t rx_pcb = 0U;
            const uint8_t *rx_inf = NULL;
            size_t rx_inf_len = 0U;
            err = isodep_parse_rx_header(rx_frame, rx_len, session, &rx_pcb, &rx_inf, &rx_inf_len);
            if (err != ESP_OK) {
                if (retries >= max_retries) {
                    return err;
                }
                retries++;
                send_len = isodep_build_rblock(ctrl_frame, true, session);
                send_ptr = ctrl_frame;
                continue;
            }

            /* S(WTX): waiting time extension requested by PICC. */
            if ((rx_pcb & 0xF7U) == BJQ_MFRC522_ISODEP_PCB_SBLOCK_WTX) {
                if (rx_inf_len != 1U) {
                    return ESP_ERR_INVALID_RESPONSE;
                }
                uint8_t wtxm = (uint8_t)(rx_inf[0] & 0x3FU);
                if (wtxm == 0U || wtxm > BJQ_MFRC522_ISODEP_MAX_WTXM) {
                    return ESP_ERR_INVALID_RESPONSE;
                }
                wtx_count++;
                if (wtx_count > max_wtx) {
                    return ESP_ERR_TIMEOUT;
                }
                send_len = isodep_build_wtx_response(ctrl_frame, wtxm, session);
                send_ptr = ctrl_frame;
                timeout_ms = isodep_clamp_timeout(session->fwt_ms, wtxm, io);
                continue;
            }

            /* R(ACK): either acknowledges chained TX block or requests re-transmission of last I-block. */
            if ((rx_pcb & 0xF6U) == BJQ_MFRC522_ISODEP_PCB_RBLOCK_ACK) {
                uint8_t ack_bn = (uint8_t)(rx_pcb & BJQ_MFRC522_ISODEP_PCB_BLOCK_NUM_MASK);
                if (more_tx && ack_bn == session->block_num) {
                    session->block_num ^= 1U;
                    tx_offset += chunk;
                    block_done = true;
                    continue;
                }
                if (ack_bn != session->block_num) {
                    if (retries >= max_retries) {
                        return ESP_ERR_INVALID_RESPONSE;
                    }
                    retries++;
                    send_ptr = tx_frame;
                    send_len = tx_frame_len;
                    continue;
                }
                return ESP_ERR_INVALID_RESPONSE;
            }

            /* I-Block: valid response only after final TX block with matching block number. */
            if ((rx_pcb & 0xE6U) == BJQ_MFRC522_ISODEP_PCB_IBLOCK) {
                uint8_t ib_bn = (uint8_t)(rx_pcb & BJQ_MFRC522_ISODEP_PCB_BLOCK_NUM_MASK);
                if (more_tx || ib_bn != session->block_num) {
                    return ESP_ERR_INVALID_RESPONSE;
                }
                if (rx_inf_len > rx_buf_size - rx_offset) {
                    return ESP_ERR_INVALID_SIZE;
                }
                if (rx_inf_len > 0U) {
                    memcpy(&rx_apdu[rx_offset], rx_inf, rx_inf_len);
                    rx_offset += rx_inf_len;
                }
                session->block_num ^= 1U;
                tx_offset += chunk;
                rx_chaining = ((rx_pcb & BJQ_MFRC522_ISODEP_PCB_CHAINING) != 0U);
                block_done = true;
                continue;
            }

            return ESP_ERR_INVALID_RESPONSE;
        }
    }

    /* Phase 2: Reassemble chained RX I-blocks from PICC using R(ACK). */
    while (rx_chaining) {
        size_t ack_len = isodep_build_rblock(ctrl_frame, false, session);
        const uint8_t *send_ptr = ctrl_frame;
        size_t send_len = ack_len;
        uint32_t timeout_ms = base_timeout_ms;
        uint32_t retries = 0U;
        bool block_done = false;

        while (!block_done) {
            size_t rx_len = sizeof(rx_frame);
            esp_err_t err = io->transceive_frame(io->ctx, send_ptr, send_len, rx_frame, &rx_len, timeout_ms);
            timeout_ms = base_timeout_ms;

            if (err != ESP_OK) {
                if (!isodep_is_retryable_err(err) || retries >= max_retries) {
                    return err;
                }
                retries++;
                send_len = isodep_build_rblock(ctrl_frame, false, session);
                send_ptr = ctrl_frame;
                continue;
            }

            uint8_t rx_pcb = 0U;
            const uint8_t *rx_inf = NULL;
            size_t rx_inf_len = 0U;
            err = isodep_parse_rx_header(rx_frame, rx_len, session, &rx_pcb, &rx_inf, &rx_inf_len);
            if (err != ESP_OK) {
                if (retries >= max_retries) {
                    return err;
                }
                retries++;
                send_len = isodep_build_rblock(ctrl_frame, false, session);
                send_ptr = ctrl_frame;
                continue;
            }

            if ((rx_pcb & 0xF7U) == BJQ_MFRC522_ISODEP_PCB_SBLOCK_WTX) {
                if (rx_inf_len != 1U) {
                    return ESP_ERR_INVALID_RESPONSE;
                }
                uint8_t wtxm = (uint8_t)(rx_inf[0] & 0x3FU);
                if (wtxm == 0U || wtxm > BJQ_MFRC522_ISODEP_MAX_WTXM) {
                    return ESP_ERR_INVALID_RESPONSE;
                }
                wtx_count++;
                if (wtx_count > max_wtx) {
                    return ESP_ERR_TIMEOUT;
                }
                send_len = isodep_build_wtx_response(ctrl_frame, wtxm, session);
                send_ptr = ctrl_frame;
                timeout_ms = isodep_clamp_timeout(session->fwt_ms, wtxm, io);
                continue;
            }

            if ((rx_pcb & 0xE6U) == BJQ_MFRC522_ISODEP_PCB_IBLOCK) {
                uint8_t ib_bn = (uint8_t)(rx_pcb & BJQ_MFRC522_ISODEP_PCB_BLOCK_NUM_MASK);
                if (ib_bn != session->block_num) {
                    return ESP_ERR_INVALID_RESPONSE;
                }
                if (rx_inf_len > rx_buf_size - rx_offset) {
                    return ESP_ERR_INVALID_SIZE;
                }
                if (rx_inf_len > 0U) {
                    memcpy(&rx_apdu[rx_offset], rx_inf, rx_inf_len);
                    rx_offset += rx_inf_len;
                }
                session->block_num ^= 1U;
                rx_chaining = ((rx_pcb & BJQ_MFRC522_ISODEP_PCB_CHAINING) != 0U);
                block_done = true;
                continue;
            }

            return ESP_ERR_INVALID_RESPONSE;
        }
    }

    *out_rx_len = rx_offset;
    return ESP_OK;
}

esp_err_t bjq_mfrc522_isodep_deselect_io(const bjq_mfrc522_isodep_io_t *io, bjq_mfrc522_isodep_t *session)
{
    if (io == NULL || io->transceive_frame == NULL || session == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    if (!session->active) {
        return ESP_OK;
    }

    uint8_t tx_frame[2] = {0};
    size_t tx_len = 0U;
    uint8_t pcb = BJQ_MFRC522_ISODEP_PCB_SBLOCK_DESELECT;
    if (isodep_use_cid(session)) {
        pcb |= BJQ_MFRC522_ISODEP_PCB_CID_FOLLOWING;
        tx_frame[tx_len++] = pcb;
        tx_frame[tx_len++] = session->cid;
    } else {
        tx_frame[tx_len++] = pcb;
    }

    const uint32_t max_retries = (io->max_retries > 0U) ? io->max_retries : 3U;
    const uint32_t timeout_ms = isodep_clamp_timeout(session->fwt_ms, 1U, io);
    uint8_t rx_frame[ISODEP_MAX_FRAME_NO_CRC] = {0};
    esp_err_t last_err = ESP_ERR_TIMEOUT;

    for (uint32_t attempt = 0U; attempt <= max_retries; attempt++) {
        size_t rx_len = sizeof(rx_frame);
        esp_err_t err = io->transceive_frame(io->ctx, tx_frame, tx_len, rx_frame, &rx_len, timeout_ms);
        if (err == ESP_OK) {
            uint8_t rx_pcb = 0U;
            const uint8_t *rx_inf = NULL;
            size_t rx_inf_len = 0U;
            err = isodep_parse_rx_header(rx_frame, rx_len, session, &rx_pcb, &rx_inf, &rx_inf_len);
            if (err == ESP_OK && (rx_pcb & 0xF7U) == BJQ_MFRC522_ISODEP_PCB_SBLOCK_DESELECT && rx_inf_len == 0U) {
                session->active = false;
                return ESP_OK;
            }
            last_err = ESP_ERR_INVALID_RESPONSE;
        } else {
            last_err = err;
            if (!isodep_is_retryable_err(err)) {
                break;
            }
        }
    }

    session->active = false;
    return last_err;
}
