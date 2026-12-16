#ifndef UI_H
#define UI_H

#include <stdint.h>

//User interface with one button and one RGB LED, see docs/bedienung.md.
//
//Colors have one meaning each:
//  green  - running, connected to the app
//  blue   - running, waiting for the app (Bluetooth advertising)
//  pink   - one flash per detected heartbeat (electrode check)
//A short press also opens the window in which the app may change settings.
//  yellow - battery half empty (status display only)
//  red    - battery low, error, or "release to switch off"

#define UI_OFF_HOLD_MS 2000 //hold the button at least this long, then release to switch off
#define UI_OFF_SETTLE_MS 100 //released this long without a bounce before the power goes off

void ui_startup_ok(void);           //1 s green: device is on
void ui_startup_error(int blinks);  //blocking: red blinks, 3 = ECG ADC, 2 = motion sensor
void ui_tick(uint32_t ms);          //call from the main loop
void ui_button_held(uint32_t held_ms);
void ui_button_released(uint32_t held_ms); //short press: battery status, then heartbeats for 30 s
void ui_low_battery_off(void);      //blocking: 5 slow red blinks before power off

#endif
