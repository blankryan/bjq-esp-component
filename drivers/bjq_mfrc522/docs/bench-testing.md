# Bench Testing & Hardware Validation — `bjq_mfrc522`

This document tracks real-hardware and Wokwi verification results for `bjq_mfrc522`, including per-chip availability status, observed hardware behavior, measured resource usage, and curated serial monitor evidence.

## Test Environment Notes

- **Wokwi (`test_apps/` & `examples/basic`):** Both apps include `wokwi.toml` (`build/flasher_args.json`) and `diagram.json` wired with `board-esp32-s3-devkitc-1` + `board-mfrc522` (`GPIO2=MISO`, `GPIO4=MOSI`, `GPIO5=SCK`, `GPIO6=SDA/CS`, `3.3V`, `GND`) to verify Unity unit tests, SPI2 register I/O, `VersionReg` probing, simulated ISO/IEC 14443-3A UID/SAK detection, `PCD_MFAuthent`, and `stop_crypto()`. **Simulator limitation:** Wokwi's built-in `board-mfrc522` does not emulate MIFARE Classic 16-byte block memory (returns empty FIFO `rx_len=0` on `MF_READ` `0x30`), so real physical hardware is required to verify live block read/write.
- **Real Hardware:** Required to verify live MIFARE Classic block read/write (`0x30`/`0xA0`), physical RF range, antenna tuning (`bjq_mfrc522_set_rx_gain()`), 7-/10-byte cascade cards, and physical SPI signal integrity across PCB/breadboard setups.
- **Run interactively before release:**
  ```bash
  python tools/bench_test.py --component drivers/bjq_mfrc522
  ```
  *(Serial COM ports are never auto-selected — the tool always requires explicit engineer confirmation.)*

## Verification Matrix

<!-- BENCH_TEST_MATRIX_START -->
| Target SoC | Environment | Board / Setup | App | Version / Commit | Date | Status | Notes |
|---|---|---|---|---|---|---|---|
| `esp32` | Build-only (CI) | N/A | `examples/ + test_apps/` | `0.3.0` (`5d9342d`) | 2026-12-27 | **BUILD-ONLY** | Board unavailable on bench |
| `esp32s3` | Real HW | ESP32-S3 DevKit (rev v0.2) + blue RFID-RC522 (`MISO=2, MOSI=4, SCK=5, CS=6, RST=3.3V`, SPI2 @ 4 MHz) | `examples/basic` + `bjq_desfire/examples/basic` | `0.3.0` (`5d9342d`) | 2026-12-27 | **PASS** | `VersionReg=0x92`; 26/26 MIFARE Classic 1K (`SAK=0x08`) Key A auth + block 4 R/W passes across 8 cards; 7/7 live RF ISO-DEP (`SAK=0x28`) `RATS`/`ATS` (20 B ATS) -> APDU (`SW=6D:00`) -> `S(DESELECT)` passes (`test_apps` skipped per engineer) |
| `esp32c3` | Build-only (CI) | N/A | `examples/ + test_apps/` | `0.3.0` (`5d9342d`) | 2026-12-27 | **BUILD-ONLY** | Board unavailable on bench |
| `esp32c6` | Build-only (CI) | N/A | `examples/ + test_apps/` | `0.3.0` (`5d9342d`) | 2026-12-27 | **BUILD-ONLY** | Board unavailable on bench |
<!-- BENCH_TEST_MATRIX_END -->

## Bench-Test Sessions

### 2026-12-27 — `v0.3.0` (`5d9342d`) — `esp32s3` (Real HW) — PASS (`examples/basic` & Live RF ISO-DEP)

