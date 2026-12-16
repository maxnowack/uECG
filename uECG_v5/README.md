# uECG v5 Firmware Map

Bare-metal firmware for the nRF52832-based uECG v5 lives here. The code turns the MCP3911 analog front end and BMI160 IMU into ECG/EMG plus motion streams, pushes them through one of three radios (BLE, 2 Mbps star protocol, or a 250 kbps “Arduino-friendly” link), and relies on the lightweight `urf_lib` SDK located one level up.

## Key Data Flows at a Glance

1. **Boot & bring-up**  
   `main.c` → `board_config.c` (pin map, power rails) → `leds.c` (diagnostics) → `spim_functions.c` (shared SPI) → `mcp3911.c`/`bmi160.c` (sensor init).

2. **ECG sample path**  
   MCP3911 DRDY interrupt (`GPIOTE_IRQHandler` in `mcp3911.c`) → `spi_read_buf()` callback (`mcp_rx_cplt`) → ring buffer inside `mcp3911.c`.  
   `main.c` polls `mcp3911_read()` and, when it returns `1`, calls `process_mcp_data()` (`ecg_processor.c`).  
   `process_mcp_data()` feeds `r_detector_step()` (`r_detector.c`), maintains `ecg_params` buffers, and optionally toggles EMG FFT (`fft_opt.c`).  
   `data_packing.c` later reads `ecg_params`, `hrv_params`, `emg_params`, and `r_detector` state to assemble packets consumed by `radio_functions.c`.

3. **IMU path**  
   `main.c` triggers `bmi160_read()` as soon as ECG handling is done. The data callback stored inside `bmi160.c` updates the global `bmi` struct. `process_imu_data()` (`imu_processor.c`) then derives steps and feeds motion summaries used by `data_packing.c` and LED/EMG heuristics.

4. **Radio orchestration**  
   User button (if enabled) toggles `dev_config.radio_mode` (defined in `board_config.h`). `radio_set_mode()` (`radio_functions.c`) reconfigures the RF front end via `urf_radio` / `urf_ble_peripheral`. Inside the main loop, `radio_process_sending()` consults the selected mode and pulls the appropriate payload builder from `data_packing.c`.

5. **Config/state propagation**  
   `board_config.c` owns three global structs: `board_config` (hardware layout), `dev_state` (battery/button/LED overrides), and `dev_config` (persistent user settings). They are referenced from almost every module (LEDs, radio, ECG processing) and act as the central wiring harness.

Keep this section handy whenever you need to figure out “why does file X touch file Y?”—each line highlights the implicit dependencies that are easy to miss at first glance.

## File-by-File Guide (with connection hints)

### Entry point & scheduling

- **`main.c`**  
  - Owns the boot sequence (clock start, `time_start`, `device_config_init`, `board_power_on`) and LED startup animations.  
  - Wires SPI/ADC/IMU init in a fixed order so MCP DRDY cannot fire before SPI is ready.  
  - The main loop interleaves three responsibilities:  
    1. Drain MCP samples (`mcp3911_read()` → `process_mcp_data()`), which indirectly updates ECG/HRV/EMG globals.  
    2. Refresh IMU/step counts (`bmi160_read()`, `process_imu_data()`).  
    3. Periodically call `radio_process_sending()` while updating the watchdog and battery guard.  
  - The commented-out button handler shows how `process_btn_short()`/`process_btn_long()` switch `dev_config.radio_mode`/`dev_config.signal_measurement_mode`, then immediately call `radio_set_mode()` or `mcp_fft_mode()`—that inter-file link matters if you re-enable buttons.

### Board support & hardware control

- **`board_config.c` / `board_config.h`**  
  - Implements version detection, pin muxing, rail control, and SAADC-based battery reads.  
  - Exposes `device_config_*` helpers; the current implementation simply seeds defaults in RAM, but every other module already reads `dev_config`, so a future flash-backed implementation will propagate automatically.  
  - Provides the shared `board_config`, `dev_state`, and `dev_config` structs used by `main.c`, `radio_functions.c`, `data_packing.c`, LEDs, and power management routines.
- **`leds.c` / `leds.h`**  
  - Controls PWM0/TIMER4 to blink diagnostic patterns and beat flashes.  
  - `r_detector.c`, `ecg_processor.c`, and `main.c` all call `leds_pulse()`/`leds_set()` through the header—LED side effects are therefore triggered from several asynchronous contexts (main loop, EMG mode, R-peak confirmation).
