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
| `esp32` | Build-only (CI) | N/A | `examples/ + test_apps/` | `0.1.0` (`e747d1f`) | 2026-12-27 | **BUILD-ONLY** | Board unavailable on bench |
| `esp32s3` | Real HW | ESP32-S3 DevKit (rev v0.2) + blue RFID-RC522 (`MISO=2, MOSI=4, SCK=5, CS=6, RST=3.3V`, SPI2 @ 4 MHz) | `test_apps + examples/basic` | `0.1.0` (`e747d1f`) | 2026-12-27 | **PASS** | `test_apps`: Unity 5/5 PASS on real PSA AES-128 HW + TRNG (~110 ms); `examples/basic`: offline AN10922 OK + 7/7 live RF ISO-DEP `RATS`/`ATS` -> `GetVersion` APDU (`SW=6D:00`) -> `S(DESELECT)` passes on `SAK=0x28` card (physical DESFire EV2/EV3 card unavailable on bench) |
| `esp32c3` | Build-only (CI) | N/A | `examples/ + test_apps/` | `0.1.0` (`e747d1f`) | 2026-12-27 | **BUILD-ONLY** | Board unavailable on bench |
| `esp32c6` | Build-only (CI) | N/A | `examples/ + test_apps/` | `0.1.0` (`e747d1f`) | 2026-12-27 | **BUILD-ONLY** | Board unavailable on bench |
<!-- BENCH_TEST_MATRIX_END -->

## Bench-Test Sessions

### 2026-12-27 — `v0.1.0` (`e747d1f`) — `esp32s3` (Real HW) — PASS (`test_apps`)

- **Board / Setup:** ESP32-S3 DevKit (chip rev `v0.2`, 16 MB Winbond DIO flash, UART0 on `GPIO43/44`), flashed/monitored over explicitly confirmed port `COM4` @ `115200` baud
- **App Tested:** `test_apps` (`bjq_desfire_test_app`, ESP-IDF `v6.1`, `CONFIG_BJQ_DESFIRE_ENABLE_TEST_HOOKS=y`)
- **Measured Size / Memory:** Total image `268,112` bytes (`Flash Code: 148,098 B`, `Flash Data: 56,364 B`, `DIRAM: 50,262 B` / `14.71%`, `IRAM: 16,384 B`); `libbjq_desfire.a` measured `7,024 B` total (`Flash Code .text: 7,016 B`, `DIRAM .bss: 8 B` for test-hook RNG pointer, `IRAM: 0 B`); boot dynamic RAM available: `340 KiB + 21 KiB + 32 KiB DRAM`
- **Captured Errors/Warnings/Panics:** Only the expected negative-security test warning (`W (382) bjq_desfire: AuthenticateEV2First RndA' verification failed`) and harmless flash header size notice; zero panics or unexpected errors
- **Engineer Notes:** All 5 Unity test cases passed in ~110 ms on real ESP32-S3 hardware PSA AES-128 (`psa/crypto.h`) and hardware TRNG (`esp_fill_random()`), verifying RFC 4493 AES-128-CMAC, NXP AN10922 diversification, NXP AN12196 `AuthenticateEV2First` + `CommMode.Full`/`MAC` `ReadData`/`WriteData` + `ChangeKey`, 3-frame `GetVersion`, `CreateApplication`, `CreateStdDataFile`, multi-frame `0xAF` writes, and negative security zeroization.

```text
I (24) boot: ESP-IDF v6.1-dirty 2nd stage bootloader
I (25) boot: chip revision: v0.2
./main/test_bjq_desfire.c:76:init, deinit, and API argument/state validation:PASS
./main/test_bjq_desfire.c:124:RFC 4493 AES-128-CMAC and NXP AN10922 key diversification match official vectors:PASS
./main/test_bjq_desfire.c:194:NXP AN12196 AuthenticateEV2First, CommMode.Full/MAC I/O, and ChangeKey:PASS
./main/test_bjq_desfire.c:324:GetVersion 3-frame 0xAF, CreateApplication, CreateStdDataFile, and multi-frame WriteData:PASS
W (382) bjq_desfire: AuthenticateEV2First RndA' verification failed
./main/test_bjq_desfire.c:382:negative security: bad RndA', tampered CMAC, and counter desync reject and zeroize:PASS
5 Tests 0 Failures 0 Ignored
```

