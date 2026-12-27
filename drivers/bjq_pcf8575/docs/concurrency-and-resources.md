# Concurrency & Resource Usage — `bjq_pcf8575`

## Concurrency & Thread Safety

- **Task model:** `bjq_pcf8575` creates no background FreeRTOS tasks or software timers. All I2C transfers run synchronously in the caller's task context.
- **Thread safety:** Every handle owns a FreeRTOS mutex (`SemaphoreHandle_t`) that serializes `output_latch` read-modify-write sequences and I2C device transfers across concurrent tasks calling into the same `bjq_pcf8575_handle_t`. Shared-bus arbitration across multiple I2C devices on the same `i2c_master_bus_handle_t` is handled internally by ESP-IDF's `esp_driver_i2c`.
- **Blocking behavior:** All I/O calls block up to `timeout_ms` waiting for the handle mutex and up to `timeout_ms` for the underlying `esp_driver_i2c` transfer. `bjq_pcf8575_deinit()` must only be called once all worker tasks have stopped using the handle.
- **ISR constraints:**
  - `bjq_pcf8575_int_isr_cb_t` executes inside the ESP-IDF GPIO ISR handler (`IRAM_ATTR`).
  - **No `bjq_pcf8575_*` function is ISR-safe.** Never call `bjq_pcf8575_read_port()` or any write/probe function inside `int_cb`; instead, wake a FreeRTOS task (e.g., `vTaskNotifyGiveFromISR()` or `xQueueSendFromISR()`) to read the port in task context and clear the PCF8575 `INT` latch.

## Resource Usage

> Values below explicitly distinguish **measured** values from **estimates**. Do not treat estimates as measured worst-case budgets.

| Resource | Value | Classification | Notes |
|---|---|---|---|
| Component Flash & IRAM (`libbjq_pcf8575.a`) | `1,811` bytes Flash `.text`, `18` bytes IRAM `.text` (`1,854` bytes total archive with test hooks) | Measured (`esp32s3`, ESP-IDF `6.1.0`, `test_apps`) | From `esp_idf_size --archives` (`v0.1.0`); 18 B IRAM is the `IRAM_ATTR` GPIO `INT` ISR trampoline. |
| Component Static RAM (`libbjq_pcf8575.a`) | `25` bytes `.bss` (test builds); `0` bytes `.data`/`.bss` (production builds) | Measured (`esp32s3`, ESP-IDF `6.1.0`, `test_apps`) | All per-instance state resides in heap context; 25-byte test-hook I2C ops struct compiles out when `CONFIG_BJQ_PCF8575_ENABLE_TEST_HOOKS=n`. |
| Reference test app total image (`test_apps`) | `196,744` bytes (`Flash Code: 90,786 B`, `Flash Data: 43,020 B`, `DIRAM: 49,382 B`, `IRAM: 16,384 B`) | Measured (`esp32s3`, ESP-IDF `6.1.0`, `idf.py size`) | Includes Unity test framework, `esp_driver_i2c`, `esp_driver_gpio`, and `bjq_pcf8575`. |
| Driver context heap per handle | `sizeof(struct bjq_pcf8575_ctx)` (~48 bytes) + 1 FreeRTOS mutex (~88 bytes) | Estimated | Allocated once in `bjq_pcf8575_init()`, freed in `bjq_pcf8575_deinit()`. Excludes `i2c_master_dev_handle_t` internal allocation in `esp_driver_i2c`. |
| Dynamic heap during read/write/probe | `0` bytes | Current behavior | Uses 2-byte stack arrays for I2C frames. |
| Peak stack usage in driver calls | ~192–320 bytes (plus `esp_driver_i2c` call stack) | Estimated | Measure with FreeRTOS high-water mark during physical bench testing. |
| FreeRTOS tasks / queues | `0` tasks, `0` queues, `1` mutex per handle | Current behavior | Synchronous caller-driven API. |
| Hardware peripherals | 1 I2C device slot (+ optional 1 input GPIO with falling-edge ISR) | Current behavior | I2C master bus is shared and owned by the caller. |
