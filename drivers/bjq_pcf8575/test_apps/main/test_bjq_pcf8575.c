/*
 * SPDX-FileCopyrightText: 2026 Bojaqu
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "driver/gpio.h"
#include "esp_attr.h"
#include "unity.h"
#include "bjq_pcf8575.h"
#include "bjq_pcf8575_test_hooks.h"

typedef struct {
    int add_calls;
    int rm_calls;
    int probe_calls;
    int tx_calls;
    int rx_calls;
    uint16_t last_probe_addr;
    uint8_t last_tx[2];
    size_t last_tx_len;
    uint8_t rx_data[2];
    esp_err_t next_tx_err;
    esp_err_t next_rx_err;
    esp_err_t next_probe_err;
} mock_i2c_state_t;

static int s_fake_bus_storage;
static int s_fake_dev_storage;

static i2c_master_bus_handle_t test_fake_bus(void)
{
    void *ptr = &s_fake_bus_storage;
    return (i2c_master_bus_handle_t)ptr;
}

static i2c_master_dev_handle_t test_fake_dev(void)
{
    void *ptr = &s_fake_dev_storage;
    return (i2c_master_dev_handle_t)ptr;
}

#define TEST_FAKE_BUS test_fake_bus()
#define TEST_FAKE_DEV test_fake_dev()

typedef struct {
    volatile uint32_t count;
} test_isr_ctx_t;

static esp_err_t mock_add_device(void *ctx, i2c_master_bus_handle_t bus, const i2c_device_config_t *dev_cfg,
                                 i2c_master_dev_handle_t *out_dev)
{
    mock_i2c_state_t *st = (mock_i2c_state_t *)ctx;
    (void)bus;
    (void)dev_cfg;
    st->add_calls++;
    *out_dev = TEST_FAKE_DEV;
    return ESP_OK;
}

static esp_err_t mock_rm_device(void *ctx, i2c_master_dev_handle_t dev)
{
    mock_i2c_state_t *st = (mock_i2c_state_t *)ctx;
    (void)dev;
    st->rm_calls++;
    return ESP_OK;
}

static esp_err_t mock_probe(void *ctx, i2c_master_bus_handle_t bus, uint16_t dev_addr, int timeout_ms)
{
    mock_i2c_state_t *st = (mock_i2c_state_t *)ctx;
    (void)bus;
    (void)timeout_ms;
    st->probe_calls++;
    st->last_probe_addr = dev_addr;
    return st->next_probe_err;
}

static esp_err_t mock_transmit(void *ctx, i2c_master_dev_handle_t dev, const uint8_t *data, size_t len, int timeout_ms)
{
    mock_i2c_state_t *st = (mock_i2c_state_t *)ctx;
    (void)dev;
    (void)timeout_ms;
    st->tx_calls++;
    st->last_tx_len = len;
    if (len >= 2U) {
        st->last_tx[0] = data[0];
        st->last_tx[1] = data[1];
    }
    return st->next_tx_err;
}

static esp_err_t mock_receive(void *ctx, i2c_master_dev_handle_t dev, uint8_t *data, size_t len, int timeout_ms)
{
    mock_i2c_state_t *st = (mock_i2c_state_t *)ctx;
    (void)dev;
    (void)timeout_ms;
    st->rx_calls++;
    if (st->next_rx_err != ESP_OK) {
        return st->next_rx_err;
    }
    if (len >= 2U) {
        data[0] = st->rx_data[0];
        data[1] = st->rx_data[1];
    }
    return ESP_OK;
}

static void install_mock_io(mock_i2c_state_t *state)
{
    memset(state, 0, sizeof(*state));
    state->next_tx_err = ESP_OK;
    state->next_rx_err = ESP_OK;
    state->next_probe_err = ESP_OK;

    bjq_pcf8575_test_io_ops_t ops = {
        .add_device = mock_add_device,
        .rm_device = mock_rm_device,
        .probe = mock_probe,
        .transmit = mock_transmit,
        .receive = mock_receive,
        .ctx = state,
    };
    bjq_pcf8575_test_set_io_ops(&ops);
}

static void IRAM_ATTR dummy_int_cb(bjq_pcf8575_handle_t handle, void *user_ctx)
{
    (void)handle;
    if (user_ctx != NULL) {
        test_isr_ctx_t *ctx = (test_isr_ctx_t *)user_ctx;
        ctx->count++;
    }
}

TEST_CASE("init rejects null pointers, invalid addresses, speed limits, and INT mismatches", "[bjq_pcf8575]")
{
    bjq_pcf8575_test_set_io_ops(NULL);

    bjq_pcf8575_handle_t handle = NULL;
    bjq_pcf8575_config_t cfg = {
        .i2c_bus = TEST_FAKE_BUS,
        .dev_addr = 0x20U,
        .scl_speed_hz = 0,
        .timeout_ms = 0,
        .input_mask = 0x00FFU,
        .initial_output_mask = 0xFF00U,
        .int_io_num = GPIO_NUM_NC,
        .int_pullup_enable = false,
        .int_cb = NULL,
        .int_user_ctx = NULL,
    };

    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_pcf8575_init(NULL, &handle));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_pcf8575_init(&cfg, NULL));

    cfg.i2c_bus = NULL;
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_pcf8575_init(&cfg, &handle));
    cfg.i2c_bus = TEST_FAKE_BUS;

    cfg.dev_addr = 0x1FU;
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_pcf8575_init(&cfg, &handle));
    cfg.dev_addr = 0x28U;
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_pcf8575_init(&cfg, &handle));
    cfg.dev_addr = 0x20U;

    cfg.scl_speed_hz = 500000U;
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_pcf8575_init(&cfg, &handle));
    cfg.scl_speed_hz = 400000U;

    cfg.int_io_num = GPIO_NUM_4;
    cfg.int_cb = NULL;
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_pcf8575_init(&cfg, &handle));

    cfg.int_io_num = GPIO_NUM_NC;
    cfg.int_cb = dummy_int_cb;
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_pcf8575_init(&cfg, &handle));

    cfg.int_io_num = (gpio_num_t)99;
    cfg.int_cb = dummy_int_cb;
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_pcf8575_init(&cfg, &handle));
}

TEST_CASE("APIs reject null handles and out-of-range pins", "[bjq_pcf8575]")
{
    uint16_t port = 0;
    uint16_t latch = 0;
    uint16_t input_mask = 0;
    bool level = false;

    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_pcf8575_deinit(NULL));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_pcf8575_probe(NULL));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_pcf8575_read_port(NULL, &port));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_pcf8575_read_pin(NULL, 0U, &level));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_pcf8575_write_port(NULL, 0xFFFFU));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_pcf8575_write_masked(NULL, 0x00FFU, 0x00AAU));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_pcf8575_write_pin(NULL, 0U, true));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_pcf8575_get_shadow(NULL, &latch, &input_mask));
}

TEST_CASE("input_mask invariant protects input pins across init, port, masked, and pin writes", "[bjq_pcf8575]")
{
    mock_i2c_state_t io = {0};
    install_mock_io(&io);

    bjq_pcf8575_config_t cfg = {
        .i2c_bus = TEST_FAKE_BUS,
        .dev_addr = 0x20U,
        .scl_speed_hz = 400000U,
        .timeout_ms = 50U,
        .input_mask = 0x0F0FU,
        .initial_output_mask = 0x0000U,
        .int_io_num = GPIO_NUM_NC,
    };

    /* Verify fail-fast init cleans up when initial I2C write fails. */
    bjq_pcf8575_handle_t handle = NULL;
    io.next_tx_err = ESP_ERR_INVALID_RESPONSE;
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_RESPONSE, bjq_pcf8575_init(&cfg, &handle));
    TEST_ASSERT_NULL(handle);
    TEST_ASSERT_EQUAL(1, io.add_calls);
    TEST_ASSERT_EQUAL(1, io.rm_calls);

    /* Successful init applies (initial_output_mask | input_mask) atomically. */
    io.next_tx_err = ESP_OK;
    TEST_ASSERT_EQUAL(ESP_OK, bjq_pcf8575_init(&cfg, &handle));
    TEST_ASSERT_NOT_NULL(handle);
    TEST_ASSERT_EQUAL(2U, io.last_tx_len);
    TEST_ASSERT_EQUAL_HEX8(0x0FU, io.last_tx[0]);
    TEST_ASSERT_EQUAL_HEX8(0x0FU, io.last_tx[1]);

    uint16_t latch = 0;
    uint16_t input_mask = 0;
    TEST_ASSERT_EQUAL(ESP_OK, bjq_pcf8575_get_shadow(handle, &latch, &input_mask));
    TEST_ASSERT_EQUAL_HEX16(0x0F0FU, latch);
    TEST_ASSERT_EQUAL_HEX16(0x0F0FU, input_mask);
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_pcf8575_get_shadow(handle, NULL, NULL));

    /* write_port silently forces input_mask bits HIGH. */
    TEST_ASSERT_EQUAL(ESP_OK, bjq_pcf8575_write_port(handle, 0xA050U));
    TEST_ASSERT_EQUAL_HEX8(0x5FU, io.last_tx[0]);
    TEST_ASSERT_EQUAL_HEX8(0xAFU, io.last_tx[1]);

    /* write_masked updates only masked output bits and keeps input_mask bits HIGH. */
    TEST_ASSERT_EQUAL(ESP_OK, bjq_pcf8575_write_masked(handle, 0xF0FFU, 0x5000U));
    TEST_ASSERT_EQUAL_HEX8(0x0FU, io.last_tx[0]);
    TEST_ASSERT_EQUAL_HEX8(0x5FU, io.last_tx[1]);

    /* write_pin rejects input_mask pins with ESP_ERR_INVALID_ARG and no I2C traffic. */
    int tx_before = io.tx_calls;
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_pcf8575_write_pin(handle, 0U, false));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_pcf8575_write_pin(handle, 11U, true));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_pcf8575_write_pin(handle, 16U, true));
    TEST_ASSERT_EQUAL(tx_before, io.tx_calls);

    /* write_pin succeeds on output pin 4 (P04) and leaves other bits intact. */
    TEST_ASSERT_EQUAL(ESP_OK, bjq_pcf8575_write_pin(handle, 4U, true));
    TEST_ASSERT_EQUAL_HEX8(0x1FU, io.last_tx[0]);
    TEST_ASSERT_EQUAL_HEX8(0x5FU, io.last_tx[1]);
    TEST_ASSERT_EQUAL(ESP_OK, bjq_pcf8575_write_pin(handle, 4U, false));
    TEST_ASSERT_EQUAL_HEX8(0x0FU, io.last_tx[0]);
    TEST_ASSERT_EQUAL_HEX8(0x5FU, io.last_tx[1]);

    /* Failed I2C write does not corrupt shadow latch. */
    io.next_tx_err = ESP_ERR_TIMEOUT;
    TEST_ASSERT_EQUAL(ESP_ERR_TIMEOUT, bjq_pcf8575_write_port(handle, 0xFFFFU));
    TEST_ASSERT_EQUAL(ESP_OK, bjq_pcf8575_get_shadow(handle, &latch, NULL));
    TEST_ASSERT_EQUAL_HEX16(0x5F0FU, latch);

    TEST_ASSERT_EQUAL(ESP_OK, bjq_pcf8575_deinit(handle));
    bjq_pcf8575_test_set_io_ops(NULL);
}

