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

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @file bjq_desfire.h
 * @brief Public API for the Bojaqu MIFARE DESFire EV2/EV3 AES-128 mutual auth and secure messaging library.
 */

/**
 * @brief Length in bytes of an AES-128 key used by MIFARE DESFire EV2/EV3.
 */
#define BJQ_DESFIRE_AES128_KEY_LEN 16U

/**
 * @brief Length in bytes of a MIFARE DESFire Application Identifier (AID).
 */
#define BJQ_DESFIRE_AID_LEN 3U

/**
 * @brief Maximum diversification input length in bytes accepted by bjq_desfire_diversify_aes128_key() (NXP AN10922).
 */
#define BJQ_DESFIRE_DIV_INPUT_MAX_LEN 31U

/**
 * @brief Maximum DESFire standard file ID (0..31).
 */
#define BJQ_DESFIRE_MAX_FILE_ID 31U

/**
 * @brief Maximum DESFire AES-128 key slot number within an application (0..13).
 */
#define BJQ_DESFIRE_MAX_KEY_NO 13U

/**
 * @brief Initializer for the PICC-level Master Application AID (00:00:00).
 */
#define BJQ_DESFIRE_PICC_AID {0x00U, 0x00U, 0x00U}

/**
 * @brief Build the DESFire `key_settings_2` byte for an AES-128 application (`0x80 | (num_keys & 0x0F)`).
 *
 * @param num_keys Number of AES-128 keys in the application (1..14).
 */
#define BJQ_DESFIRE_KEY_SETTINGS2_AES(num_keys) ((uint8_t)(0x80U | ((uint8_t)(num_keys) & 0x0FU)))

/**
 * @brief Pack DESFire 16-bit file access rights (`Read`, `Write`, `ReadWrite`, `Change` nibbles, 0x0..0xF).
 *
 * Nibbles `0x0..0xD` reference application keys 0..13, `0xE` means Free access, and `0xF` means Deny access.
 * Serialized on the wire in little-endian order (`byte0 = (rw << 4) | change`, `byte1 = (read << 4) | write`).
 *
 * @param read   Key index (0..13), 0xE (free), or 0xF (never) for Read access.
 * @param write  Key index (0..13), 0xE (free), or 0xF (never) for Write access.
 * @param rw     Key index (0..13), 0xE (free), or 0xF (never) for Read+Write access.
 * @param change Key index (0..13), 0xE (free), or 0xF (never) for ChangeFileSettings access.
 */
#define BJQ_DESFIRE_ACCESS_RIGHTS(read, write, rw, change)                                                             \
    ((uint16_t)((((uint16_t)(read) & 0x0FU) << 12U) | (((uint16_t)(write) & 0x0FU) << 8U) |                            \
                (((uint16_t)(rw) & 0x0FU) << 4U) | ((uint16_t)(change) & 0x0FU)))

/**
 * @brief Injected ISO/IEC 14443-4 (ISO-DEP) APDU transceive callback.
 *
 * Wraps an NFC reader transport such as `bjq_mfrc522_isodep_transceive()` or a Unity mock card.
 *
 * @param[in]  transport_ctx Opaque transport pointer from bjq_desfire_config_t::transport_ctx.
 * @param[in]  tx_apdu       Outgoing ISO 7816-4 native-wrapped APDU bytes.
 * @param[in]  tx_len        Outgoing APDU byte length.
 * @param[out] rx_apdu       Destination buffer for the response APDU (including SW1/SW2).
 * @param[in]  rx_buf_size   Capacity of @p rx_apdu in bytes.
 * @param[out] out_rx_len    Number of valid response bytes written into @p rx_apdu.
 *
 * @return ESP_OK on transport success, or a transport error code on RF/I/O failure.
 */
typedef esp_err_t (*bjq_desfire_apdu_transceive_fn_t)(void *transport_ctx, const uint8_t *tx_apdu, size_t tx_len,
                                                      uint8_t *rx_apdu, size_t rx_buf_size, size_t *out_rx_len);

/**
 * @brief MIFARE DESFire EV2/EV3 secure messaging communication modes (NXP AN12196).
 */
typedef enum {
    BJQ_DESFIRE_COMM_PLAIN = 0, /**< Plaintext transfer (no MAC, no encryption; increments CmdCtr if authenticated). */
    BJQ_DESFIRE_COMM_MAC = 1,   /**< Plaintext data authenticated with 8-byte truncated AES-128-CMAC. */
    BJQ_DESFIRE_COMM_FULL = 3,  /**< AES-128-CBC encrypted data + 8-byte truncated AES-128-CMAC. */
} bjq_desfire_comm_mode_t;

