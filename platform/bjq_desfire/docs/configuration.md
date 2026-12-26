# Configuration — `bjq_desfire`

## Kconfig Options

| Option | Type | Default | Range | Description |
|---|---|---|---|---|
| `CONFIG_BJQ_DESFIRE_MAX_APDU_LEN` | `int` | `261` | `64..512` | Fixed size in bytes of the internal TX and RX APDU scratch buffers inside each `bjq_desfire_handle_t`. |
| `CONFIG_BJQ_DESFIRE_MAX_DATA_LEN` | `int` | `240` | `32..1024` | Maximum single-call plaintext payload length for `bjq_desfire_read_data()` and `bjq_desfire_write_data()`. Larger files can be accessed in chunks via `offset`. |
| `CONFIG_BJQ_DESFIRE_ENABLE_TEST_HOOKS` | `bool` | `n` | `y/n` | Enables deterministic `RndA` injection and session debug inspection strictly for NXP AN12196 Unity test vectors. **Keep disabled (`n`) in production firmware.** |

## Runtime Configuration (`bjq_desfire_config_t`)

| Field | Required | Notes |
|---|---|---|
| `transceive` | Yes | ISO-DEP APDU exchange callback (`bjq_desfire_apdu_transceive_fn_t`). Must return `ESP_OK` and write the response APDU including `SW1`/`SW2` into `rx_apdu`. |
| `transport_ctx` | No | Opaque context pointer passed verbatim to `transceive` (for example a struct holding `bjq_mfrc522_handle_t` and `bjq_mfrc522_isodep_t *`). |
