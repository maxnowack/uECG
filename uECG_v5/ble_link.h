#ifndef BLE_LINK_H
#define BLE_LINK_H

#include <stdint.h>

//The sensor's Bluetooth link on Nordic's SoftDevice S132
//(workspace docs/adr/0011-nordic-softdevice-and-secure-dfu.md). The GATT
//layout is the one the firmware had on urf_lib, so the app sees no change:
//Heart Rate (0x180D, measurement 0x2A37 notify), Battery (0x180F, level
//0x2A19 read) and the uECG service 93375900-F229-8B49-B397-44B5899B8600 with
//  FC7A850D-C1A5-F61F-0DA7-9995621FBD00  20-byte packets, read + notify
//  4AC2927D-0469-BD24-286C-ECFBA5CA9000  settings: write a command, read the status
//  FC7A850D-C1A5-F61F-0DA7-9995621FBD01  the 488 Hz stream (ecg_long.h), read + notify

typedef enum
{
	BLE_CH_SHORT = 0,	//FC7A850D-...BD00
	BLE_CH_LONG,		//FC7A850D-...BD01
	BLE_CH_HEART_RATE,	//0x2A37
	BLE_CH_COUNT
} eBleNotifyCh;

//Counters since start for packet type 10, format 3 (data_packing.c).
typedef struct
{
	uint32_t queued;		//notifications the SoftDevice accepted
	uint32_t completed;		//notifications the phone's link layer acknowledged
	uint32_t queue_full;	//notifications refused because the queue was full
	uint32_t disconnects;
	uint8_t last_disconnect_reason; //HCI status code of the last disconnect
} ble_link_stats_t;

//Enables the SoftDevice and its BLE stack, builds the GATT table, sets the
//name and starts advertising the name and the Heart Rate service. Returns 0
//or the SoftDevice's error code.
uint32_t ble_link_init(const char *name);

int ble_link_connected(void);
//whether the phone subscribed to notifications on this characteristic
int ble_link_subscribed(eBleNotifyCh ch);
//queues a notification; 0 when the SoftDevice's queue is full or nobody
//subscribed (the caller keeps the packet and offers it again)
int ble_link_notify(eBleNotifyCh ch, const uint8_t *data, uint16_t len);
//the value a read of the characteristic returns
void ble_link_set_value(eBleNotifyCh ch, const uint8_t *data, uint16_t len);
void ble_link_set_settings_status(const uint8_t *data, uint16_t len);
void ble_link_set_battery(uint8_t percent);

//the last command written to the settings characteristic, once: its length,
//or 0 when none is waiting
int ble_link_take_settings_write(uint8_t *buf, int max);

//values for the settings status (settings_store.c)
int ble_link_mtu(void);			//ATT MTU, 23 until the phone exchanged it
int ble_link_max_tx_octets(void);	//link-layer payload, 27 until data length update
int ble_link_conn_interval_units(void); //1.25 ms units
int ble_link_rssi(void);			//dBm, 0 without a connection
const ble_link_stats_t *ble_link_stats(void);

//flash on the SoftDevice: the result of the last sd_flash_* call arrives
//here (settings_store.c)
void settings_store_flash_done(int success);

#endif