/**
 * @brief Parsed 28-byte MIFARE DESFire hardware, software, and production metadata from `GetVersion` (`0x60`).
 */
typedef struct {
    uint8_t hw_vendor_id;     /**< Hardware vendor ID (0x04 = NXP Semiconductors). */
    uint8_t hw_type;          /**< Hardware type (0x01 = MIFARE DESFire). */
    uint8_t hw_subtype;       /**< Hardware subtype. */
    uint8_t hw_major_version; /**< Hardware major version (0x12 = EV2, 0x33 = EV3). */
    uint8_t hw_minor_version; /**< Hardware minor version. */
    uint8_t hw_storage_size;  /**< Encoded EEPROM size (e.g., 0x16 = 2 KB, 0x18 = 4 KB, 0x1A = 8 KB). */
    uint8_t hw_protocol;      /**< Communication protocol type (0x05 = ISO/IEC 14443-4). */
    uint8_t sw_vendor_id;     /**< Software vendor ID. */
    uint8_t sw_type;          /**< Software type. */
    uint8_t sw_subtype;       /**< Software subtype. */
    uint8_t sw_major_version; /**< Software major version. */
    uint8_t sw_minor_version; /**< Software minor version. */
    uint8_t sw_storage_size;  /**< Encoded software storage size. */
    uint8_t sw_protocol;      /**< Software protocol type. */
    uint8_t uid[7];           /**< 7-byte card UID (or random/masked value depending on card config). */
    uint8_t batch_no[5];      /**< 5-byte production batch number. */
    uint8_t prod_week;        /**< Production calendar week (BCD). */
    uint8_t prod_year;        /**< Production year (BCD). */
} bjq_desfire_version_t;

/**
 * @brief Opaque handle representing a MIFARE DESFire EV2/EV3 protocol session context.
 */
typedef struct bjq_desfire_ctx *bjq_desfire_handle_t;

/**
 * @brief Configuration for initializing a hardware-agnostic DESFire EV2/EV3 handle.
 */
typedef struct {
    bjq_desfire_apdu_transceive_fn_t transceive; /**< Required ISO-DEP APDU transceive callback. */
    void *transport_ctx;                         /**< Optional opaque pointer forwarded to @p transceive. */
} bjq_desfire_config_t;

/**
 * @brief Allocate and initialize a MIFARE DESFire EV2/EV3 protocol handle.
 *
 * @param[in]  config     Configuration specifying the APDU transceive callback. Must not be NULL.
 * @param[out] out_handle Returned opaque handle on success. Must not be NULL.
 *
 * @return
 *      - ESP_OK on success
 *      - ESP_ERR_INVALID_ARG if @p config, @p config->transceive, or @p out_handle is NULL
 *      - ESP_ERR_NO_MEM if context allocation fails
 */
esp_err_t bjq_desfire_init(const bjq_desfire_config_t *config, bjq_desfire_handle_t *out_handle);

/**
 * @brief Zeroize all session secrets and release resources associated with a DESFire handle.
 *
 * @param[in] handle Active handle returned by bjq_desfire_init(). Must not be NULL.
 *
 * @return
 *      - ESP_OK on success
 *      - ESP_ERR_INVALID_ARG if @p handle is NULL
 */
esp_err_t bjq_desfire_deinit(bjq_desfire_handle_t handle);

/**
 * @brief Derive a per-card AES-128 diversified key using NXP AN10922 Section 2.2.1.
 *
 * Computes AES-128-CMAC over `0x01 || div_input` padded to 32 bytes (using subkey K2 when
 * `div_input_len < 31`, or unpadded with subkey K1 when `div_input_len == 31`). Typical
 * `div_input` layout is `UID || AID || SystemIdentifier`.
 *
 * @param[in]  master_key    16-byte master AES-128 key. Must not be NULL.
 * @param[in]  div_input     Diversification input bytes (1..31 bytes). Must not be NULL.
 * @param[in]  div_input_len Length of @p div_input in bytes (must be 1..31).
 * @param[out] out_key       Destination receiving the 16-byte diversified AES-128 key. Must not be NULL.
 *
 * @return
 *      - ESP_OK on success
 *      - ESP_ERR_INVALID_ARG if pointers are NULL or @p div_input_len is 0 or exceeds 31
 *      - ESP_FAIL if the underlying PSA Crypto AES operation fails
 */
