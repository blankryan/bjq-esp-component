/*
 * SPDX-FileCopyrightText: 2026 Bojaqu
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <inttypes.h>
#include <limits.h>
#include <stdlib.h>
#include "sdkconfig.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "bjq_pcf8575.h"
#include "bjq_pcf8575_test_hooks.h"

static const char *TAG = "bjq_pcf8575";

struct bjq_pcf8575_ctx {
    i2c_master_bus_handle_t i2c_bus;
    i2c_master_dev_handle_t i2c_dev;
    uint8_t dev_addr;
    uint32_t scl_speed_hz;
    uint32_t timeout_ms;
    uint16_t input_mask;
    uint16_t output_latch;
    gpio_num_t int_io_num;
    bjq_pcf8575_int_isr_cb_t int_cb;
    void *int_user_ctx;
    bool int_installed;
    SemaphoreHandle_t lock;
};

#ifdef CONFIG_BJQ_PCF8575_ENABLE_TEST_HOOKS
static bjq_pcf8575_test_io_ops_t s_test_io_ops = {0};
static bool s_test_io_enabled = false;

void bjq_pcf8575_test_set_io_ops(const bjq_pcf8575_test_io_ops_t *ops)
{
    if (ops == NULL) {
        s_test_io_ops = (bjq_pcf8575_test_io_ops_t){0};
        s_test_io_enabled = false;
    } else {
        s_test_io_ops = *ops;
        s_test_io_enabled = true;
    }
}
#endif

static esp_err_t pcf8575_io_add_device(i2c_master_bus_handle_t bus, const i2c_device_config_t *dev_cfg,
                                       i2c_master_dev_handle_t *out_dev)
{
#ifdef CONFIG_BJQ_PCF8575_ENABLE_TEST_HOOKS
    if (s_test_io_enabled && s_test_io_ops.add_device != NULL) {
        return s_test_io_ops.add_device(s_test_io_ops.ctx, bus, dev_cfg, out_dev);
    }
#endif
    return i2c_master_bus_add_device(bus, dev_cfg, out_dev);
}

static esp_err_t pcf8575_io_rm_device(i2c_master_dev_handle_t dev)
{
#ifdef CONFIG_BJQ_PCF8575_ENABLE_TEST_HOOKS
    if (s_test_io_enabled && s_test_io_ops.rm_device != NULL) {
        return s_test_io_ops.rm_device(s_test_io_ops.ctx, dev);
    }
#endif
    return i2c_master_bus_rm_device(dev);
}

static esp_err_t pcf8575_io_probe(i2c_master_bus_handle_t bus, uint16_t dev_addr, int timeout_ms)
{
#ifdef CONFIG_BJQ_PCF8575_ENABLE_TEST_HOOKS
    if (s_test_io_enabled && s_test_io_ops.probe != NULL) {
        return s_test_io_ops.probe(s_test_io_ops.ctx, bus, dev_addr, timeout_ms);
    }
#endif
    return i2c_master_probe(bus, dev_addr, timeout_ms);
}

static esp_err_t pcf8575_io_transmit(i2c_master_dev_handle_t dev, const uint8_t *data, size_t len, int timeout_ms)
{
#ifdef CONFIG_BJQ_PCF8575_ENABLE_TEST_HOOKS
    if (s_test_io_enabled && s_test_io_ops.transmit != NULL) {
        return s_test_io_ops.transmit(s_test_io_ops.ctx, dev, data, len, timeout_ms);
    }
#endif
    return i2c_master_transmit(dev, data, len, timeout_ms);
}

static esp_err_t pcf8575_io_receive(i2c_master_dev_handle_t dev, uint8_t *data, size_t len, int timeout_ms)
{
#ifdef CONFIG_BJQ_PCF8575_ENABLE_TEST_HOOKS
    if (s_test_io_enabled && s_test_io_ops.receive != NULL) {
        return s_test_io_ops.receive(s_test_io_ops.ctx, dev, data, len, timeout_ms);
    }
#endif
    return i2c_master_receive(dev, data, len, timeout_ms);
}

static inline TickType_t pcf8575_timeout_ticks(uint32_t timeout_ms)
{
    TickType_t ticks = pdMS_TO_TICKS(timeout_ms);
    return (ticks > 0U) ? ticks : 1U;
}

static esp_err_t pcf8575_lock(bjq_pcf8575_handle_t handle)
{
    if (xSemaphoreTake(handle->lock, pcf8575_timeout_ticks(handle->timeout_ms)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }
    return ESP_OK;
}

static inline void pcf8575_unlock(bjq_pcf8575_handle_t handle)
{
    xSemaphoreGive(handle->lock);
}

static esp_err_t pcf8575_write_raw_locked(bjq_pcf8575_handle_t handle, uint16_t raw_value)
{
    uint16_t effective = (uint16_t)(raw_value | handle->input_mask);
    uint8_t tx_buf[2] = {
        (uint8_t)(effective & 0xFFU),
        (uint8_t)((effective >> 8U) & 0xFFU),
    };

    esp_err_t err = pcf8575_io_transmit(handle->i2c_dev, tx_buf, sizeof(tx_buf), (int)handle->timeout_ms);
    if (err == ESP_OK) {
        handle->output_latch = effective;
    }
    return err;
}

static void IRAM_ATTR pcf8575_gpio_isr_handler(void *arg)
{
    struct bjq_pcf8575_ctx *ctx = (struct bjq_pcf8575_ctx *)arg;
    if (ctx != NULL && ctx->int_cb != NULL) {
        ctx->int_cb(ctx, ctx->int_user_ctx);
    }
}

esp_err_t bjq_pcf8575_init(const bjq_pcf8575_config_t *config, bjq_pcf8575_handle_t *out_handle)
{
    if (config == NULL || out_handle == NULL || config->i2c_bus == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    if (config->dev_addr < BJQ_PCF8575_I2C_ADDR_MIN || config->dev_addr > BJQ_PCF8575_I2C_ADDR_MAX) {
        ESP_LOGE(TAG, "Invalid PCF8575 I2C address: 0x%02X (valid: 0x%02X..0x%02X)", config->dev_addr,
                 BJQ_PCF8575_I2C_ADDR_MIN, BJQ_PCF8575_I2C_ADDR_MAX);
        return ESP_ERR_INVALID_ARG;
    }

    uint32_t scl_speed_hz =
        (config->scl_speed_hz > 0U) ? config->scl_speed_hz : (uint32_t)CONFIG_BJQ_PCF8575_DEFAULT_I2C_FREQ_HZ;
    if (scl_speed_hz == 0U || scl_speed_hz > BJQ_PCF8575_MAX_I2C_FREQ_HZ) {
        ESP_LOGE(TAG, "I2C SCL frequency %" PRIu32 " Hz exceeds PCF8575 limit (%u Hz)", scl_speed_hz,
                 (unsigned)BJQ_PCF8575_MAX_I2C_FREQ_HZ);
        return ESP_ERR_INVALID_ARG;
    }

    uint32_t timeout_ms =
        (config->timeout_ms > 0U) ? config->timeout_ms : (uint32_t)CONFIG_BJQ_PCF8575_DEFAULT_TIMEOUT_MS;
    if (timeout_ms == 0U || timeout_ms > (uint32_t)INT_MAX) {
        return ESP_ERR_INVALID_ARG;
    }

    if (config->int_io_num != GPIO_NUM_NC) {
        if (!GPIO_IS_VALID_GPIO(config->int_io_num) || config->int_cb == NULL) {
            ESP_LOGE(TAG, "Invalid INT GPIO (%d) or missing INT callback", (int)config->int_io_num);
            return ESP_ERR_INVALID_ARG;
        }
    } else if (config->int_cb != NULL) {
        ESP_LOGE(TAG, "INT callback supplied without valid int_io_num");
        return ESP_ERR_INVALID_ARG;
    }

    struct bjq_pcf8575_ctx *ctx = calloc(1, sizeof(*ctx));
    if (ctx == NULL) {
        return ESP_ERR_NO_MEM;
    }

    ctx->lock = xSemaphoreCreateMutex();
    if (ctx->lock == NULL) {
        free(ctx);
        return ESP_ERR_NO_MEM;
    }

    ctx->i2c_bus = config->i2c_bus;
    ctx->dev_addr = config->dev_addr;
    ctx->scl_speed_hz = scl_speed_hz;
    ctx->timeout_ms = timeout_ms;
    ctx->input_mask = config->input_mask;
    ctx->output_latch = (uint16_t)(config->initial_output_mask | config->input_mask);
    ctx->int_io_num = config->int_io_num;
    ctx->int_cb = config->int_cb;
    ctx->int_user_ctx = config->int_user_ctx;

    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = ctx->dev_addr,
        .scl_speed_hz = ctx->scl_speed_hz,
    };

    esp_err_t err = pcf8575_io_add_device(ctx->i2c_bus, &dev_cfg, &ctx->i2c_dev);
    if (err != ESP_OK) {
        vSemaphoreDelete(ctx->lock);
        free(ctx);
        return err;
    }

    /* Fail-fast initial port write enforcing input_mask bits HIGH. */
    err = pcf8575_write_raw_locked(ctx, ctx->output_latch);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Initial I2C write failed for PCF8575 @ 0x%02X: %s", ctx->dev_addr, esp_err_to_name(err));
        (void)pcf8575_io_rm_device(ctx->i2c_dev);
        vSemaphoreDelete(ctx->lock);
        free(ctx);
        return err;
    }

    if (ctx->int_io_num != GPIO_NUM_NC) {
        gpio_config_t io_cfg = {
            .pin_bit_mask = (1ULL << (uint32_t)ctx->int_io_num),
            .mode = GPIO_MODE_INPUT,
            .pull_up_en = config->int_pullup_enable ? GPIO_PULLUP_ENABLE : GPIO_PULLUP_DISABLE,
            .pull_down_en = GPIO_PULLDOWN_DISABLE,
            .intr_type = GPIO_INTR_NEGEDGE,
        };
        err = gpio_config(&io_cfg);
        if (err != ESP_OK) {
            (void)pcf8575_io_rm_device(ctx->i2c_dev);
            vSemaphoreDelete(ctx->lock);
            free(ctx);
            return err;
        }

        err = gpio_install_isr_service(0);
        if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
            (void)pcf8575_io_rm_device(ctx->i2c_dev);
            vSemaphoreDelete(ctx->lock);
            free(ctx);
            return err;
        }

        err = gpio_isr_handler_add(ctx->int_io_num, pcf8575_gpio_isr_handler, ctx);
        if (err != ESP_OK) {
            (void)pcf8575_io_rm_device(ctx->i2c_dev);
            vSemaphoreDelete(ctx->lock);
            free(ctx);
            return err;
        }
        ctx->int_installed = true;
    }

    *out_handle = ctx;
    ESP_LOGI(TAG, "Initialized bjq_pcf8575 @ 0x%02X (SCL=%" PRIu32 " Hz, input_mask=0x%04X, latch=0x%04X, INT=%d)",
             ctx->dev_addr, ctx->scl_speed_hz, ctx->input_mask, ctx->output_latch, (int)ctx->int_io_num);
    return ESP_OK;
}

