# bjq_pcf8575

ESP-IDF v6.1 driver for the TI/NXP PCF8575 16-bit I2C/SMBus quasi-bidirectional GPIO expander.

## Overview

- **Layer:** `drivers`
- **Current behavior:** Full ESP-IDF v6.1 `esp_driver_i2c` master device lifecycle (`0x20`–`0x27`, 100–400 kHz), 16-bit little-endian port reads/writes (`P00`–`P07`, `P10`–`P17`), FreeRTOS mutex-protected shadow latch and quasi-bidirectional `input_mask` invariant protection, atomic masked writes (`bjq_pcf8575_write_masked()`), single-pin read/write helpers, address probing, and optional active-low open-drain `INT` falling-edge GPIO ISR hook.
- **Design intent:** Provide a reusable, thread-safe GPIO expander driver for shared I2C buses without owning the host I2C bus or product-specific pin semantics.
- **Scope:** Reusable I2C driver built on ESP-IDF v6.1 modular drivers (`esp_driver_i2c`, `esp_driver_gpio`).
- **Non-goals:** Creating or deleting the caller-owned `i2c_master_bus_handle_t`, debouncing buttons, or embedding product-specific lock/peripheral logic.

## Compatibility

| Item | Supported |
|---|---|
| ESP-IDF | `>=6.1.0,<7.0.0` |
| Target SoCs | `esp32`, `esp32s3`, `esp32c3`, `esp32c6` |
| License | Apache-2.0 |

## Dependencies

- **ESP-IDF components:** `esp_driver_i2c`, `esp_driver_gpio` (public); `log`, `freertos`, `esp_timer` (private).
- **Intra-repo components:** None.
- **Hardware requirements:**
  - TI or NXP PCF8575 16-bit I2C GPIO expander wired to an initialized ESP-IDF I2C master bus (SDA, SCL with pull-ups; 7-bit address `0x20`–`0x27`, up to 400 kHz).
  - Optional active-low open-drain `INT` signal wired to a valid ESP32 input-capable GPIO (with external pull-up resistor, or `int_pullup_enable = true` on 3.3 V setups).

## Integration

Add `bjq_pcf8575` to your product's `main/idf_component.yml`:

```yaml
dependencies:
  idf:
    version: ">=6.1.0,<7.0.0"
  bjq_pcf8575:
    git: "https://github.com/blankryan/bjq-esp-component.git"
    path: "drivers/bjq_pcf8575"
    version: "bjq_pcf8575/v0.1.0"
```

Initialize the shared I2C master bus in your product firmware and attach `bjq_pcf8575`:

```c
#include "driver/i2c_master.h"
#include "bjq_pcf8575.h"

i2c_master_bus_handle_t i2c_bus = NULL; /* Created via i2c_new_master_bus() */

bjq_pcf8575_config_t cfg = {
    .i2c_bus = i2c_bus,
    .dev_addr = 0x20U,
    .scl_speed_hz = 0,               /* Uses CONFIG_BJQ_PCF8575_DEFAULT_I2C_FREQ_HZ */
    .timeout_ms = 0,                 /* Uses CONFIG_BJQ_PCF8575_DEFAULT_TIMEOUT_MS */
    .input_mask = 0x00FFU,           /* P00..P07 inputs (always forced HIGH on writes) */
    .initial_output_mask = 0xFF00U,  /* P10..P17 outputs initialized HIGH */
    .int_io_num = GPIO_NUM_NC,
};

bjq_pcf8575_handle_t pcf = NULL;
ESP_ERROR_CHECK(bjq_pcf8575_init(&cfg, &pcf));

ESP_ERROR_CHECK(bjq_pcf8575_write_pin(pcf, 8U, false)); /* Drive P10 LOW */

uint16_t state = 0;
ESP_ERROR_CHECK(bjq_pcf8575_read_port(pcf, &state));
```

## Documentation

- [Architecture](docs/architecture.md)
- [Configuration](docs/configuration.md)
- [Concurrency & Resources](docs/concurrency-and-resources.md)
- [Troubleshooting & Error Handling](docs/troubleshooting.md)
- [Bench Testing & Hardware Validation](docs/bench-testing.md)
- [Changelog](CHANGELOG.md)

## Testing

- **Examples:** `examples/basic` — initializes an ESP-IDF v6.1 I2C0 master bus, attaches `bjq_pcf8575` at `0x20`, binds an ISR-to-task notification handler on `INT`, reads port states, and toggles `P10` (compiled in CI across `esp32`, `esp32s3`, `esp32c3`, `esp32c6`).
- **Test App:** `test_apps/` — Unity test suite verifying parameter/bounds checks, fail-fast init cleanup, quasi-bidirectional `input_mask` invariant protection (`write_port`, `write_masked`, `write_pin` rejection), 16-bit LE decoding, and repeated `INT` GPIO ISR attach/detach cycles (compiled in CI on all 4 targets).
- **Bench verification (`0.1.0`):** Real-hardware verified on `esp32s3`: `test_apps` passed 5/5 Unity tests including real ESP32-S3 GPIO `INT` ISR attach/detach cycles (using mock I2C test hooks; live physical PCF8575 IC I2C wiring test remains pending bench wiring). `esp32`, `esp32c3`, and `esp32c6` are CI build-verified (physical boards unavailable on bench). See [docs/bench-testing.md](docs/bench-testing.md).

## License

Licensed under the [Apache License 2.0](LICENSE).
