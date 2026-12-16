/**
 */

#include <stdbool.h>
#include <stdint.h>
#include <math.h>
#include "mcp3911.h"
//#include "bmi160.h"
#include "leds.h"
#include "ecg_processor.h"
#include "urf_timer.h"
#include "urf_radio.h"
#include "urf_ble_peripheral.h"
#include "ble_const.h"
#include "board_config.h"
#include "radio_functions.h"
#include "spim_functions.h"
#include "imu_processor.h"
#include "ui.h"
#include "settings_store.h"
#include "device_settings.h"

//Sleeps until the next event: an interrupt (ADC sample about every 1 ms,
//SPI, radio, timers) or one that came since the last sleep. Everything the
//main loop waits for is raised by an interrupt, so it only runs later by
//the wake-up time, a few microseconds; the BLE link itself runs in the
//radio and timer interrupts. Plan: workspace plans/DEVICE_POWER_AND_CONTROL.md, phase 3.
static void sleep_until_event()
{
	//nRF52832 erratum 87: a pending FPU exception flag keeps the CPU awake
	__set_FPSCR(__get_FPSCR() & ~0x9Fu);
	(void)__get_FPSCR();
	NVIC_ClearPendingIRQ(FPU_IRQn);
	//the first WFE sleeps, or returns at once for an event that came while the
	//loop ran; SEV + WFE then clear the event register for the next round
	__WFE();
	__SEV();
	__WFE();
}

//openocd -f interface/stlink-v2.cfg -f target/nrf52.cfg
//flash write_image erase _build/nrf52832_xxaa.hex

int battery_mv = 3500; //by default non zero to prevent power off before actual measurement
int battery_low_threshold = 3200;

void fast_clock_start()
{
	NRF_CLOCK->EVENTS_HFCLKSTARTED = 0;
	NRF_CLOCK->TASKS_HFCLKSTART = 1;
	while (NRF_CLOCK->EVENTS_HFCLKSTARTED == 0) {}
}
void slow_clock_start()
{
	NRF_CLOCK->LFCLKSRC = 0;
	NRF_CLOCK->TASKS_LFCLKSTART = 1;
	while (NRF_CLOCK->EVENTS_LFCLKSTARTED == 0) {}
}
void fast_clock_stop()
{
	slow_clock_start();
	NRF_CLOCK->TASKS_HFCLKSTOP = 1;
}

void switch_to_ble()
{
	rf_disable();
	ble_init_radio();
}

void switch_to_fr32()
{
	rf_disable();
//	fr_poweroff();
	rf_init(21, 1000, 0);
	rf_listen();
}

void switch_to_fr64()
{
	rf_disable();
//	fr_poweroff();
	rf_init(21, 1000, 3);
	rf_listen();
}

