# Architecture — `bjq_mfrc522`

## Current Behavior vs. Design Intent

- **Current behavior:** Implements full SPI register I/O (single and 64-byte FIFO burst transfers), native GPIO / external callback / software reset, `VersionReg` reading, antenna TX1/TX2 & receiver gain control, MFRC522 hardware CRC_A calculation, ISO/IEC 14443-3A card detection (`REQA`/`WUPA`), multi-cascade anticollision/select (4-, 7-, and 10-byte UIDs), `HLTA`, SAK PICC type decoding, UID formatting, MIFARE Classic Crypto1 sector authentication (`PCD_MFAuthent`) + 16-byte block read/write, and ISO/IEC 14443-4 (ISO-DEP) half-duplex APDU framing (`RATS`/`ATS`, TX/RX chaining, `S(WTX)`, `R(NAK)`/`R(ACK)` retries, and `S(DESELECT)`).
- **Design intent:** Keep `bjq_mfrc522` strictly scoped to MFRC522 SPI/RF transport and ISO 14443-3A/4 framing; higher-level cryptographic smartcard protocols (such as MIFARE DESFire EV2/EV3 AES-128 secure messaging in `platform/bjq_desfire`) layer on top via `bjq_mfrc522_isodep_transceive()`.

## Module Overview

```mermaid
flowchart LR
    APP["Consuming Product / Protocol Stack"] -->|Initializes SPI bus| SPIBUS["ESP-IDF SPI Host Bus (esp_driver_spi)"]
    APP -->|Public C API| DRV["bjq_mfrc522 Core (src/bjq_mfrc522.c)"]
    DRV -->|ISO-DEP State Machine| ISODEP["ISO/IEC 14443-4 Engine (src/bjq_mfrc522_isodep.c)"]
    DRV -->|SPI Mode 0 Register & FIFO I/O| SPIBUS
    DRV -->|Optional Native RST GPIO| GPIO["ESP-IDF GPIO (esp_driver_gpio)"]
    DRV -.->|Optional External RST Callback| EXT["External GPIO Expander (e.g., bjq_pcf8575)"]
    DRV -->|Polling & FWT/WTX Deadlines| TIMER["ESP-IDF Timer & FreeRTOS"]
```

## ISO/IEC 14443-3A & 14443-4 (ISO-DEP) Sequence

```mermaid
sequenceDiagram
    participant App as Product / bjq_desfire
    participant Drv as bjq_mfrc522
    participant Chip as MFRC522 (SPI)
    participant Card as ISO14443-4 PICC (e.g. DESFire)

    App->>Drv: bjq_mfrc522_is_new_card_present() + read_card_uid()
    Drv->>Chip: REQA -> ANTICOLL / SELECT (CL1..CL3)
    Chip->>Card: RF ISO14443-3A activation
    Card-->>Drv: UID + SAK (0x20 = ISO/IEC 14443-4)

    App->>Drv: bjq_mfrc522_isodep_rats(fsdi=5, cid=0, &session)
    Drv->>Chip: RATS (0xE0, 0x50, CRC_A) with TAuto=0 & esp_timer deadline
    Chip->>Card: RF RATS
    Card-->>Drv: ATS (TL, T0/FSCI, TA1, TB1/FWI/SFGI, TC1/CID)
    Drv-->>App: session (fsc, fwt_ms, block_num=0, active=true)

    App->>Drv: bjq_mfrc522_isodep_transceive(&session, tx_apdu, rx_apdu)
    loop TX Chaining (chunks <= min(FSC, 60) bytes)
        Drv->>Chip: I-Block (PCB | M | block_num, INF, CRC_A)
        Chip->>Card: RF I-Block
        Card-->>Drv: R(ACK) / S(WTX) / Response I-Block
    end
    loop RX Chaining (while PICC I-Block M=1)
        Drv->>Chip: R(ACK, next block_num)
        Chip->>Card: RF R(ACK)
        Card-->>Drv: Next I-Block (reassembled into rx_apdu)
    end
    Drv-->>App: Reassembled APDU + baseline 25 ms timer restored

    App->>Drv: bjq_mfrc522_isodep_deselect(&session)
    Drv->>Chip: S(DESELECT) (0xC2, CRC_A)
    Chip->>Card: RF DESELECT
    Card-->>Drv: 0xC2 (session.active = false)
```

## Reset Precedence & Ownership

1. The consuming product calls `spi_bus_initialize()` once for the shared SPI host.
2. `bjq_mfrc522_init()` attaches `spi_device_handle_t` and invokes `bjq_mfrc522_reset()`, which selects the reset path in strict order:
   - Native GPIO pulse (`rst_io_num != GPIO_NUM_NC`): 10 us LOW -> HIGH -> 50 ms settle.
   - External hardware reset callback (`hw_reset_cb != NULL`, mutually exclusive with `rst_io_num`): `cb(true)` -> 10 us -> `cb(false)` -> 50 ms settle.
   - Software reset fallback (`CMD_SOFT_RESET` `0x0F` polling `PowerDown` clear).
3. During ISO-DEP exchanges, the driver disables MFRC522's fixed 25 ms `TAuto` hardware timer so `FWT` / `WTXM * FWT` waits are governed by `esp_timer`, and unconditionally restores the 25 ms baseline timer afterward so ISO 14443-3A and MIFARE Classic timing remain unchanged.
4. `bjq_mfrc522_deinit()` turns off the RF antenna, detaches the SPI device, and frees the handle without touching the caller-owned SPI bus.
