/*
 * SPDX-FileCopyrightText: 2026 Bojaqu
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @file bjq_pcf8575.h
 * @brief Public API for the Bojaqu PCF8575 16-bit I2C/SMBus quasi-bidirectional GPIO expander driver.
 */

/**
 * @brief Lowest valid 7-bit I2C address for the PCF8575 (A2=0, A1=0, A0=0).
 */
#define BJQ_PCF8575_I2C_ADDR_MIN 0x20U

/**
 * @brief Highest valid 7-bit I2C address for the PCF8575 (A2=1, A1=1, A0=1).
 */
#define BJQ_PCF8575_I2C_ADDR_MAX 0x27U

/**
 * @brief Maximum I2C Fast Mode SCL clock frequency supported by the PCF8575 (400 kHz).
 */
#define BJQ_PCF8575_MAX_I2C_FREQ_HZ 400000U

/**
 * @brief Total number of GPIO pins exposed by a PCF8575 expander (P00..P07 and P10..P17).
 */
#define BJQ_PCF8575_PIN_COUNT 16U

/**
 * @brief Convert a PCF8575 pin index (0..15) into a 16-bit port bitmask.
 *
 * Bits 0..7 map to Port 0 (P00..P07) and bits 8..15 map to Port 1 (P10..P17).
 *
 * @param pin Pin index in range 0..15.
 */
#define BJQ_PCF8575_PIN_MASK(pin) ((uint16_t)(1U << (pin)))

/**
 * @brief Opaque handle representing an initialized PCF8575 driver instance.
 */
typedef struct bjq_pcf8575_ctx *bjq_pcf8575_handle_t;

/**
 * @brief ISR-context callback invoked on a falling edge of the PCF8575 open-drain INT pin.
 *
 * @warning This callback executes in GPIO interrupt context. Implementations must be short,
 *          non-blocking, and must NOT call any I2C-performing bjq_pcf8575_* APIs directly.
 *          Signal a FreeRTOS task (for example via xTaskNotifyFromISR()) to call
 *          bjq_pcf8575_read_port(), which reads the updated input state and clears the
 *          PCF8575 hardware interrupt latch.
 *
 * @param[in] handle   PCF8575 driver handle associated with the interrupt.
 * @param[in] user_ctx Opaque user pointer supplied in bjq_pcf8575_config_t::int_user_ctx.
 */
typedef void (*bjq_pcf8575_int_isr_cb_t)(bjq_pcf8575_handle_t handle, void *user_ctx);

/**
 * @brief Configuration parameters for attaching a PCF8575 expander to an ESP-IDF I2C master bus.
 *
 * The caller is responsible for creating and managing the lifetime of @p i2c_bus via
 * i2c_new_master_bus() before calling bjq_pcf8575_init().
 */
typedef struct {
    i2c_master_bus_handle_t i2c_bus; /**< Initialized ESP-IDF I2C master bus handle (caller-owned). */
    uint8_t dev_addr;                /**< 7-bit I2C device address in range 0x20..0x27. */
    uint32_t scl_speed_hz;           /**< SCL speed in Hz (0 uses CONFIG_BJQ_PCF8575_DEFAULT_I2C_FREQ_HZ). */
    uint32_t timeout_ms;             /**< I2C/mutex timeout in ms (0 uses CONFIG_BJQ_PCF8575_DEFAULT_TIMEOUT_MS). */
    uint16_t input_mask;             /**< Bitmask of input pins (1 = input, always forced HIGH on writes). */
    uint16_t initial_output_mask;    /**< Initial output latch level for non-input pins applied during init. */
    gpio_num_t int_io_num;           /**< Optional active-low INT GPIO pin, or GPIO_NUM_NC if unused. */
    bool int_pullup_enable;          /**< Enable ESP internal pull-up on INT GPIO (false assumes external pull-up). */
    bjq_pcf8575_int_isr_cb_t int_cb; /**< ISR callback invoked on INT falling edge (required if int_io_num != NC). */
    void *int_user_ctx;              /**< Optional opaque context pointer passed to @p int_cb. */
} bjq_pcf8575_config_t;

