# uECG v5 Firmware Map

Bare-metal firmware for the nRF52832-based uECG v5 lives here. The code turns the MCP3911 analog front end and BMI160 IMU into ECG/EMG plus motion streams, sends them over BLE through Nordic's SoftDevice S132 (nRF5 SDK 17.1.0 in `../nrf5_sdk/`, workspace `docs/adr/0011-nordic-softdevice-and-secure-dfu.md`). The direct radio modes and the `urf_lib` SDK of the upstream firmware are gone.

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
   BLE only. `ble_link.c` owns the SoftDevice: advertising, the connection, the GATT services and the Buttonless DFU service. Inside the main loop, `radio_process_sending()` (`radio_functions.c`) sends the 488 Hz ECG stream (`ecg_stream.c`) and the side packets from `data_packing.c` through `ble_link`.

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
  - The button is handled in `ui.c` (power on and off, status blink, settings window); `../docs/bedienung.md` describes it.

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
  - Because it references `millis()` (`time_base.c`) and `leds`, ensure those modules are initialized before the first MCP sample arrives (which `main.c` already does).
- **`fft_opt.c` / `fft_opt.h`**  
  - Contains the optimized 64-point radix-8 butterfly used exclusively by EMG mode (`mcp_fft_process`). No other module should call it directly; look into `mcp3911.c` if you need to adjust FFT sizing.

### Data formatting & radios

- **`data_packing.c` / `data_packing.h`**  
  - Builds the side packets that go beside the ECG stream (`data_prepare_ble_side()`: settings, IMU and RR, beats, HRV, link diagnostics) and the BLE connection packets (`data_prepare_ble_conn()`); the packet types are documented in the enum at the top.
- **`radio_functions.c` / `radio_functions.h`**  
  - `radio_fill_ble_services()` (called from `main.c`) starts `ble_link`; if the SoftDevice refuses to start, the firmware reboots into the update mode, so the app can always reach the sensor. `radio_process_sending()` (main loop) paces the stream and the side packets and handles commands from the app.
- **`ble_link.c` / `ble_link.h`**  
  - The only module that talks to the SoftDevice. Keeps the service and characteristic UUIDs and their order from the upstream firmware, so the app sees no change.

### Build & tooling

- **`Makefile`**  
  Based on the nRF5 SDK's `Makefile.common`; lists every source file in this directory and the SDK modules it needs, and links with `uECG_sd.ld`. Add any new module to `SRC_FILES` here.
- **`uECG_sd.ld`**  
  Places the firmware after the SoftDevice (flash `0x26000`, RAM `0x20004800`) and below its settings page at `0x77000`. The full flash map is in `../docs/hardware-v4.52.md` §1.
- **`uECG.project`**  
  CodeLite project pointing to this repo; its custom build steps simply run `make` inside `uECG_v5/`.
- **`build/`**  
  Output directory produced by `make`/CodeLite (`.out`, `.hex`, `.bin`). Treat as generated—never commit.

### External dependencies (outside this folder)

- `../nrf5_sdk/` – Nordic's nRF5 SDK with the SoftDevice, fetched by `../scripts/fetch-nrf5-sdk.sh` and never edited.  
- `../bootloader/` – the Secure DFU bootloader; firmware reaches a sensor only as a signed package through it (`../AGENTS.md`).  
- `../build.sh` – runs `make clean && make` inside the Podman toolchain image and produces fresh binaries under `uECG_v5/build/`.  
- `../scripts/flash-nordic-stack.sh` – moves a sensor onto the SoftDevice and the bootloader once, by ST-Link.

## Locating Specific Behavior Quickly

| Feature | Primary files | Hidden dependencies |
| --- | --- | --- |
| EMG mode & FFT spectrum | `main.c` (`process_btn_long`), `ecg_processor.c` (EMG branch), `mcp3911.c` (FFT buffers), `fft_opt.c` | `data_packing.c` EMG packet builders, LED color mapping in `ecg_processor.c` |
| Beat detection / HRV | `r_detector.c`, `ecg_processor.c` | `leds.c` (beat flashes), `data_packing.c` (RR/HRV exports), BLE heart-rate characteristic in `radio_functions.c` |
| IMU step counter | `bmi160.c`, `imu_processor.c` | Shared `bmi` struct consumed by `data_packing.c`, watchdog logic in `main.c` (reinit path) |
| Battery safety shutdown | `main.c` (loop), `board_config.c` (`board_read_battery`) | LED warning pattern (`leds_pulse`), `board_power_off` (turns off analog + clocks) |

Use this table when you need to trace a behavior that spans multiple files—the “hidden dependencies” column lists the less obvious modules you must check to understand the full picture.

---

Whenever you add firmware features, ask yourself which of the global structs (`board_config`, `dev_state`, `dev_config`, `ecg_params`, `hrv_params`, `emg_params`, `bmi`) you are touching; those globals form the backbone that keeps all files in this folder connected. This README is meant to save you from spelunking every time. Feel free to extend it as new modules appear.
