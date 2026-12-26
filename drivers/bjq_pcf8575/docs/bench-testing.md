# Bench Testing & Hardware Validation — `bjq_pcf8575`

This document tracks real-hardware and Wokwi verification results for `bjq_pcf8575`, including per-chip availability status, observed hardware behavior, measured resource usage, and curated serial monitor evidence.

## Test Environment Notes

- **Unity Unit Tests (`test_apps/`):** Uses `CONFIG_BJQ_PCF8575_ENABLE_TEST_HOOKS=y` (`test_apps/sdkconfig.defaults`) to validate parameter/bounds guards, fail-fast init cleanup, quasi-bidirectional `input_mask` enforcement (`write_port`, `write_masked`, `write_pin` rejection), 16-bit LE decoding, and repeated GPIO `INT` ISR attach/detach cycles without requiring a physical PCF8575 attached.
- **Real Hardware:** Required to verify live 400 kHz shared-I2C operation with a physical PCF8575 at `0x20` (and `0x20..0x27`), quasi-bidirectional weak pull-up input sensing, and hardware `INT` falling-edge assertion and read-to-clear behavior.
- **Run interactively before release:**
  ```bash
  python tools/bench_test.py --component drivers/bjq_pcf8575
  ```
  *(Serial COM ports are never auto-selected — the tool always requires explicit engineer confirmation.)*

## Verification Matrix

<!-- BENCH_TEST_MATRIX_START -->
| Target SoC | Environment | Board / Setup | App | Version / Commit | Date | Status | Notes |
|---|---|---|---|---|---|---|---|
| `esp32` | Build-only (CI) | N/A | `examples/ + test_apps/` | `0.1.0` (`unreleased`) | 2026-12-26 | **BUILD-ONLY** | Initial implementation — pending pre-release bench confirmation |
| `esp32s3` | Build-only (CI) | N/A | `examples/ + test_apps/` | `0.1.0` (`unreleased`) | 2026-12-26 | **BUILD-ONLY** | Initial implementation — pending pre-release bench confirmation |
| `esp32c3` | Build-only (CI) | N/A | `examples/ + test_apps/` | `0.1.0` (`unreleased`) | 2026-12-26 | **BUILD-ONLY** | Initial implementation — pending pre-release bench confirmation |
| `esp32c6` | Build-only (CI) | N/A | `examples/ + test_apps/` | `0.1.0` (`unreleased`) | 2026-12-26 | **BUILD-ONLY** | Initial implementation — pending pre-release bench confirmation |
<!-- BENCH_TEST_MATRIX_END -->

## Bench-Test Sessions

_No bench-test sessions recorded yet. Before tagging `bjq_pcf8575/v0.1.0`, confirm Real HW / Wokwi / skip decisions per chip and record curated serial evidence here._
