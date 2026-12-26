# Configuration — `bjq_pcf8575`

## Kconfig Options

| Option | Type | Default | Range | Description |
|---|---|---|---|---|
| `CONFIG_BJQ_PCF8575_DEFAULT_I2C_FREQ_HZ` | `int` | `400000` | `10000..400000` | Default I2C SCL speed in Hz when `config->scl_speed_hz` is `0`. |
| `CONFIG_BJQ_PCF8575_DEFAULT_TIMEOUT_MS` | `int` | `100` | `1..5000` | Default timeout in milliseconds for I2C transactions and mutex acquisition when `config->timeout_ms` is `0`. |
| `CONFIG_BJQ_PCF8575_ENABLE_TEST_HOOKS` | `bool` | `n` | `y/n` | Enables internal mock I2C transport hooks for deterministic Unity unit testing (`test_apps/`). Leave disabled in production builds. |

## Runtime Configuration (`bjq_pcf8575_config_t`)

| Field | Required | Notes |
|---|---|---|
| `i2c_bus` | Yes | Caller-owned `i2c_master_bus_handle_t` created via `i2c_new_master_bus()`. |
| `dev_addr` | Yes | 7-bit I2C address in range `0x20`–`0x27` (set by A2/A1/A0 pins). |
| `scl_speed_hz` | No | Set to `0` to inherit `CONFIG_BJQ_PCF8575_DEFAULT_I2C_FREQ_HZ`. Maximum allowed is `400000` Hz. |
| `timeout_ms` | No | Set to `0` to inherit `CONFIG_BJQ_PCF8575_DEFAULT_TIMEOUT_MS`. |
| `input_mask` | No | Bitmask of quasi-bidirectional input pins (`1` = input, always forced HIGH on writes; bit `0..7` = `P00..P07`, bit `8..15` = `P10..P17`). |
| `initial_output_mask` | No | Initial latch levels for output bits written atomically during `bjq_pcf8575_init()`. |
| `int_io_num` | No | Active-low open-drain `INT` GPIO pin, or `GPIO_NUM_NC` if unused. Must pass `GPIO_IS_VALID_GPIO()`. |
| `int_pullup_enable` | No | `false` (default) assumes an external pull-up resistor on `INT`; set `true` to enable the ESP32 internal pull-up on 3.3 V setups. |
| `int_cb` | Conditional | Required (non-NULL) when `int_io_num != GPIO_NUM_NC`; must be NULL when `int_io_num == GPIO_NUM_NC`. Invoked in ISR context on falling edges. |
| `int_user_ctx` | No | Opaque context pointer passed to `int_cb`. |
