#!/bin/sh
# Moves a uECG onto Nordic's stack by cable (ST-Link V2, OpenOCD), once per
# sensor (workspace plans/done/NORDIC_BLE_STACK.md, phase 4):
#   1. saves the whole flash and the UICR to flash_backup/ (gitignored),
#   2. erases the chip,
#   3. writes SoftDevice S132 7.2.0 and the Secure DFU bootloader.
# The bootloader then finds no application and waits in update mode (red
# LED); the app installs the firmware from its sensor list.
#
# Undo: docs/hardware-v4.52.md
# §"Sicherung und Wiederherstellung" with the files this run saved.
set -eu

root=$(cd "$(dirname "$0")/.." && pwd)
cd "$root"
sd=nrf5_sdk/components/softdevice/s132/hex/s132_nrf52_7.2.0_softdevice.hex
bl=bootloader/_build/nrf52832_xxaa_s132.hex
stamp=$(date +%Y-%m-%d_%H%M%S)
openocd="openocd -f interface/stlink.cfg -f target/nrf52.cfg"

[ -f "$sd" ] || { echo "missing $sd: run scripts/fetch-nrf5-sdk.sh" >&2; exit 1; }
if [ -n "$(git status --porcelain --untracked-files=no -- bootloader)" ]; then
	echo "bootloader/ has uncommitted changes: commit them first" >&2
	exit 1
fi
podman machine start >/dev/null 2>&1 || true
podman run --rm -v "$root":/data arm-none-eabi-gcc sh -c "cd bootloader && rm -rf _build && make >/dev/null"
[ -f "$bl" ] || { echo "bootloader build failed" >&2; exit 1; }

mkdir -p flash_backup
echo "1/3 saving flash and UICR"
$openocd -c init -c "reset halt" \
	-c "dump_image flash_backup/uecg_flash_backup_$stamp.bin 0x0 0x80000" \
	-c "dump_image flash_backup/uecg_uicr_backup_$stamp.bin 0x10001000 0x400" \
	-c exit
size=$(wc -c < "flash_backup/uecg_flash_backup_$stamp.bin" | tr -d ' ')
[ "$size" -eq 524288 ] || { echo "backup is $size bytes, expected 524288: stopping before the erase" >&2; exit 1; }

echo "2/3 erasing the chip"
echo "3/3 writing SoftDevice and bootloader"
$openocd -c init -c "reset halt" -c "nrf5 mass_erase" \
	-c "program $sd verify" -c "program $bl verify" \
	-c "reset run" -c exit
echo "done: the red LED shows update mode; install the firmware from the app's sensor list"
echo "backup: flash_backup/uecg_flash_backup_$stamp.bin, flash_backup/uecg_uicr_backup_$stamp.bin"