- **Board / Setup:** ESP32-S3 DevKit (chip rev `v0.2`, 16 MB Winbond DIO flash, UART0 on `GPIO43/44`) + standard blue `RFID-RC522` breakout on breadboard jumpers (`MISO=GPIO2`, `MOSI=GPIO4`, `SCK=GPIO5`, `SDA/CS=GPIO6`, `RST=3.3V`, powered from DevKit `3V3`), flashed/monitored over explicitly confirmed port `COM4` @ `115200` baud
- **App Tested:** `examples/basic` (`bjq_mfrc522_basic_example`) + live RF ISO-DEP session via `platform/bjq_desfire/examples/basic` (ESP-IDF `v6.1`); `drivers/bjq_mfrc522/test_apps` skipped on hardware per engineer confirmation
- **Measured Size / Memory:** Total image `228,584` bytes (`Flash Code: 103,270 B`, `Flash Data: 51,064 B`, `DIRAM: 60,534 B` / `17.71%`, `IRAM: 16,384 B`); `libbjq_mfrc522.a` measured `8,772 B` total (`Flash Code .text: 8,737 B`, `Flash Data .rodata: 35 B`, `DIRAM .data/.bss: 0 B`, `IRAM: 0 B`); boot dynamic RAM available: `330 KiB + 21 KiB + 32 KiB DRAM`
- **Captured Errors/Warnings/Panics:** Only harmless `W (245) spi_flash: Detected size(16384k) larger than the size in the binary image header(2048k)`; zero driver warnings, errors, or panics across 26 MIFARE Classic taps and 7 live ISO-DEP taps
- **Observed Hardware Behavior:**
  - Initially hit repeating `W (...) bjq_mfrc522: Transceive error: ErrorReg=0xFF` even when `VersionReg=0x92` succeeded once at boot; isolated via rapid SPI polling to a faulty breadboard `SDA` (`CS`) jumper wire floating at 50 Hz mains hum. Replacing the `SDA` jumper immediately resolved all errors.
  - Across 8 distinct physical MIFARE Classic 1K cards (`SAK=0x08`, 4-byte UIDs redacted below), all 26 taps completed `REQA` -> anticollision/select -> Key A Crypto1 auth -> block 4 read -> block 4 write (`"BJQ_MFRC522_V03"`) -> readback verify -> `HLTA` + `stop_crypto()` in ~50 ms per tap.
  - Across 7 physical taps of a dual-mode ISO/IEC 14443-4 smartcard (`SAK=0x28`, UID redacted below), `bjq_mfrc522_get_picc_type()` decoded `ISO/IEC 14443-4` (added `0x28`/`0x38` per NXP AN10833), `bjq_mfrc522_isodep_rats()` parsed its 20-byte `ATS` (`FSC=256`, `FWT=39 ms`, `SFGT=10 ms`, `CID=yes`), `bjq_mfrc522_isodep_transceive()` exchanged an I-Block APDU (`90 60 00 00 00` -> `SW=6D:00` INS not supported on non-DESFire smartcard), and `bjq_mfrc522_isodep_deselect()` completed `S(DESELECT) OK` while restoring the 25 ms timer cleanly for subsequent MIFARE Classic taps.
  - Physical MIFARE DESFire EV2/EV3 (`SAK=0x20`) RF tap remains pending physical DESFire card availability; DESFire multi-frame `GetVersion`/chaining/`S(WTX)`/`R(NAK)` paths are covered by deterministic Unity tests in `test_apps/`.

```text
I (24) boot: ESP-IDF v6.1-dirty 2nd stage bootloader
I (25) boot: chip revision: v0.2
I (291) bjq_mfrc522: Initialized bjq_mfrc522 on host 1 (CS=6, clock=4000000 Hz, timeout=100 ms)
I (291) bjq_mfrc522_example: MFRC522 VersionReg=0x92
I (291) bjq_mfrc522_example: Polling for ISO/IEC 14443-3A cards...
I (4761) bjq_mfrc522_example: Card detected: UID=01:93:XX:XX (4 bytes) SAK=0x08 Type=MIFARE Classic 1K
I (4781) bjq_mfrc522_example: 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00
I (4811) bjq_mfrc522_example: MIFARE block 4 write/readback verified: "BJQ_MFRC522_V03"
I (21381) bjq_mfrc522_example: Card detected: UID=83:94:XX:XX (4 bytes) SAK=0x08 Type=MIFARE Classic 1K
I (21431) bjq_mfrc522_example: MIFARE block 4 write/readback verified: "BJQ_MFRC522_V03"
I (283471) bjq_mfrc522_example: Card detected: UID=C3:D1:XX:XX (4 bytes) SAK=0x08 Type=MIFARE Classic 1K
I (283521) bjq_mfrc522_example: MIFARE block 4 write/readback verified: "BJQ_MFRC522_V03"

# Live RF ISO-DEP verification on same ESP32-S3 + RC522 setup (SAK=0x28 dual-mode card):
I (16091) bjq_desfire_example: Card detected: UID=2E:16:XX:XX (4 bytes) SAK=0x28 Type=ISO/IEC 14443-4
I (16111) bjq_desfire_example: ISO-DEP RATS/ATS OK: len=20 FSC=256 FWT=39 ms SFGT=10 ms CID=yes
W (16321) bjq_desfire_example: DESFire GetVersion not supported/rejected (err=ESP_ERR_INVALID_RESPONSE, SW=6D:00 - expected for non-DESFire ISO-DEP cards such as e-KTP/e-Money/EMV)
I (16331) bjq_desfire_example: ISO-DEP S(DESELECT) OK
```

### 2026-11-26 — `v0.2.0` (`f0dc497`) — `esp32s3` (Wokwi) — PASS (`test_apps`)

