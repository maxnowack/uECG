//uECG PCB v4.5/v4.52 for the SDK's boards.h, which nrf_bootloader.c
//includes: the bootloader uses no LED or button through it (main.c drives
//SYS_ON and the red LED itself; the update mode is entered by the
//application, never by the button).
#ifndef CUSTOM_BOARD_H
#define CUSTOM_BOARD_H

#define LEDS_NUMBER 0
#define LEDS_ACTIVE_STATE 1
#define LEDS_LIST {}
#define LEDS_INV_MASK 0
#define BUTTONS_NUMBER 0
#define BUTTONS_ACTIVE_STATE 0
#define BUTTONS_LIST {}
#define BUTTON_PULL NRF_GPIO_PIN_NOPULL

#endif