esp_err_t bjq_pcf8575_deinit(bjq_pcf8575_handle_t handle)
{
    if (handle == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    if (handle->int_installed) {
        (void)gpio_intr_disable(handle->int_io_num);
        (void)gpio_isr_handler_remove(handle->int_io_num);
        handle->int_installed = false;
    }

    (void)xSemaphoreTake(handle->lock, portMAX_DELAY);
    esp_err_t err = pcf8575_io_rm_device(handle->i2c_dev);
    handle->i2c_dev = NULL;
    xSemaphoreGive(handle->lock);

    vSemaphoreDelete(handle->lock);
    free(handle);
    return err;
}

esp_err_t bjq_pcf8575_probe(bjq_pcf8575_handle_t handle)
{
    if (handle == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t err = pcf8575_lock(handle);
    if (err != ESP_OK) {
        return err;
    }

    err = pcf8575_io_probe(handle->i2c_bus, handle->dev_addr, (int)handle->timeout_ms);
    pcf8575_unlock(handle);
    return err;
}

esp_err_t bjq_pcf8575_read_port(bjq_pcf8575_handle_t handle, uint16_t *out_value)
{
    if (handle == NULL || out_value == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t err = pcf8575_lock(handle);
    if (err != ESP_OK) {
        return err;
    }

    uint8_t rx_buf[2] = {0};
    err = pcf8575_io_receive(handle->i2c_dev, rx_buf, sizeof(rx_buf), (int)handle->timeout_ms);
    if (err == ESP_OK) {
        *out_value = (uint16_t)((uint16_t)rx_buf[0] | ((uint16_t)rx_buf[1] << 8U));
    }

    pcf8575_unlock(handle);
    return err;
}

esp_err_t bjq_pcf8575_read_pin(bjq_pcf8575_handle_t handle, uint8_t pin, bool *out_level)
{
    if (handle == NULL || out_level == NULL || pin >= BJQ_PCF8575_PIN_COUNT) {
        return ESP_ERR_INVALID_ARG;
    }

    uint16_t port_val = 0U;
    esp_err_t err = bjq_pcf8575_read_port(handle, &port_val);
    if (err == ESP_OK) {
        *out_level = ((port_val & BJQ_PCF8575_PIN_MASK(pin)) != 0U);
    }
    return err;
}

esp_err_t bjq_pcf8575_write_port(bjq_pcf8575_handle_t handle, uint16_t value)
{
    if (handle == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t err = pcf8575_lock(handle);
    if (err != ESP_OK) {
        return err;
    }

    err = pcf8575_write_raw_locked(handle, value);
    pcf8575_unlock(handle);
    return err;
}

esp_err_t bjq_pcf8575_write_masked(bjq_pcf8575_handle_t handle, uint16_t mask, uint16_t value)
{
    if (handle == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t err = pcf8575_lock(handle);
    if (err != ESP_OK) {
        return err;
    }

    uint16_t next_latch = (uint16_t)((handle->output_latch & (uint16_t)(~mask)) | (value & mask));
    err = pcf8575_write_raw_locked(handle, next_latch);
    pcf8575_unlock(handle);
    return err;
}

esp_err_t bjq_pcf8575_write_pin(bjq_pcf8575_handle_t handle, uint8_t pin, bool level)
{
    if (handle == NULL || pin >= BJQ_PCF8575_PIN_COUNT) {
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t err = pcf8575_lock(handle);
    if (err != ESP_OK) {
        return err;
    }

    uint16_t bit = BJQ_PCF8575_PIN_MASK(pin);
    if ((handle->input_mask & bit) != 0U) {
        pcf8575_unlock(handle);
        return ESP_ERR_INVALID_ARG;
    }

    uint16_t next_latch =
        level ? (uint16_t)(handle->output_latch | bit) : (uint16_t)(handle->output_latch & (uint16_t)(~bit));
    err = pcf8575_write_raw_locked(handle, next_latch);
    pcf8575_unlock(handle);
    return err;
}

esp_err_t bjq_pcf8575_get_shadow(bjq_pcf8575_handle_t handle, uint16_t *out_latch, uint16_t *out_input_mask)
{
    if (handle == NULL || (out_latch == NULL && out_input_mask == NULL)) {
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t err = pcf8575_lock(handle);
    if (err != ESP_OK) {
        return err;
    }

    if (out_latch != NULL) {
        *out_latch = handle->output_latch;
    }
    if (out_input_mask != NULL) {
        *out_input_mask = handle->input_mask;
    }

    pcf8575_unlock(handle);
    return ESP_OK;
}
