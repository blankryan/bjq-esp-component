# Changelog

All notable changes to `bjq_mfrc522` will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

## [0.3.0] - 2026-12-27

### Added

- ISO/IEC 14443-4 (ISO-DEP) half-duplex block protocol API (`bjq_mfrc522_isodep_rats`, `bjq_mfrc522_isodep_transceive`, `bjq_mfrc522_isodep_deselect`, `bjq_mfrc522_isodep_t`) supporting `RATS`/`ATS` parsing (`FSC`, `FWT`, `SFGT`, `CID`), PCB block-number toggling, TX/RX chaining within the 64-byte MFRC522 FIFO, `S(WTX)` waiting-time extensions with dynamic host timeouts, `R(NAK)`/`R(ACK)` error retries, and `S(DESELECT)`.
- Recognition of dual-mode ISO/IEC 14443-4 SAK values (`0x28` SmartMX/JCOP 1K + ISO-DEP and `0x38` SmartMX 4K + ISO-DEP per NXP AN10833) in `bjq_mfrc522_get_picc_type()`.
- External hardware reset callback support (`bjq_mfrc522_hw_reset_cb_t`, `bjq_mfrc522_set_hw_reset_cb`, and optional `hw_reset_cb`/`hw_reset_user_ctx` fields on `bjq_mfrc522_config_t`) so products routing `RST_N` via an I2C GPIO expander (such as `bjq_pcf8575`) can pulse hardware reset inside `bjq_mfrc522_reset()`.
- Kconfig options `CONFIG_BJQ_MFRC522_ISODEP_MAX_RETRIES`, `CONFIG_BJQ_MFRC522_ISODEP_MAX_WTX_COUNT`, and `CONFIG_BJQ_MFRC522_ISODEP_MAX_FWT_MS`.
- Deterministic Unity tests in `test_apps/` covering ATS parsing, FSDI clamping, PCB block toggling, TX/RX chaining, `S(WTX)` timeout scaling & flood rejection, `R(NAK)` CRC retry recovery, `S(DESELECT)`, and external reset mutual-exclusion guards.
- MIFARE Classic Crypto1 sector authentication (`bjq_mfrc522_mifare_authenticate`) supporting Key A (`0x60`), Key B (`0x61`), and 4-/7-/10-byte card UIDs.
- MIFARE Classic 16-byte block read (`bjq_mfrc522_mifare_read_block` with hardware `CRC_A` verification), safe user data-block write (`bjq_mfrc522_mifare_write_block` guarding block 0 and 1K/4K sector trailers), and explicit raw write (`bjq_mfrc522_mifare_write_block_raw`).
- Pure MIFARE block safety helpers (`bjq_mfrc522_mifare_is_sector_trailer`, `bjq_mfrc522_mifare_is_manufacturer_block`) and factory-default key initializer (`BJQ_MFRC522_MIFARE_DEFAULT_KEY`).
- MIFARE Classic block 4 authenticate/read/write/readback and ISO-DEP (`SAK=0x20`) `RATS`/`ATS` -> `GetVersion` -> `S(DESELECT)` demo in `examples/basic`, plus physical ESP32-S3 + RC522 hardware bench-test verification in `docs/bench-testing.md`.

## [0.2.0] - 2026-11-26

### Added

- SPI register access API (`bjq_mfrc522_write_reg`, `bjq_mfrc522_write_reg_buf`, `bjq_mfrc522_read_reg`, `bjq_mfrc522_read_reg_buf`, `bjq_mfrc522_set_reg_bits`, `bjq_mfrc522_clear_reg_bits`).
- Transceiver control API (`bjq_mfrc522_reset`, `bjq_mfrc522_read_version`, `bjq_mfrc522_set_antenna`, `bjq_mfrc522_set_rx_gain`, `bjq_mfrc522_stop_crypto`).
- ISO/IEC 14443-3A card detection and UID reading protocol (`bjq_mfrc522_is_new_card_present`, `bjq_mfrc522_wakeup_card`, `bjq_mfrc522_read_card_uid`, `bjq_mfrc522_halt_card`) supporting 4-, 7-, and 10-byte UIDs with bit-level anticollision, BCC, and MFRC522 hardware CRC_A verification.
- Card metadata helpers (`bjq_mfrc522_get_picc_type`, `bjq_mfrc522_picc_type_name`, `bjq_mfrc522_uid_to_hex`).
- Kconfig option `CONFIG_BJQ_MFRC522_DEFAULT_RX_GAIN` for default `RFCfgReg` antenna gain.
- Continuous card-polling loop in `examples/basic`, expanded Unity unit tests in `test_apps/`, and Wokwi ESP32-S3 + `board-mfrc522` simulation configs (`wokwi.toml`, `diagram.json`) with recorded bench-test evidence in `docs/bench-testing.md`.

### Changed

- `bjq_mfrc522_init()` now resets and configures the MFRC522 transceiver and enables the RF antenna automatically; `bjq_mfrc522_deinit()` disables the RF antenna before detaching the SPI device.

## [0.1.0] - 2026-11-25

### Added

- Renamed component to `bjq_mfrc522` under `drivers/bjq_mfrc522` with full `bjq_` namespacing.
- Added ESP-IDF v6.1.0 modular driver `CMakeLists.txt` (`esp_driver_spi`, `esp_driver_gpio`), `Kconfig`, and `idf_component.yml`.
- Added Doxygen-documented lifecycle API (`bjq_mfrc522_init`, `bjq_mfrc522_deinit`, `bjq_mfrc522_get_config`) with SPI device handle management and optional reset GPIO setup.
- Added component documentation (`README.md`, `docs/`), `examples/basic`, and `test_apps/`.

[Unreleased]: https://github.com/blankryan/bjq-esp-component/compare/bjq_mfrc522/v0.3.0...HEAD
[0.3.0]: https://github.com/blankryan/bjq-esp-component/compare/bjq_mfrc522/v0.2.0...bjq_mfrc522/v0.3.0
[0.2.0]: https://github.com/blankryan/bjq-esp-component/compare/bjq_mfrc522/v0.1.0...bjq_mfrc522/v0.2.0
[0.1.0]: https://github.com/blankryan/bjq-esp-component/releases/tag/bjq_mfrc522/v0.1.0
