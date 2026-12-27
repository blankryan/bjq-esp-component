# Troubleshooting & Error Handling — `bjq_mfrc522`

## Error Handling

| Return Code | Cause | Recommended Recovery |
|---|---|---|
| `ESP_OK` | Operation succeeded | None |
| `ESP_ERR_INVALID_ARG` | `NULL` pointer, invalid CS/RST GPIO, both `rst_io_num` and `hw_reset_cb` configured, register > `0x3F`, buffer length `0`/`>64`, invalid UID size, `fsdi > 8`, `cid > 14`, or `spi_clock_hz > 10 MHz` | Validate caller inputs and target chip GPIO capabilities |
| `ESP_ERR_INVALID_SIZE` | Output buffer too small (e.g., `bjq_mfrc522_uid_to_hex()` buffer `< uid->size * 3`, reassembled ISO-DEP RX APDU > `rx_buf_size`, or FIFO overflow) | Provide sufficient output buffer capacity (e.g., `>= 30` bytes for UID hex or `>= 261` bytes for DESFire APDUs) |
| `ESP_ERR_INVALID_STATE` | `spi_bus_add_device()` called before `spi_bus_initialize()`, unresolved RF collision, or ISO-DEP transceive called on an inactive session | Initialize SPI bus first; call `bjq_mfrc522_isodep_rats()` before `bjq_mfrc522_isodep_transceive()` |
| `ESP_ERR_NOT_SUPPORTED` | Non-zero `cid` requested in `bjq_mfrc522_isodep_rats()`, but card `ATS` `TC1` reports CID is unsupported | Pass `cid = 0` when communicating with single-card targets that omit CID support |
| `ESP_ERR_TIMEOUT` | MFRC522 failed to exit soft reset, CRC timed out, card left RF field, or `S(WTX)` count exceeded `CONFIG_BJQ_MFRC522_ISODEP_MAX_WTX_COUNT` | Check 3.3 V power, SPI wiring, and RST pin polarity; retry poll or raise `CONFIG_BJQ_MFRC522_ISODEP_MAX_WTX_COUNT` / `MAX_FWT_MS` for slow NVM writes |
| `ESP_ERR_INVALID_CRC` | Anticollision BCC mismatch or SAK hardware CRC_A mismatch | Card moved out of field or RF noise; retry poll or adjust `bjq_mfrc522_set_rx_gain()` |
| `ESP_ERR_INVALID_RESPONSE` | Parity/protocol/buffer-overflow error in `ErrorReg`, malformed frame length, or unexpected reply to `HLTA` | Retry poll; verify SPI clock speed (`<= 4 MHz` recommended on breadboards) |
| `ESP_ERR_NOT_ALLOWED` | MIFARE Classic Crypto1 key rejected (`MFCrypto1On` stayed cleared) or card returned a 4-bit NACK on block read/write | Verify sector Key A/B and access bits, re-select card (`REQA`/`WUPA` + `read_card_uid`), and ensure `bjq_mfrc522_stop_crypto()` is called between sessions |
| `ESP_ERR_NO_MEM` | Heap allocation failed for driver context or SPI device descriptor | Inspect free heap (`esp_get_free_heap_size()`) |

## Common Hardware Checks

1. **`bjq_mfrc522_read_version()` returns `0x00` or `0xFF`, or polling logs `Transceive error: ErrorReg=0xFF` after `VersionReg=0x92`:**
   - Expected values are `0x91` (MFRC522 v1.0), `0x92` (MFRC522 v2.0), or `0x88` (FM17522 clone).
   - `0x00` or `0xFF` indicates MOSI/MISO swap, disconnected CS/SCLK, missing 3.3 V power, or `RST` held low.
   - `ErrorReg=0xFF` repeating every poll interval (even if `VersionReg=0x92` briefly succeeded at boot) indicates a **floating or broken `SDA` (`CS`) wire** (picking up 50/60 Hz hum so `MISO` tri-states to `0xFF`), a floating `RST` pin, or a `3.3V` brownout during RF TX. Verify continuity on `SDA` (`CS`) and tie `RST` firmly to `3.3V` or an active output GPIO.
2. **Card never detected (`out_present == false`):**
   - Confirm `bjq_mfrc522_read_version()` returns a valid silicon ID first.
   - Verify the card is ISO/IEC 14443-3A (13.56 MHz, e.g., MIFARE Classic / Ultralight / NTAG / DESFire — 125 kHz EM4100 cards are not compatible).
   - Try increasing receiver gain with `bjq_mfrc522_set_rx_gain(handle, BJQ_MFRC522_RX_GAIN_48DB)`.

3. **Subsequent card polls fail after a MIFARE Classic read/write session:**
   - Always call `bjq_mfrc522_stop_crypto(handle)` after finishing an authenticated MIFARE session (usually right after `bjq_mfrc522_halt_card()`). Leaving `Status2Reg.MFCrypto1On` set causes future `REQA`/`WUPA` frames to fail.
4. **`bjq_mfrc522_mifare_write_block()` returns `ESP_ERR_INVALID_ARG` on blocks 0, 3, 7, 11, ...:**
   - `bjq_mfrc522_mifare_write_block()` intentionally blocks writes to manufacturer block 0 and all MIFARE 1K/4K sector trailers to prevent corrupting access bits. Only use `bjq_mfrc522_mifare_write_block_raw()` when deliberately updating sector keys/access bits.

## Known Limitations

- **Current scope:** Covers SPI register I/O, native/callback/soft reset, ISO/IEC 14443-3A card detection + UID reading (`REQA`, `WUPA`, Cascade Levels 1–3 anticollision/select, `HLTA`), MIFARE Classic Crypto1 authentication + 16-byte block read/write, and ISO/IEC 14443-4 (ISO-DEP) APDU transceive (`RATS`/`ATS`, TX/RX chaining, `S(WTX)`, `R(NAK)` retries, `S(DESELECT)`). ISO-DEP data rate remains 106 kbps (PPS baud-rate negotiation and NAD addressing are not implemented). MIFARE value-block commands (`INCREMENT`/`DECREMENT`/`TRANSFER`) and Ultralight/NTAG page writes are not implemented yet.
- **Bus interface:** SPI mode 0 only; I2C and UART interfaces of the MFRC522 chip are out of scope.
- **Hardware testing:** Real-hardware verified on `esp32s3` (ESP32-S3 DevKit + blue `RFID-RC522` module, SPI2 @ 4 MHz: `VersionReg=0x92`, 26/26 physical MIFARE Classic 1K Key A auth + block 4 write/readback passes across 8 cards, and 7/7 live RF ISO-DEP `RATS`/`ATS` -> APDU -> `S(DESELECT)` passes on a `SAK=0x28` dual-mode ISO/IEC 14443-4 smartcard; see [bench-testing.md](bench-testing.md)), Wokwi-verified for `v0.2.0`, and build-verified in CI across `esp32`, `esp32s3`, `esp32c3`, and `esp32c6`. Physical MIFARE DESFire EV2/EV3 (`SAK=0x20`) RF bench verification remains pending physical DESFire card availability.
