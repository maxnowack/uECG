//Runtime settings written by the app over BLE (workspace docs/adr/0004).
//Plain C without hardware access, so the command parser and the flash
//record codec build and run on the host (tests/test_device_settings.c).
//
//Command, written to the settings characteristic 4AC2927D-...-9000:
//  byte 0  protocol version (DS_PROTOCOL_VERSION)
//  byte 1  command (DS_CMD_*)
//  byte 2  sequence number, echoed in the status packet
//  byte 3  parameter id (DS_SET only)
//  byte 4  value, high byte (DS_SET only)
//  byte 5  value, low byte (DS_SET only)
//DS_CMD_RESEND instead carries from byte 3 up to DS_RESEND_MAX packet ids
//(16 bit each): the ids of 488 Hz stream packets (type 9) the app missed.
//It changes nothing, works outside the button window and sends no status
//(workspace docs/adr/0010).
//Multi-byte values are big-endian, as in the other packet types.
//
//Status, packet type 8 on the ECG characteristic: see ds_fill_status().
//
//Parameter ids are only ever added; an id never changes its meaning.
//Every parameter so far is a feature switch: id n is bit n-1 of the
//feature mask, value 0 (off) or 1 (on).
#ifndef DEVICE_SETTINGS_H
#define DEVICE_SETTINGS_H

#include <stdint.h>

#define DS_PROTOCOL_VERSION	1

#define DS_CMD_GET			1 //no change, report the status
#define DS_CMD_SET			2 //set one parameter in RAM, effective at once
#define DS_CMD_SAVE			3 //write the active settings to flash
#define DS_CMD_RESET		4 //back to the defaults, in RAM
#define DS_CMD_RESEND		5 //send these stream packets again (ids from byte 3)
#define DS_RESEND_MAX		8

#define DS_PARAM_GYRO		1 //gyroscope (LSM6DS3TR-C); off sends 0 rates
#define DS_PARAM_SKIN		2 //MCP3911 channel 1, the "skin" value; off sends 0
#define DS_PARAM_ALIVE_LED	3 //the "I'm on" flash every 4 s; the low-battery flash stays
#define DS_PARAM_CPU_SLEEP	4 //CPU sleeps between interrupts (main.c); off by default until tested

#define DS_FEATURE(param)	(1u << ((param) - 1))
#define DS_FEATURES_SUPPORTED	(DS_FEATURE(DS_PARAM_GYRO) | DS_FEATURE(DS_PARAM_SKIN) | DS_FEATURE(DS_PARAM_ALIVE_LED) \
								| DS_FEATURE(DS_PARAM_CPU_SLEEP))
//gyroscope and skin channel off: nothing analyzes them (plans/DEVICE_POWER_AND_CONTROL.md)
#define DS_FEATURES_DEFAULT		(DS_FEATURE(DS_PARAM_ALIVE_LED))

#define DS_OK				0
#define DS_ERR_VERSION		1 //protocol version not supported
#define DS_ERR_COMMAND		2 //unknown command
#define DS_ERR_PARAM		3 //unknown parameter id
#define DS_ERR_VALUE		4 //value out of range
#define DS_ERR_LENGTH		5 //command too short
#define DS_ERR_LOCKED		6 //no short button press within DS_UNLOCK_MS
#define DS_ERR_FLASH		7 //saving failed

//writes are accepted for this long after a short button press (workspace docs/adr/0004)
#define DS_UNLOCK_MS		120000u

#define DS_RECORD_SIZE		12
#define DS_STATUS_SIZE		20

typedef struct
{
	uint16_t active;		//features in effect
	uint16_t saved;			//features in flash (the defaults if the page is empty or invalid)
	uint8_t last_seq;
	uint8_t last_cmd;
	uint8_t last_result;
} sDeviceSettings;

typedef enum
{
	DS_ACTION_NONE,		//nothing to do but report
	DS_ACTION_APPLY,	//active changed: apply it to the hardware
	DS_ACTION_SAVE,		//write active to flash, then call ds_saved()
} eDsAction;

void ds_init(sDeviceSettings *s, uint16_t saved);

//Parses one command. unlocked: a short button press lies less than
//DS_UNLOCK_MS back. Records seq, command and result in s.
eDsAction ds_command(sDeviceSettings *s, const uint8_t *buf, int len, int unlocked);

//For a DS_CMD_RESEND command: writes its packet ids (at most DS_RESEND_MAX)
//to ids and returns how many; 0 for any other command.
int ds_resend_ids(const uint8_t *buf, int len, uint16_t *ids);

//Result of a DS_ACTION_SAVE; ok 0 records DS_ERR_FLASH.
void ds_saved(sDeviceSettings *s, int ok);

//Flash record: magic, format, features, CRC-32 over the first 8 bytes.
void ds_encode_record(uint16_t features, uint8_t *out);
//Returns 1 and the features for a valid record, 0 otherwise.
int ds_decode_record(const uint8_t *in, uint16_t *features);

//Status packet, DS_STATUS_SIZE bytes from buf[0] (the packet type):
//  0 type 8, 1 protocol version, 2-3 active, 4-5 supported, 6-7 saved
//  (feature masks, big-endian), 8 seconds left to write (0 = locked),
//  9 last seq, 10 last command, 11 last result,
//  12-15 firmware build id (big-endian; the first 8 hex digits of the uECG
//  commit it was built from, 0 = not built from a clean commit);
//  16-19 link values, filled by settings_store_fill_status(): the RSSI of
//  the phone (signed dBm), connection interval (1.25 ms units, 255 = longer),
//  ATT MTU and LL data length (255 = more)
void ds_fill_status(const sDeviceSettings *s, uint8_t *buf, uint8_t unlock_seconds, uint32_t build_id);

#endif