- **`spim_functions.c` / `spim_functions.h`**  
  - Single shared SPI controller for both MCP3911 and BMI160.  
  - Each transfer records a callback, so beware of nested SPI calls inside interrupt context (e.g., `mcp_rx_cplt`): the code relies on `spi_busy` to serialize them.  
  - `mcp3911.c` and `bmi160.c` include `spim_functions.h` directly; no other file should touch SPI hardware.

### Sensors & acquisition

- **`mcp3911.c` / `mcp3911.h`**  
  - Sets up DRDY via `GPIOTE` (channel 0) and toggles the MCP clock output using `NRF_TIMER1` + `PPI`.  
  - `mcp_rx_cplt()` is the hidden glue between IRQ land and `process_mcp_data()`; it copies raw samples, runs the optional mains filter (`push_mcp_filter`), and flips `mcp_has_new_data`, which `main.c` polls.  
  - Exposes EMG FFT control (`mcp_fft_mode`, `mcp_fft_process`, `mcp_fft_get_spectr`), which `ecg_processor.c` calls when long button presses request EMG mode.  
  - Power-down helpers (`mcp3911_turnoff`, `board_analog_off`) are invoked from `board_power_off()` to guarantee the ADC stops toggling pins during deep sleep.
- **`bmi160.c` / `bmi160.h`**  
  - Wraps SPI register IO with configuration presets (`bmi160_normal_mode`, `bmi160_lp_mode`, `bmi160_acc_mode`).  
  - Provides `bmi160_read()` (non-blocking, callback-driven) and `bmi160_read_steps()`/`bmi160_read_temp()` helpers that `main.c` schedules after each ECG sample.  
  - Contains a mini state machine (`bmi160_reinit_start`/`bmi160_reinit_done`) triggered by `main.c` when IMU data stops changing, resetting the sensor without rebooting the MCU.  
  - Shares the global `sBMI160 bmi` struct consumed by `data_packing.c` and EMG heuristics.
- **`imu_processor.c` / `imu_processor.h`**  
  - Reads the `bmi` struct from `bmi160.c` to derive steps based on acceleration spikes.  
  - Updates `bmi.step_cnt`, which is then read by `data_packing.c` (for telemetry) and the BLE characteristics (for future use). This implicit write/read is easy to overlook when changing the step logic.

### Signal processing

- **`ecg_processor.c` / `ecg_processor.h`**  
  - Houses all buffers (`ecg_params.data_buffer`, `data_buffer_ble`) and parameter structs (`ecg_params`, `hrv_params`, `emg_params`). Every consumer—including `data_packing.c`, `radio_functions.c`, and the LED routines—reads these globals, so any change to their layout must be reflected everywhere.  
  - `process_mcp_data()` is the hub called from `main.c`. It fetches filtered samples from `mcp3911.c`, pushes them through `r_detector_step()`, tracks RR intervals (`push_RR`, `get_RR`), and handles EMG FFT output formatting.  
  - `set_emg_mode()` and `set_led_indication()` simply mutate flags in the parameter structs; button code in `main.c` relies on that side effect rather than talking to LEDs directly.
- **`r_detector.c` / `r_detector.h`**  
  - Implements an adaptive, polarity-agnostic slope detector. Once `r_detector_step()` confirms a beat, it calls `push_RR()` (declared in `ecg_processor.h`) and `leds_pulse_default()` (from `leds.h`).  
  - Maintains decimation state (`r_detector.dec_p`, `r_detector.v_dec`) consumed by `ecg_processor.c` when down-sampling into BLE buffers.  
  - Because it references `millis()` (`urf_timer`) and `leds`, ensure those modules are initialized before the first MCP sample arrives (which `main.c` already does).
- **`fft_opt.c` / `fft_opt.h`**  
  - Contains the optimized 64-point radix-8 butterfly used exclusively by EMG mode (`mcp_fft_process`). No other module should call it directly; look into `mcp3911.c` if you need to adjust FFT sizing.

### Data formatting & radios

- **`data_packing.c` / `data_packing.h`**  
  - Serves four consumers: 32-byte RF (`data_prepare_packet_r32`), 64-byte star protocol (`data_prepare_packet_r64`), BLE advertising payloads, and BLE connection packets (`data_prepare_ble_conn`). Each routine pulls from the same global state (`board_config.unit_id`, `dev_state.battery_mv`, `ecg_params`, `hrv_params`, `emg_params`, `bmi`).  
  - Compression helpers like `encode_16_8()` and delta encoding for BLE short packets live here; if you change the size of BLE notifications in `radio_functions.c`, update the packers to match.  
  - Maintains a handful of static counters (`packet_id`, `param_send_id`, `bin_send_id`) that keep radio payloads redundant enough to survive packet loss. These counters are reset only on power-up, so reusing this module elsewhere requires manual initialization.