TEST_CASE("read_port, read_pin, and probe decode little-endian port frames", "[bjq_pcf8575]")
{
    mock_i2c_state_t io = {0};
    install_mock_io(&io);
    io.rx_data[0] = 0xA5U; /* Port 0: P00..P07 */
    io.rx_data[1] = 0x3CU; /* Port 1: P10..P17 */

    bjq_pcf8575_config_t cfg = {
        .i2c_bus = TEST_FAKE_BUS,
        .dev_addr = 0x27U,
        .input_mask = 0xFFFFU,
        .int_io_num = GPIO_NUM_NC,
    };

    bjq_pcf8575_handle_t handle = NULL;
    TEST_ASSERT_EQUAL(ESP_OK, bjq_pcf8575_init(&cfg, &handle));

    TEST_ASSERT_EQUAL(ESP_OK, bjq_pcf8575_probe(handle));
    TEST_ASSERT_EQUAL_HEX16(0x27U, io.last_probe_addr);

    io.next_probe_err = ESP_ERR_NOT_FOUND;
    TEST_ASSERT_EQUAL(ESP_ERR_NOT_FOUND, bjq_pcf8575_probe(handle));

    uint16_t port_val = 0;
    TEST_ASSERT_EQUAL(ESP_OK, bjq_pcf8575_read_port(handle, &port_val));
    TEST_ASSERT_EQUAL_HEX16(0x3CA5U, port_val);

    bool level = false;
    TEST_ASSERT_EQUAL(ESP_OK, bjq_pcf8575_read_pin(handle, 0U, &level));
    TEST_ASSERT_TRUE(level);
    TEST_ASSERT_EQUAL(ESP_OK, bjq_pcf8575_read_pin(handle, 1U, &level));
    TEST_ASSERT_FALSE(level);
    TEST_ASSERT_EQUAL(ESP_OK, bjq_pcf8575_read_pin(handle, 10U, &level));
    TEST_ASSERT_TRUE(level);
    TEST_ASSERT_EQUAL(ESP_OK, bjq_pcf8575_read_pin(handle, 15U, &level));
    TEST_ASSERT_FALSE(level);
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_pcf8575_read_pin(handle, 16U, &level));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_pcf8575_read_pin(handle, 0U, NULL));
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, bjq_pcf8575_read_port(handle, NULL));

    TEST_ASSERT_EQUAL(ESP_OK, bjq_pcf8575_deinit(handle));
    bjq_pcf8575_test_set_io_ops(NULL);
}

