#ifndef TIME_BASE_H
#define TIME_BASE_H
#include <stdint.h>

//Milliseconds since time_start(), from TIMER2 (1 MHz, wraps into an
//interrupt once a second). Taken from urf_lib's urf_timer when urf_lib was
//removed (workspace docs/adr/0011-nordic-softdevice-and-secure-dfu.md);
//only what the firmware uses is kept.
void time_start(void);
void time_stop(void);
uint32_t millis(void);
void delay_ms(uint32_t ms);

#endif