- **`radio_functions.c` / `radio_functions.h`**  
  - Wraps all radio modes with a single API: `radio_set_mode()` (called from `main.c` and button handlers) rewires the Nordic radio, while `radio_process_sending()` (called inside the main loop) checks which transport is active and pulls buffers from `data_packing.c`.  
  - BLE specifics: `radio_fill_ble_services()` builds GAP/Heart Rate/Battery + a custom uECG service via `urf_ble_peripheral`. Characteristics share state with other modules—for example, `heart_rate_ch` reads from `ecg_params`, `battery_lvl_ch` reads from `dev_state`, and the custom ECG characteristic copies `data_get_ble_ecg_ch()`.  
  - Direct RF modes rely on `urf_radio` (`rf_init`, `rf_send`) or `urf_star_protocol` (`star_queue_send`). These functions are declared in `../urf_lib`, so look there if you need to extend channel maps or timing.

### Build & tooling

- **`Makefile`**  
  Knows about every source file in this directory plus the supporting `urf_lib` sources. It defines `SDK_ROOT := ../urf_lib/nrf_usdk52` and uses `uECG_nrf52.ld`, so any new module should be added to `SRC_FILES` here.
- **`uECG_nrf52.ld`**  
  Places the firmware at flash origin `0x4000` (to leave bootloader space) and 64 KB of RAM, then includes `nrf5x_common.ld`. Modify this file if you add logging sections or need a different memory split.
- **`rfupload.sh`**  
  Convenience uploader for the USB bootloader path (`node cmd_fw_uploader_mk2.js build/uECG5.bin`). Depends on the node project living at `~/robotics/uECG/nodejs_bootloader_usb/`.
- **`uECG.project`**  
  CodeLite project pointing to this repo; its custom build steps simply run `make` inside `uECG_v5/`.
- **`build/`**  
  Output directory produced by `make`/CodeLite (`.out`, `.hex`, `.bin`). Treat as generated—never commit.

### External dependencies (outside this folder)

- `../urf_lib/` – lightweight SDK covering timers (`urf_timer`), BLE (`urf_ble_peripheral`, `urf_ble_att_process`, `urf_ble_encryption`, `urf_ble_smp_process`), radio primitives (`urf_radio`, `urf_star_protocol`), and utilities reused throughout `main.c`/`radio_functions.c`.  
- `../build.sh` – runs `make clean && make` inside the Podman toolchain image and produces fresh binaries under `uECG_v5/build/`.  
- `../upload.sh` – flashes `build/uECG5.hex` via OpenOCD + ST-Link (requires the board in bootloader mode).

## Locating Specific Behavior Quickly

| Feature | Primary files | Hidden dependencies |
| --- | --- | --- |
| Switch BLE ↔ direct RF | `main.c` (`process_btn_short`, `radio_set_mode`) | `board_config.h` enums, `radio_functions.c` mode handling, LED feedback in `main.c` |
| EMG mode & FFT spectrum | `main.c` (`process_btn_long`), `ecg_processor.c` (EMG branch), `mcp3911.c` (FFT buffers), `fft_opt.c` | `data_packing.c` EMG packet builders, LED color mapping in `ecg_processor.c` |
| Beat detection / HRV | `r_detector.c`, `ecg_processor.c` | `leds.c` (beat flashes), `data_packing.c` (RR/HRV exports), BLE heart-rate characteristic in `radio_functions.c` |
| IMU step counter | `bmi160.c`, `imu_processor.c` | Shared `bmi` struct consumed by `data_packing.c`, watchdog logic in `main.c` (reinit path) |
| Battery safety shutdown | `main.c` (loop), `board_config.c` (`board_read_battery`) | LED warning pattern (`leds_pulse`), `board_power_off` (turns off analog + clocks) |

Use this table when you need to trace a behavior that spans multiple files—the “hidden dependencies” column lists the less obvious modules you must check to understand the full picture.

---

Whenever you add firmware features, ask yourself which of the global structs (`board_config`, `dev_state`, `dev_config`, `ecg_params`, `hrv_params`, `emg_params`, `bmi`) you are touching; those globals form the backbone that keeps all files in this folder connected. This README is meant to save you from spelunking every time. Feel free to extend it as new modules appear.