int main(void)
{
	int init_ok = 1;

	fast_clock_start();
	time_start();
	board_config_init();
	device_config_init();
	board_power_on();
	board_analog_on();

	leds_init(board_config.led_r, board_config.led_g, board_config.led_b, board_config.out_driver);

	leds_set(0, 0, 0);

	spi_init();

	//IMU first: on PCB v4.52 the LSM6DS3 must have its I2C interface disabled before any
	//MCP3911 traffic runs over the shared SCLK/COPI lines (see lsm6ds3.c)
	bmi160_init(board_config.bmi_CS, board_config.bmi_INT);
	int imu_ok = bmi160_is_ok();

	mcp3911_init(board_config.mcp_CS, board_config.mcp_DR);
	if(!mcp3911_is_ok())
	{
		init_ok = 0;
		ui_startup_error(3); //ECG ADC does not answer
	}

	if(!imu_ok)
	{
		init_ok = 0;
		ui_startup_error(2); //motion sensor does not answer
	}
//	leds_set(0, 255, 0);

	delay_ms(100);

	ecg_processor_init();

	radio_fill_ble_services();
	radio_set_mode(dev_config.radio_mode);

	settings_store_init(); //saved runtime settings: gyroscope, skin channel, LED

	ui_startup_ok(); //also after a sensor error: the device runs, just without that sensor
	(void)init_ok;

	dev_state.battery_mv = board_read_battery();

	NRF_WDT->CRV = 4*32768; //4 seconds timeout - impossible to miss during normal operation
	NRF_WDT->TASKS_START = 1;

	while(1)
	{
		NRF_WDT->RR[0] = 0x6E524635; //reload watchdog
		uint32_t ms = millis();


		//the button that powered the board on may still be held when the main loop starts:
		//only react to presses that begin after it was released once
		static int btn_armed = 0;
		if(!btn_armed)
		{
			if(!board_read_button()) btn_armed = 1;
		}
		else if(board_read_button())
		{
			dev_state.led_overriden = 1;
			if(!dev_state.btn_pressed)
			{
				dev_state.btn_pressed = 1;
				dev_state.btn_on_time = ms;
			}
			ui_button_held(ms - dev_state.btn_on_time); //turns steady red once releasing would switch off
		}
		else
		{
			dev_state.led_overriden = 0;
			if(dev_state.btn_pressed)
			{
				dev_state.btn_pressed = 0;
				uint32_t btn_time = ms - dev_state.btn_on_time;
				ui_button_released(btn_time); //short press: battery status, then heartbeats for 30 s
				if(btn_time >= UI_OFF_HOLD_MS)
				{
					leds_set(0, 0, 0);
					//let the contact stop bouncing first: a bounce after SYS_ON drops can
					//power the board up again, and the bootloader latches SYS_ON at once
					uint32_t up_since = millis();
					while(millis() - up_since < UI_OFF_SETTLE_MS)
					{
						NRF_WDT->RR[0] = 0x6E524635;
						if(board_read_button()) up_since = millis();
					}
					board_power_off(); //v5: clears SYS_ON, the load switch opens now that the button is released
					while(1); //wait for the supply to drop; if power stays (e.g. USB/ST-Link), the watchdog resets after 4 s
				}
			}
		}
		ui_tick(ms);
		if(mcp3911_read())
		{
			process_mcp_data();
			//need to read BMI data right after MCP data are available so transfer won't be interrupted
			if(ms - bmi.imu_read_time > 10)
			{
				bmi160_read();
				process_imu_data(&bmi);
				bmi.T = 0.25f*NRF_TEMP->TEMP;
				NRF_TEMP->TASKS_START = 1;
				bmi.imu_read_time = ms;
				static int prev_bmi_ax = 0;
				static int prev_bmi_ay = 0;
				static int prev_bmi_az = 0;
				static int last_bmi_change = 0;
				if(prev_bmi_ax != bmi.raX || prev_bmi_ay != bmi.raY || prev_bmi_az != bmi.raZ) last_bmi_change = millis();
				prev_bmi_ax = bmi.raX;
				prev_bmi_ay = bmi.raY;
				prev_bmi_az = bmi.raZ;
				if(ms - last_bmi_change > 500) //impossible during normal operation: noise would be present anyway
				{
					static int in_bmi_reinit = 0;
					if(in_bmi_reinit)
					{
						if(bmi160_reinit_done()) in_bmi_reinit = 0;
						last_bmi_change = ms;
					}
					else if(!bmi160_is_ok())
					{
						in_bmi_reinit = 1;
						bmi160_reinit_start(); //reset settings
					}
				}
			}
			else if(ms - bmi.imu_read_time > 5 && ms - bmi.steps_read_time > 311)
			{
				bmi.steps_read_time = ms;
				bmi160_read_steps();
			}
			else if(ms - bmi.imu_read_time > 5 && ms - bmi.temp_read_time > 573)
			{
				bmi.temp_read_time = ms;
//				bmi160_read_temp();
			}
			settings_store_tick(ms); //between two samples: its SPI writes cannot collide with a read
		}

		radio_process_sending();

		if(ms - dev_state.battery_update_time > 503)
		{
			dev_state.battery_mv = (7*dev_state.battery_mv + board_read_battery())/8;
			dev_state.battery_update_time = ms;
			if(dev_state.battery_mv < 3200 && ms > 10000) //too low battery - shutdown or LP mode
			{
				ui_low_battery_off();
				board_power_off();
			}
		}

		//only while the ADC runs: its samples are the wake-up that keeps
		//button, LED and radio sending on time (otherwise only once a second)
		if(settings_feature(DS_PARAM_CPU_SLEEP) && mcp3911_is_ok())
			sleep_until_event();
	}

}
