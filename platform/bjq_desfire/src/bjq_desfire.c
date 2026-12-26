/*
 * SPDX-FileCopyrightText: 2026 Bojaqu
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "sdkconfig.h"
#include "esp_log.h"
#include "bjq_desfire.h"
#include "bjq_desfire_crypto.h"

static const char *TAG = "bjq_desfire";

/* ISO 7816-4 native-wrapped APDU constants */
#define DESFIRE_ISO_CLA 0x90U
#define DESFIRE_ISO_SW1 0x91U
#define DESFIRE_SW2_OK 0x00U
#define DESFIRE_SW2_MORE 0xAFU
#define DESFIRE_SW2_OUT_OF_EEPROM 0x0EU
#define DESFIRE_SW2_INTEGRITY_ERR 0x1EU
#define DESFIRE_SW2_NO_SUCH_KEY 0x40U
#define DESFIRE_SW2_LENGTH_ERR 0x7EU
#define DESFIRE_SW2_PERMISSION_DENIED 0x9DU
#define DESFIRE_SW2_PARAMETER_ERR 0x9EU
#define DESFIRE_SW2_APP_NOT_FOUND 0xA0U
#define DESFIRE_SW2_AUTH_ERR 0xAEU
#define DESFIRE_SW2_BOUNDARY_ERR 0xBEU
#define DESFIRE_SW2_CMD_ABORTED 0xCAU
#define DESFIRE_SW2_DUPLICATE_ERR 0xDEU
#define DESFIRE_SW2_FILE_NOT_FOUND 0xF0U

/* DESFire EV2/EV3 command codes */
#define DESFIRE_CMD_GET_VERSION 0x60U
#define DESFIRE_CMD_SELECT_APP 0x5AU
#define DESFIRE_CMD_AUTH_EV2_FIRST 0x71U
#define DESFIRE_CMD_ADDITIONAL_FRAME 0xAFU
#define DESFIRE_CMD_READ_DATA 0xBDU
#define DESFIRE_CMD_WRITE_DATA 0x3DU
#define DESFIRE_CMD_CREATE_APP 0xCAU
#define DESFIRE_CMD_CREATE_STD_FILE 0xCDU
#define DESFIRE_CMD_CHANGE_KEY 0xC4U

#define DESFIRE_MAC_LEN 8U
#define DESFIRE_TI_LEN 4U
#define DESFIRE_VERSION_TOTAL_LEN 28U
#define DESFIRE_NATIVE_CHUNK_MAX 59U
#define DESFIRE_WORK_BUF_SIZE ((size_t)CONFIG_BJQ_DESFIRE_MAX_DATA_LEN + 32U)

struct bjq_desfire_ctx {
    bjq_desfire_apdu_transceive_fn_t transceive;
    void *transport_ctx;
    bool authenticated;
    uint8_t auth_key_no;
    uint8_t ses_enc_key[BJQ_DESFIRE_AES128_KEY_LEN];
    uint8_t ses_mac_key[BJQ_DESFIRE_AES128_KEY_LEN];
    uint8_t ti[DESFIRE_TI_LEN];
    uint16_t cmd_ctr;
    uint8_t last_sw2;
    uint8_t apdu_tx[CONFIG_BJQ_DESFIRE_MAX_APDU_LEN];
    uint8_t apdu_rx[CONFIG_BJQ_DESFIRE_MAX_APDU_LEN];
    uint8_t work_buf[DESFIRE_WORK_BUF_SIZE];
};

static esp_err_t desfire_sw2_to_err(uint8_t sw2)
{
    switch (sw2) {
    case DESFIRE_SW2_OK:
        return ESP_OK;
    case DESFIRE_SW2_AUTH_ERR:
    case DESFIRE_SW2_PERMISSION_DENIED:
        return ESP_ERR_NOT_ALLOWED;
    case DESFIRE_SW2_INTEGRITY_ERR:
        return ESP_ERR_INVALID_MAC;
    case DESFIRE_SW2_APP_NOT_FOUND:
    case DESFIRE_SW2_FILE_NOT_FOUND:
    case DESFIRE_SW2_NO_SUCH_KEY:
        return ESP_ERR_NOT_FOUND;
    case DESFIRE_SW2_LENGTH_ERR:
    case DESFIRE_SW2_BOUNDARY_ERR:
        return ESP_ERR_INVALID_SIZE;
    case DESFIRE_SW2_PARAMETER_ERR:
        return ESP_ERR_INVALID_ARG;
    case DESFIRE_SW2_OUT_OF_EEPROM:
        return ESP_ERR_NO_MEM;
    case DESFIRE_SW2_CMD_ABORTED:
    case DESFIRE_SW2_DUPLICATE_ERR:
    default:
        return ESP_ERR_INVALID_RESPONSE;
    }
}

static bool desfire_sw2_invalidates_session(uint8_t sw2)
{
    return (sw2 == DESFIRE_SW2_AUTH_ERR || sw2 == DESFIRE_SW2_INTEGRITY_ERR || sw2 == DESFIRE_SW2_CMD_ABORTED);
}

static bool desfire_comm_mode_valid(bjq_desfire_comm_mode_t mode)
{
    return (mode == BJQ_DESFIRE_COMM_PLAIN || mode == BJQ_DESFIRE_COMM_MAC || mode == BJQ_DESFIRE_COMM_FULL);
}

static void desfire_put_le16(uint8_t out[2], uint16_t val)
{
    out[0] = (uint8_t)(val & 0xFFU);
    out[1] = (uint8_t)((val >> 8U) & 0xFFU);
}

static void desfire_put_le24(uint8_t out[3], uint32_t val)
{
    out[0] = (uint8_t)(val & 0xFFU);
    out[1] = (uint8_t)((val >> 8U) & 0xFFU);
    out[2] = (uint8_t)((val >> 16U) & 0xFFU);
}

