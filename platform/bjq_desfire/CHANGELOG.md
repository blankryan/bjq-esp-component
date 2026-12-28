# Changelog

All notable changes to `bjq_desfire` will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

## [0.1.0] - 2026-12-27

### Added

- Initial hardware-agnostic MIFARE DESFire EV2/EV3 AES-128 component under `platform/bjq_desfire` targeting ESP-IDF `>=6.1.0,<7.0.0` (PSA Crypto `psa/crypto.h` + `esp_fill_random()`).
- NXP AN10922 Section 2.2.1 per-card AES-128 key diversification (`bjq_desfire_diversify_aes128_key`) supporting both `< 31`-byte padded (`K2`) and `31`-byte unpadded (`K1`) diversification inputs.
- NXP AN12196 EV2/EV3 mutual authentication (`bjq_desfire_auth_ev2_first`, `0x71`) with hardware TRNG `RndA`, constant-time `RndA'` verification, `SV1`/`SV2` `SesAuthENCKey`/`SesAuthMACKey` derivation, `TI` capture, and `CmdCtr` tracking.
- ISO 7816-4 native-wrapped file access (`bjq_desfire_read_data`, `bjq_desfire_write_data`) across `CommMode.Plain`, `CommMode.MAC`, and `CommMode.Full` (AES-128-CBC + ISO 9797-1 M2 padding + 8-byte truncated AES-128-CMAC) with automatic `0xAF` multi-frame continuation.
- Card info and AES-128 enrollment APIs (`bjq_desfire_get_version`, `bjq_desfire_select_application`, `bjq_desfire_create_application`, `bjq_desfire_create_std_data_file`, `bjq_desfire_change_key`, `bjq_desfire_clear_session`, `bjq_desfire_get_last_status`).
- Secret zeroization on error, session end, `SelectApplication`, same-key `ChangeKey`, and `bjq_desfire_deinit()`.
- Live MFRC522 ISO-DEP reader example (`examples/basic`) demonstrating offline NXP AN10922 diversification plus real RF `RATS`/`ATS` -> `bjq_desfire_get_version()` -> `S(DESELECT)`, Unity `test_apps/` suite verified on physical ESP32-S3 hardware (5/5 PASS), and bench-test documentation in `docs/bench-testing.md`.

[Unreleased]: https://github.com/blankryan/bjq-esp-component/compare/bjq_desfire/v0.1.0...HEAD
[0.1.0]: https://github.com/blankryan/bjq-esp-component/releases/tag/bjq_desfire/v0.1.0
