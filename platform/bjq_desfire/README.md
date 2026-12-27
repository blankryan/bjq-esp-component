# bjq_desfire

ESP-IDF v6.1 hardware-agnostic MIFARE DESFire EV2/EV3 AES-128 mutual authentication and secure messaging component.

## Overview

- **Layer:** `platform`
- **Current behavior:** Implements MIFARE DESFire EV2/EV3 AES-128 mutual authentication (`AuthenticateEV2First`, `0x71`), per-card AES-128 key diversification (NXP AN10922 Section 2.2.1), ISO 7816-4 native-wrapped EV2 secure messaging (`CommMode.Plain`, `CommMode.MAC`, `CommMode.Full` per NXP AN12196), multi-frame `0xAF` `GetVersion` / `ReadData` / `WriteData`, `SelectApplication`, and AES-128 enrollment helpers (`CreateApplication`, `CreateStdDataFile`, `ChangeKey`) over an injected ISO-DEP APDU transceive callback.
- **Design intent:** Decouple DESFire EV2/EV3 cryptographic protocol logic from any specific NFC frontend (`bjq_mfrc522`, PN532, PN5180) so Bojaqu products can enforce anti-cloning card authentication and run deterministic NXP vector tests in CI without physical cards.
- **Scope:** Reusable protocol and cryptographic messaging layer built on ESP-IDF v6.1 PSA Crypto (`psa/crypto.h`) and hardware TRNG (`esp_fill_random()`).
- **Non-goals:** SPI/GPIO/MFRC522 register access, NVS/database credential storage, or legacy DES/3DES/Crypto1 authentication.

## Compatibility

| Item | Supported |
|---|---|
| ESP-IDF | `>=6.1.0,<7.0.0` |
| Target SoCs | `esp32`, `esp32s3`, `esp32c3`, `esp32c6` |
| License | Apache-2.0 |

## Dependencies

- **ESP-IDF components:** `esp_common` (public); `mbedtls` (PSA Crypto), `log`, `esp_hw_support` (`esp_fill_random`) (private).
- **Intra-repo components:** None (transport-agnostic via `bjq_desfire_apdu_transceive_fn_t`).
- **Hardware requirements:** None for offline key diversification and mock-transport unit tests; requires any ISO/IEC 14443-4 capable NFC reader (e.g., `drivers/bjq_mfrc522 >= v0.3.0`) + MIFARE DESFire EV2/EV3 PICC for live RF operation.

## Integration

Add `bjq_desfire` to your product's `main/idf_component.yml`:

```yaml
dependencies:
  idf:
    version: ">=6.1.0,<7.0.0"
  bjq_desfire:
    git: "https://github.com/blankryan/bjq-esp-component.git"
    path: "platform/bjq_desfire"
    version: "bjq_desfire/v0.1.0"
```

Inject an ISO-DEP APDU callback (such as a thin wrapper around `bjq_mfrc522_isodep_transceive()`), select your application, authenticate with a per-card diversified AES-128 key, and read encrypted credential data:

```c
#include "bjq_desfire.h"

bjq_desfire_config_t cfg = {
    .transceive = my_isodep_apdu_adapter,
    .transport_ctx = &my_reader_ctx,
};

bjq_desfire_handle_t desfire = NULL;
ESP_ERROR_CHECK(bjq_desfire_init(&cfg, &desfire));

uint8_t card_key[BJQ_DESFIRE_AES128_KEY_LEN] = {0};
ESP_ERROR_CHECK(bjq_desfire_diversify_aes128_key(master_key, div_input, div_len, card_key));

const uint8_t aid[BJQ_DESFIRE_AID_LEN] = {0x30U, 0x42U, 0xF5U};
ESP_ERROR_CHECK(bjq_desfire_select_application(desfire, aid));
ESP_ERROR_CHECK(bjq_desfire_auth_ev2_first(desfire, 0U, card_key));

uint8_t credential[32] = {0};
ESP_ERROR_CHECK(bjq_desfire_read_data(desfire, 1U, 0U, sizeof(credential),
                                      BJQ_DESFIRE_COMM_FULL, credential, sizeof(credential)));

ESP_ERROR_CHECK(bjq_desfire_clear_session(desfire));
ESP_ERROR_CHECK(bjq_desfire_deinit(desfire));
```

## Documentation

- [Architecture](docs/architecture.md)
- [Configuration](docs/configuration.md)
- [Concurrency & Resources](docs/concurrency-and-resources.md)
- [Troubleshooting & Error Handling](docs/troubleshooting.md)
- [Bench Testing & Hardware Validation](docs/bench-testing.md)
- [Changelog](CHANGELOG.md)

## Testing

- **Examples:** `examples/basic` — runs the offline NXP AN10922 AES-128 key diversification self-check, attaches `drivers/bjq_mfrc522` over SPI2, polls for ISO/IEC 14443-4 (`ISO-DEP`) cards, and runs `RATS`/`ATS` -> `bjq_desfire_get_version()` -> `SelectApplication(00:00:00)` -> `S(DESELECT)` (compiled in CI on `esp32`, `esp32s3`, `esp32c3`, `esp32c6`).
- **Test App:** `test_apps/` — Unity test suite validating RFC 4493 AES-128-CMAC, official NXP AN10922 diversification vectors, NXP AN12196 `AuthenticateEV2First` + `CommMode.Full`/`MAC` `ReadData`/`WriteData` + `ChangeKey` vectors, 3-frame `GetVersion`, `CreateApplication`/`CreateStdDataFile`, multi-frame `0xAF` writes, and negative security checks (bad `RndA'`, tampered CMAC, `CmdCtr` desync, and secret zeroization).
- **Bench verification (`0.1.0`):** Real-hardware verified on `esp32s3`: `test_apps` passed 5/5 Unity tests (~110 ms) on real ESP32-S3 PSA AES-128 hardware + TRNG, and `examples/basic` verified live RF ISO-DEP `RATS`/`ATS` -> `GetVersion` APDU (`SW=6D:00`) -> `S(DESELECT)` across 7 taps on a `SAK=0x28` card over `bjq_mfrc522` (live RF interop with a physical NXP MIFARE DESFire EV2/EV3 card remains pending card availability). `esp32`, `esp32c3`, and `esp32c6` are CI build-verified (physical boards unavailable on bench). See [docs/bench-testing.md](docs/bench-testing.md).

## License

Licensed under the [Apache License 2.0](LICENSE).