- **Board / Setup:** Wokwi `board-esp32-s3-devkitc-1` + `board-mfrc522` (`MISO=GPIO2`, `MOSI=GPIO4`, `SCK=GPIO5`, `SDA/CS=GPIO6`, `3.3V`, `GND`)
- **App Tested:** `test_apps` (`bjq_mfrc522_test_app`, ESP-IDF `v6.1`)
- **Measured Size / Memory:** Total image `210,436` bytes (`Flash Code: 89,910 B`, `Flash Data: 46,964 B`, `DIRAM: 60,014 B`, `.data: 13,319 B`, `.bss: 2,872 B`); boot dynamic RAM available: `330 KiB + 21 KiB + 32 KiB DRAM`
- **Captured Errors/Warnings/Panics:** Only the 2 expected validation error logs asserted by Unity negative test cases (`Invalid CS GPIO: -1` and `SPI clock 20000000 Hz exceeds MFRC522 limit`); zero panics or unexpected errors
- **Engineer Notes:** All 5 Unity test cases passed (`5 Tests 0 Failures 0 Ignored`) and returned cleanly from `app_main()`.

```text
I (5) boot: ESP-IDF v6.1-dirty 2nd stage bootloader
E (250) bjq_mfrc522: Invalid CS GPIO: -1
./main/test_bjq_mfrc522.c:15:init rejects null and invalid arguments:PASS
E (270) bjq_mfrc522: SPI clock 20000000 Hz exceeds MFRC522 limit (10000000 Hz)
./main/test_bjq_mfrc522.c:33:init rejects spi clock above MFRC522 datasheet limit:PASS
./main/test_bjq_mfrc522.c:47:protocol and register APIs reject null handles and invalid arguments:PASS
./main/test_bjq_mfrc522.c:71:get_picc_type decodes standard ISO14443A SAK values:PASS
./main/test_bjq_mfrc522.c:84:uid_to_hex formats 4, 7, and 10 byte UIDs and enforces bounds:PASS
5 Tests 0 Failures 0 Ignored
```

### 2026-11-26 — `v0.2.0` (`f0dc497`) — `esp32s3` (Wokwi) — PASS (`examples/basic`)

- **Board / Setup:** Wokwi `board-esp32-s3-devkitc-1` + `board-mfrc522` (`MISO=GPIO2`, `MOSI=GPIO4`, `SCK=GPIO5`, `SDA/CS=GPIO6`, `3.3V`, `GND`, `RST=NC`)
- **App Tested:** `examples/basic` (`bjq_mfrc522_basic_example`, ESP-IDF `v6.1`)
- **Measured Size / Memory:** Total image `220,776` bytes (`Flash Code: 97,082 B`, `Flash Data: 49,672 B`, `DIRAM: 60,314 B`, `.data: 13,159 B`, `.bss: 2,712 B`); `libbjq_mfrc522.a` measured `.text: 4,371 B`, `.data: 0 B`, `.bss: 0 B`
- **Captured Errors/Warnings/Panics:** None
- **Engineer Notes:** Verified SPI2 initialization at 4 MHz, soft reset, `VersionReg=0x92` (MFRC522 v2.0), antenna enable, ISO/IEC 14443-3A `REQA` polling, anticollision + BCC + hardware `CRC_A` + `SELECT` + `HLTA`, and SAK decoding (`0x08` -> `MIFARE Classic 1K`) across two simulated cards (`01:02:03:04` and `11:22:33:44`). Note: Wokwi's `board-mfrc522` re-presents the simulated card while held in the simulator UI (~1.1–1.3 s interval). Physical hardware RF bench-testing remains planned for a future release.

```text
I (5) boot: ESP-IDF v6.1-dirty 2nd stage bootloader
I (244) bjq_mfrc522: Initialized bjq_mfrc522 on host 1 (CS=6, clock=4000000 Hz, timeout=100 ms)
I (244) bjq_mfrc522_example: MFRC522 VersionReg=0x92
I (6874) bjq_mfrc522_example: Card detected: UID=01:02:03:04 (4 bytes) SAK=0x08 Type=MIFARE Classic 1K
I (17284) bjq_mfrc522_example: Card detected: UID=11:22:33:44 (4 bytes) SAK=0x08 Type=MIFARE Classic 1K
I (24694) bjq_mfrc522_example: Card detected: UID=01:02:03:04 (4 bytes) SAK=0x08 Type=MIFARE Classic 1K
I (31824) bjq_mfrc522_example: Card detected: UID=11:22:33:44 (4 bytes) SAK=0x08 Type=MIFARE Classic 1K
```

### 2026-11-25 — `v0.1.0` (`db24208`) — `all` (Skipped) — BUILD-ONLY

- **Board / Setup:** N/A
- **App Tested:** `examples/basic` + `test_apps` (GitHub Actions ESP-IDF v6.1 matrix)
- **Measured Size / Memory:** Not measured on hardware (`0.1.0` reference skeleton)
- **Engineer Notes:** Initial `0.1.0` skeleton release validated repository tooling, CI builds across all 4 targets, and Git-based ESP-IDF Component Manager consumption.
