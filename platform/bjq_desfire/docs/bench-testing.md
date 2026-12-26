# Bench Testing & Hardware Validation — `bjq_desfire`

This document tracks real-hardware and Wokwi verification results for `bjq_desfire`, including per-chip availability status, observed hardware behavior, measured resource usage, and curated serial monitor evidence.

## Test Environment Notes

- **Unity Vector Suite (`test_apps/`):** Uses `CONFIG_BJQ_DESFIRE_ENABLE_TEST_HOOKS=y` (`test_apps/sdkconfig.defaults`) to deterministically verify RFC 4493 AES-128-CMAC, NXP AN10922 key diversification, NXP AN12196 `AuthenticateEV2First` + `CommMode.Full`/`MAC` `ReadData`/`WriteData` + `ChangeKey`, 3-frame `GetVersion`, enrollment commands, and negative security checks (bad `RndA'`, tampered CMAC, counter desync, and secret zeroization) via mock APDU transport on any ESP32 target or Wokwi.
- **Real Hardware:** Required to verify live end-to-end interoperability over RF on `esp32s3` + `drivers/bjq_mfrc522` (`v0.3.0`) against a physical MIFARE DESFire EV2/EV3 card.
- **Run interactively before release:**
  ```bash
  python tools/bench_test.py --component platform/bjq_desfire
  ```
  *(Serial COM ports are never auto-selected — the tool always requires explicit engineer confirmation.)*

## Verification Matrix

<!-- BENCH_TEST_MATRIX_START -->
| Target SoC | Environment | Board / Setup | App | Version / Commit | Date | Status | Notes |
|---|---|---|---|---|---|---|---|
| `esp32` | Build-only (CI) | N/A | `examples/ + test_apps/` | `0.1.0` (`unreleased`) | 2026-12-26 | **BUILD-ONLY** | Initial implementation — pending pre-release bench confirmation |
| `esp32s3` | Build-only (CI) | N/A | `examples/ + test_apps/` | `0.1.0` (`unreleased`) | 2026-12-26 | **BUILD-ONLY** | Initial implementation — pending `bjq_mfrc522 v0.3.0` + DESFire EV2/EV3 bench test |
| `esp32c3` | Build-only (CI) | N/A | `examples/ + test_apps/` | `0.1.0` (`unreleased`) | 2026-12-26 | **BUILD-ONLY** | Initial implementation — pending pre-release bench confirmation |
| `esp32c6` | Build-only (CI) | N/A | `examples/ + test_apps/` | `0.1.0` (`unreleased`) | 2026-12-26 | **BUILD-ONLY** | Initial implementation — pending pre-release bench confirmation |
<!-- BENCH_TEST_MATRIX_END -->

## Bench-Test Sessions

_No bench-test sessions recorded yet. Before tagging `bjq_desfire/v0.1.0`, confirm Real HW / Wokwi / skip decisions per chip and record curated serial evidence here._
