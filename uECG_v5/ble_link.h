#ifndef BLE_LINK_H
#define BLE_LINK_H

#include <stdint.h>

//The sensor's Bluetooth link on Nordic's SoftDevice S132
//(workspace docs/adr/0011-nordic-softdevice-and-secure-dfu.md).

//Enables the SoftDevice and its BLE stack, sets the device name and starts
//advertising the name and the Heart Rate service (0x180D), as the firmware
//on urf_lib did. Returns 0 or the SoftDevice's error code.
uint32_t ble_link_init(const char *name);

#endif
