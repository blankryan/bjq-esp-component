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
| `esp32` | Build-only (CI) | N/A | `examples/ + test_apps/` | `0.1.0` (`e747d1f`) | 2026-12-27 | **BUILD-ONLY** | Board unavailable on bench |
| `esp32s3` | Real HW | ESP32-S3 DevKit (rev v0.2, UART0 `GPIO43/44`, no physical PCF8575 IC wired yet) | `test_apps` | `0.1.0` (`e747d1f`) | 2026-12-27 | **PASS** | Unity 5/5 PASS including real ESP32-S3 GPIO ISR attach/detach cycles (`mock I2C` test hooks); live physical PCF8575 I2C bench test pending hardware wiring |
| `esp32c3` | Build-only (CI) | N/A | `examples/ + test_apps/` | `0.1.0` (`e747d1f`) | 2026-12-27 | **BUILD-ONLY** | Board unavailable on bench |
| `esp32c6` | Build-only (CI) | N/A | `examples/ + test_apps/` | `0.1.0` (`e747d1f`) | 2026-12-27 | **BUILD-ONLY** | Board unavailable on bench |
<!-- BENCH_TEST_MATRIX_END -->

## Bench-Test Sessions

### 2026-12-27 — `v0.1.0` (`e747d1f`) — `esp32s3` (Real HW) — PASS (`test_apps`)

- **Board / Setup:** ESP32-S3 DevKit (chip rev `v0.2`, 16 MB Winbond DIO flash, UART0 on `GPIO43/44`), flashed/monitored over explicitly confirmed port `COM4` @ `115200` baud
- **App Tested:** `test_apps` (`bjq_pcf8575_test_app`, ESP-IDF `v6.1`, `CONFIG_BJQ_PCF8575_ENABLE_TEST_HOOKS=y`)
- **Measured Size / Memory:** Total image `196,744` bytes (`Flash Code: 90,786 B`, `Flash Data: 43,020 B`, `DIRAM: 49,382 B` / `14.45%`, `IRAM: 16,384 B`); `libbjq_pcf8575.a` measured `1,854 B` total (`Flash Code .text: 1,811 B`, `IRAM .text: 18 B` for `IRAM_ATTR` INT ISR trampoline, `DIRAM .bss: 25 B` for test-hook I2C ops struct); boot dynamic RAM available: `341 KiB + 21 KiB + 32 KiB DRAM`
- **Captured Errors/Warnings/Panics:** Only the expected validation error logs asserted by Unity negative test cases (invalid address `0x1F`/`0x28`, SCL > 400 kHz, INT GPIO mismatch, fail-fast initial I2C write error, and ESP-IDF's benign `GPIO isr service already installed` on re-init) plus harmless flash header size notice; zero panics or unexpected errors
- **Engineer Notes:** All 5 Unity test cases passed on physical ESP32-S3 hardware (`5 Tests 0 Failures 0 Ignored`), confirming argument/bounds guards, fail-fast cleanup, quasi-bidirectional `input_mask` invariant protection, 16-bit LE port decoding, and repeated real ESP32-S3 GPIO `INT` ISR attach/detach cycles. Live physical PCF8575 IC I2C wiring verification (`examples/basic` @ `0x20` 400 kHz + hardware `INT` edge) was not run because the PCF8575 breakout was not wired on the bench yet.

```text
I (24) boot: ESP-IDF v6.1-dirty 2nd stage bootloader
I (25) boot: chip revision: v0.2
./main/test_bjq_pcf8575.c:139:init rejects null pointers, invalid addresses, speed limits, and INT mismatches:PASS
./main/test_bjq_pcf8575.c:187:APIs reject null handles and out-of-range pins:PASS
I (364) bjq_pcf8575: Initialized bjq_pcf8575 @ 0x20 (SCL=400000 Hz, input_mask=0x0F0F, latch=0x0F0F, INT=-1)
./main/test_bjq_pcf8575.c:204:input_mask invariant protects input pins across init, port, masked, and pin writes:PASS
I (394) bjq_pcf8575: Initialized bjq_pcf8575 @ 0x27 (SCL=400000 Hz, input_mask=0xFFFF, latch=0xFFFF, INT=-1)
./main/test_bjq_pcf8575.c:277:read_port, read_pin, and probe decode little-endian port frames:PASS
I (424) bjq_pcf8575: Initialized bjq_pcf8575 @ 0x20 (SCL=400000 Hz, input_mask=0x00FF, latch=0xFFFF, INT=4)
E (424) gpio: gpio_install_isr_service(568): GPIO isr service already installed
I (434) bjq_pcf8575: Initialized bjq_pcf8575 @ 0x20 (SCL=400000 Hz, input_mask=0x00FF, latch=0xFFFF, INT=4)
./main/test_bjq_pcf8575.c:321:INT GPIO ISR attaches and detaches cleanly across repeated init/deinit cycles:PASS
5 Tests 0 Failures 0 Ignored
```
