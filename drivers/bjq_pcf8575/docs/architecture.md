# Architecture — `bjq_pcf8575`

## Current Behavior vs. Design Intent

- **Current behavior:** Implements complete 16-bit I2C port I/O for PCF8575 expanders (`0x20`–`0x27`, up to 400 kHz) on ESP-IDF v6.1 `esp_driver_i2c`, mutex-serialized shadow latch tracking with `input_mask` invariant enforcement, atomic masked writes, single-pin helpers, bus probing, and optional falling-edge `INT` GPIO ISR registration.
- **Design intent:** Remain a thin, hardware-accurate, thread-safe peripheral driver suitable for shared I2C buses across Bojaqu products without embedding application-level debounce or pin-role state machines.

## Module Overview

```mermaid
flowchart LR
    APP["Consuming Product Firmware"] -->|Creates & owns bus| I2CBUS["ESP-IDF I2C Master Bus (esp_driver_i2c)"]
    APP -->|Public C API| DRV["bjq_pcf8575 Driver (Mutex + Shadow Latch)"]
    DRV -->|2-Byte LE I2C Transfers| I2CBUS
    GPIO["ESP-IDF GPIO ISR (esp_driver_gpio)"] -->|Falling-edge INT cb| APP
    DRV -->|Configures & binds INT| GPIO
```

## Quasi-Bidirectional `input_mask` Architecture

PCF8575 I/O pins are quasi-bidirectional open-drain/weak-pull-up ports: a pin can only sense an external HIGH/LOW signal when its internal output latch is written to `1`. Driving a `0` latches the pin strongly LOW and masks external inputs.

To prevent accidental latch corruption across concurrent tasks:

1. `bjq_pcf8575_init()` stores `input_mask` and writes `initial_output_mask | input_mask` atomically in a single 2-byte little-endian transfer (`byte[0] = P00..P07`, `byte[1] = P10..P17`).
2. Every subsequent write (`bjq_pcf8575_write_port()`, `bjq_pcf8575_write_masked()`, `bjq_pcf8575_write_pin()`) executes under the handle's FreeRTOS mutex and ORs `input_mask` into the outgoing 16-bit word before transmitting.
3. `bjq_pcf8575_write_pin()` additionally rejects any `pin` set in `input_mask` with `ESP_ERR_INVALID_ARG` so firmware logic bugs fail loudly.
4. The cached `output_latch` is updated **only** after `i2c_master_transmit()` returns `ESP_OK`.

## Interrupt Handling Sequence

```mermaid
sequenceDiagram
    participant Pin as PCF8575 Input Pin
    participant Chip as PCF8575 (INT open-drain)
    participant ISR as GPIO Falling-Edge ISR
    participant Task as Product Task
    participant Drv as bjq_pcf8575

    Pin->>Chip: Input state changes
    Chip->>ISR: Pulls INT LOW (falling edge)
    ISR->>Task: int_cb() notifies task (e.g. vTaskNotifyGiveFromISR)
    Task->>Drv: bjq_pcf8575_read_port()
    Drv->>Chip: 2-byte I2C read (P00..P07, P10..P17)
    Chip-->>Drv: Updated 16-bit state (INT releases HIGH)
    Drv-->>Task: out_value
```

## Ownership & Lifecycle

1. The consuming product calls `i2c_new_master_bus()` once for the shared I2C bus.
2. `bjq_pcf8575_init()` attaches an `i2c_master_dev_handle_t`, performs a fail-fast initial 2-byte write, and optionally configures `int_io_num` and installs its GPIO ISR handler (treating an already-installed global ISR service as benign).
3. `bjq_pcf8575_deinit()` disables and removes only its own GPIO ISR handler, detaches `i2c_master_dev_handle_t`, deletes the mutex, and frees the handle without touching the caller-owned I2C bus or global GPIO ISR service.