static void desfire_put_le32(uint8_t out[4], uint32_t val)
{
    out[0] = (uint8_t)(val & 0xFFU);
    out[1] = (uint8_t)((val >> 8U) & 0xFFU);
    out[2] = (uint8_t)((val >> 16U) & 0xFFU);
    out[3] = (uint8_t)((val >> 24U) & 0xFFU);
}

static void desfire_rotl1(const uint8_t in[16], uint8_t out[16])
{
    memcpy(out, &in[1], 15U);
    out[15] = in[0];
}

static esp_err_t desfire_pad_m2(const uint8_t *in, size_t in_len, uint8_t *out, size_t out_cap, size_t *out_len)
{
    size_t padded = ((in_len / 16U) + 1U) * 16U;
    if (padded > out_cap) {
        return ESP_ERR_INVALID_SIZE;
    }
    if (in_len > 0U && in != out) {
        memcpy(out, in, in_len);
    }
    out[in_len] = 0x80U;
    if (padded > in_len + 1U) {
        memset(&out[in_len + 1U], 0, padded - (in_len + 1U));
    }
    *out_len = padded;
    return ESP_OK;
}

static esp_err_t desfire_unpad_m2(const uint8_t *buf, size_t buf_len, size_t *out_plain_len)
{
    if (buf == NULL || out_plain_len == NULL || buf_len == 0U || (buf_len % 16U) != 0U) {
        return ESP_ERR_INVALID_RESPONSE;
    }

    size_t min_idx = (buf_len >= 16U) ? (buf_len - 16U) : 0U;
    for (size_t i = buf_len; i > min_idx; i--) {
        uint8_t b = buf[i - 1U];
        if (b == 0x80U) {
            *out_plain_len = i - 1U;
            return ESP_OK;
        }
        if (b != 0x00U) {
            return ESP_ERR_INVALID_RESPONSE;
        }
    }
    return ESP_ERR_INVALID_RESPONSE;
}

static esp_err_t desfire_compute_iv(const struct bjq_desfire_ctx *ctx, bool is_cmd, uint16_t ctr, uint8_t out_iv[16])
{
    uint8_t iv_in[16] = {0};
    iv_in[0] = is_cmd ? 0xA5U : 0x5AU;
    iv_in[1] = is_cmd ? 0x5AU : 0xA5U;
    memcpy(&iv_in[2], ctx->ti, DESFIRE_TI_LEN);
    desfire_put_le16(&iv_in[6], ctr);

    esp_err_t err = bjq_desfire_aes128_ecb_encrypt(ctx->ses_enc_key, iv_in, out_iv);
    bjq_desfire_zeroize(iv_in, sizeof(iv_in));
    return err;
}

static esp_err_t desfire_compute_cmd_mac(const struct bjq_desfire_ctx *ctx, uint8_t cmd, const uint8_t *hdr,
                                         size_t hdr_len, const uint8_t *data, size_t data_len, uint8_t out_mac_t[8])
{
    uint8_t prefix[7] = {0};
    prefix[0] = cmd;
    desfire_put_le16(&prefix[1], ctx->cmd_ctr);
    memcpy(&prefix[3], ctx->ti, DESFIRE_TI_LEN);

    bjq_desfire_iov_t iovs[3] = {
        {.data = prefix, .len = sizeof(prefix)},
        {.data = hdr, .len = hdr_len},
        {.data = data, .len = data_len},
    };
    uint8_t full_mac[16] = {0};
    esp_err_t err = bjq_desfire_aes128_cmac_iov(ctx->ses_mac_key, iovs, 3U, full_mac);
    if (err == ESP_OK) {
        bjq_desfire_truncate_cmac(full_mac, out_mac_t);
    }
    bjq_desfire_zeroize(full_mac, sizeof(full_mac));
    bjq_desfire_zeroize(prefix, sizeof(prefix));
    return err;
}

static esp_err_t desfire_verify_resp_mac(struct bjq_desfire_ctx *ctx, uint8_t sw2, uint16_t next_ctr,
                                         const uint8_t *resp_data, size_t resp_data_len, const uint8_t rx_mac_t[8])
{
    uint8_t prefix[7] = {0};
    prefix[0] = sw2;
    desfire_put_le16(&prefix[1], next_ctr);
    memcpy(&prefix[3], ctx->ti, DESFIRE_TI_LEN);

    bjq_desfire_iov_t iovs[2] = {
        {.data = prefix, .len = sizeof(prefix)},
        {.data = resp_data, .len = resp_data_len},
    };
    uint8_t full_mac[16] = {0};
    uint8_t exp_mac_t[DESFIRE_MAC_LEN] = {0};

    esp_err_t err = bjq_desfire_aes128_cmac_iov(ctx->ses_mac_key, iovs, 2U, full_mac);
    if (err == ESP_OK) {
        bjq_desfire_truncate_cmac(full_mac, exp_mac_t);
        if (!bjq_desfire_ct_equal(exp_mac_t, rx_mac_t, DESFIRE_MAC_LEN)) {
            err = ESP_ERR_INVALID_MAC;
        }
    }

    bjq_desfire_zeroize(full_mac, sizeof(full_mac));
    bjq_desfire_zeroize(exp_mac_t, sizeof(exp_mac_t));
    bjq_desfire_zeroize(prefix, sizeof(prefix));
    if (err == ESP_ERR_INVALID_MAC) {
        (void)bjq_desfire_clear_session(ctx);
    }
    return err;
}