/**
 * @brief Initialize a PCF8575 driver instance, apply the initial port latch, and optionally bind INT.
 *
 * Attaches the device at @p config->dev_addr to @p config->i2c_bus, writes
 * `(config->initial_output_mask | config->input_mask)` immediately on the I2C bus (fail-fast
 * if the expander does not ACK), and configures the optional falling-edge INT GPIO ISR.
 *
 * @param[in]  config     Pointer to device configuration. Must not be NULL.
 * @param[out] out_handle Returned opaque driver handle on success. Must not be NULL.
 *
 * @return
 *      - ESP_OK on success
 *      - ESP_ERR_INVALID_ARG if arguments are NULL, address/speed/timeout are out of range,
 *        or INT pin and callback configuration are invalid or mismatched
 *      - ESP_ERR_NO_MEM if memory or mutex allocation fails
 *      - ESP_ERR_INVALID_RESPONSE if the PCF8575 NACKs the initial I2C write
 *      - ESP_ERR_TIMEOUT if the initial I2C write times out
 *      - Other error codes propagated from esp_driver_i2c or esp_driver_gpio
 */
esp_err_t bjq_pcf8575_init(const bjq_pcf8575_config_t *config, bjq_pcf8575_handle_t *out_handle);

/**
 * @brief Detach the PCF8575 I2C device, remove its GPIO ISR handler if installed, and free resources.
 *
 * The caller-owned I2C master bus and the global ESP-IDF GPIO ISR service are never deleted or
 * uninstalled by this function.
 *
 * @param[in] handle Active driver handle returned by bjq_pcf8575_init().
 *
 * @return
 *      - ESP_OK on success
 *      - ESP_ERR_INVALID_ARG if @p handle is NULL
 *      - Other error codes propagated from i2c_master_bus_rm_device()
 */
esp_err_t bjq_pcf8575_deinit(bjq_pcf8575_handle_t handle);

/**
 * @brief Probe the PCF8575 7-bit I2C address on the shared bus and verify ACK presence.
 *
 * @param[in] handle Active driver handle. Must not be NULL.
 *
 * @return
 *      - ESP_OK if the PCF8575 acknowledged its address
 *      - ESP_ERR_INVALID_ARG if @p handle is NULL
 *      - ESP_ERR_NOT_FOUND if no device acknowledged at the configured address
 *      - ESP_ERR_TIMEOUT if mutex acquisition or I2C probing timed out
 *      - Other error codes propagated from esp_driver_i2c
 */
esp_err_t bjq_pcf8575_probe(bjq_pcf8575_handle_t handle);

/**
 * @brief Read all 16 GPIO pin states from the PCF8575 in a single 2-byte I2C transaction.
 *
 * Bits 0..7 represent Port 0 (P00..P07) and bits 8..15 represent Port 1 (P10..P17).
 * Reading the port also releases the PCF8575 open-drain INT line after an input change.
 *
 * @param[in]  handle    Active driver handle. Must not be NULL.
 * @param[out] out_value Destination receiving the 16-bit pin state bitmask. Must not be NULL.
 *
 * @return
 *      - ESP_OK on success
 *      - ESP_ERR_INVALID_ARG if @p handle or @p out_value is NULL
 *      - ESP_ERR_INVALID_RESPONSE if the PCF8575 NACKed the transfer
 *      - ESP_ERR_TIMEOUT if mutex acquisition or the I2C read timed out
 *      - Other error codes propagated from esp_driver_i2c
 */
esp_err_t bjq_pcf8575_read_port(bjq_pcf8575_handle_t handle, uint16_t *out_value);

/**
 * @brief Read the logic level of a single PCF8575 pin (0..15).
 *
 * Internally performs a 2-byte port read under the handle mutex and extracts bit @p pin.
 *
 * @param[in]  handle    Active driver handle. Must not be NULL.
 * @param[in]  pin       Pin index in range 0..15 (0..7 = P00..P07, 8..15 = P10..P17).
 * @param[out] out_level Destination receiving true for logic HIGH or false for logic LOW. Must not be NULL.
 *
 * @return
 *      - ESP_OK on success
 *      - ESP_ERR_INVALID_ARG if @p handle or @p out_level is NULL, or @p pin >= 16
 *      - Other error codes propagated from bjq_pcf8575_read_port()
 */
