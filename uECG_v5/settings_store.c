#include "settings_store.h"
#include "device_settings.h"
#include "bmi160.h"
#include "mcp3911.h"
#include "spim_functions.h"
#include "urf_timer.h"
#include "nrf.h"
#include "urf_ble_peripheral.h"
#include "ecg_stream.h"

//The last flash page (nRF52832: 512 KB, 4 KB pages). The linker script
//ends the application before it, and the bootloader erases only the pages
//an uploaded image needs, below 0x40000 (uECG_bootloader main.c).
#define SETTINGS_PAGE_ADDR	0x7F000u
#define STATUS_PERIOD_MS	2000

static sDeviceSettings settings;
static uint16_t applied;			//features as last applied to the hardware
static uint8_t unlock_active = 0;
static uint32_t unlock_until = 0;
static uint8_t status_pending = 1;
static uint32_t last_status_ms = 0;

static uint8_t rx_buf[24];
static int rx_len = 0;
static volatile uint8_t rx_pending = 0;

static void flash_wait(void)
{
	while(NRF_NVMC->READY == NVMC_READY_READY_Busy) {}
}

//Erasing stalls the CPU for about 85 ms: the ECG loses that stretch, and
//the BLE link may miss a connection event (the supervision timeout is 2 s).
//Only an explicit save from the app does it.
static int flash_save(uint16_t features)
{
	uint8_t rec[DS_RECORD_SIZE];
	ds_encode_record(features, rec);

	NRF_NVMC->CONFIG = NVMC_CONFIG_WEN_Een << NVMC_CONFIG_WEN_Pos;
	flash_wait();
	NRF_NVMC->ERASEPAGE = SETTINGS_PAGE_ADDR;
	flash_wait();
	NRF_NVMC->CONFIG = NVMC_CONFIG_WEN_Wen << NVMC_CONFIG_WEN_Pos;
	flash_wait();
	volatile uint32_t *dst = (volatile uint32_t *)SETTINGS_PAGE_ADDR;
	for(int w = 0; w < DS_RECORD_SIZE / 4; w++)
	{
		dst[w] = (uint32_t)rec[w*4] | ((uint32_t)rec[w*4+1] << 8) | ((uint32_t)rec[w*4+2] << 16) | ((uint32_t)rec[w*4+3] << 24);
		flash_wait();
	}
	NRF_NVMC->CONFIG = NVMC_CONFIG_WEN_Ren << NVMC_CONFIG_WEN_Pos;
	flash_wait();

	uint16_t check = 0;
	return ds_decode_record((const uint8_t *)SETTINGS_PAGE_ADDR, &check) && check == features;
}

//SPI writes to the IMU and the ADC share the bus with the ADC's sample
//reads, which the data-ready interrupt starts on its own. Holding that
//interrupt off until the writes are done keeps them apart; a sample that
//becomes ready meanwhile is read as soon as it is enabled again.
static void apply(void)
{
	NVIC_DisableIRQ(GPIOTE_IRQn);
	while(spi_is_busy()) {}
	bmi160_set_gyro(settings_feature(DS_PARAM_GYRO));
	mcp3911_set_skin(settings_feature(DS_PARAM_SKIN));
	while(spi_is_busy()) {}
	NVIC_EnableIRQ(GPIOTE_IRQn);
	applied = settings.active;
}

void settings_store_init(void)
{
	uint16_t saved = DS_FEATURES_DEFAULT;
	uint16_t stored;
	if(ds_decode_record((const uint8_t *)SETTINGS_PAGE_ADDR, &stored)) saved = stored;
	ds_init(&settings, saved);
	apply();
}

int settings_feature(uint8_t param)
{
	return (settings.active & DS_FEATURE(param)) != 0;
}

void settings_store_unlock(uint32_t ms)
{
	unlock_active = 1;
	unlock_until = ms + DS_UNLOCK_MS;
	status_pending = 1;
}

static uint32_t unlock_left_ms(uint32_t ms)
{
	if(!unlock_active) return 0;
	int32_t left = (int32_t)(unlock_until - ms);
	if(left <= 0)
	{
		unlock_active = 0;
		status_pending = 1;
		return 0;
	}
	return left;
}

void settings_store_received(const volatile uint8_t *buf, int len)
{
	//a resend request goes straight to the stream: no status, not queued
	//behind a settings command
	uint8_t cmd[3 + 2 * DS_RESEND_MAX];
	int n = len < (int)sizeof(cmd) ? len : (int)sizeof(cmd);
	for(int x = 0; x < n; x++) cmd[x] = buf[x];
	uint16_t ids[DS_RESEND_MAX];
	int count = ds_resend_ids(cmd, n, ids);
	if(count > 0)
	{
		for(int i = 0; i < count; i++) ecg_stream_request(ids[i]);
		return;
	}
	if(rx_pending) return; //one command at a time; the app waits for the status
	if(len > (int)sizeof(rx_buf)) len = sizeof(rx_buf);
	if(len < 0) len = 0;
	for(int x = 0; x < len; x++) rx_buf[x] = buf[x];
	rx_len = len;
	rx_pending = 1;
}

void settings_store_tick(uint32_t ms)
{
	if(rx_pending)
	{
		eDsAction action = ds_command(&settings, rx_buf, rx_len, unlock_left_ms(ms) > 0);
		rx_pending = 0;
		if(action == DS_ACTION_SAVE)
			ds_saved(&settings, flash_save(settings.active));
		status_pending = 1;
	}
	if(settings.active != applied) apply();
	unlock_left_ms(ms); //reports the end of the window
	if(ms - last_status_ms >= STATUS_PERIOD_MS)
	{
		last_status_ms = ms;
		status_pending = 1;
	}
}

int settings_store_status_pending(void)
{
	return status_pending;
}

void settings_store_fill_status(uint8_t *buf)
{
	uint32_t left = unlock_left_ms(millis());
	uint32_t seconds = (left + 999) / 1000;
	ds_fill_status(&settings, buf, seconds > 255 ? 255 : seconds, FW_BUILD_ID);
	int interval = ble_get_conn_interval();
	int mtu = ble_get_current_MTU();
	buf[16] = (int8_t)ble_get_last_rssi();
	buf[17] = interval > 255 ? 255 : interval;
	buf[18] = mtu > 255 ? 255 : mtu;
	buf[19] = ble_get_max_tx_octets();
}

void settings_store_packet_sent(const uint8_t *packet)
{
	if(packet[0] == 8) status_pending = 0;
}
