#include <stdint.h>
#include "nrf.h"

#include "radio_functions.h"

#include "time_base.h"
#include "ble_link.h"
#include "nrf_sdh.h"
#include "nrf_soc.h"
#include "nrf_bootloader_info.h"
#include "settings_store.h"
#include "ecg_long.h"
#include "ecg_stream.h"
#include "device_settings.h"

#include "board_config.h"
#include "data_packing.h"
#include "ecg_processor.h"

//BLE only: the direct radio modes of the firmware on urf_lib are gone
//(workspace docs/adr/0011-nordic-softdevice-and-secure-dfu.md). ui.c reads
//whether a phone is connected from here.
int cur_radio_mode = radio_mode_ble_adv;

static uint32_t radio_last_send_time = 0;
static uint32_t ble_ecg_ch_time = 0;
static uint32_t ble_hrv_ch_time = 0;

static int stream_subscribed = 0; //the 488 Hz stream was being sent at the last check
static int side_slot = 0; //10 ms slots since the last IMU/beats/HRV packet in stream mode
//a packet the SoftDevice's queue had no room for, offered again first
static uint8_t long_pending[ECG_LONG_SIZE];
static int long_pending_valid = 0;
static uint8_t short_pending[20];
static int short_pending_valid = 0;

void radio_fill_ble_services()
{
	char name[] = "uECG v4.0";
	name[8] = (char)('0' + board_config.version % 10);
	uint32_t err = ble_link_init(name);
	if(err)
	{
		//Without radio the app can neither reach the sensor nor update it, and
		//the bootloader starts this firmware as long as it is valid: hand over
		//to the bootloader's update mode, which the app finds ("uECG update")
		if(nrf_sdh_is_enabled())
			sd_power_gpregret_set(0, BOOTLOADER_DFU_START);
		else
			NRF_POWER->GPREGRET = BOOTLOADER_DFU_START;
		NVIC_SystemReset();
	}
}

//the 20-byte packet: a settings status is done once it is queued, since the
//SoftDevice delivers what it queued unless the link drops
static void send_short(void)
{
	if(!short_pending_valid) return;
	if(ble_link_notify(BLE_CH_SHORT, short_pending, sizeof(short_pending)) || !ble_link_subscribed(BLE_CH_SHORT))
	{
		settings_store_packet_sent(short_pending);
		short_pending_valid = 0;
	}
}

static void stage_short(const uint8_t *packet, int len)
{
	for(int x = 0; x < (int)sizeof(short_pending); x++)
		short_pending[x] = x < len ? packet[x] : 0;
	short_pending_valid = 1;
	ble_link_set_value(BLE_CH_SHORT, short_pending, sizeof(short_pending));
}

//the 488 Hz stream: as many packets as the queue takes, each once
//(workspace docs/adr/0008-ecg-488hz-gapless.md)
static void send_stream(void)
{
	while(1)
	{
		if(!long_pending_valid)
		{
			if(!ecg_stream_next(long_pending)) return;
			long_pending_valid = 1;
		}
		if(!ble_link_notify(BLE_CH_LONG, long_pending, ECG_LONG_SIZE)) return;
		long_pending_valid = 0;
	}
}

static void update_heart_rate_and_status(void)
{
	uint8_t hr[12];
	int len = 0;
	hr[len++] = 0b10000; //flags: 8-bit BPM, RR intervals present, contact detection not supported
	hr[len++] = ecg_params.BPM_normal;
	int rr_fill = ecg_params.unsent_RR_cnt;
	if(rr_fill > 5) rr_fill = 5; //max number of RR intervals to send
	for(int r = 0; r < rr_fill; r++)
	{
		uint16_t RR = get_RR(rr_fill - r); //older first
		hr[len++] = RR; //lso first
		hr[len++] = RR>>8;
	}
	if(ble_link_notify(BLE_CH_HEART_RATE, hr, len))
		ecg_params.unsent_RR_cnt = 0;

	int batt_mv = dev_state.battery_mv;
	int batt_perc;
	if(batt_mv > 4000)
		batt_perc = 95 + (batt_mv - 4000) / 30;
	else if(batt_mv > 3500)
		batt_perc = 10 + (batt_mv - 3500) / 5.9;
	else batt_perc = (batt_mv - 3200) / 30;
	if(batt_perc < 0) batt_perc = 0;
	if(batt_perc > 100) batt_perc = 100;
	ble_link_set_battery(batt_perc);

	//a read of the settings characteristic returns the status (packet type 8 layout)
	uint8_t status[20] = {0};
	settings_store_fill_status(status);
	ble_link_set_settings_status(status, DS_STATUS_SIZE);
}

void radio_process_sending()
{
	uint32_t ms = millis();
	cur_radio_mode = ble_link_connected() ? radio_mode_ble_conn : radio_mode_ble_adv;

	uint8_t cmd[20];
	int cmd_len = ble_link_take_settings_write(cmd, sizeof(cmd));
	if(cmd_len > 0) settings_store_received(cmd, cmd_len);

	if(!ble_link_connected())
	{
		stream_subscribed = 0;
		return;
	}
	send_short();
	if(stream_subscribed) send_stream();

	if(ms - radio_last_send_time < 5) return;
	int pack_size = data_prepare_ble_conn();
	radio_last_send_time = ms;

	if(ms - ble_hrv_ch_time > 713)
	{
		ble_hrv_ch_time = ms;
		update_heart_rate_and_status();
	}
	if(ms - ble_ecg_ch_time > 10)
	{
		ble_ecg_ch_time = ms;
		//The ECG goes as the 488 Hz stream, each packet once, when the app
		//subscribed to the long characteristic and the link carries packets
		//that long (workspace docs/adr/0008-ecg-488hz-gapless.md); otherwise
		//as packet type 1 at 122 Hz, the newest samples overlapping.
		int gapless = ble_link_subscribed(BLE_CH_LONG)
			&& ble_link_max_tx_octets() >= ECG_LONG_SIZE + 7 //L2CAP 4 + ATT 3
			&& ble_link_mtu() >= ECG_LONG_SIZE + 3;
		if(gapless && !stream_subscribed)
		{
			//a new subscription: the packet in flight when the last connection
			//dropped may be lost, so send the last two again (the app drops repeats)
			long_pending_valid = 0;
			ecg_stream_rewind(2);
		}
		stream_subscribed = gapless;
		if(gapless)
		{
			send_stream();
			//IMU, beats, HRV and settings: one packet per 200 ms (data_prepare_ble_side)
			if(++side_slot >= 20 || settings_store_status_pending())
			{
				side_slot = 0;
				data_prepare_ble_side();
				stage_short(data_get_ble_ecg_ch(), pack_size);
			}
		}
		else stage_short(data_get_ble_ecg_ch(), pack_size);
		send_short();
	}
}
