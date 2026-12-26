# Changelog

All notable changes to `bjq_pcf8575` will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

### Added

- Initial ESP-IDF v6.1.0 driver for the TI/NXP PCF8575 16-bit I2C/SMBus GPIO expander (`drivers/bjq_pcf8575`) built on `esp_driver_i2c` and `esp_driver_gpio`.
- Lifecycle and probing APIs (`bjq_pcf8575_init`, `bjq_pcf8575_deinit`, `bjq_pcf8575_probe`) with caller-owned `i2c_master_bus_handle_t` and fail-fast initial latch write.
- Thread-safe 16-bit port and pin I/O (`bjq_pcf8575_read_port`, `bjq_pcf8575_read_pin`, `bjq_pcf8575_write_port`, `bjq_pcf8575_write_masked`, `bjq_pcf8575_write_pin`, `bjq_pcf8575_get_shadow`) with quasi-bidirectional `input_mask` protection.
- Optional active-low open-drain `INT` falling-edge GPIO ISR hook (`int_io_num`, `int_pullup_enable`, `int_cb`, `int_user_ctx`) that leaves the global GPIO ISR service intact on `deinit`.
- Kconfig defaults (`CONFIG_BJQ_PCF8575_DEFAULT_I2C_FREQ_HZ`, `CONFIG_BJQ_PCF8575_DEFAULT_TIMEOUT_MS`), buildable `examples/basic`, and Unity `test_apps/` suite.
