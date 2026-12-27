# Concurrency & Resource Usage — `bjq_desfire`

## Concurrency & Thread Safety

- **Task model:** `bjq_desfire` spawns no background FreeRTOS tasks or timers. Every API call runs synchronously in the caller's task context.
- **Thread safety:** Operations on a single `bjq_desfire_handle_t` are **not** internally mutex-protected because an EV2 session maintains strictly ordered `CmdCtr` state coupled to a single physical card on an RF field. Callers sharing one handle across tasks must serialize access externally.
- **Stateless helpers:** `bjq_desfire_diversify_aes128_key()` holds no mutable global state and may be called concurrently from multiple tasks (subject to ESP-IDF PSA Crypto thread safety).
- **ISR constraints:** No function in `bjq_desfire.h` is ISR-safe. All APIs invoke PSA Crypto or the blocking APDU transport and must be called from task context only.

## Resource Usage

> Values below explicitly distinguish **measured** values from **estimates**. Do not treat estimates as measured worst-case budgets.

| Resource | Value | Classification | Notes |
|---|---|---|---|
| Component Flash code (`libbjq_desfire.a`) | `7,016` bytes `.text` (`7,024` bytes total archive with test hooks) | Measured (`esp32s3`, ESP-IDF `6.1.0`, `test_apps`) | From `esp_idf_size --archives` (`v0.1.0`). Excludes ESP-IDF `mbedtls`/TF-PSA-Crypto runtime. |
| Component Static RAM (`libbjq_desfire.a`) | `8` bytes `.bss` (test builds); `0` bytes `.data`/`.bss` (production builds), `0` bytes IRAM | Measured (`esp32s3`, ESP-IDF `6.1.0`, `test_apps`) | 8-byte `.bss` is the test RNG hook pointer, which compiles out when `CONFIG_BJQ_DESFIRE_ENABLE_TEST_HOOKS=n`. |
| Reference app total image (`examples/basic`) | `303,520` bytes (`Flash Code: 163,162 B`, `Flash Data: 65,568 B`, `DIRAM: 61,306 B`, `IRAM: 16,384 B`) | Measured (`esp32s3`, ESP-IDF `6.1.0`, `idf.py size`) | Includes ESP-IDF runtime, PSA Crypto, `bjq_mfrc522`, and `bjq_desfire`. |
| Reference test app total image (`test_apps`) | `268,112` bytes (`Flash Code: 148,098 B`, `Flash Data: 56,364 B`, `DIRAM: 50,262 B`, `IRAM: 16,384 B`) | Measured (`esp32s3`, ESP-IDF `6.1.0`, `idf.py size`) | Includes Unity test framework, PSA Crypto, and `bjq_desfire`. |
| Context heap per handle | ~850 bytes at default Kconfig (`2 * 261` APDU buffers + `272` work buffer + ~56 bytes session state) | Estimated (compile-time struct size) | Allocated once in `bjq_desfire_init()`, fully zeroized and freed in `bjq_desfire_deinit()`. |
| Dynamic heap per command / auth | `0` bytes (driver); transient PSA volatile key slot inside `mbedtls` | Current behavior | PSA key handles are imported and destroyed within each crypto call. |
| Peak stack usage in driver calls | ~384–640 bytes (plus PSA Crypto & APDU callback stack) | Estimated | Measure with FreeRTOS high-water mark during physical `esp32s3` bench testing. |
| FreeRTOS tasks / mutexes | `0` | Current behavior | Synchronous caller-driven API. |
| Hardware peripherals | Hardware AES peripheral (via PSA driver) + Hardware TRNG (`esp_fill_random()`) | Current behavior | No direct SPI, I2C, or GPIO access. |