esp_err_t bjq_desfire_diversify_aes128_key(const uint8_t master_key[BJQ_DESFIRE_AES128_KEY_LEN],
                                           const uint8_t *div_input, size_t div_input_len,
                                           uint8_t out_key[BJQ_DESFIRE_AES128_KEY_LEN]);

/**
 * @brief Read hardware, software, and production metadata via `GetVersion` (`0x60` / `0xAF`).
 *
 * Automatically executes plain framing when unauthenticated and EV2 `CommMode.MAC` when an
 * EV2 session is active.
 *
 * @param[in]  handle      Active DESFire handle. Must not be NULL.
 * @param[out] out_version Destination structure populated with the 28-byte version record. Must not be NULL.
 *
 * @return
 *      - ESP_OK on success
 *      - ESP_ERR_INVALID_ARG if @p handle or @p out_version is NULL
 *      - ESP_ERR_INVALID_MAC if response CMAC verification fails in an authenticated session
 *      - ESP_ERR_INVALID_RESPONSE if the card returns an unexpected status or malformed length
 *      - Other error codes propagated from the injected APDU transport
 */
esp_err_t bjq_desfire_get_version(bjq_desfire_handle_t handle, bjq_desfire_version_t *out_version);

/**
 * @brief Select a DESFire application by its 3-byte AID (`SelectApplication`, `0x5A`).
 *
 * Always clears and zeroizes any active EV2 authentication session state because selecting
 * an application invalidates authentication on the PICC.
 *
 * @param[in] handle Active DESFire handle. Must not be NULL.
 * @param[in] aid    3-byte Application Identifier (use `BJQ_DESFIRE_PICC_AID` for PICC master app). Must not be NULL.
 *
 * @return
 *      - ESP_OK on success
 *      - ESP_ERR_INVALID_ARG if @p handle or @p aid is NULL
 *      - ESP_ERR_NOT_FOUND if the card reports Application Not Found (`0xA0`)
 *      - ESP_ERR_INVALID_RESPONSE or transport error on protocol/RF failure
 */
esp_err_t bjq_desfire_select_application(bjq_desfire_handle_t handle, const uint8_t aid[BJQ_DESFIRE_AID_LEN]);

/**
 * @brief Perform MIFARE DESFire EV2/EV3 AES-128 mutual authentication (`AuthenticateEV2First`, `0x71`).
 *
 * Uses ESP-IDF hardware TRNG (`esp_fill_random()`) for `RndA`, verifies the card's rotated `RndA'`
 * in constant time, derives `SesAuthENCKey` and `SesAuthMACKey` per NXP AN12196 SV1/SV2, captures
 * the 4-byte Transaction Identifier (`TI`), and resets `CmdCtr = 0`. Zeroizes all temporary key
 * material and nonces before returning (and clears session state on any failure).
 *
 * @param[in] handle  Active DESFire handle. Must not be NULL.
 * @param[in] key_no  Target application key slot (0..13).
 * @param[in] aes_key 16-byte AES-128 authentication key. Must not be NULL.
 *
 * @return
 *      - ESP_OK on mutual authentication success
 *      - ESP_ERR_INVALID_ARG if @p handle or @p aes_key is NULL, or @p key_no > 13
 *      - ESP_ERR_NOT_ALLOWED if the card rejects authentication (`0xAE`) or `RndA'` verification fails
 *      - ESP_ERR_INVALID_RESPONSE or transport error on framing/protocol failure
 */
esp_err_t bjq_desfire_auth_ev2_first(bjq_desfire_handle_t handle, uint8_t key_no,
                                     const uint8_t aes_key[BJQ_DESFIRE_AES128_KEY_LEN]);