static esp_err_t desfire_transceive_frame(struct bjq_desfire_ctx *ctx, uint8_t cmd, const uint8_t *tx_data,
                                          size_t tx_data_len, const uint8_t **out_rx_data, size_t *out_rx_data_len,
                                          uint8_t *out_sw2)
{
    size_t tx_len = 0U;
    if (tx_data_len == 0U) {
        if (sizeof(ctx->apdu_tx) < 5U) {
            return ESP_ERR_INVALID_SIZE;
        }
        ctx->apdu_tx[0] = DESFIRE_ISO_CLA;
        ctx->apdu_tx[1] = cmd;
        ctx->apdu_tx[2] = 0x00U;
        ctx->apdu_tx[3] = 0x00U;
        ctx->apdu_tx[4] = 0x00U;
        tx_len = 5U;
    } else {
        if (tx_data == NULL || tx_data_len > 255U || (tx_data_len + 6U) > sizeof(ctx->apdu_tx)) {
            return ESP_ERR_INVALID_SIZE;
        }
        ctx->apdu_tx[0] = DESFIRE_ISO_CLA;
        ctx->apdu_tx[1] = cmd;
        ctx->apdu_tx[2] = 0x00U;
        ctx->apdu_tx[3] = 0x00U;
        ctx->apdu_tx[4] = (uint8_t)tx_data_len;
        memcpy(&ctx->apdu_tx[5], tx_data, tx_data_len);
        ctx->apdu_tx[5U + tx_data_len] = 0x00U;
        tx_len = tx_data_len + 6U;
    }

    size_t rx_len = 0U;
    esp_err_t err =
        ctx->transceive(ctx->transport_ctx, ctx->apdu_tx, tx_len, ctx->apdu_rx, sizeof(ctx->apdu_rx), &rx_len);
    if (err != ESP_OK) {
        return err;
    }
    if (rx_len < 2U || ctx->apdu_rx[rx_len - 2U] != DESFIRE_ISO_SW1) {
        ESP_LOGW(TAG, "Unexpected APDU response framing (len=%u)", (unsigned)rx_len);
        return ESP_ERR_INVALID_RESPONSE;
    }

    uint8_t sw2 = ctx->apdu_rx[rx_len - 1U];
    ctx->last_sw2 = sw2;
    if (out_sw2 != NULL) {
        *out_sw2 = sw2;
    }
    if (out_rx_data != NULL) {
        *out_rx_data = ctx->apdu_rx;
    }
    if (out_rx_data_len != NULL) {
        *out_rx_data_len = rx_len - 2U;
    }
    return ESP_OK;
}

static esp_err_t desfire_collect_rx_frames(struct bjq_desfire_ctx *ctx, uint8_t cmd, const uint8_t *tx_data,
                                           size_t tx_data_len, uint8_t *out_buf, size_t out_cap, size_t *out_total_len)
{
    size_t total = 0U;
    uint8_t cur_cmd = cmd;
    const uint8_t *cur_tx = tx_data;
    size_t cur_tx_len = tx_data_len;

    while (true) {
        const uint8_t *chunk = NULL;
        size_t chunk_len = 0U;
        uint8_t sw2 = 0U;

        esp_err_t err = desfire_transceive_frame(ctx, cur_cmd, cur_tx, cur_tx_len, &chunk, &chunk_len, &sw2);
        if (err != ESP_OK) {
            return err;
        }

        if (sw2 != DESFIRE_SW2_OK && sw2 != DESFIRE_SW2_MORE) {
            if (desfire_sw2_invalidates_session(sw2)) {
                (void)bjq_desfire_clear_session(ctx);
            }
            return desfire_sw2_to_err(sw2);
        }

        if (chunk_len > out_cap - total) {
            return ESP_ERR_INVALID_SIZE;
        }
        if (chunk_len > 0U) {
            memcpy(&out_buf[total], chunk, chunk_len);
            total += chunk_len;
        }

        if (sw2 == DESFIRE_SW2_OK) {
            *out_total_len = total;
            return ESP_OK;
        }

        cur_cmd = DESFIRE_CMD_ADDITIONAL_FRAME;
        cur_tx = NULL;
        cur_tx_len = 0U;
    }
}

static esp_err_t desfire_send_mac_command(struct bjq_desfire_ctx *ctx, uint8_t cmd, const uint8_t *hdr, size_t hdr_len)
{
    uint8_t payload[32] = {0};
    size_t payload_len = hdr_len;
    if (hdr_len > sizeof(payload) - DESFIRE_MAC_LEN) {
        return ESP_ERR_INVALID_SIZE;
    }
    if (hdr_len > 0U) {
        memcpy(payload, hdr, hdr_len);
    }

    uint16_t next_ctr = 0U;
    bool use_mac = ctx->authenticated;
    if (use_mac) {
        if (ctx->cmd_ctr == 0xFFFFU) {
            (void)bjq_desfire_clear_session(ctx);
            return ESP_ERR_INVALID_STATE;
        }
        esp_err_t err = desfire_compute_cmd_mac(ctx, cmd, hdr, hdr_len, NULL, 0U, &payload[hdr_len]);
        if (err != ESP_OK) {
            return err;
        }
        payload_len += DESFIRE_MAC_LEN;
        next_ctr = (uint16_t)(ctx->cmd_ctr + 1U);
    }

    const uint8_t *rx = NULL;
    size_t rx_len = 0U;
    uint8_t sw2 = 0U;
    esp_err_t err = desfire_transceive_frame(ctx, cmd, payload, payload_len, &rx, &rx_len, &sw2);
    bjq_desfire_zeroize(payload, sizeof(payload));
    if (err != ESP_OK) {
        return err;
    }
    if (sw2 != DESFIRE_SW2_OK) {
        if (desfire_sw2_invalidates_session(sw2)) {
            (void)bjq_desfire_clear_session(ctx);
        }
        return desfire_sw2_to_err(sw2);
    }

    if (use_mac) {
        if (rx_len != DESFIRE_MAC_LEN) {
            (void)bjq_desfire_clear_session(ctx);
            return ESP_ERR_INVALID_MAC;
        }
        err = desfire_verify_resp_mac(ctx, sw2, next_ctr, NULL, 0U, rx);
        if (err != ESP_OK) {
            return err;
        }
        ctx->cmd_ctr = next_ctr;
    } else if (rx_len != 0U) {
        return ESP_ERR_INVALID_RESPONSE;
    }

    return ESP_OK;
}

