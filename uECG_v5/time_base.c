#include "time_base.h"
#include "nrf.h"

static volatile uint32_t ms_time = 0; //whole seconds counted by the interrupt, in ms
static volatile uint8_t timer_on = 0;

void time_start(void)
{
	NRF_TIMER2->MODE = TIMER_MODE_MODE_Timer;
	NRF_TIMER2->BITMODE = 3; //32-bit
	NRF_TIMER2->CC[0] = 1000000; //1 s at 1 MHz
	NRF_TIMER2->PRESCALER = 4; //16 MHz / 2^4
	NRF_TIMER2->INTENSET = (TIMER_INTENSET_COMPARE0_Enabled << TIMER_INTENSET_COMPARE0_Pos);
	NRF_TIMER2->SHORTS = 1; //COMPARE[0] -> CLEAR
	NVIC_EnableIRQ(TIMER2_IRQn);
	NVIC_SetPriority(TIMER2_IRQn, 2);
	ms_time = 0;
	NRF_TIMER2->TASKS_START = 1;
	timer_on = 1;
}

void time_stop(void)
{
	NVIC_DisableIRQ(TIMER2_IRQn);
	NRF_TIMER2->TASKS_SHUTDOWN = 1;
	timer_on = 0;
}

uint32_t millis(void)
{
	NRF_TIMER2->TASKS_CAPTURE[2] = 1;
	uint32_t tv = NRF_TIMER2->CC[2];
	return ms_time + tv/1000;
}

void TIMER2_IRQHandler(void)
{
	NRF_TIMER2->EVENTS_COMPARE[0] = 0;
	ms_time += 1000;
}

void delay_ms(uint32_t ms)
{
	if(!timer_on) return;
	uint32_t start = millis();
	while(millis() - start < ms) ;
}
