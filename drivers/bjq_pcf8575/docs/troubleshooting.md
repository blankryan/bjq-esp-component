# Troubleshooting & Error Handling — `bjq_pcf8575`

## Error Handling

| Return Code | Cause | Recommended Recovery |
|---|---|---|
| `ESP_OK` | Operation succeeded | None |
| `ESP_ERR_INVALID_ARG` | `NULL` pointer, `dev_addr` outside `0x20..0x27`, `scl_speed_hz > 400000`, `pin >= 16`, mismatched `int_io_num`/`int_cb`, or `bjq_pcf8575_write_pin()` called on an `input_mask` pin | Validate configuration parameters and verify pin index against `input_mask` |
| `ESP_ERR_NO_MEM` | Heap allocation failed for driver context, mutex, or I2C device handle | Inspect available heap (`esp_get_free_heap_size()`) |
| `ESP_ERR_INVALID_RESPONSE` | PCF8575 returned an I2C NACK during initial latch write or port transfer | Verify 7-bit address (`A2`/`A1`/`A0` straps), 3.3 V power, GND, and SDA/SCL wiring |
| `ESP_ERR_NOT_FOUND` | `bjq_pcf8575_probe()` received NACK at `dev_addr` | Confirm expander address (`0x20..0x27`) and I2C bus pull-ups |
| `ESP_ERR_TIMEOUT` | Handle mutex acquisition timed out or I2C bus stalled/missing pull-ups | Check external pull-up resistors (typically 4.7 kOhm on 3.3 V), inspect for stuck SDA, or increase `timeout_ms` |
| `ESP_ERR_INVALID_STATE` | Underlying `i2c_master_bus_handle_t` is invalid or in an error state | Ensure `i2c_new_master_bus()` completed before `bjq_pcf8575_init()` |

## Common Hardware Checks

1. **Input pins always read `0` (LOW) after a write:**
   - Ensure every input pin bit is set to `1` in `bjq_pcf8575_config_t::input_mask`. On quasi-bidirectional PCF8575 ports, writing `0` to an input pin drives it hard LOW until `1` is written back.
2. **`INT` pin stays LOW and never triggers another falling edge:**
   - PCF8575 holds `INT` LOW until either the input returns to its previous state or a 2-byte read (`bjq_pcf8575_read_port()`) is performed. Always read the port in task context after receiving an `INT` notification, and perform an initial `bjq_pcf8575_read_port()` right after `bjq_pcf8575_init()` to clear any power-on interrupt state.
3. **I2C NACK or timeouts at 400 kHz on long breadboard wires:**
   - Verify 2.2 kOhm–4.7 kOhm pull-ups on SDA/SCL (ESP32 internal ~45 kOhm pull-ups are too weak for 400 kHz Fast Mode) or test at `100000` Hz first.
4. **Input-only ESP32 GPIOs (e.g., GPIO34–39 on ESP32) with `INT`:**
   - Leave `int_pullup_enable = false` and use an external 10 kOhm pull-up resistor to 3.3 V because input-only pins lack internal pull-up resistors.

## Known Limitations

- **Current scope:** Covers synchronous 16-bit port/pin I/O, shadow-protected masked writes, bus probing, and open-drain `INT` ISR callback delivery. Asynchronous `esp_driver_i2c` queued callbacks and software input debouncing are intentionally out of scope.
- **Port direction changes at runtime:** `input_mask` is fixed at `bjq_pcf8575_init()` time to preserve thread-safe invariants across shared tasks; re-initializing the handle is required to change pin direction assignments.
- **Hardware testing:** Unit-tested via mock I2C transport and compiled in CI across `esp32`, `esp32s3`, `esp32c3`, and `esp32c6`; physical PCF8575 bench verification at `0x20` (400 kHz shared bus + `INT` edge trigger) is pending.
