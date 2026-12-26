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
| Component Flash code (`libbjq_pcf8575.a`) | `TBD — not yet measured` (~1.5–2.5 KiB estimated) | Estimated | Update with `.map` linker measurement after first ESP-IDF v6.1 build. |
| Component Static RAM (`libbjq_pcf8575.a`) | `0` bytes `.data`, `0` bytes `.bss` (production builds) | Estimated (compile-time layout) | All per-instance state resides in heap context; test hook statics compile out when `CONFIG_BJQ_PCF8575_ENABLE_TEST_HOOKS=n`. |
| Driver context heap per handle | `sizeof(struct bjq_pcf8575_ctx)` (~48 bytes) + 1 FreeRTOS mutex (~88 bytes) | Estimated | Allocated once in `bjq_pcf8575_init()`, freed in `bjq_pcf8575_deinit()`. Excludes `i2c_master_dev_handle_t` internal allocation in `esp_driver_i2c`. |
| Dynamic heap during read/write/probe | `0` bytes | Current behavior | Uses 2-byte stack arrays for I2C frames. |
| Peak stack usage in driver calls | ~192–320 bytes (plus `esp_driver_i2c` call stack) | Estimated | Measure with FreeRTOS high-water mark during physical bench testing. |
| FreeRTOS tasks / queues | `0` tasks, `0` queues, `1` mutex per handle | Current behavior | Synchronous caller-driven API. |
| Hardware peripherals | 1 I2C device slot (+ optional 1 input GPIO with falling-edge ISR) | Current behavior | I2C master bus is shared and owned by the caller. |