esp_err_t bjq_desfire_init(const bjq_desfire_config_t *config, bjq_desfire_handle_t *out_handle)
{
    if (config == NULL || config->transceive == NULL || out_handle == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    struct bjq_desfire_ctx *ctx = calloc(1, sizeof(*ctx));
    if (ctx == NULL) {
        return ESP_ERR_NO_MEM;
    }

    ctx->transceive = config->transceive;
    ctx->transport_ctx = config->transport_ctx;
    *out_handle = ctx;
    return ESP_OK;
}

esp_err_t bjq_desfire_deinit(bjq_desfire_handle_t handle)
{
    if (handle == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    bjq_desfire_zeroize(handle, sizeof(*handle));
    free(handle);
    return ESP_OK;
}

esp_err_t bjq_desfire_clear_session(bjq_desfire_handle_t handle)
{
    if (handle == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    handle->authenticated = false;
    handle->auth_key_no = 0U;
    handle->cmd_ctr = 0U;
    bjq_desfire_zeroize(handle->ses_enc_key, sizeof(handle->ses_enc_key));
    bjq_desfire_zeroize(handle->ses_mac_key, sizeof(handle->ses_mac_key));
    bjq_desfire_zeroize(handle->ti, sizeof(handle->ti));
    bjq_desfire_zeroize(handle->apdu_tx, sizeof(handle->apdu_tx));
    bjq_desfire_zeroize(handle->apdu_rx, sizeof(handle->apdu_rx));
    bjq_desfire_zeroize(handle->work_buf, sizeof(handle->work_buf));
    return ESP_OK;
}

esp_err_t bjq_desfire_get_last_status(bjq_desfire_handle_t handle, uint8_t *out_sw2)
{
    if (handle == NULL || out_sw2 == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    *out_sw2 = handle->last_sw2;
    return ESP_OK;
}

esp_err_t bjq_desfire_diversify_aes128_key(const uint8_t master_key[BJQ_DESFIRE_AES128_KEY_LEN],
                                           const uint8_t *div_input, size_t div_input_len,
                                           uint8_t out_key[BJQ_DESFIRE_AES128_KEY_LEN])
{
    return bjq_desfire_an10922_diversify(master_key, div_input, div_input_len, out_key);
}

esp_err_t bjq_desfire_get_version(bjq_desfire_handle_t handle, bjq_desfire_version_t *out_version)
{
    if (handle == NULL || out_version == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    uint8_t cmd_mac[DESFIRE_MAC_LEN] = {0};
    const uint8_t *tx_ptr = NULL;
    size_t tx_len = 0U;
    uint16_t next_ctr = 0U;
    bool use_mac = handle->authenticated;

    if (use_mac) {
        if (handle->cmd_ctr == 0xFFFFU) {
            (void)bjq_desfire_clear_session(handle);
            return ESP_ERR_INVALID_STATE;
        }
        esp_err_t err = desfire_compute_cmd_mac(handle, DESFIRE_CMD_GET_VERSION, NULL, 0U, NULL, 0U, cmd_mac);
        if (err != ESP_OK) {
            return err;
        }
        tx_ptr = cmd_mac;
        tx_len = sizeof(cmd_mac);
        next_ctr = (uint16_t)(handle->cmd_ctr + 1U);
    }

    size_t total_len = 0U;
    esp_err_t err = desfire_collect_rx_frames(handle, DESFIRE_CMD_GET_VERSION, tx_ptr, tx_len, handle->work_buf,
                                              sizeof(handle->work_buf), &total_len);
    bjq_desfire_zeroize(cmd_mac, sizeof(cmd_mac));
    if (err != ESP_OK) {
        return err;
    }

    size_t data_len = total_len;
    if (use_mac) {
        if (total_len < DESFIRE_VERSION_TOTAL_LEN + DESFIRE_MAC_LEN) {
            (void)bjq_desfire_clear_session(handle);
            return ESP_ERR_INVALID_MAC;
        }
        data_len = total_len - DESFIRE_MAC_LEN;
        err = desfire_verify_resp_mac(handle, DESFIRE_SW2_OK, next_ctr, handle->work_buf, data_len,
                                      &handle->work_buf[data_len]);
        if (err != ESP_OK) {
            return err;
        }
        handle->cmd_ctr = next_ctr;
    }

    if (data_len < DESFIRE_VERSION_TOTAL_LEN) {
        return ESP_ERR_INVALID_RESPONSE;
    }

    const uint8_t *v = handle->work_buf;
    out_version->hw_vendor_id = v[0];
    out_version->hw_type = v[1];
    out_version->hw_subtype = v[2];
    out_version->hw_major_version = v[3];
    out_version->hw_minor_version = v[4];
    out_version->hw_storage_size = v[5];
    out_version->hw_protocol = v[6];
    out_version->sw_vendor_id = v[7];
    out_version->sw_type = v[8];
    out_version->sw_subtype = v[9];
    out_version->sw_major_version = v[10];
    out_version->sw_minor_version = v[11];
    out_version->sw_storage_size = v[12];
    out_version->sw_protocol = v[13];
    memcpy(out_version->uid, &v[14], 7U);
    memcpy(out_version->batch_no, &v[21], 5U);
    out_version->prod_week = v[26];
    out_version->prod_year = v[27];
    return ESP_OK;
}

esp_err_t bjq_desfire_select_application(bjq_desfire_handle_t handle, const uint8_t aid[BJQ_DESFIRE_AID_LEN])
{
    if (handle == NULL || aid == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    /* Selecting an application invalidates any active EV2 session on the PICC. */
    (void)bjq_desfire_clear_session(handle);

    const uint8_t *rx = NULL;
    size_t rx_len = 0U;
    uint8_t sw2 = 0U;
    esp_err_t err =
        desfire_transceive_frame(handle, DESFIRE_CMD_SELECT_APP, aid, BJQ_DESFIRE_AID_LEN, &rx, &rx_len, &sw2);
    if (err != ESP_OK) {
        return err;
    }
    return desfire_sw2_to_err(sw2);
}

esp_err_t bjq_desfire_auth_ev2_first(bjq_desfire_handle_t handle, uint8_t key_no,
                                     const uint8_t aes_key[BJQ_DESFIRE_AES128_KEY_LEN])
{
    if (handle == NULL || aes_key == NULL || key_no > BJQ_DESFIRE_MAX_KEY_NO) {
        return ESP_ERR_INVALID_ARG;
    }

    (void)bjq_desfire_clear_session(handle);

    uint8_t zero_iv[16] = {0};
    uint8_t rnd_a[16] = {0};
    uint8_t rnd_a_rot[16] = {0};
    uint8_t rnd_b[16] = {0};
    uint8_t rnd_b_rot[16] = {0};
    uint8_t step2_plain[32] = {0};
    uint8_t step2_enc[32] = {0};
    uint8_t step3_dec[32] = {0};
    uint8_t sv1[32] = {0};
    uint8_t sv2[32] = {0};

    esp_err_t err = ESP_FAIL;

    /* Step 1: Send AuthenticateEV2First (0x71) with key_no and LenCap=0x00. */
    uint8_t step1_req[2] = {key_no, 0x00U};
    const uint8_t *rx = NULL;
    size_t rx_len = 0U;
    uint8_t sw2 = 0U;

    err =
        desfire_transceive_frame(handle, DESFIRE_CMD_AUTH_EV2_FIRST, step1_req, sizeof(step1_req), &rx, &rx_len, &sw2);
    if (err != ESP_OK) {
        goto cleanup;
    }
    if (sw2 != DESFIRE_SW2_MORE) {
        err = (sw2 == DESFIRE_SW2_OK) ? ESP_ERR_INVALID_RESPONSE : desfire_sw2_to_err(sw2);
        goto cleanup;
    }
    if (rx_len != 16U) {
        err = ESP_ERR_INVALID_RESPONSE;
        goto cleanup;
    }

    /* Step 2: Decrypt RndB, rotate left by 1 byte, generate TRNG RndA, encrypt RndA || RndB'. */
    err = bjq_desfire_aes128_cbc_crypt(false, aes_key, zero_iv, rx, rnd_b, 16U);
    if (err != ESP_OK) {
        goto cleanup;
    }
    desfire_rotl1(rnd_b, rnd_b_rot);

    bjq_desfire_fill_random(rnd_a, sizeof(rnd_a));
    desfire_rotl1(rnd_a, rnd_a_rot);

    memcpy(&step2_plain[0], rnd_a, 16U);
    memcpy(&step2_plain[16], rnd_b_rot, 16U);

    err = bjq_desfire_aes128_cbc_crypt(true, aes_key, zero_iv, step2_plain, step2_enc, sizeof(step2_enc));
    if (err != ESP_OK) {
        goto cleanup;
    }

    err = desfire_transceive_frame(handle, DESFIRE_CMD_ADDITIONAL_FRAME, step2_enc, sizeof(step2_enc), &rx, &rx_len,
                                   &sw2);
    if (err != ESP_OK) {
        goto cleanup;
    }
    if (sw2 != DESFIRE_SW2_OK) {
        err = desfire_sw2_to_err(sw2);
        goto cleanup;
    }
    if (rx_len != 32U) {
        err = ESP_ERR_INVALID_RESPONSE;
        goto cleanup;
    }

    /* Step 3: Decrypt TI || RndA' || PDcap2 || PCDcap2 and verify RndA' in constant time. */
    err = bjq_desfire_aes128_cbc_crypt(false, aes_key, zero_iv, rx, step3_dec, sizeof(step3_dec));
    if (err != ESP_OK) {
        goto cleanup;
    }

    if (!bjq_desfire_ct_equal(rnd_a_rot, &step3_dec[4], 16U)) {
        ESP_LOGW(TAG, "AuthenticateEV2First RndA' verification failed");
        err = ESP_ERR_NOT_ALLOWED;
        goto cleanup;
    }

    /* Step 4: Derive EV2 session keys (NXP AN12196 SV1 / SV2). */
    sv1[0] = 0xA5U;
    sv1[1] = 0x5AU;
    sv1[2] = 0x00U;
    sv1[3] = 0x01U;
    sv1[4] = 0x00U;
    sv1[5] = 0x80U;
    sv1[6] = rnd_a[0];
    sv1[7] = rnd_a[1];
    for (size_t i = 0U; i < 6U; i++) {
        sv1[8U + i] = (uint8_t)(rnd_a[2U + i] ^ rnd_b[i]);
    }
    memcpy(&sv1[14], &rnd_b[6], 10U);
    memcpy(&sv1[24], &rnd_a[8], 8U);

    memcpy(sv2, sv1, sizeof(sv2));
    sv2[0] = 0x5AU;
    sv2[1] = 0xA5U;

    bjq_desfire_iov_t sv1_iov = {.data = sv1, .len = sizeof(sv1)};
    bjq_desfire_iov_t sv2_iov = {.data = sv2, .len = sizeof(sv2)};

    err = bjq_desfire_aes128_cmac_iov(aes_key, &sv1_iov, 1U, handle->ses_enc_key);
    if (err != ESP_OK) {
        goto cleanup;
    }
    err = bjq_desfire_aes128_cmac_iov(aes_key, &sv2_iov, 1U, handle->ses_mac_key);
    if (err != ESP_OK) {
        goto cleanup;
    }

    memcpy(handle->ti, &step3_dec[0], DESFIRE_TI_LEN);
    handle->auth_key_no = key_no;
    handle->cmd_ctr = 0U;
    handle->authenticated = true;
    err = ESP_OK;

cleanup:
    bjq_desfire_zeroize(rnd_a, sizeof(rnd_a));
    bjq_desfire_zeroize(rnd_a_rot, sizeof(rnd_a_rot));
    bjq_desfire_zeroize(rnd_b, sizeof(rnd_b));
    bjq_desfire_zeroize(rnd_b_rot, sizeof(rnd_b_rot));
    bjq_desfire_zeroize(step2_plain, sizeof(step2_plain));
    bjq_desfire_zeroize(step2_enc, sizeof(step2_enc));
    bjq_desfire_zeroize(step3_dec, sizeof(step3_dec));
    bjq_desfire_zeroize(sv1, sizeof(sv1));
    bjq_desfire_zeroize(sv2, sizeof(sv2));
    if (err != ESP_OK) {
        (void)bjq_desfire_clear_session(handle);
    }
    return err;
}

esp_err_t bjq_desfire_read_data(bjq_desfire_handle_t handle, uint8_t file_id, uint32_t offset, size_t length,
                                bjq_desfire_comm_mode_t comm_mode, uint8_t *out_data, size_t out_buf_size)
{
    if (handle == NULL || out_data == NULL || file_id > BJQ_DESFIRE_MAX_FILE_ID || offset > 0xFFFFFFUL ||
        length == 0U || !desfire_comm_mode_valid(comm_mode)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (length > (size_t)CONFIG_BJQ_DESFIRE_MAX_DATA_LEN || out_buf_size < length) {
        return ESP_ERR_INVALID_SIZE;
    }
    if (comm_mode != BJQ_DESFIRE_COMM_PLAIN && !handle->authenticated) {
        return ESP_ERR_INVALID_STATE;
    }
    if (handle->authenticated && handle->cmd_ctr == 0xFFFFU) {
        (void)bjq_desfire_clear_session(handle);
        return ESP_ERR_INVALID_STATE;
    }

    uint8_t req[7U + DESFIRE_MAC_LEN] = {0};
    req[0] = file_id;
    desfire_put_le24(&req[1], offset);
    desfire_put_le24(&req[4], (uint32_t)length);
    size_t req_len = 7U;

    uint16_t next_ctr = (uint16_t)(handle->cmd_ctr + 1U);
    if (comm_mode != BJQ_DESFIRE_COMM_PLAIN) {
        esp_err_t err = desfire_compute_cmd_mac(handle, DESFIRE_CMD_READ_DATA, req, 7U, NULL, 0U, &req[7]);
        if (err != ESP_OK) {
            return err;
        }
        req_len += DESFIRE_MAC_LEN;
    }

    size_t total_rx = 0U;
    esp_err_t err = desfire_collect_rx_frames(handle, DESFIRE_CMD_READ_DATA, req, req_len, handle->work_buf,
                                              sizeof(handle->work_buf), &total_rx);
    bjq_desfire_zeroize(req, sizeof(req));
    if (err != ESP_OK) {
        bjq_desfire_zeroize(handle->work_buf, sizeof(handle->work_buf));
        return err;
    }

    if (comm_mode == BJQ_DESFIRE_COMM_PLAIN) {
        if (total_rx != length) {
            bjq_desfire_zeroize(handle->work_buf, sizeof(handle->work_buf));
            return ESP_ERR_INVALID_RESPONSE;
        }
        memcpy(out_data, handle->work_buf, length);
        if (handle->authenticated) {
            handle->cmd_ctr = next_ctr;
        }
    } else if (comm_mode == BJQ_DESFIRE_COMM_MAC) {
        if (total_rx != length + DESFIRE_MAC_LEN) {
            (void)bjq_desfire_clear_session(handle);
            return ESP_ERR_INVALID_MAC;
        }
        err = desfire_verify_resp_mac(handle, DESFIRE_SW2_OK, next_ctr, handle->work_buf, length,
                                      &handle->work_buf[length]);
        if (err != ESP_OK) {
            return err;
        }
        handle->cmd_ctr = next_ctr;
        memcpy(out_data, handle->work_buf, length);
    } else {
        /* CommMode.Full: EncRespData (multiple of 16B) || MACt (8B). */
        if (total_rx < (16U + DESFIRE_MAC_LEN) || ((total_rx - DESFIRE_MAC_LEN) % 16U) != 0U) {
            (void)bjq_desfire_clear_session(handle);
            return ESP_ERR_INVALID_MAC;
        }
        size_t enc_len = total_rx - DESFIRE_MAC_LEN;
        err = desfire_verify_resp_mac(handle, DESFIRE_SW2_OK, next_ctr, handle->work_buf, enc_len,
                                      &handle->work_buf[enc_len]);
        if (err != ESP_OK) {
            return err;
        }
        handle->cmd_ctr = next_ctr;

        uint8_t iv_r[16] = {0};
        err = desfire_compute_iv(handle, false, handle->cmd_ctr, iv_r);
        if (err == ESP_OK) {
            err = bjq_desfire_aes128_cbc_crypt(false, handle->ses_enc_key, iv_r, handle->work_buf, handle->work_buf,
                                               enc_len);
        }
        bjq_desfire_zeroize(iv_r, sizeof(iv_r));
        if (err != ESP_OK) {
            bjq_desfire_zeroize(handle->work_buf, sizeof(handle->work_buf));
            return err;
        }

        size_t plain_len = 0U;
        err = desfire_unpad_m2(handle->work_buf, enc_len, &plain_len);
        if (err != ESP_OK || plain_len != length) {
            bjq_desfire_zeroize(handle->work_buf, sizeof(handle->work_buf));
            return ESP_ERR_INVALID_RESPONSE;
        }
        memcpy(out_data, handle->work_buf, length);
    }

    bjq_desfire_zeroize(handle->work_buf, sizeof(handle->work_buf));
    return ESP_OK;
}

esp_err_t bjq_desfire_write_data(bjq_desfire_handle_t handle, uint8_t file_id, uint32_t offset, const uint8_t *data,
                                 size_t length, bjq_desfire_comm_mode_t comm_mode)
{
    if (handle == NULL || data == NULL || file_id > BJQ_DESFIRE_MAX_FILE_ID || offset > 0xFFFFFFUL || length == 0U ||
        !desfire_comm_mode_valid(comm_mode)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (length > (size_t)CONFIG_BJQ_DESFIRE_MAX_DATA_LEN) {
        return ESP_ERR_INVALID_SIZE;
    }
    if (comm_mode != BJQ_DESFIRE_COMM_PLAIN && !handle->authenticated) {
        return ESP_ERR_INVALID_STATE;
    }
    if (handle->authenticated && handle->cmd_ctr == 0xFFFFU) {
        (void)bjq_desfire_clear_session(handle);
        return ESP_ERR_INVALID_STATE;
    }

    /* Assemble CmdHeader(7) + CmdData/EncCmdData + optional MACt(8) in handle->work_buf. */
    uint8_t *buf = handle->work_buf;
    buf[0] = file_id;
    desfire_put_le24(&buf[1], offset);
    desfire_put_le24(&buf[4], (uint32_t)length);

    size_t body_len = 0U;
    esp_err_t err = ESP_OK;

    if (comm_mode == BJQ_DESFIRE_COMM_FULL) {
        err = desfire_pad_m2(data, length, &buf[7], sizeof(handle->work_buf) - 7U - DESFIRE_MAC_LEN, &body_len);
        if (err != ESP_OK) {
            goto cleanup;
        }
        uint8_t iv_c[16] = {0};
        err = desfire_compute_iv(handle, true, handle->cmd_ctr, iv_c);
        if (err == ESP_OK) {
            err = bjq_desfire_aes128_cbc_crypt(true, handle->ses_enc_key, iv_c, &buf[7], &buf[7], body_len);
        }
        bjq_desfire_zeroize(iv_c, sizeof(iv_c));
        if (err != ESP_OK) {
            goto cleanup;
        }
    } else {
        if (7U + length + DESFIRE_MAC_LEN > sizeof(handle->work_buf)) {
            err = ESP_ERR_INVALID_SIZE;
            goto cleanup;
        }
        memcpy(&buf[7], data, length);
        body_len = length;
    }

    size_t total_tx = 7U + body_len;
    if (comm_mode != BJQ_DESFIRE_COMM_PLAIN) {
        err = desfire_compute_cmd_mac(handle, DESFIRE_CMD_WRITE_DATA, buf, 7U, &buf[7], body_len, &buf[total_tx]);
        if (err != ESP_OK) {
            goto cleanup;
        }
        total_tx += DESFIRE_MAC_LEN;
    }

    uint16_t next_ctr = (uint16_t)(handle->cmd_ctr + 1U);
    size_t sent = 0U;
    uint8_t cur_cmd = DESFIRE_CMD_WRITE_DATA;
    const uint8_t *rx = NULL;
    size_t rx_len = 0U;
    uint8_t sw2 = 0U;

    while (sent < total_tx) {
        size_t chunk = total_tx - sent;
        if (chunk > DESFIRE_NATIVE_CHUNK_MAX) {
            chunk = DESFIRE_NATIVE_CHUNK_MAX;
        }
        bool is_last = (sent + chunk) == total_tx;

        err = desfire_transceive_frame(handle, cur_cmd, &buf[sent], chunk, &rx, &rx_len, &sw2);
        if (err != ESP_OK) {
            goto cleanup;
        }
        sent += chunk;

        if (!is_last) {
            if (sw2 != DESFIRE_SW2_MORE) {
                if (desfire_sw2_invalidates_session(sw2)) {
                    (void)bjq_desfire_clear_session(handle);
                }
                err = (sw2 == DESFIRE_SW2_OK) ? ESP_ERR_INVALID_RESPONSE : desfire_sw2_to_err(sw2);
                goto cleanup;
            }
            cur_cmd = DESFIRE_CMD_ADDITIONAL_FRAME;
        } else {
            if (sw2 != DESFIRE_SW2_OK) {
                if (desfire_sw2_invalidates_session(sw2)) {
                    (void)bjq_desfire_clear_session(handle);
                }
                err = desfire_sw2_to_err(sw2);
                goto cleanup;
            }
        }
    }

    if (comm_mode != BJQ_DESFIRE_COMM_PLAIN) {
        if (rx_len != DESFIRE_MAC_LEN) {
            (void)bjq_desfire_clear_session(handle);
            err = ESP_ERR_INVALID_MAC;
            goto cleanup;
        }
        err = desfire_verify_resp_mac(handle, DESFIRE_SW2_OK, next_ctr, NULL, 0U, rx);
        if (err != ESP_OK) {
            goto cleanup;
        }
        handle->cmd_ctr = next_ctr;
    } else {
        if (rx_len != 0U) {
            err = ESP_ERR_INVALID_RESPONSE;
            goto cleanup;
        }
        if (handle->authenticated) {
            handle->cmd_ctr = next_ctr;
        }
    }

cleanup:
    bjq_desfire_zeroize(handle->work_buf, sizeof(handle->work_buf));
    return err;
}

esp_err_t bjq_desfire_create_application(bjq_desfire_handle_t handle, const uint8_t aid[BJQ_DESFIRE_AID_LEN],
                                         uint8_t key_settings_1, uint8_t key_settings_2)
{
    if (handle == NULL || aid == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (aid[0] == 0x00U && aid[1] == 0x00U && aid[2] == 0x00U) {
        return ESP_ERR_INVALID_ARG;
    }
    /* Enforce AES-128 key type (bits 7..6 = 10b) and 1..14 keys. */
    if ((key_settings_2 & 0xC0U) != 0x80U || (key_settings_2 & 0x0FU) == 0U || (key_settings_2 & 0x0FU) > 14U) {
        return ESP_ERR_INVALID_ARG;
    }

    uint8_t hdr[5] = {aid[0], aid[1], aid[2], key_settings_1, key_settings_2};
    return desfire_send_mac_command(handle, DESFIRE_CMD_CREATE_APP, hdr, sizeof(hdr));
}

esp_err_t bjq_desfire_create_std_data_file(bjq_desfire_handle_t handle, uint8_t file_id,
                                           bjq_desfire_comm_mode_t comm_mode, uint16_t access_rights,
                                           uint32_t file_size)
{
    if (handle == NULL || file_id > BJQ_DESFIRE_MAX_FILE_ID || !desfire_comm_mode_valid(comm_mode) ||
        file_size == 0UL || file_size > 0xFFFFFFUL) {
        return ESP_ERR_INVALID_ARG;
    }

    uint8_t hdr[7] = {0};
    hdr[0] = file_id;
    hdr[1] = (uint8_t)comm_mode;
    desfire_put_le16(&hdr[2], access_rights);
    desfire_put_le24(&hdr[4], file_size);
    return desfire_send_mac_command(handle, DESFIRE_CMD_CREATE_STD_FILE, hdr, sizeof(hdr));
}

esp_err_t bjq_desfire_change_key(bjq_desfire_handle_t handle, uint8_t key_no,
                                 const uint8_t new_key[BJQ_DESFIRE_AES128_KEY_LEN], uint8_t new_key_ver,
                                 const uint8_t old_key[BJQ_DESFIRE_AES128_KEY_LEN])
{
    if (handle == NULL || new_key == NULL || key_no > BJQ_DESFIRE_MAX_KEY_NO) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!handle->authenticated) {
        return ESP_ERR_INVALID_STATE;
    }
    if (handle->cmd_ctr == 0xFFFFU) {
        (void)bjq_desfire_clear_session(handle);
        return ESP_ERR_INVALID_STATE;
    }

    bool same_key = (key_no == handle->auth_key_no);
    if (!same_key && old_key == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    uint8_t key_data_plain[32] = {0};
    uint8_t key_data_enc[32] = {0};
    uint8_t iv_c[16] = {0};
    uint8_t payload[1U + 32U + DESFIRE_MAC_LEN] = {0};
    esp_err_t err = ESP_FAIL;

    size_t raw_len = 0U;
    if (same_key) {
        memcpy(&key_data_plain[0], new_key, BJQ_DESFIRE_AES128_KEY_LEN);
        key_data_plain[16] = new_key_ver;
        raw_len = 17U;
    } else {
        for (size_t i = 0U; i < BJQ_DESFIRE_AES128_KEY_LEN; i++) {
            key_data_plain[i] = (uint8_t)(new_key[i] ^ old_key[i]);
        }
        key_data_plain[16] = new_key_ver;
        uint32_t crc = bjq_desfire_crc32_jam(new_key, BJQ_DESFIRE_AES128_KEY_LEN);
        desfire_put_le32(&key_data_plain[17], crc);
        raw_len = 21U;
    }

    size_t padded_len = 0U;
    err = desfire_pad_m2(key_data_plain, raw_len, key_data_plain, sizeof(key_data_plain), &padded_len);
    if (err != ESP_OK || padded_len != 32U) {
        goto cleanup;
    }

    err = desfire_compute_iv(handle, true, handle->cmd_ctr, iv_c);
    if (err != ESP_OK) {
        goto cleanup;
    }
    err = bjq_desfire_aes128_cbc_crypt(true, handle->ses_enc_key, iv_c, key_data_plain, key_data_enc, 32U);
    if (err != ESP_OK) {
        goto cleanup;
    }

    payload[0] = key_no;
    memcpy(&payload[1], key_data_enc, 32U);
    err = desfire_compute_cmd_mac(handle, DESFIRE_CMD_CHANGE_KEY, &payload[0], 1U, key_data_enc, 32U, &payload[33]);
    if (err != ESP_OK) {
        goto cleanup;
    }

    uint16_t next_ctr = (uint16_t)(handle->cmd_ctr + 1U);
    const uint8_t *rx = NULL;
    size_t rx_len = 0U;
    uint8_t sw2 = 0U;
    err = desfire_transceive_frame(handle, DESFIRE_CMD_CHANGE_KEY, payload, sizeof(payload), &rx, &rx_len, &sw2);
    if (err != ESP_OK) {
        goto cleanup;
    }
    if (sw2 != DESFIRE_SW2_OK) {
        if (desfire_sw2_invalidates_session(sw2)) {
            (void)bjq_desfire_clear_session(handle);
        }
        err = desfire_sw2_to_err(sw2);
        goto cleanup;
    }

    if (same_key) {
        /* Changing the currently authenticated key invalidates the EV2 session on the card (no resp MAC). */
        if (rx_len != 0U) {
            err = ESP_ERR_INVALID_RESPONSE;
        }
        (void)bjq_desfire_clear_session(handle);
    } else {
        if (rx_len != DESFIRE_MAC_LEN) {
            (void)bjq_desfire_clear_session(handle);
            err = ESP_ERR_INVALID_MAC;
            goto cleanup;
        }
        err = desfire_verify_resp_mac(handle, DESFIRE_SW2_OK, next_ctr, NULL, 0U, rx);
        if (err == ESP_OK) {
            handle->cmd_ctr = next_ctr;
        }
    }

cleanup:
    bjq_desfire_zeroize(key_data_plain, sizeof(key_data_plain));
    bjq_desfire_zeroize(key_data_enc, sizeof(key_data_enc));
    bjq_desfire_zeroize(iv_c, sizeof(iv_c));
    bjq_desfire_zeroize(payload, sizeof(payload));
    return err;
}

#ifdef CONFIG_BJQ_DESFIRE_ENABLE_TEST_HOOKS
bool bjq_desfire_test_get_session_debug(const struct bjq_desfire_ctx *ctx, uint8_t out_enc_key[16],
                                        uint8_t out_mac_key[16], uint8_t out_ti[4], uint16_t *out_cmd_ctr)
{
    if (ctx == NULL) {
        return false;
    }
    if (out_enc_key != NULL) {
        memcpy(out_enc_key, ctx->ses_enc_key, BJQ_DESFIRE_AES128_KEY_LEN);
    }
    if (out_mac_key != NULL) {
        memcpy(out_mac_key, ctx->ses_mac_key, BJQ_DESFIRE_AES128_KEY_LEN);
    }
    if (out_ti != NULL) {
        memcpy(out_ti, ctx->ti, DESFIRE_TI_LEN);
    }
    if (out_cmd_ctr != NULL) {
        *out_cmd_ctr = ctx->cmd_ctr;
    }
    return ctx->authenticated;
}
#endif
