#include "settings_store.h"
#include "device_settings.h"
#include "bmi160.h"
#include "mcp3911.h"
#include "spim_functions.h"
#include "urf_timer.h"
#include "nrf.h"
#include "ble_link.h"
#include "nrf_soc.h"
#include "ecg_stream.h"

//The page below the Secure DFU bootloader (uECG_sd.ld): the application
//ends before it, and the bootloader keeps it as application data through
//an update (workspace docs/adr/0011-nordic-softdevice-and-secure-dfu.md).
#define SETTINGS_PAGE_ADDR	0x77000u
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

//Saving goes through the SoftDevice, which fits the erase and the write
//between its radio events and reports each with a SoC event
//(settings_store_flash_done). Erasing still stalls the CPU for about
//85 ms, so the ECG loses that stretch; only an explicit save from the app
//does it.
typedef enum { FLASH_IDLE, FLASH_ERASE, FLASH_ERASING, FLASH_WRITING } eFlashStep;
static eFlashStep flash_step = FLASH_IDLE;
static uint16_t flash_features;
static uint32_t flash_words[DS_RECORD_SIZE / 4];
static volatile uint8_t flash_event = 0;
static volatile uint8_t flash_ok = 0;

void settings_store_flash_done(int success)
{
	flash_ok = success;
	flash_event = 1;
}

static void flash_save_start(uint16_t features)
{
	uint8_t rec[DS_RECORD_SIZE];
	ds_encode_record(features, rec);
	for(int w = 0; w < DS_RECORD_SIZE / 4; w++)
		flash_words[w] = (uint32_t)rec[w*4] | ((uint32_t)rec[w*4+1] << 8) | ((uint32_t)rec[w*4+2] << 16) | ((uint32_t)rec[w*4+3] << 24);
	flash_features = features;
	flash_step = FLASH_ERASE;
}

static void flash_finish(int ok)
{
	uint16_t check = 0;
	ok = ok && ds_decode_record((const uint8_t *)SETTINGS_PAGE_ADDR, &check) && check == flash_features;
	ds_saved(&settings, ok);
	flash_step = FLASH_IDLE;
	status_pending = 1;
}

static void flash_tick(void)
{
	if(flash_step == FLASH_ERASE)
	{
		flash_event = 0;
		uint32_t err = sd_flash_page_erase(SETTINGS_PAGE_ADDR / 4096);
		if(err == NRF_SUCCESS) flash_step = FLASH_ERASING;
		else if(err != NRF_ERROR_BUSY) flash_finish(0);
		return;
	}
	if(!flash_event) return;
	flash_event = 0;
	if(flash_step == FLASH_ERASING)
	{
		if(!flash_ok) { flash_finish(0); return; }
		if(sd_flash_write((uint32_t *)SETTINGS_PAGE_ADDR, flash_words, DS_RECORD_SIZE / 4) == NRF_SUCCESS)
			flash_step = FLASH_WRITING;
		else flash_finish(0);
	}
	else if(flash_step == FLASH_WRITING) flash_finish(flash_ok);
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
	flash_tick();
	if(rx_pending && flash_step == FLASH_IDLE)
	{
		eDsAction action = ds_command(&settings, rx_buf, rx_len, unlock_left_ms(ms) > 0);
		rx_pending = 0;
		if(action == DS_ACTION_SAVE)
			flash_save_start(settings.active);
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
	int interval = ble_link_conn_interval_units();
	int mtu = ble_link_mtu();
	int octets = ble_link_max_tx_octets();
	buf[16] = (int8_t)ble_link_rssi();
	buf[17] = interval > 255 ? 255 : interval;
	buf[18] = mtu > 255 ? 255 : mtu;
	buf[19] = octets > 255 ? 255 : octets;
}

void settings_store_packet_sent(const uint8_t *packet)
{
	if(packet[0] == 8) status_pending = 0;
}