### 2026-12-27 — `v0.1.0` — `esp32s3` (Real HW) — PASS (`examples/basic` + `bjq_mfrc522` Live RF ISO-DEP)

- **Board / Setup:** ESP32-S3 DevKit (chip rev `v0.2`) + blue `RFID-RC522` (`MISO=GPIO2`, `MOSI=GPIO4`, `SCK=GPIO5`, `SDA/CS=GPIO6`, `RST=3.3V`, SPI2 @ 4 MHz) over explicitly confirmed port `COM4`
- **App Tested:** `examples/basic` (`bjq_desfire_basic_example`, ESP-IDF `v6.1`) wired to `drivers/bjq_mfrc522` ISO-DEP transport
- **Measured Size / Memory:** Total image `303,520` bytes (`Flash Code: 163,162 B`, `Flash Data: 65,568 B`, `DIRAM: 61,306 B` / `17.94%`, `IRAM: 16,384 B`)
- **Captured Errors/Warnings/Panics:** Expected non-DESFire ISO-DEP card warning (`SW=6D:00` INS not supported); zero panics or SPI/RF errors
- **Engineer Notes:** Verified boot-time NXP AN10922 diversification self-check, `MFRC522 VersionReg=0x92`, and 7/7 live physical RF taps on a `SAK=0x28` dual-mode ISO/IEC 14443-4 smartcard (`UID` redacted below): `RATS`/`ATS` (20-byte ATS: `FSC=256`, `FWT=39 ms`, `SFGT=10 ms`, `CID=yes`) -> `bjq_desfire_get_version()` transmitting `90 60 00 00 00` over ISO-DEP and cleanly rejecting non-DESFire `SW=6D:00` with session cleanup -> `S(DESELECT) OK`. Also verified clean fallback on `SAK=0x08` MIFARE Classic 1K cards; note that a physical NXP MIFARE DESFire EV2/EV3 card (`SAK=0x20`) was not available on the bench (and the tested e-KTP used ISO 14443-B, which MFRC522 hardware does not support).

```text
I (301) bjq_desfire_example: NXP AN10922 AES-128 key diversification self-check OK (key bytes not logged)
I (301) bjq_mfrc522: Initialized bjq_mfrc522 on host 1 (CS=6, clock=4000000 Hz, timeout=100 ms)
I (311) bjq_desfire_example: MFRC522 VersionReg=0x92
I (16091) bjq_desfire_example: Card detected: UID=2E:16:XX:XX (4 bytes) SAK=0x28 Type=ISO/IEC 14443-4
I (16111) bjq_desfire_example: ISO-DEP RATS/ATS OK: len=20 FSC=256 FWT=39 ms SFGT=10 ms CID=yes
W (16321) bjq_desfire: Unexpected APDU response framing (len=2)
W (16321) bjq_desfire_example: DESFire GetVersion not supported/rejected (err=ESP_ERR_INVALID_RESPONSE, SW=6D:00 - expected for non-DESFire ISO-DEP cards such as e-KTP/e-Money/EMV)
I (16331) bjq_desfire_example: ISO-DEP S(DESELECT) OK
I (40801) bjq_desfire_example: Card detected: UID=01:93:XX:XX (4 bytes) SAK=0x08 Type=MIFARE Classic 1K
I (40801) bjq_desfire_example: Non-ISO-DEP card (SAK=0x08); skipping DESFire probe (needs ISO-DEP SAK)
```
