//The ECG at 488 Hz without gaps (workspace docs/adr/0008-ecg-488hz-gapless.md).
//
//ecg_stream_push() takes every ADC sample (976.5625 Hz), low-pass filters
//it (31-tap FIR, flat to 150 Hz, -33 dB at 244 Hz, below -55 dB from
//260 Hz) and keeps every second output: 488.28125 Hz. Every
//ECG_LONG_SAMPLES samples become one packet type 9, format 2
//(ecg_long.h), kept in a ring of ECG_STREAM_RING packets (36 s). The
//sender takes packets in order with ecg_stream_next() and each one once;
//ecg_stream_rewind() goes back after a new subscription, so the packet in
//flight at a dropped connection is sent again. When the ring is full the
//oldest packet is dropped; its samples show as missing ids.
//
//Numbering: the sample at ADC position p (push_beat() in ecg_processor.c)
//is 488 Hz sample p / 2 when p is even, so a sensor beat at p lies in
//sample p / 2 at phase p % 2. A packet's data id is its newest sample's
//number plus one, 16 bit, as in type 1.
//
//Plain C without hardware access: tests/test_ecg_stream.c.
#ifndef ECG_STREAM_H
#define ECG_STREAM_H

#include <stdint.h>
#include "ecg_long.h"

#define ECG_STREAM_TAPS		31
#define ECG_STREAM_DELAY	15 //group delay of the filter, in ADC samples
#define ECG_STREAM_RING		360

void ecg_stream_init(void);
//value: the ADC sample at position pos976; bpm goes into finished packets
void ecg_stream_push(int value, uint32_t pos976, uint8_t bpm);
//copies the next packet not yet taken to out, returns its length or 0
int ecg_stream_next(uint8_t *out);
//makes the last n packets taken (as far as the ring still holds them) the
//next ones again
void ecg_stream_rewind(int n);
//packets waiting to be taken
int ecg_stream_backlog(void);

//Packets dropped unsent because the ring was full, and packets taken for
//sending (repeats after a rewind included), since start. They wrap.
uint32_t ecg_stream_dropped(void);
uint32_t ecg_stream_taken(void);

//The app missed the packet with this id (the 16-bit id in its type 9
//header): send it again before the next new one, if the ring still holds
//it. Up to ECG_STREAM_RESEND_QUEUE requests wait; more are ignored
//(workspace docs/adr/0010). Counters since start: requests received, and
//packets sent again.
#define ECG_STREAM_RESEND_QUEUE	16
void ecg_stream_request(uint16_t id);
uint32_t ecg_stream_requests(void);
uint32_t ecg_stream_resent(void);

#endif