TEST_CASE("INT GPIO ISR attaches and detaches cleanly across repeated init/deinit cycles", "[bjq_pcf8575]")
{
    mock_i2c_state_t io = {0};
    install_mock_io(&io);

    test_isr_ctx_t isr_ctx = {.count = 0};
    bjq_pcf8575_config_t cfg = {
        .i2c_bus = TEST_FAKE_BUS,
        .dev_addr = 0x20U,
        .input_mask = 0x00FFU,
        .initial_output_mask = 0xFF00U,
        .int_io_num = GPIO_NUM_4,
        .int_pullup_enable = true,
        .int_cb = dummy_int_cb,
        .int_user_ctx = &isr_ctx,
    };

    bjq_pcf8575_handle_t handle = NULL;
    TEST_ASSERT_EQUAL(ESP_OK, bjq_pcf8575_init(&cfg, &handle));
    TEST_ASSERT_NOT_NULL(handle);
    TEST_ASSERT_EQUAL(ESP_OK, bjq_pcf8575_deinit(handle));

    /* Re-init verifies ESP_ERR_INVALID_STATE from gpio_install_isr_service() is handled cleanly. */
    handle = NULL;
    TEST_ASSERT_EQUAL(ESP_OK, bjq_pcf8575_init(&cfg, &handle));
    TEST_ASSERT_NOT_NULL(handle);
    TEST_ASSERT_EQUAL(ESP_OK, bjq_pcf8575_deinit(handle));

    bjq_pcf8575_test_set_io_ops(NULL);
}

void app_main(void)
{
    UNITY_BEGIN();
    unity_run_all_tests();
    UNITY_END();
}