/**
 * @brief Read bytes from a DESFire Standard Data File (`ReadData`, `0xBD`) with automatic `0xAF` continuation.
 *
 * Supports `CommMode.Plain`, `CommMode.MAC`, and `CommMode.Full` (AES-128-CBC decryption + ISO 9797-1 M2
 * unpadding + constant-time 8-byte truncated CMAC verification). `CommMode.MAC` and `CommMode.Full`
 * require an active session from bjq_desfire_auth_ev2_first().
 *
 * @param[in]  handle       Active DESFire handle. Must not be NULL.
 * @param[in]  file_id      Target file ID (0..31).
 * @param[in]  offset       24-bit byte offset within the file (`0..0xFFFFFF`).
 * @param[in]  length       Number of bytes to read (`1..CONFIG_BJQ_DESFIRE_MAX_DATA_LEN`).
 * @param[in]  comm_mode    Security communication mode (`PLAIN`, `MAC`, or `FULL`).
 * @param[out] out_data     Destination buffer receiving @p length plaintext bytes. Must not be NULL.
 * @param[in]  out_buf_size Capacity of @p out_data in bytes (must be >= @p length).
 *
 * @return
 *      - ESP_OK on success
 *      - ESP_ERR_INVALID_ARG if arguments are NULL or out of range
 *      - ESP_ERR_INVALID_SIZE if @p out_buf_size < @p length or @p length exceeds CONFIG_BJQ_DESFIRE_MAX_DATA_LEN
 *      - ESP_ERR_INVALID_STATE if `MAC`/`FULL` is requested without an active EV2 session or `CmdCtr` overflowed
 *      - ESP_ERR_INVALID_MAC if response truncated CMAC verification fails
 *      - ESP_ERR_NOT_ALLOWED / ESP_ERR_NOT_FOUND / ESP_ERR_INVALID_RESPONSE on card error status
 */
esp_err_t bjq_desfire_read_data(bjq_desfire_handle_t handle, uint8_t file_id, uint32_t offset, size_t length,
                                bjq_desfire_comm_mode_t comm_mode, uint8_t *out_data, size_t out_buf_size);

/**
 * @brief Write bytes to a DESFire Standard Data File (`WriteData`, `0x3D`) with automatic `0xAF` chunking.
 *
 * Supports `CommMode.Plain`, `CommMode.MAC`, and `CommMode.Full` (ISO 9797-1 M2 padding + AES-128-CBC
 * encryption + 8-byte truncated CMAC on command and response).
 *
 * @param[in] handle    Active DESFire handle. Must not be NULL.
 * @param[in] file_id   Target file ID (0..31).
 * @param[in] offset    24-bit byte offset within the file (`0..0xFFFFFF`).
 * @param[in] data      Plaintext bytes to write. Must not be NULL.
 * @param[in] length    Number of bytes to write (`1..CONFIG_BJQ_DESFIRE_MAX_DATA_LEN`).
 * @param[in] comm_mode Security communication mode (`PLAIN`, `MAC`, or `FULL`).
 *
 * @return
 *      - ESP_OK on success
 *      - ESP_ERR_INVALID_ARG if arguments are NULL or out of range
 *      - ESP_ERR_INVALID_SIZE if @p length exceeds CONFIG_BJQ_DESFIRE_MAX_DATA_LEN
 *      - ESP_ERR_INVALID_STATE if `MAC`/`FULL` is requested without an active EV2 session or `CmdCtr` overflowed
 *      - ESP_ERR_INVALID_MAC if response truncated CMAC verification fails
 *      - ESP_ERR_NOT_ALLOWED / ESP_ERR_NOT_FOUND / ESP_ERR_INVALID_RESPONSE on card error status
 */
esp_err_t bjq_desfire_write_data(bjq_desfire_handle_t handle, uint8_t file_id, uint32_t offset, const uint8_t *data,
                                 size_t length, bjq_desfire_comm_mode_t comm_mode);

/**
 * @brief Create a new AES-128 DESFire application (`CreateApplication`, `0xCA`).
 *
 * Requires the PICC Master Application (`00:00:00`) to be selected and authenticated with the PICC Master Key
 * (or free creation enabled). Enforces AES-128 crypto bits (`(key_settings_2 & 0xC0) == 0x80`) and rejects
 * legacy DES/3DES applications.
 *
 * @param[in] handle         Active DESFire handle. Must not be NULL.
 * @param[in] aid            3-byte non-zero Application Identifier. Must not be NULL.
 * @param[in] key_settings_1 Application key settings byte 1 (e.g., `0x0F`).
 * @param[in] key_settings_2 Application key settings byte 2 (use `BJQ_DESFIRE_KEY_SETTINGS2_AES(n)`).
 *
 * @return
 *      - ESP_OK on success
 *      - ESP_ERR_INVALID_ARG if pointers are NULL, AID is all-zero, or AES crypto bits (`0x80`) are not set
 *      - ESP_ERR_INVALID_MAC if response CMAC verification fails
 *      - ESP_ERR_NOT_ALLOWED / ESP_ERR_INVALID_RESPONSE on card error status
 */
