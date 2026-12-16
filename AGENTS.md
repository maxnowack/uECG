# Repository Guidelines

## Project Structure & Module Organization
Main firmware sources live in `uECG_v5/`, with each hardware unit split into paired `.c/.h` files such as `ecg_processor.c` and `radio_functions.c`. Generated outputs land in `uECG_v5/build/`; leave this directory out of commits. The firmware runs on Nordic's SoftDevice S132 with the nRF5 SDK 17.1.0, both used unchanged; `bootloader/` holds the Secure DFU bootloader built from the SDK's example (workspace `docs/adr/0011-nordic-softdevice-and-secure-dfu.md`; `urf_lib`, which ADR 0005 had vendored, is gone). Container assets that reproduce the toolchain are under `docker/`; `build.sh` sits at the repository root, the other helpers in `scripts/`.

## Build, Test, and Development Commands
- `./build.sh` — starts the Podman toolchain image, runs `make clean && make` in `uECG_v5/`, and emits fresh HEX/BIN files into `uECG_v5/build/`.
- `./scripts/fetch-nrf5-sdk.sh` — fetches the pinned nRF5 SDK 17.1.0 with SoftDevice S132 7.2.0 into `nrf5_sdk/` (gitignored, checked by SHA-256, never edited); the build needs it.
- `cd uECG_v5 && make` (in the Podman image) — builds the application on SoftDevice S132 into `uECG_v5/build/uECG5_sd.*` (workspace `docs/adr/0011-nordic-softdevice-and-secure-dfu.md`, layout in `uECG_sd.ld`). It needs the SoftDevice and the Secure DFU bootloader on the chip, which `scripts/flash-nordic-stack.sh` writes once per sensor by ST-Link (`docs/hardware-v4.52.md` §"Umstieg auf Nordics Stack").
- `cd bootloader && make` (in the Podman image) — builds the Secure DFU bootloader; `bootloader/dfu_public_key.c` holds the public half of the signing key.
- Firmware reaches a sensor only as a signed DFU package from the app: `../sicksinus/scripts/bundle-uecg-firmware.sh` builds it with `scripts/make-dfu-package.py`, signing with the key in the build Mac's keychain. Flashing the application alone by cable does not work: the bootloader keeps a CRC of the application in its settings page and refuses one it did not take itself.
- `cd uECG_v5 && make test` — builds and runs the host tests (`uECG_v5/tests/`) with the host C compiler: the settings command parser and its flash record.
Always confirm that `arm-none-eabi-gcc` matches the version expected by the SDK.

## Coding Style & Naming Conventions
Source files follow GNU C17 with tab indentation and brace placement on the following line (`void foo()\n{`). Use `lower_snake_case` for functions/variables (`fast_clock_start`), capitalized constants for macros, and keep module-scope globals in the matching `.c` file unless shared via headers. Maintain existing header include ordering: project headers first, then SDK includes. When touching protocol or BLE definitions, document new values inline to aid reverse-engineering on the mobile side.

## Testing Guidelines
Code without hardware access (such as `device_settings.c`) has host tests in `uECG_v5/tests/`, run by `make test`; everything else relies on device-level validation. After building, flash the firmware and verify ECG streaming, BLE connection, and accelerometer data using the companion app or `uECG_nodejs`. When altering filters or timing, capture at least one five-minute recording and compare HRV stability against a known-good build. Prefer logging temporary diagnostics via LED patterns or radio debug packets instead of `printf`, which impacts timing.

## Commit & Pull Request Guidelines
Recent history favors concise, imperative summaries (e.g., `chore: ignore urf_lib`). Use the same style for new commits, grouping related firmware changes together. For pull requests, describe the hardware setup used for validation, link any relevant issues, and attach screenshots or logs from the companion app when behavior changes. Highlight protocol or timing adjustments so reviewers can sync updates across upstream apps and bootloaders.
