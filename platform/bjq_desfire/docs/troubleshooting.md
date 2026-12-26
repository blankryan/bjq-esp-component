# Troubleshooting & Error Handling — `bjq_desfire`

## Error Handling

| Return Code | Cause | Recommended Recovery |
|---|---|---|
| `ESP_OK` | Operation succeeded | None |
| `ESP_ERR_INVALID_ARG` | `NULL` pointer, `key_no > 13`, `file_id > 31`, `offset > 0xFFFFFF`, `div_input_len` not in `1..31`, all-zero AID or non-AES `key_settings_2` on `CreateApplication`, or `old_key == NULL` when changing a non-authenticated key | Validate inputs against DESFire EV2/EV3 AES-128 constraints |
| `ESP_ERR_INVALID_SIZE` | `length > CONFIG_BJQ_DESFIRE_MAX_DATA_LEN`, `out_buf_size < length`, APDU buffer too small, or card returned `0x7E` / `0xBE` | Increase `CONFIG_BJQ_DESFIRE_MAX_DATA_LEN` or read/write in smaller `offset` chunks; check file size |
| `ESP_ERR_INVALID_STATE` | `CommMode.MAC`/`FULL` or `ChangeKey` called without an active EV2 session, or `CmdCtr` reached `0xFFFF` | Call `bjq_desfire_auth_ev2_first()` to establish a fresh session |
| `ESP_ERR_NOT_ALLOWED` | Card returned `0xAE` (Auth Error) / `0x9D` (Permission Denied), or `RndA'` verification failed | Verify diversified key material, key slot access rights, and re-authenticate |
| `ESP_ERR_INVALID_MAC` | Card returned `0x1E` (Integrity Error) or constant-time response `MACt` check failed (tampering or `CmdCtr` desync) | Session is automatically cleared and zeroized; re-select application and re-authenticate |
| `ESP_ERR_NOT_FOUND` | Card returned `0xA0` (App Not Found), `0xF0` (File Not Found), or `0x40` (No Such Key) | Verify application AID, file ID, or key slot provisioning |
| `ESP_ERR_INVALID_RESPONSE` | Non-`0x91` `SW1`, malformed padding (`0x80 0x00...`), unexpected frame length, or card status `0xDE`/`0xCA` | Inspect `bjq_desfire_get_last_status()` (`SW2`) and verify ISO-DEP framing |

## Common Integration Checks

1. **`bjq_desfire_auth_ev2_first()` returns `ESP_ERR_NOT_ALLOWED` (`SW2=0xAE`) on a fresh card:**
   - Factory-blank DESFire EV2/EV3 cards ship with a 3DES/2K3DES PICC master key (`0x00` bytes) until switched or provisioned to AES-128, or with a factory AES-128 key depending on card variant. Ensure the target application/key slot is configured for AES-128 (`BJQ_DESFIRE_KEY_SETTINGS2_AES(n)`).
2. **`bjq_desfire_read_data()` returns `ESP_ERR_INVALID_MAC` after another command ran:**
   - Any authenticated command — including `CommMode.Plain` inside an EV2 session — increments `CmdCtr` on the card. Do not send out-of-band raw APDUs to the card between `bjq_desfire_*` calls while a session is active.
3. **Same-key `bjq_desfire_change_key()` requires re-authentication afterwards:**
   - Per NXP AN12196, changing the currently authenticated key slot invalidates the active EV2 session on the card. `bjq_desfire_change_key()` automatically zeroizes the session; call `bjq_desfire_auth_ev2_first()` with the new key before issuing further secured commands.

## Known Limitations

- **Current scope:** Implements AES-128 `AuthenticateEV2First` (`0x71`), AN10922 key diversification, `GetVersion`, `SelectApplication`, `ReadData` (`0xBD`), `WriteData` (`0x3D`), `CreateApplication` (`0xCA`), `CreateStdDataFile` (`0xCD`), and `ChangeKey` (`0xC4`). `AuthenticateEV2NonFirst` (`0x77`), `GetCardUID` (`0x51`), value/record files, and legacy DES/3DES/Crypto1 modes are out of scope for `v0.1.0`.
- **Single-call payload cap:** Single calls to `ReadData`/`WriteData` are bounded by `CONFIG_BJQ_DESFIRE_MAX_DATA_LEN` (default `240` bytes) to eliminate per-call heap allocations; larger files are supported via chunked `offset` calls.
- **Hardware testing:** Cryptographically verified via Unity mock transport against RFC 4493, NXP AN10922, and NXP AN12196 vectors and compiled in CI across `esp32`, `esp32s3`, `esp32c3`, and `esp32c6`; live `esp32s3` + `bjq_mfrc522 v0.3.0` + physical DESFire EV2/EV3 card bench testing is pending.