esp_err_t bjq_desfire_create_application(bjq_desfire_handle_t handle, const uint8_t aid[BJQ_DESFIRE_AID_LEN],
                                         uint8_t key_settings_1, uint8_t key_settings_2);

/**
 * @brief Create a Standard Data File inside the currently selected DESFire application (`CreateStdDataFile`, `0xCD`).
 *
 * @param[in] handle        Active DESFire handle. Must not be NULL.
 * @param[in] file_id       File ID (`0..31`).
 * @param[in] comm_mode     File security communication mode (`PLAIN`, `MAC`, or `FULL`).
 * @param[in] access_rights 16-bit packed access rights (use `BJQ_DESFIRE_ACCESS_RIGHTS()`).
 * @param[in] file_size     24-bit file size in bytes (`1..0xFFFFFF`).
 *
 * @return
 *      - ESP_OK on success
 *      - ESP_ERR_INVALID_ARG if arguments are invalid or out of range
 *      - ESP_ERR_INVALID_MAC if response CMAC verification fails
 *      - ESP_ERR_NOT_ALLOWED / ESP_ERR_INVALID_RESPONSE on card error status
 */
esp_err_t bjq_desfire_create_std_data_file(bjq_desfire_handle_t handle, uint8_t file_id,
                                           bjq_desfire_comm_mode_t comm_mode, uint16_t access_rights,
                                           uint32_t file_size);

/**
 * @brief Change an AES-128 key slot inside the currently selected application (`ChangeKey`, `0xC4`).
 *
 * Requires an active EV2 session. When changing the currently authenticated key (`key_no == auth_key_no`),
 * @p old_key may be NULL and the session is automatically cleared on success per NXP AN12196. When changing
 * a different key slot (`key_no != auth_key_no`), @p old_key must be non-NULL (used for XOR + JAMCRC) and
 * the active session remains valid with response CMAC verification.
 *
 * @param[in] handle      Active DESFire handle with active EV2 authentication. Must not be NULL.
 * @param[in] key_no      Target AES-128 key slot (`0..13`).
 * @param[in] new_key     16-byte new AES-128 key material. Must not be NULL.
 * @param[in] new_key_ver New 8-bit key version stored on the card.
 * @param[in] old_key     16-byte previous AES-128 key (required if changing a key other than the authenticated key;
 *                        may be NULL when changing the currently authenticated key).
 *
 * @return
 *      - ESP_OK on success
 *      - ESP_ERR_INVALID_ARG if arguments are NULL/out of range or @p old_key is NULL for a different key slot
 *      - ESP_ERR_INVALID_STATE if no EV2 session is active or `CmdCtr` overflowed
 *      - ESP_ERR_INVALID_MAC if response CMAC verification fails (different-key change)
 *      - ESP_ERR_NOT_ALLOWED / ESP_ERR_INVALID_RESPONSE on card error status
 */
esp_err_t bjq_desfire_change_key(bjq_desfire_handle_t handle, uint8_t key_no,
                                 const uint8_t new_key[BJQ_DESFIRE_AES128_KEY_LEN], uint8_t new_key_ver,
                                 const uint8_t old_key[BJQ_DESFIRE_AES128_KEY_LEN]);

/**
 * @brief Zeroize and clear all EV2 session keys (`SesAuthENCKey`, `SesAuthMACKey`, `TI`, `CmdCtr`).
 *
 * @param[in] handle Active DESFire handle. Must not be NULL.
 *
 * @return
 *      - ESP_OK on success
 *      - ESP_ERR_INVALID_ARG if @p handle is NULL
 */
esp_err_t bjq_desfire_clear_session(bjq_desfire_handle_t handle);

/**
 * @brief Retrieve the last DESFire `SW2` status byte observed by the handle (for diagnostics).
 *
 * @param[in]  handle  Active DESFire handle. Must not be NULL.
 * @param[out] out_sw2 Destination receiving the last DESFire SW2 status byte (`0x00` = OK). Must not be NULL.
 *
 * @return
 *      - ESP_OK on success
 *      - ESP_ERR_INVALID_ARG if @p handle or @p out_sw2 is NULL
 */
esp_err_t bjq_desfire_get_last_status(bjq_desfire_handle_t handle, uint8_t *out_sw2);

#ifdef __cplusplus
}
#endif
