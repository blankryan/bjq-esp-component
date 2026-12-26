# Architecture — `bjq_desfire`

## Current Behavior vs. Design Intent

- **Current behavior:** Implements hardware-agnostic MIFARE DESFire EV2/EV3 AES-128 authentication (`AuthenticateEV2First`), NXP AN10922 per-card key diversification, NXP AN12196 secure messaging (`Plain`, `MAC`, `Full`) over ISO 7816-4 native-wrapped APDUs (`CLA=0x90`, `SW1=0x91`), multi-frame `0xAF` continuation, `GetVersion`, `SelectApplication`, and enrollment commands (`CreateApplication`, `CreateStdDataFile`, `ChangeKey`).
- **Design intent:** Stay strictly decoupled from physical NFC frontends via the injected `bjq_desfire_apdu_transceive_fn_t` callback so products can pair `bjq_desfire` with `bjq_mfrc522` (ISO-DEP) or future PN532/PN5180 drivers while keeping cryptographic logic unit-testable in CI.

## Module Overview

```mermaid
flowchart LR
    APP["Consuming Product (e.g., bojaqu-door-lock)"] -->|Public C API| DF["platform/bjq_desfire (src/bjq_desfire.c)"]
    DF -->|PSA AES-128-CBC/ECB & CMAC| CRYPTO["Crypto Core (src/bjq_desfire_crypto.c)"]
    CRYPTO -->|Hardware-Accelerated AES| PSA["ESP-IDF v6.1 PSA Crypto (mbedtls / TF-PSA-Crypto)"]
    CRYPTO -->|TRNG RndA| RNG["ESP-IDF Hardware TRNG (esp_fill_random)"]
    DF -->|Injected APDU Callback| TRANSPORT["NFC Frontend Adapter (bjq_mfrc522_isodep_transceive / Mock)"]
```

## EV2 Mutual Authentication & Secure Messaging Flow

```mermaid
sequenceDiagram
    participant App as Product Firmware
    participant DF as bjq_desfire
    participant Card as DESFire EV2/EV3 PICC

    App->>DF: bjq_desfire_diversify_aes128_key(master, UID||AID||SysID)
    DF-->>App: per-card AES-128 key (AN10922)

    App->>DF: bjq_desfire_select_application(AID)
    DF->>Card: 90 5A 00 00 03 <AID> 00
    Card-->>DF: 91 00 (session cleared)

    App->>DF: bjq_desfire_auth_ev2_first(key_no, card_key)
    DF->>Card: 90 71 00 00 02 <key_no> 00 00
    Card-->>DF: E(K, RndB) || 91 AF
    DF->>Card: 90 AF 00 00 20 E(K, RndA || RndB') 00
    Card-->>DF: E(K, TI || RndA' || PDcap2 || PCDcap2) || 91 00
    Note over DF: Constant-time RndA' check -> derive SesAuthENCKey (SV1) & SesAuthMACKey (SV2), CmdCtr = 0

    App->>DF: bjq_desfire_read_data(file, off, len, COMM_FULL)
    DF->>Card: 90 BD 00 00 0F <hdr> <MACt(CmdCtr)> 00
    Card-->>DF: Enc(M2Pad(data)) || MACt(CmdCtr+1) || 91 00 (0xAF chunks if needed)
    Note over DF: Constant-time MACt check -> AES-CBC decrypt (IVr) -> strip M2 padding -> zeroize work_buf
```

## Cryptographic & Secret Hygiene Design

- **ESP-IDF v6.1 PSA Crypto:** Uses `psa/crypto.h` (`PSA_ALG_CBC_NO_PADDING` for AES-128-CBC and RFC 4493 AES-128-CMAC implemented directly over `PSA_ALG_ECB_NO_PADDING`) so hardware AES acceleration works out of the box without requiring extra consumer `CONFIG_MBEDTLS_CMAC_C` flags.
- **Zero Per-Call Heap Allocation:** APDU scratch buffers (`apdu_tx`, `apdu_rx`) and `work_buf` reside inside `struct bjq_desfire_ctx`, allocated once in `bjq_desfire_init()` and completely wiped before `free()` in `bjq_desfire_deinit()`.
- **Fail-Closed Session Clearing:** Any `RndA'` mismatch, response CMAC mismatch, `CmdCtr` overflow (`0xFFFF`), card integrity/auth/abort status (`0x1E`, `0xAE`, `0xCA`), `SelectApplication`, or same-key `ChangeKey` immediately zeroizes `SesAuthENCKey`, `SesAuthMACKey`, `TI`, and scratch buffers.
