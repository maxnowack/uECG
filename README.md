## uECG device main firmware
This firmware version supports BLE connection to uECG app with full functionality (ECG data with RR, HRV, GSR and accel/gyro, steps data) - and also can work as a generic pulse tracking device (in generic mode, only BPM and RR intervals are available - but it can work with popular fitness apps).

In this fork the firmware runs on Nordic's SoftDevice S132 7.2.0 with the nRF5 SDK 17.1.0 (fetched by `scripts/fetch-nrf5-sdk.sh`), and updates go through Nordic's Secure DFU bootloader in `bootloader/`; the upstream micro-SDK `urf_lib` and the upstream bootloader are no longer used. Build and flashing: `AGENTS.md`.

### Links to other parts of the project:
* Bootloader: https://github.com/ultimaterobotics/uECG_bootloader
* USB base receiver: https://github.com/ultimaterobotics/udevices_base
* PCB design: https://github.com/ultimaterobotics/uECG_pcb
* NodeJS app for receiving data on PC: https://github.com/ultimaterobotics/uECG_nodejs
* Android app: https://github.com/ultimaterobotics/uECG_android 
* previous version of this repository now is located here: https://github.com/ultimaterobotics/uECG_v4_3_all
