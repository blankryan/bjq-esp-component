# Concurrency & Resource Usage — `bjq_mfrc522`

## Concurrency & Thread Safety

- **Task model:** `bjq_mfrc522` creates no background FreeRTOS tasks or timers. All SPI transfers and RF polling run synchronously in the caller's task context.
- **Blocking behavior:** SPI transfers use `spi_device_transmit()` (blocking/yielding cleanly to FreeRTOS). ISO 14443-3A RF waits poll `ComIrqReg` with `vTaskDelay(1)` between checks; ISO-DEP waits spin briefly (`250 us` for the first `2 ms`) before yielding with `vTaskDelay(1)` up to the ATS-derived `FWT` / `WTXM * FWT` deadline (clamped to `CONFIG_BJQ_MFRC522_ISODEP_MAX_FWT_MS`). CRC_A waits use 100 us `esp_rom_delay_us()` intervals because hardware CRC completes in tens of microseconds.
- **Thread safety:** Operations on a single `bjq_mfrc522_handle_t` are **not** internally mutex-protected. Callers sharing one handle across multiple tasks must serialize access externally. Multiple distinct handles on the same SPI host bus are serialized automatically by ESP-IDF's `esp_driver_spi`.
- **ISR constraints:** No API function in `bjq_mfrc522.h` is ISR-safe except pure stateless helpers (`bjq_mfrc522_get_picc_type()`, `bjq_mfrc522_picc_type_name()`, `bjq_mfrc522_mifare_is_sector_trailer()`, and `bjq_mfrc522_mifare_is_manufacturer_block()`). Call all handle-based APIs from task context only.

## Resource Usage

> Values below explicitly distinguish **measured** values from **estimates**. Do not treat estimates as measured worst-case budgets.

| Resource | Value | Classification | Notes |
|---|---|---|---|
| Component Flash code (`libbjq_mfrc522.a`) | `8,772` bytes (`8,737 B` `.text` + `35 B` `.rodata`) | Measured (`esp32s3`, ESP-IDF `6.1.0`, `examples/basic`) | From `esp_idf_size --archives` (`v0.3.0`, includes ISO 14443-3A, MIFARE Classic Crypto1, and ISO-DEP). |
| Component Static RAM (`libbjq_mfrc522.a`) | `0` bytes `.data`, `0` bytes `.bss`, `0` bytes IRAM | Measured (`esp32s3`, ESP-IDF `6.1.0`, `examples/basic`) | All driver state is per-instance heap context; string literals reside in Flash `.rodata`. |
| Reference app total image (`examples/basic`) | `228,584` bytes (`Flash Code: 103,270 B`, `Flash Data: 51,064 B`, `DIRAM: 60,534 B`, `IRAM: 16,384 B`) | Measured (`esp32s3`, ESP-IDF `6.1.0`, `idf.py size`) | Includes ESP-IDF runtime, `esp_driver_spi`, `esp_driver_gpio`, and `bjq_mfrc522 v0.3.0`. |
| Reference test app total image (`test_apps`) | `210,436` bytes (`Flash Code: 89,910 B`, `Flash Data: 46,964 B`, `DIRAM: 60,014 B`) | Measured (`esp32s3`, ESP-IDF `6.1.0`, `idf.py size`) | Includes Unity test framework and `bjq_mfrc522` (`v0.2.0` baseline). |
| Driver context heap per handle | `sizeof(struct bjq_mfrc522_ctx)` (~40 bytes) | Estimated (compile-time struct size) | Allocated once in `bjq_mfrc522_init()`, freed in `bjq_mfrc522_deinit()`. Excludes `spi_device_handle_t` internal allocation inside `esp_driver_spi`. |
| Dynamic heap during polling / UID / ISO-DEP | `0` bytes | Current behavior | All register, FIFO burst, CRC, anticollision, and ISO-DEP block frames use fixed-size stack arrays. |
| Peak stack usage in driver calls | ~384–512 bytes (ISO-DEP 62-byte TX/RX block frames + 64-byte CRC/FIFO buffers) | Estimated | Update with FreeRTOS high-water-mark measurements during physical hardware bench testing. |
| FreeRTOS tasks / queues | `0` | Current behavior | Synchronous caller-driven API. |
| Hardware peripherals | 1 SPI device slot + 1 CS GPIO (+ optional 1 RST GPIO) | Current behavior | SPI host bus is shared and owned by the caller. |