esp_err_t bjq_pcf8575_read_pin(bjq_pcf8575_handle_t handle, uint8_t pin, bool *out_level);

/**
 * @brief Write all 16 PCF8575 port bits while preserving the input_mask invariant.
 *
 * All bits set in `input_mask` are silently forced to `1` (HIGH) before transmission so
 * quasi-bidirectional input pins are never driven LOW. The internal shadow latch is updated
 * only if the 2-byte I2C write succeeds.
 *
 * @param[in] handle Active driver handle. Must not be NULL.
 * @param[in] value  Desired 16-bit output bitmask (bits 0..7 = P00..P07, bits 8..15 = P10..P17).
 *
 * @return
 *      - ESP_OK on success
 *      - ESP_ERR_INVALID_ARG if @p handle is NULL
 *      - ESP_ERR_INVALID_RESPONSE if the PCF8575 NACKed the transfer
 *      - ESP_ERR_TIMEOUT if mutex acquisition or the I2C write timed out
 *      - Other error codes propagated from esp_driver_i2c
 */
esp_err_t bjq_pcf8575_write_port(bjq_pcf8575_handle_t handle, uint16_t value);

/**
 * @brief Atomically update a subset of PCF8575 output bits under the driver mutex.
 *
 * Computes `((shadow_latch & ~mask) | (value & mask)) | input_mask` while holding the
 * internal mutex to prevent read-modify-write races across concurrent FreeRTOS tasks.
 * Any bits set in `input_mask` are always forced to `1`.
 *
 * @param[in] handle Active driver handle. Must not be NULL.
 * @param[in] mask   Bitmask of pins to modify (1 = update from @p value, 0 = preserve current shadow bit).
 * @param[in] value  New logic levels for bits selected by @p mask.
 *
 * @return
 *      - ESP_OK on success
 *      - ESP_ERR_INVALID_ARG if @p handle is NULL
 *      - ESP_ERR_INVALID_RESPONSE if the PCF8575 NACKed the transfer
 *      - ESP_ERR_TIMEOUT if mutex acquisition or the I2C write timed out
 *      - Other error codes propagated from esp_driver_i2c
 */
esp_err_t bjq_pcf8575_write_masked(bjq_pcf8575_handle_t handle, uint16_t mask, uint16_t value);

/**
 * @brief Set the logic level of a single output pin (0..15) atomically under the driver mutex.
 *
 * Rejects writes targeting any pin marked in `input_mask` with `ESP_ERR_INVALID_ARG` to catch
 * accidental attempts to drive quasi-bidirectional input pins.
 *
 * @param[in] handle Active driver handle. Must not be NULL.
 * @param[in] pin    Output pin index in range 0..15 (must not be set in `input_mask`).
 * @param[in] level  Desired logic level (true = HIGH, false = LOW).
 *
 * @return
 *      - ESP_OK on success
 *      - ESP_ERR_INVALID_ARG if @p handle is NULL, @p pin >= 16, or @p pin is configured as an input
 *      - ESP_ERR_INVALID_RESPONSE if the PCF8575 NACKed the transfer
 *      - ESP_ERR_TIMEOUT if mutex acquisition or the I2C write timed out
 *      - Other error codes propagated from esp_driver_i2c
 */
esp_err_t bjq_pcf8575_write_pin(bjq_pcf8575_handle_t handle, uint8_t pin, bool level);

/**
 * @brief Copy the driver's cached output latch and input_mask shadow state without performing I2C I/O.
 *
 * At least one of @p out_latch or @p out_input_mask must be non-NULL.
 *
 * @param[in]  handle         Active driver handle. Must not be NULL.
 * @param[out] out_latch      Optional destination receiving the current 16-bit shadow latch (may be NULL).
 * @param[out] out_input_mask Optional destination receiving the configured 16-bit input_mask (may be NULL).
 *
 * @return
 *      - ESP_OK on success
 *      - ESP_ERR_INVALID_ARG if @p handle is NULL or both output pointers are NULL
 *      - ESP_ERR_TIMEOUT if mutex acquisition timed out
 */
esp_err_t bjq_pcf8575_get_shadow(bjq_pcf8575_handle_t handle, uint16_t *out_latch, uint16_t *out_input_mask);

#ifdef __cplusplus
}
#endif
