/*
 * SPDX-FileCopyrightText: 2026 Bojaqu
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <stddef.h>
#include <stdint.h>
#include "driver/i2c_master.h"
#include "esp_err.h"
#include "sdkconfig.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifdef CONFIG_BJQ_PCF8575_ENABLE_TEST_HOOKS

typedef struct {
    esp_err_t (*add_device)(void *ctx, i2c_master_bus_handle_t bus, const i2c_device_config_t *dev_cfg,
                            i2c_master_dev_handle_t *out_dev);
    esp_err_t (*rm_device)(void *ctx, i2c_master_dev_handle_t dev);
    esp_err_t (*probe)(void *ctx, i2c_master_bus_handle_t bus, uint16_t dev_addr, int timeout_ms);
    esp_err_t (*transmit)(void *ctx, i2c_master_dev_handle_t dev, const uint8_t *data, size_t len, int timeout_ms);
    esp_err_t (*receive)(void *ctx, i2c_master_dev_handle_t dev, uint8_t *data, size_t len, int timeout_ms);
    void *ctx;
} bjq_pcf8575_test_io_ops_t;

void bjq_pcf8575_test_set_io_ops(const bjq_pcf8575_test_io_ops_t *ops);

#endif /* CONFIG_BJQ_PCF8575_ENABLE_TEST_HOOKS */

#ifdef __cplusplus
}
#endif
