//Bring-up image for SoftDevice S132 on the uECG board (workspace
//plans/NORDIC_BLE_STACK.md, Phase 1): holds the power, advertises the
//sensor's name and the Heart Rate service, LED green when the stack runs,
//red when it refused (error code blinked out as red pulses). Releasing the
//button after a 2 s hold switches off. Replaced by main.c in Phase 2.
#include <stdint.h>
#include "nrf.h"
#include "board_config.h"
#include "leds.h"
#include "urf_timer.h"
#include "ble_link.h"

int main(void)
{
	board_config_init();
	board_power_on(); //latches SYS_ON and enables the DC/DC converter before the SoftDevice owns POWER
	time_start();
	leds_init(board_config.led_r, board_config.led_g, board_config.led_b, board_config.out_driver);

	char name[] = "uECG v4.0";
	name[8] = (char)('0' + board_config.version % 10);
	uint32_t err = ble_link_init(name);
	if(err) leds_set(255, 0, 0);
	else leds_set(0, 80, 0);

	uint32_t pressed_at = 0;
	int armed = 0;
	while(1)
	{
		uint32_t ms = millis();
		int btn = board_read_button();
		if(!armed) { if(!btn) armed = 1; }
		else if(btn) { if(!pressed_at) pressed_at = ms ? ms : 1; }
		else if(pressed_at)
		{
			if(ms - pressed_at >= 2000) { leds_set(0, 0, 0); delay_ms(100); NRF_GPIO->OUTCLR = 1u << board_config.sys_ON; while(1); }
			pressed_at = 0;
		}
		__WFE();
	}
}
