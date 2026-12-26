/*
 * SPDX-FileCopyrightText: 2026 Bojaqu
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <inttypes.h>
#include <stdbool.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_attr.h"
#include "esp_err.h"
#include "esp_log.h"
#include "bjq_pcf8575.h"

static const char *TAG = "bjq_pcf8575_example";

/* Adjust these GPIOs to match your board wiring. */
#define EXAMPLE_I2C_PORT I2C_NUM_0
#define EXAMPLE_I2C_SDA_IO GPIO_NUM_4
#define EXAMPLE_I2C_SCL_IO GPIO_NUM_5
#define EXAMPLE_PCF8575_INT_IO GPIO_NUM_2
#define EXAMPLE_PCF8575_ADDR 0x20U

/* Port 0 (P00..P07) configured as inputs; Port 1 (P10..P17) configured as outputs. */
#define EXAMPLE_INPUT_MASK 0x00FFU
#define EXAMPLE_INITIAL_OUTPUT_MASK 0xFF00U
#define EXAMPLE_LED_OUTPUT_PIN 8U /* P10 */

static void IRAM_ATTR example_pcf8575_int_cb(bjq_pcf8575_handle_t handle, void *user_ctx)
{
    (void)handle;
    TaskHandle_t task_to_notify = (TaskHandle_t)user_ctx;
    BaseType_t higher_prio_woken = pdFALSE;
    if (task_to_notify != NULL) {
        vTaskNotifyGiveFromISR(task_to_notify, &higher_prio_woken);
        portYIELD_FROM_ISR(higher_prio_woken);
    }
}

void app_main(void)
{
    i2c_master_bus_config_t bus_cfg = {
        .i2c_port = EXAMPLE_I2C_PORT,
        .sda_io_num = EXAMPLE_I2C_SDA_IO,
        .scl_io_num = EXAMPLE_I2C_SCL_IO,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };

    i2c_master_bus_handle_t i2c_bus = NULL;
    ESP_ERROR_CHECK(i2c_new_master_bus(&bus_cfg, &i2c_bus));

    bjq_pcf8575_config_t pcf_cfg = {
        .i2c_bus = i2c_bus,
        .dev_addr = EXAMPLE_PCF8575_ADDR,
        .scl_speed_hz = 0, /* Uses CONFIG_BJQ_PCF8575_DEFAULT_I2C_FREQ_HZ */
        .timeout_ms = 0,   /* Uses CONFIG_BJQ_PCF8575_DEFAULT_TIMEOUT_MS */
        .input_mask = EXAMPLE_INPUT_MASK,
        .initial_output_mask = EXAMPLE_INITIAL_OUTPUT_MASK,
        .int_io_num = EXAMPLE_PCF8575_INT_IO,
        .int_pullup_enable = true,
        .int_cb = example_pcf8575_int_cb,
        .int_user_ctx = (void *)xTaskGetCurrentTaskHandle(),
    };

    bjq_pcf8575_handle_t expander = NULL;
    esp_err_t err = bjq_pcf8575_init(&pcf_cfg, &expander);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to initialize PCF8575 @ 0x%02X: %s", EXAMPLE_PCF8575_ADDR, esp_err_to_name(err));
        ESP_ERROR_CHECK(i2c_del_master_bus(i2c_bus));
        return;
    }

    ESP_ERROR_CHECK(bjq_pcf8575_probe(expander));

    uint16_t port_state = 0;
    if (bjq_pcf8575_read_port(expander, &port_state) == ESP_OK) {
        ESP_LOGI(TAG, "Initial PCF8575 port state: 0x%04X", port_state);
    }

    bool led_level = true;
    while (true) {
        /* Wait for an INT edge or periodic 1-second output toggle. */
        uint32_t int_events = ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1000));
        if (int_events > 0U) {
            if (bjq_pcf8575_read_port(expander, &port_state) == ESP_OK) {
                ESP_LOGI(TAG, "INT event (%" PRIu32 "): port=0x%04X (inputs=0x%02X)", int_events, port_state,
                         (unsigned)(port_state & EXAMPLE_INPUT_MASK));
            }
        }

        led_level = !led_level;
        err = bjq_pcf8575_write_pin(expander, EXAMPLE_LED_OUTPUT_PIN, led_level);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "Failed to toggle P10: %s", esp_err_to_name(err));
        }
    }
}
