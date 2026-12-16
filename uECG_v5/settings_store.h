//The hardware side of the runtime settings (device_settings.h): the flash
//page, the write window after a short button press, applying a setting to
//the sensors and LEDs, and when the status packet is due.
#ifndef SETTINGS_STORE_H
#define SETTINGS_STORE_H

#include <stdint.h>

//Loads the saved settings and applies them. Call after the sensors are
//initialized and before the main loop.
void settings_store_init(void);

//1 while the feature (DS_PARAM_*) is on.
int settings_feature(uint8_t param);

//A short button press: writes are accepted for DS_UNLOCK_MS.
void settings_store_unlock(uint32_t ms);

//A write arrived on the settings characteristic (radio, any context).
void settings_store_received(const volatile uint8_t *buf, int len);

//Main loop, right after the ADC sample was read, so SPI writes to the
//sensors fall between two samples: handles a received command, applies
//changes, schedules the periodic status packet.
void settings_store_tick(uint32_t ms);

//Status packet type 8: due, fill (20 bytes, caller zeroes), and the
//radio's report that a copied packet was notified.
int settings_store_status_pending(void);
void settings_store_fill_status(uint8_t *buf);
void settings_store_packet_sent(const uint8_t *packet);

#endif
