#include "ui.h"
#include "leds.h"
#include "board_config.h"
#include "ecg_processor.h"
#include "time_base.h"
#include "settings_store.h"
#include "device_settings.h"
#include "ble_link.h"


#define UI_ALIVE_PERIOD_MS 4000  //"I'm on" flash interval, only while no app is connected
#define UI_ALIVE_FLASH_MS 80
#define UI_ALIVE_LEVEL 90        //dim, it repeats all the time
#define UI_BEATS_SHOW_MS 30000   //heartbeat flashes after power-on and after a short press
#define UI_BATT_GOOD_MV 3800
#define UI_BATT_LOW_MV 3500

typedef struct
{
	uint8_t r, g, b;
	uint16_t on_ms, off_ms;
} ui_step;

static ui_step seq[8];
static int seq_len = 0;
static int seq_pos = 0;
static uint32_t seq_next = 0;
static uint32_t alive_last = 0;
static uint32_t beats_until = 0;
static uint32_t held_refresh = 0;
static int held = 0;

static void seq_add(uint8_t r, uint8_t g, uint8_t b, uint16_t on_ms, uint16_t off_ms)
{
	if(seq_len >= (int)(sizeof(seq)/sizeof(seq[0]))) return;
	seq[seq_len].r = r;
	seq[seq_len].g = g;
	seq[seq_len].b = b;
	seq[seq_len].on_ms = on_ms;
	seq[seq_len].off_ms = off_ms;
	seq_len++;
}

static void seq_clear(uint32_t ms)
{
	seq_len = 0;
	seq_pos = 0;
	seq_next = ms;
}

static void battery_color(uint8_t *r, uint8_t *g, uint8_t *b)
{
	int mv = dev_state.battery_mv;
	if(mv >= UI_BATT_GOOD_MV) { *r = 0; *g = 255; *b = 0; }
	else if(mv >= UI_BATT_LOW_MV) { *r = 255; *g = 150; *b = 0; }
	else { *r = 255; *g = 0; *b = 0; }
}

void ui_startup_ok(void)
{
	uint32_t ms = millis();
	leds_set_default_color(255, 0, 110); //pink heartbeat flash
	leds_pulse(0, 255, 0, 1000);
	alive_last = ms + 1000;
	beats_until = ms + 1000 + UI_BEATS_SHOW_MS;
	seq_clear(ms + 1200);
}

void ui_startup_error(int blinks)
{
	for(int x = 0; x < blinks; x++)
	{
		leds_pulse(255, 0, 0, 300);
		delay_ms(600);
	}
	delay_ms(600);
}

void ui_tick(uint32_t ms)
{
	//heartbeat flashes come from r_detector.c, gated by ecg_params.led_enabled
	ecg_params.led_enabled = (!held && (int32_t)(beats_until - ms) > 0);
	if(held) return;

	if(seq_pos < seq_len)
	{
		if((int32_t)(ms - seq_next) >= 0)
		{
			ui_step *s = &seq[seq_pos++];
			leds_pulse(s->r, s->g, s->b, s->on_ms);
			seq_next = ms + s->on_ms + s->off_ms;
		}
		return;
	}
	if((int32_t)(ms - seq_next) < 0) return; //let the last step finish

	if((int32_t)(ms - alive_last) >= UI_ALIVE_PERIOD_MS)
	{
		alive_last = ms;
		seq_clear(ms);
		//No flash while the app is connected: off the skin the electrodes float, and every
		//flash couples into the ECG as a dip the analysis takes for a beat (a false 4 s
		//pause each time, workspace plans/SENSOR_OFF_BODY.md). The app shows the
		//connection and the battery meanwhile.
		if(ble_link_connected())
			return;
		if(settings_feature(DS_PARAM_ALIVE_LED)) //switched off in the app: the low-battery flash below stays
			seq_add(0, 0, UI_ALIVE_LEVEL + 60, UI_ALIVE_FLASH_MS, 250);
		if(dev_state.battery_mv < UI_BATT_LOW_MV)
			seq_add(UI_ALIVE_LEVEL + 60, 0, 0, UI_ALIVE_FLASH_MS, 0);
	}
}

void ui_button_held(uint32_t held_ms)
{
	uint32_t ms = millis();
	held = 1;
	ecg_params.led_enabled = 0;
	if(held_ms >= UI_OFF_HOLD_MS && ms - held_refresh > 80)
	{
		held_refresh = ms;
		leds_pulse(255, 0, 0, 150); //steady red: release now to switch off
	}
}

void ui_button_released(uint32_t held_ms)
{
	uint32_t ms = millis();
	held = 0;
	if(held_ms < 25 || held_ms >= UI_OFF_HOLD_MS) return; //noise, or power off (handled in main)
	settings_store_unlock(ms); //the app may change settings for a while (workspace docs/adr/0004)
	uint8_t r, g, b;
	battery_color(&r, &g, &b);
	seq_clear(ms);
	for(int x = 0; x < 3; x++)
		seq_add(r, g, b, 200, 200);
	beats_until = ms + 1200 + UI_BEATS_SHOW_MS;
	alive_last = ms + 1200;
}

void ui_low_battery_off(void)
{
	for(int x = 0; x < 5; x++)
	{
		leds_pulse(255, 0, 0, 400);
		delay_ms(800);
		NRF_WDT->RR[0] = 0x6E524635;
	}
}
